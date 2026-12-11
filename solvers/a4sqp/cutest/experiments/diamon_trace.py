#!/usr/bin/python3
"""Compute offline DIAMON area spectra and summarize original CUTEst gradient traces."""
import argparse
import csv
from pathlib import Path
import sys

import numpy as np

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
from diamon_study import PowderFit, study_input


def row(model, trial, mu, objective, point, gradient):
    basis = model.basis(point)
    residual = point[0] @ basis - model.y
    check = float(residual @ residual)
    if not np.isclose(check, objective, rtol=1e-8, atol=1e-7):
        raise ValueError(f"objective mismatch at trial {trial}: {check} vs {objective}")
    # Orthogonal factor preserves singular values and right singular vectors.
    tri = np.linalg.qr(basis.T, mode='r')
    _, singular, directions = np.linalg.svd(tri, full_matrices=False)
    rank = sum(singular > max(basis.shape)*np.finfo(float).eps*singular[0])
    weak = directions[-1].copy()
    indices = np.argsort(-abs(weak))
    weak *= np.sign(weak[indices[0]])
    out = dict(trial=trial, mu=mu, objective=objective, rank=rank,
               condition=singular[0]/singular[-1] if singular[-1] else np.inf,
               max_abs_area=max(abs(point[0])))
    for j, field in enumerate(('area', 'width', 'centre')[:len(point)]):
        i = np.argmax(abs(gradient[j]))
        out[field+'_gradient'] = abs(gradient[j,i])
        out[field+'_peak'] = i+1
    out['weakest_direction'] = ' '.join(f'{i+1}:{weak[i]:+.4f}' for i in indices[:4])
    out['singular_values'] = ' '.join(f'{s:.10g}' for s in singular)
    return out


def run(model, trace):
    if not trace:
        f, g, _, _ = model.derivatives(model.start)
        yield row(model, -1, 0, f, model.start, g.reshape(model.start.shape))
        return
    with study_input(trace, 'DIAMON_WORK_DIR').open() as lines:
        n = model.start.size
        for line in lines:
            if not line.startswith('VP_POINT '):
                continue
            values = line.split()
            if len(values) != 4 + 2*n:
                raise ValueError(f'incomplete point in {trace}')
            data = np.array(values[4:], dtype=float).reshape((2, 33, -1))
            yield row(model, int(values[1]), float(values[2]), float(values[3]), data[0].T, data[1].T)


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('sif', type=Path, help='SIF file under MASTSIF (default: current directory)')
    parser.add_argument('trace', nargs='?', type=Path, help='trace file under DIAMON_WORK_DIR (default: current directory)')
    args = parser.parse_args()
    try:
        rows = run(PowderFit(args.sif, False), args.trace)
        first = next(rows, None)
        if first is None:
            parser.error('trace contains no VP_POINT records')
        writer = csv.DictWriter(sys.stdout, delimiter='\t', fieldnames=first.keys())
        writer.writeheader()
        writer.writerow(first)
        writer.writerows(rows)
    except (OSError, ValueError) as exc:
        parser.error(str(exc))
