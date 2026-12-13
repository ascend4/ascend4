/* Conservative Hessian structure from ASCEND token relations. No variable
 * values, multipliers or derivative evaluations enter the pattern. */
#define ASC_BUILDING_INTERFACE
#include "asc_a4sqp_internal.h"
#include "a4sqp_hessian.h"

#include <limits.h>
#include <string.h>
#include <ascend/compiler/mathinst.h>
#include <ascend/compiler/relation_util.h>
#include <ascend/system/rel.h>

struct Pattern {
	int32 n, count, capacity, limit;
	int32 *positions;
};

static int compare_positions(const void *a, const void *b){
	int32 x = *(const int32 *)a, y = *(const int32 *)b;
	return (x > y) - (x < y);
}

static void unique_positions(struct Pattern *p){
	qsort(p->positions,p->count,sizeof(int32),compare_positions);
	int32 out = 0;
	for(int32 i = 0; i < p->count; ++i){
		if(!out || p->positions[i] != p->positions[out-1])p->positions[out++] = p->positions[i];
	}
	p->count = out;
}

/* A positive return selects the full triangle. Negative means out of memory. */
static int add_position(struct Pattern *p, int32 i, int32 j){
	if(p->count == p->capacity){
		if(p->capacity == p->limit){
			unique_positions(p);
			if(p->count > p->limit/2)return 1;
		}else{
			int32 cap = p->capacity > p->limit/2 ? p->limit : 2*p->capacity;
			if((size_t)cap > SIZE_MAX/sizeof(int32))return -1;
			int32 *more = realloc(p->positions,(size_t)cap*sizeof(int32));
			if(!more)return -1;
			p->positions = more;
			p->capacity = cap;
		}
	}
	p->positions[p->count++] = a4sqp_hessian_position(p->n,i > j ? i : j,i > j ? j : i);
	return 0;
}

/* Each operand of a postfix operation occupies a contiguous range of
 * variable occurrences. Children have already emitted their own Hessians.
 * A product adds cross pairs. Division also couples the denominator with
 * itself. A function or power may couple every pair in its argument(s). */
static int add_pairs(struct Pattern *p, const int32 *vars, int32 begin, int32 mid,
		int32 end, enum Expr_enum op){
	if(op == e_plus || op == e_minus || op == e_uminus)return 0;
	if(op == e_times && (mid == begin || mid == end))return 0;
	int32 first = op == e_times || op == e_divide ? mid : begin;
	for(int32 i = first; i < end; ++i){
		int32 stop = op == e_times ? mid : i;
		for(int32 j = begin; j < stop; ++j){
			if(vars[i] == vars[j])continue; /* All diagonals are included. */
			int rc = add_position(p,vars[i],vars[j]);
			if(rc)return rc;
		}
	}
	return 0;
}

static int scan_side(struct Pattern *p, const struct relation *rel, int lhs,
		const int32 *columns, int32 len, int32 *stack, int32 *vars){
	unsigned long terms = RelationLength(rel,lhs);
	if(!terms)return 0;
	int32 depth = 0, end = 0;
	for(unsigned long k = 1; k <= terms; ++k){
		const struct relation_term *term = RelationTerm(rel,k,lhs);
		if(!term)return 1;
		enum Expr_enum op = RelationTermType(term);
		int32 mid = end;
		switch(op){
		case e_zero: case e_real: case e_int:
			stack[depth++] = end;
			continue;
		case e_var: {
			unsigned long index = TermVarNumber(term);
			if(!index || index > (unsigned long)len)return 1;
			stack[depth++] = end;
			if(columns[index-1] >= 0)vars[end++] = columns[index-1];
			continue;
		}
		case e_func: case e_uminus:
			if(!depth)return 1;
			break;
		case e_plus: case e_minus: case e_times: case e_divide: case e_power: case e_ipower:
			if(depth < 2)return 1;
			mid = stack[--depth];
			break;
		default:
			return 1;
		}
		int rc = add_pairs(p,vars,stack[depth-1],mid,end,op);
		if(rc)return rc;
	}
	return depth != 1;
}

static int scan_relation(struct Pattern *p, const struct A4SqpView *view, struct rel_relation *r){
	if(!r || !rel_instance(r))return 1;
	enum Expr_enum type;
	const struct relation *rel = GetInstanceRelation(rel_instance(r),&type);
	if(!rel || type != e_token)return 1;
	int32 len = rel_n_incidences(r);
	if(len < 0 || NumberVariables(rel) != (unsigned long)len)return 1;
	if(len < 2)return 0;
	const struct var_variable **incidence = rel_incidence_list(r);
	if(!incidence)return 1;
	unsigned long left = RelationLength(rel,1), right = RelationLength(rel,0);
	unsigned long terms = left > right ? left : right;
	if(terms == 0 || terms > INT_MAX || (size_t)len > SIZE_MAX/sizeof(int32)
		|| terms > (SIZE_MAX/sizeof(int32)-(size_t)len)/2)return 1;
	int32 *columns = A4SQP_NEW_ARRAY(int32,(size_t)len + 2*(size_t)terms);
	if(!columns)return -1;
	for(int32 i = 0; i < len; ++i)columns[i] = a4sqp_view_var_col_from_var(view,incidence[i]);
	int32 *stack = columns+len, *vars = stack+terms;
	int rc = scan_side(p,rel,1,columns,len,stack,vars);
	if(!rc)rc = scan_side(p,rel,0,columns,len,stack,vars);
	A4SQP_FREE(columns);
	return rc;
}

int32 asc_a4sqp_hessian_pattern(const struct A4SqpView *view, const char *mode, int32 **positions){
	int32 n = view->n_var, full = a4sqp_hessian_lower_triangle_nnz(n);
	*positions = NULL;
	if(!view->obj)return 0;
	if(n < 2 || full < 0 || !mode || !strncmp(mode,"BFGS",4))return full;
	struct Pattern p = {.n = n, .capacity = n, .limit = full};
	p.positions = A4SQP_NEW_ARRAY(int32,n);
	if(!p.positions)return -1;
	/* Keep even linear diagonals. A zero-sized Hessian means identity to
	 * the core, which differs from an explicitly supplied zero Hessian. */
	for(int32 i = 0; i < n; ++i)p.positions[p.count++] = a4sqp_hessian_position(n,i,i);
	int rc = scan_relation(&p,view,view->obj);
	if(strcmp(mode,"EXACT_OBJ") != 0){
		for(int32 i = 0; !rc && i < view->n_rel; ++i)rc = scan_relation(&p,view,view->rels[i]);
	}
	if(!rc)unique_positions(&p);
	/* Each retained entry needs an extra index beside the two coordinates
	 * and value. Prefer dense packing when savings would be marginal. */
	if(rc || p.count >= full - full/4){
		A4SQP_FREE(p.positions);
		return rc < 0 ? -1 : full;
	}
	/* Release unused capacity after eliminating duplicate pairs. */
	int32 *compact = realloc(p.positions,(size_t)p.count*sizeof(int32));
	*positions = compact ? compact : p.positions;
	return p.count;
}

void asc_a4sqp_hessian_coordinates(int32 n, int32 nnz, const int32 *positions, int32 *rows, int32 *cols){
	/* Every diagonal is present, so consecutive keys advance at most one column. */
	int32 col = 0, start = 0;
	for(int32 k = 0; k < nnz; ++k){
		if(positions[k]-start >= n-col){
			start += n-col;
			++col;
		}
		rows[k] = col + (positions[k]-start);
		cols[k] = col;
	}
}
