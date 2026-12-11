#!/usr/bin/env python3
"""Explore separable Lorentzian fits in the DIAMON/DMN SIFs, outside A4SQP."""

import argparse
import os
from pathlib import Path
import re
import tempfile
import time

import numpy as np
from scipy.linalg import eigh, lstsq
from scipy.linalg.blas import dsyrk


def study_path(path, root_variable):
    """Resolve a CLI path within the directory selected by the operator."""
    root = Path(os.environ.get(root_variable, ".")).resolve()
    candidate = (root / path).resolve()
    if not candidate.is_relative_to(root):
        raise ValueError(f"{path} is outside {root_variable} ({root})")
    return candidate


def study_input(path, root_variable):
    path = study_path(path, root_variable)
    if not path.is_file():
        raise ValueError(f"Expected a regular input file: {path}")
    return path


def sif_column(text, section, prefix):
    pattern = rf"^\s*{section}\s+{prefix}(\d+)\s+(\S+)"
    pairs = sorted(re.findall(pattern, text, re.MULTILINE), key=lambda pair: int(pair[0]))
    if any(int(index) != i for i, (index, _) in enumerate(pairs, 1)):
        raise ValueError(f"Missing entry in {section} {prefix}")
    return np.array([float(value) for _, value in pairs])


class PowderFit:
    def __init__(self, path, seed_centres):
        text = study_input(path, "MASTSIF").read_text()
        self.x = sif_column(text, "RE", "X")
        self.y = sif_column(text, "RE", "Y")
        self.fixed = sif_column(text, "RE", "POS")
        cols = [sif_column(text, "START1", field) for field in ("WEIGHT", "WIDTH", "POSIT")]
        self.start = np.array([v for v in cols if v.size])
        if self.x.size != 4643 or self.y.shape != self.x.shape or self.start.shape not in ((2, 33), (3, 33)):
            raise ValueError(f"Unexpected powder fit dimensions in {path}")
        if len(self.start) == 2 and self.fixed.size != 33:
            raise ValueError(f"Missing fixed peak centres in {path}")
        if seed_centres:
            from scipy.ndimage import gaussian_filter1d
            from scipy.signal import find_peaks
            if len(self.start) != 3:
                raise ValueError("Peak seeding requires movable centres")
            indices, props = find_peaks(gaussian_filter1d(self.y, 3), distance=14, prominence=.01)
            strongest = np.argsort(props["prominences"])[-33:]
            if len(strongest) != 33:
                raise ValueError("Too few peaks for this seeding experiment")
            self.start[2] = self.x[np.sort(indices[strongest])]

    def basis(self, z):
        centres = z[2] if len(z) == 3 else self.fixed
        offsets = centres[:, None] - self.x
        widths = z[1, :, None]
        return widths / np.pi / (offsets**2 + widths**2)

    def derivatives(self, z):
        weights, widths = z[:2]
        centres = z[2] if len(z) == 3 else self.fixed
        d = centres[:, None] - self.x
        w = widths[:, None]
        k = 1 / (d*d + w*w)
        b = w*k / np.pi
        r = weights @ b - self.y
        bw = (1 - 2*w*w*k)*k / np.pi
        bp = -2*d*b*k
        rows = [b, weights[:, None]*bw]
        if len(z) == 3:
            rows.append(weights[:, None]*bp)
        jac_t = np.vstack(rows)
        gram = dsyrk(2., jac_t, lower=1)
        h = np.tril(gram) + np.tril(gram, -1).T
        scales = np.sqrt(np.maximum(h.diagonal(), 1e-30))

        # Only parameters of the same peak share a residual second derivative.
        a = np.arange(len(weights))
        iw = a + len(a)
        ip = iw + len(a)
        h[a, iw] += 2*bw @ r
        h[iw, a] = h[a, iw]
        h[iw, iw] += 2*weights*((b*k*(-6 + 8*w*w*k)) @ r)
        if len(z) == 3:
            h[a, ip] += 2*bp @ r
            h[ip, a] = h[a, ip]
            h[iw, ip] += 2*weights*((-2*d*k*k/np.pi*(1 - 4*w*w*k)) @ r)
            h[ip, iw] = h[iw, ip]
            h[ip, ip] += 2*weights*((b*k*(-2 + 8*d*d*k)) @ r)
        return r @ r, 2*jac_t @ r, h, scales


class ProjectedFit:
    def __init__(self, model, penalty):
        self.model = model
        self.target = np.zeros_like(model.start)
        self.penalty = np.ones_like(model.start)
        if penalty == "weights":
            self.penalty[1:] = 0
        elif penalty == "anchored":
            self.target[1:] = model.start[1:]
            self.penalty[1:] = 1 / .02**2

    def evaluate(self, v, mu, derivatives):
        model = self.model
        z = model.start.copy()
        n = z.shape[1]
        z[1:] = v.reshape(z[1:].shape)
        z[1] = np.exp(z[1])
        basis = model.basis(z)
        augmented = np.vstack((basis.T, np.sqrt(mu)*np.eye(n)))
        z[0] = lstsq(augmented, np.r_[model.y, np.zeros(n)], cond=1e-13, lapack_driver="gelsy")[0]
        penalty = mu*np.sum(self.penalty*(z - self.target)**2)
        if not derivatives:
            residuals = z[0] @ basis - model.y
            return residuals @ residuals + penalty

        f, g, h, scales = model.derivatives(z)
        g += 2*mu*(self.penalty*(z - self.target)).ravel()
        h.flat[::z.size+1] += 2*mu*self.penalty.ravel()
        # Implicit differentiation of the conditional weight solve.
        cross = h[:n, n:]
        reduced = h[n:, n:] - cross.T @ lstsq(h[:n, :n], cross, cond=1e-14)[0]
        raw = g[n:]
        chain = np.ones_like(raw)
        chain[:n] = z[1]
        reduced = reduced*chain[:, None]*chain
        reduced.flat[::len(raw)+1] += np.r_[raw[:n]*z[1], np.zeros(len(raw)-n)]
        return f + penalty, raw*chain, reduced, np.maximum(scales[n:]*chain, 1e-5), z, raw


def trust_step(eigenvalues, gradient, radius):
    def step(shift):
        return -gradient / np.maximum(eigenvalues + shift, 1e-17)
    if eigenvalues[0] > 0 and np.linalg.norm(step(0)) <= radius:
        return step(0)
    low = max(-eigenvalues[0], 0.)
    high = low + max(np.linalg.norm(gradient)/radius, 1e-13)
    for _ in range(45):
        mid = (low + high)/2
        if np.linalg.norm(step(mid)) > radius:
            low = mid
        else:
            high = mid
    return step(high)


def run(path, args):
    model = PowderFit(path, args.seed_centres)
    if args.save:
        directory = study_path(args.save, "DIAMON_WORK_DIR")
        directory.mkdir(exist_ok=True, parents=True)
        endpoint = directory / f"{path.stem}.x"
        if endpoint.is_symlink() or (endpoint.exists() and not endpoint.is_file()):
            raise ValueError(f"Expected a regular endpoint file: {endpoint}")
    fit = ProjectedFit(model, args.penalty)
    n = model.start.shape[1]
    v = model.start[1:].ravel().copy()
    v[:n] = np.log(v[:n])
    schedule = {
        "all": (1, .01, 1e-4, 1e-6, 1e-8, 1e-10, 0),
        "weights": (1, .01, 1e-4, 1e-6, 1e-7, 1e-8, 1e-9, 1e-10, 1e-11, 1e-12, 0),
        "anchored": (1, .01, 1e-4, 1e-6, 1e-8, 1e-10, 1e-12, 1e-14, 0),
    }
    iterations = 0
    start = time.monotonic()
    for mu in schedule[args.penalty]:
        radius = 3.
        for _ in range(75):
            f, g, h, scale, z, raw = fit.evaluate(v, mu, True)
            eigenvalues, vectors = eigh(h/scale[:, None]/scale, driver="evd")
            if max(abs(raw)) < max(2e-9, .005*mu) and eigenvalues[0] > -1e-7:
                break
            iterations += 1
            projected = vectors.T @ (g/scale)
            step = trust_step(eigenvalues, projected, radius)
            dv = (vectors @ step)/scale
            shrink = max(1, np.max(abs(dv[:n])))
            dv /= shrink
            step /= shrink
            predicted = -(projected @ step + .5*(eigenvalues*step) @ step)
            if predicted <= 0:
                break
            trial = fit.evaluate(v + dv, mu, False)
            ratio = (f - trial)/predicted
            rounding = 1e-13*max(f, 1)
            if predicted < rounding and abs(f - trial) < rounding:
                trial_gradient = fit.evaluate(v + dv, mu, True)[1]
                if np.linalg.norm(trial_gradient/scale) < np.linalg.norm(g/scale):
                    ratio = 1
            if ratio > .05:
                v += dv
            if ratio < .25:
                radius = max(.25*np.linalg.norm(step), 1e-12)
            if ratio > .75 and np.linalg.norm(step)*shrink > .8*radius:
                radius = min(1e5, 2*radius)

        z = fit.evaluate(v, mu, True)[4]
        objective, gradient, _, _ = model.derivatives(z)
        error = np.linalg.norm(gradient, np.inf)
        print(f"{path.stem}\t{args.penalty}\t{mu:g}\t{iterations}\t{time.monotonic()-start:.3f}"
              f"\t{objective:.12g}\t{error:.8g}\t{np.max(abs(z)):.8g}", flush=True)
        if args.save:
            # Publish a complete endpoint without writing through an existing link.
            out = tempfile.NamedTemporaryFile(dir=directory, mode="w", delete=False)
            try:
                with out:
                    np.savetxt(out, z.T.ravel(), fmt="%.17g")
                os.replace(out.name, endpoint)
            finally:
                Path(out.name).unlink(missing_ok=True)
        if error <= args.tol:
            break


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("sifs", type=Path, nargs="+", help="SIF files under MASTSIF (default: current directory)")
    parser.add_argument("--penalty", choices=("weights", "all", "anchored"), default="weights")
    parser.add_argument("--seed-centres", action="store_true", help="seed all free centres from the observed profile")
    parser.add_argument("--tol", type=float, default=1e-5, help="original full objective gradient infinity norm")
    parser.add_argument("--save", type=Path, help="endpoint directory under DIAMON_WORK_DIR (default root: current directory)")
    args = parser.parse_args()
    print("problem\tpenalty\tmu\tsteps\tseconds\tobjective\tgradient_inf\tmax_abs_parameter")
    for sif in args.sifs:
        try:
            run(sif, args)
        except (OSError, ValueError) as exc:
            parser.error(str(exc))
