/* Standalone SUNDIALS 6.x (double) experiment, GPL-2.0-or-later.
 * See ../SENSITIVITY.md. No ASCEND library or model compiler required.
 * x' = a z, z = k x, x(0) = u. Optional single upward crossing z = c
 * changes a from 1 to 2 and sets x+ = r x-. Output is z(1).
 */
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <idas/idas.h>
#include <idas/idas_ls.h>
#include <nvector/nvector_serial.h>
#include <sunlinsol/sunlinsol_dense.h>

enum { U, K, C, R, NP };
enum method { VALUE, FORWARD, ADJOINT };
typedef struct {
    double a, k, c, start;
    void *mem;
    N_Vector y, yp, s[NP], sp[NP], b, bp, q;
    SUNMatrix A, B;
    SUNLinearSolver ls, lsB;
} Segment;

#define V(v,i) NV_Ith_S(v,i)
#define CHECK(call) do { int flag_ = (call); if (flag_ != IDA_SUCCESS) { \
    fprintf(stderr, "%s returned %d\n", #call, flag_); exit(1); } } while (0)
#define REQUIRE(expr) do { if (!(expr)) { \
    fprintf(stderr, "Failed at line %d: %s\n", __LINE__, #expr); exit(1); } } while (0)

static int residual(double t, N_Vector y, N_Vector yp, N_Vector f, void *data){
    Segment *d = data;
    (void)t;
    V(f,0) = V(yp,0) - d->a * V(y,1);
    V(f,1) = V(y,1) - d->k * V(y,0);
    return 0;
}

static int root(double t, N_Vector y, N_Vector yp, double *g, void *data){
    (void)t; (void)yp;
    *g = V(y,1) - ((Segment *)data)->c;
    return 0;
}

static int tangent(int n, double t, N_Vector y, N_Vector yp, N_Vector f,
        N_Vector *s, N_Vector *sp, N_Vector *fs, void *data,
        N_Vector tmp1, N_Vector tmp2, N_Vector tmp3){
    (void)f; (void)yp; (void)tmp1; (void)tmp2; (void)tmp3;
    for(int i=0; i<n; ++i)
        residual(t, s[i], sp[i], fs[i], data);
    V(fs[K],1) -= V(y,0);
    return 0;
}

/* b = (lambda, mu1, mu2). Keep both residual multipliers algebraic. */
static int backward(double t, N_Vector y, N_Vector yp, N_Vector b,
        N_Vector bp, N_Vector f, void *data){
    Segment *d = data;
    (void)t; (void)y; (void)yp;
    V(f,0) = V(bp,0) + d->k * V(b,2);
    V(f,1) = V(b,1) - V(b,0);
    V(f,2) = V(b,2) - d->a * V(b,1);
    return 0;
}

static int quadrature(double t, N_Vector y, N_Vector yp, N_Vector b,
        N_Vector bp, N_Vector qdot, void *data){
    (void)t; (void)yp; (void)bp; (void)data;
    V(qdot,0) = -V(y,0) * V(b,2); /* integrate from end to start */
    return 0;
}

static double integrate(SUNContext ctx, Segment *d, enum method method,
        double x, double *sx, int find_event){
    d->mem = IDACreate(ctx);
    d->y = N_VNew_Serial(2, ctx);
    d->yp = N_VNew_Serial(2, ctx);
    REQUIRE(d->mem && d->y && d->yp);
    V(d->y,0) = x;
    V(d->y,1) = d->k * x;
    V(d->yp,0) = d->a * d->k * x;
    V(d->yp,1) = d->k * V(d->yp,0);
    CHECK(IDAInit(d->mem, residual, d->start, d->y, d->yp));
    CHECK(IDASetUserData(d->mem, d));
    CHECK(IDASStolerances(d->mem, 1e-11, 1e-13));
    d->A = SUNDenseMatrix(2, 2, ctx);
    REQUIRE(d->A);
    d->ls = SUNLinSol_Dense(d->y, d->A, ctx);
    REQUIRE(d->ls);
    CHECK(IDASetLinearSolver(d->mem, d->ls, d->A));
    if(find_event) CHECK(IDARootInit(d->mem, 1, root));
    if(method == FORWARD){
        for(int i=0; i<NP; ++i){
            d->s[i] = N_VClone(d->y);
            d->sp[i] = N_VClone(d->yp);
            REQUIRE(d->s[i] && d->sp[i]);
            V(d->s[i],0) = sx[i];
            V(d->s[i],1) = d->k * sx[i] + (i == K ? x : 0);
            V(d->sp[i],0) = d->a * V(d->s[i],1);
            V(d->sp[i],1) = d->k * V(d->sp[i],0) + (i == K ? V(d->yp,0) : 0);
        }
        CHECK(IDASensInit(d->mem, NP, IDA_STAGGERED, tangent, d->s, d->sp));
        CHECK(IDASensEEtolerances(d->mem));
        CHECK(IDASetSensErrCon(d->mem, SUNTRUE));
    }
    double t;
    int flag, ncheck;
    if(method == ADJOINT){
        CHECK(IDAAdjInit(d->mem, 20, IDA_HERMITE));
        flag = IDASolveF(d->mem, 1, &t, d->y, d->yp, IDA_NORMAL, &ncheck);
    }else{
        flag = IDASolve(d->mem, 1, &t, d->y, d->yp, IDA_NORMAL);
    }
    REQUIRE(flag == (find_event ? IDA_ROOT_RETURN : IDA_SUCCESS));
    if(method == FORWARD) CHECK(IDAGetSensDky(d->mem, t, 0, d->s));
    if(find_event) CHECK(IDARootInit(d->mem, 0, NULL));
    return t;
}

static double reverse(SUNContext ctx, Segment *d, double end, double lambda,
        double *gradient){
    int id;
    double t;
    d->b = N_VNew_Serial(3, ctx);
    d->bp = N_VNew_Serial(3, ctx);
    d->q = N_VNew_Serial(1, ctx);
    REQUIRE(d->b && d->bp && d->q);
    V(d->b,0) = V(d->b,1) = lambda;
    V(d->b,2) = d->a * lambda;
    N_VScale(-d->k * d->a, d->b, d->bp);
    N_VConst(0, d->q);
    CHECK(IDACreateB(d->mem, &id));
    CHECK(IDAInitB(d->mem, id, backward, end, d->b, d->bp));
    CHECK(IDASetUserDataB(d->mem, id, d));
    CHECK(IDASStolerancesB(d->mem, id, 1e-11, 1e-13));
    d->B = SUNDenseMatrix(3, 3, ctx);
    REQUIRE(d->B);
    d->lsB = SUNLinSol_Dense(d->b, d->B, ctx);
    REQUIRE(d->lsB);
    CHECK(IDASetLinearSolverB(d->mem, id, d->lsB, d->B));
    CHECK(IDAQuadInitB(d->mem, id, quadrature, d->q));
    CHECK(IDAQuadSStolerancesB(d->mem, id, 1e-10, 1e-12));
    CHECK(IDASetQuadErrConB(d->mem, id, SUNTRUE));
    CHECK(IDASolveB(d->mem, d->start, IDA_NORMAL));
    CHECK(IDAGetB(d->mem, id, &t, d->b, d->bp));
    CHECK(IDAGetQuadB(d->mem, id, &t, d->q));
    gradient[K] += V(d->q,0);
    return V(d->b,0);
}

static void release(Segment *d){
    IDAFree(&d->mem);
    SUNLinSolFree(d->ls);
    SUNMatDestroy(d->A);
    N_VDestroy(d->y);
    N_VDestroy(d->yp);
    if(d->b){
        SUNLinSolFree(d->lsB);
        SUNMatDestroy(d->B);
        N_VDestroy(d->b);
        N_VDestroy(d->bp);
        N_VDestroy(d->q);
    }
    if(d->s[0]) for(int i=0; i<NP; ++i){
        N_VDestroy(d->s[i]);
        N_VDestroy(d->sp[i]);
    }
}

static double run(SUNContext ctx, enum method method, const double *p,
        int event, double *grad){
    const double k = p[K], r = p[R];
    Segment left = {.a=1, .k=k, .c=p[C]}, right = {.a=2, .k=k};
    double sx[NP] = {1,0,0,0};
    double tau = integrate(ctx, &left, method, p[U], sx, event);
    double xm = V(left.y,0);
    Segment *last = &left;
    if(event){
        REQUIRE(fabs(tau - log(p[C]/(k*p[U]))/k) < 1e-8);
        if(method == FORWARD) for(int i=0; i<NP; ++i){
            double dt = ((i == C) - V(left.s[i],1)) / (k*k*xm);
            sx[i] = r * V(left.s[i],0) + (i == R ? xm : 0) - r*k*xm*dt;
        }
        right.start = tau;
        integrate(ctx, &right, method, r*xm, sx, 0);
        last = &right;
    }
    double value = V(last->y,1);
    if(method == FORWARD){
        for(int i=0; i<NP; ++i) grad[i] = V(last->s[i],1);
    }else if(method == ADJOINT){
        double lambda = k;
        grad[K] = V(last->y,0); /* direct output dependence */
        grad[C] = grad[R] = 0;
        if(event){
            lambda = reverse(ctx, &right, 1, lambda, grad);
            grad[K] += lambda * r*xm/k;
            grad[C] -= lambda * r/k;
            grad[R] += lambda * xm;
            lambda *= 2*r;
        }
        grad[U] = reverse(ctx, &left, tau, lambda, grad);
    }
    if(event) release(&right);
    release(&left);
    return value;
}

int main(void){
    SUNContext ctx;
    CHECK(SUNContext_Create(NULL, &ctx));
    double p[NP] = {1,1,2,0.75};
    for(int event=0; event<=1; ++event){
        double f[NP], a[NP], z = p[K]*p[U]*exp(p[K]);
        if(event) z *= p[R]*z/p[C];
        double power = event ? 2 : 1;
        double exact[NP] = {power*z/p[U], power*z*(1+1/p[K]),
            -event*z/p[C], event*z/p[R]};
        REQUIRE(fabs(run(ctx, FORWARD, p, event, f) - z) < 1e-8);
        REQUIRE(fabs(run(ctx, ADJOINT, p, event, a) - z) < 1e-8);
        printf("%s  z(1) = %.10f\ninput       exact       forward       adjoint    central FD\n",
            event ? "switch + reset" : "smooth", z);
        for(int i=0; i<NP; ++i){
            double old = p[i], h = old*1e-4;
            p[i] = old+h;
            double plus = run(ctx, VALUE, p, event, NULL);
            p[i] = old-h;
            double minus = run(ctx, VALUE, p, event, NULL);
            p[i] = old;
            double fd = (plus-minus)/(2*h);
            printf("  %c %13.8f %13.8f %13.8f %13.8f\n", "ukcr"[i], exact[i], f[i], a[i], fd);
            REQUIRE(fabs(f[i]-exact[i]) < 1e-7);
            REQUIRE(fabs(a[i]-exact[i]) < 1e-7);
            REQUIRE(fabs(fd-exact[i]) < 2e-6);
        }
    }
    CHECK(SUNContext_Free(&ctx));
    return 0;
}
