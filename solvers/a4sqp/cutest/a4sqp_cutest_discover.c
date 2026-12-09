#include "solvers/a4sqp/cutest/a4sqp_cutest_discover.h"

#include <limits.h>
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "cutest.h"
#include "cutest_routines.h"

void a4sqp_cutest_lsq_residuals(int, const double *, int, double *, int *);
void a4sqp_cutest_lsq_jacobian_dense(int, const double *, int, int, double *, int *);

struct Probe {
	struct A4SqpDiscovery report;
	int count;
	unsigned char mask[];
};

#if defined(__linux__) && defined(PATH_MAX)
/* A cgroup can have a tighter limit than the host and its descendants can
 * inherit that limit. A missing controller/file leaves the configured cap. */
static int read_cgroup_bytes(const char *dir, const char *file, uint64_t *value){
	char path[PATH_MAX];
	int length = snprintf(path,sizeof(path),"%s/%s",dir,file);
	if(length < 0 || (size_t)length >= sizeof(path))return 0;
	FILE *input = fopen(path,"r");
	if(!input)return 0;
	unsigned long long bytes;
	int numeric = fscanf(input,"%llu",&bytes)==1;
	fclose(input);
	if(numeric)*value = bytes;
	return numeric;
}

static uint64_t cgroup_headroom(uint64_t budget){
	static const char root[] = "/sys/fs/cgroup";
	char path[PATH_MAX], line[PATH_MAX];
	FILE *membership = fopen("/proc/self/cgroup","r");
	if(!membership)return budget;
	while(fgets(line,sizeof(line),membership)){
		if(strncmp(line,"0::/",4)!=0)continue;
		char *newline = strchr(line,'\n');
		if(newline)*newline = '\0';
		else if(!feof(membership))break; /* Incomplete path. */
		int length = snprintf(path,sizeof(path),"%s%s",root,line+3);
		if(length < 0 || (size_t)length >= sizeof(path))break;
		const char *root_end = path + sizeof(root) - 1;
		char *end = path + length;
		for(;;){
			uint64_t limit,used;
			if(read_cgroup_bytes(path,"memory.max",&limit) && read_cgroup_bytes(path,"memory.current",&used)){
				uint64_t free_bytes = used < limit ? limit-used : 0;
				if(free_bytes<budget)budget = free_bytes;
			}
			while(end > root_end && end[-1] != '/')--end;
			if(end == root_end)break;
			*--end = '\0';
		}
		break;
	}
	fclose(membership);
	return budget;
}

static uint64_t host_headroom(uint64_t budget){
	FILE *info = fopen("/proc/meminfo","r");
	if(!info)return budget;
	char line[160];
	unsigned long long kib;
	while(fgets(line,sizeof(line),info)){
		if(sscanf(line,"MemAvailable: %llu kB",&kib)==1){
			if(kib < budget/1024)budget = kib*1024;
			break;
		}
	}
	fclose(info);
	return budget;
}

#endif

static size_t packed(size_t i, size_t j){
	if(i > j)return i*(i+1)/2+j;
	return j*(j+1)/2+i;
}

/* For r affine in a block, each squared residual has a positive semidefinite
 * rank-at-most-one Hessian on that block. Check all entries, including zero rows. */
static int identify(int n, int rows, int groups, const integer *rp, const integer *vp,
	const integer *index, const double *values, struct Probe *probe){
	for(int e=0; e<groups; ++e){
		int start = rp[e]-1, width = rp[e+1]-rp[e];
		const double *h = values + (vp[e]-1);
		for(int i=0; i<width; ++i){
			double d = h[packed(i,i)];
			if(!isfinite(d))return 0;
			int col = index[start+i]-1;
			if(col < 0 || col >= n)return 0;
			if(d < 0)probe->mask[col] = 2;
			else if(d > 0 && !probe->mask[col])probe->mask[col] = 1;
		}
	}
	for(int c=0; c<n; ++c){
		probe->mask[c] = probe->mask[c] == 1;
		probe->count += probe->mask[c];
	}
	if(!probe->count || probe->count == n || probe->count > rows)return 0;
	for(int e=0; e<groups; ++e){
		int start = rp[e]-1, width = rp[e+1]-rp[e], pivot = 0;
		const double *h = values + (vp[e]-1);
		double peak = 0;
		for(int i=0; i<width; ++i){
			if(probe->mask[index[start+i]-1] && h[packed(i,i)] > peak){
				pivot = i;
				peak = h[packed(i,i)];
			}
		}
		for(int j=0; j<width; ++j){
			if(!probe->mask[index[start+j]-1])continue;
			for(int i=0; i<=j; ++i){
				if(!probe->mask[index[start+i]-1])continue;
				double pred = peak ? h[packed(j,pivot)]*(h[packed(i,pivot)]/peak) : 0;
				double error = pred-h[packed(i,j)];
				if(!isfinite(error) || fabs(error)>1e-9*fmax(peak,1e-300))return 0;
			}
		}
	}
	return 1;
}

/* Check the signed residuals at two nonlinear anchors and two joint block
 * perturbations. These are numerical checks, not a proof of global affinity. */
static int validate(int n, int rows, const double *x, struct Probe *p){
	double *anchor = calloc(n,sizeof(double)), *trial = calloc(n,sizeof(double));
	double *r = calloc(rows,sizeof(double)), *next = calloc(rows,sizeof(double));
	double *jac = calloc((size_t)n*rows,sizeof(double));
	int valid = 0;
	if(!anchor || !trial || !r || !next || !jac)goto done;
	p->report.reason = "signed residual check failed";
	for(int k=0; k<2; ++k){
		int status = 0;
		for(int j=0; j<n; ++j){
			anchor[j] = x[j];
			if(k && !p->mask[j])anchor[j] += 0.003*(1+fabs(x[j]))*sin(j+1.);
			trial[j] = anchor[j];
			if(p->mask[j])trial[j] += 0.04*(1+fabs(x[j]))*cos((2.+k)*(j+1.));
		}
		p->report.residual_calls++;
		a4sqp_cutest_lsq_residuals(n,anchor,rows,r,&status);
		if(status)goto done;
		p->report.jacobian_calls++;
		a4sqp_cutest_lsq_jacobian_dense(n,anchor,rows,n,jac,&status);
		if(status)goto done;
		p->report.residual_calls++;
		a4sqp_cutest_lsq_residuals(n,trial,rows,next,&status);
		if(status)goto done;
		for(int i=0; i<rows; ++i){
			double pred = r[i];
			for(int j=0; j<n; ++j)if(p->mask[j])
				pred += jac[(size_t)i*n+j]*(trial[j]-anchor[j]);
			double err = pred-next[i];
			if(!isfinite(err) || fabs(err)>1e-8*(1+fabs(next[i])+fabs(r[i])))goto done;
		}
	}
	valid = 1;
done:
	free(jac);
	free(next);
	free(r);
	free(trial);
	free(anchor);
	return valid;
}

static int discover_block(int n, int rows, const double *x, uint64_t budget, struct Probe *p){
	int status = 0, groups = 0, nv = 0, nr = 0, got = 0;
	logical byrows = FALSE_;
	CUTEST_udimse(&status,&groups,&nv,&nr);
	p->report.reason = "element Hessian dimensions unavailable";
	if(status || groups<=0 || groups==INT_MAX || nv<=0 || nv>INT_MAX-2 || nr<=0 || nr==INT_MAX)return 0;
	/* UDIMSE counts stored entries. Assembly grows its internal arrays if
	 * the one-based end pointer exceeds the row capacity or reaches the
	 * value capacity. Leave room for those sentinels to avoid a full-size
	 * reallocation (and possible Fortran scratch-file spill) on the last group. */
	int index_capacity = nr+1, value_capacity = nv+2;
	int cap = groups+1;
	/* Allow for caller and CUTEst element storage. Residual validation runs
	 * after freeing the caller's triangles, but CUTEst can retain its copy. */
	uint64_t elements = (uint64_t)value_capacity*sizeof(double)
		+ ((uint64_t)index_capacity+2ULL*cap)*sizeof(integer);
	uint64_t cells = (uint64_t)n*rows;
	p->report.reason = "discovery workspace exceeds memory budget";
	if(cells+2ULL*(n+(uint64_t)rows) > (UINT64_MAX-elements)/sizeof(double))return 0;
	uint64_t validation = (cells+2ULL*(n+(uint64_t)rows))*sizeof(double);
	uint64_t scratch = elements>validation ? elements : validation;
	if(scratch>UINT64_MAX-elements-sizeof(*p)-(unsigned)n)return 0;
	p->report.estimated_bytes = sizeof(*p)+(unsigned)n+elements+scratch;
	if(p->report.estimated_bytes > budget || p->report.estimated_bytes > SIZE_MAX)return 0;
#if defined(__linux__) && defined(PATH_MAX)
	uint64_t host = host_headroom(budget);
	uint64_t available = cgroup_headroom(host);
	if(p->report.estimated_bytes > available){
		p->report.reason = available<host ? "insufficient cgroup memory available" : "insufficient available physical memory";
		return 0;
	}
#endif
	int found = 0;
	p->report.reason = "discovery allocation failed";
	integer *rp = calloc(cap,sizeof(*rp)), *vp = calloc(cap,sizeof(*vp));
	integer *idx = calloc(index_capacity,sizeof(*idx));
	double *h = calloc(value_capacity,sizeof(*h));
	if(!rp || !vp || !idx || !h)goto cleanup;
	p->report.hessian_calls++;
	CUTEST_ueh(&status,&n,x,&got,&cap,rp,vp,&index_capacity,idx,&value_capacity,h,&byrows);
	p->report.reason = status==1 ? "CUTEst element Hessian allocation failed" : "CUTEst element Hessian unavailable";
	if(status || got!=groups || rp[0]!=1 || vp[0]!=1)goto cleanup;
	for(int e=0; e<groups; ++e){
		if(rp[e+1]<rp[e] || vp[e+1]<vp[e] || rp[e+1]-1>nr || vp[e+1]-1>nv)goto cleanup;
		uint64_t width = rp[e+1]-rp[e];
		if(width*(width+1)/2 != (uint64_t)(vp[e+1]-vp[e]))goto cleanup;
	}
	p->report.reason = "no joint affine block identified";
	found = identify(n,rows,groups,rp,vp,idx,h,p);
cleanup:
	free(h);
	free(idx);
	free(vp);
	free(rp);
	if(!found)return 0;
	p->report.reason = "validation allocation failed";
	if(!validate(n,rows,x,p))return 0;
	p->report.reason = "validated affine block";
	return 1;
}

int a4sqp_cutest_discover(int n, int rows, const double *x, int mib, int *columns,
	struct A4SqpDiscovery *result){
	*result = (struct A4SqpDiscovery){.reason = "discovery disabled"};
	if(mib<=0 || n<=1 || rows<=0)return 0;
	uint64_t budget = (uint64_t)mib<<20;
	size_t size = sizeof(struct Probe)+(size_t)n;
	result->reason = "discovery workspace exceeds memory budget";
	if(size>budget)return 0;
	struct Probe *p = calloc(1,size);
	result->reason = "could not allocate discovery mask";
	if(!p)return 0;
	int count = 0;
	if(discover_block(n,rows,x,budget,p)){
		for(int j=0; j<n; ++j)if(p->mask[j])columns[count++] = j;
	}
	*result = p->report;
	free(p);
	return count;
}
