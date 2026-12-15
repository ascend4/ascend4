/* Standalone Linux memory/time benchmark. See README.md in this directory. */
#include "../a4sqp_c.h"
#include "chain.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/resource.h>
#include <time.h>

int main(int argc, char **argv){
	char *end = NULL;
	long size = argc > 1 ? strtol(argv[1],&end,10) : 0;
	if(size < 1 || size > 65535 || *end || argc > 3 || (argc == 3 && strcmp(argv[2],"stationary"))){
		fprintf(stderr,"Usage: %s N [stationary]\n",argv[0]);
		return 2;
	}
	int n = (int)size;
	double *x = malloc(3*(size_t)n*sizeof(*x));
	if(!x)return 2;
	double *lo = x+n, *hi = x+2*n;
	for(int i = 0; i < n; ++i){
		lo[i] = -10;
		hi[i] = 10;
		x[i] = argc == 3 ? 1 : 0.1*(i%3);
	}
	int result = 2;
	A4SqpProblem p = CreateA4SqpProblem(n,lo,hi,0,NULL,NULL,0,3*n-2,0,
		&chain_value,NULL,&chain_gradient,NULL,&chain_hessian);
	if(!p)goto done;
	if(!AddA4SqpStrOption(p,"hessian","EXACT_OBJ") || !AddA4SqpIntOption(p,"kkt_convergence",1))goto done;
	struct chain_test test = {0};
	struct A4SqpSolveStats stats;
	struct rusage usage;
	double obj = NAN, error = 0;
	clock_t start = clock();
	int status = A4SqpSolve(p,x,NULL,&obj,NULL,NULL,NULL,&test);
	double cpu = (clock()-start)/(double)CLOCKS_PER_SEC;
	if(!GetA4SqpSolveStatistics(p,&stats) || getrusage(RUSAGE_SELF,&usage))goto done;
	for(int i = 0; i < n; ++i){
		if(!isfinite(x[i]))goto done;
		error = fmax(error,fabs(x[i]-1));
	}
	printf("n=%d status=%d iterations=%d objective=%a error=%g KKT=%g CPU=%.6fs RSS=%ld KiB\n",
		n,status,stats.iterations,obj,error,stats.kkt_error,cpu,usage.ru_maxrss);
	result = status != A4SqpSolveSucceeded || !isfinite(obj) || error > 1e-6;
done:
	if(p)FreeA4SqpProblem(p);
	free(x);
	return result;
}
