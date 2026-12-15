/*	ASCEND modelling environment
	Copyright (C) 2018 John Pye

	This program is free software; you can redistribute it and/or modify
	it under the terms of the GNU General Public License as published by
	the Free Software Foundation; either version 2, or (at your option)
	any later version.

	This program is distributed in the hope that it will be useful,
	but WITHOUT ANY WARRANTY; without even the implied warranty of
	MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
	GNU General Public License for more details.

	You should have received a copy of the GNU General Public License
	along with this program.  If not, see <http://www.gnu.org/licenses/>.
*//**
	@file
	Unit tests for compiler functions and their derivatives.
*/
#include <float.h>
#include <string.h>

#include <ascend/general/env.h>
#include <ascend/general/list.h>
#include <ascend/general/platform.h>
#include <ascend/utilities/ascEnvVar.h>
#include <ascend/utilities/error.h>

#include <ascend/compiler/func.h>

#include <test/common.h>

static void test_test1(void){
	gl_init_pool();
	gl_init();
	InitDimenList();

	const struct Func *f = LookupFunc("lnxxxx");
	CU_ASSERT(NULL == f);
	
#define EPS 1e-10

	f = LookupFunc("ln");
	CU_ASSERT(NULL != f);	
	CU_ASSERT(FuncEval(f,1)==0);
	CU_ASSERT(FuncDeriv(f,1)==1);
	CU_ASSERT(FuncEval(f,exp(1))==1);
	CU_ASSERT_DOUBLE_EQUAL(FuncDeriv(f,exp(1)),1/exp(1),EPS);
	CU_ASSERT_DOUBLE_EQUAL(FuncDeriv2(f,exp(1)),-1/exp(1)/exp(1),EPS);
	CU_ASSERT(FuncEval(f,exp(2))==2);
	CU_ASSERT_DOUBLE_EQUAL(FuncDeriv(f,exp(2)),1/exp(2),EPS);
	CU_ASSERT_DOUBLE_EQUAL(FuncDeriv2(f,5),-1./25.,EPS);
	CU_ASSERT(0==strcmp(FuncName(f),"ln"));
	CU_ASSERT(0==strcmp(FuncCName(f),"log"));
	CU_ASSERT(0==strcmp(FuncDeriv1CName(f),"dln"));
	CU_ASSERT(0==strcmp(FuncDeriv2CName(f),"dln2"));
	CU_ASSERT_FATAL(NULL!=FuncDimens(f));
	CU_ASSERT(0==CmpDimen(FuncDimens(f),Dimensionless()));
	CU_ASSERT(F_LN==FuncId(f));

	f = LookupFunc("lnm");
	CU_ASSERT(NULL != f);
	CU_ASSERT_DOUBLE_EQUAL(FuncEval(f,exp(1)),1,EPS);
	CU_ASSERT_DOUBLE_EQUAL(FuncEval(f,exp(2)),2,EPS);
	CU_ASSERT_DOUBLE_EQUAL(FuncEval(f,exp(20)),20,EPS);
	CU_ASSERT_DOUBLE_EQUAL(FuncEval(f,1e-10),1/100. + (log(1e-8) - 1) ,EPS);
	CU_ASSERT_DOUBLE_EQUAL(FuncDeriv(f,1),1,EPS);
	CU_ASSERT_DOUBLE_EQUAL(FuncDeriv(f,10),1./10,EPS);
	CU_ASSERT_DOUBLE_EQUAL(FuncDeriv(f,1e-10),1/1e-8,EPS);
	CU_ASSERT_DOUBLE_EQUAL(FuncDeriv2(f,1),-1,EPS);
	CU_ASSERT_DOUBLE_EQUAL(FuncDeriv2(f,5),-1/25.,EPS);
	CU_ASSERT_DOUBLE_EQUAL(FuncDeriv2(f,1e-10),0,EPS);

	f = LookupFunc("abs");
	CU_ASSERT(NULL != f);	
	CU_ASSERT(FuncEval(f,1.5)==1.5);
	CU_ASSERT(FuncEval(f,-1.5)==1.5);
	CU_ASSERT(FuncEval(f,0)==0);
	CU_ASSERT(FuncDeriv(f,1.5)==1);
	CU_ASSERT(FuncDeriv(f,-1.5)==-1);
	CU_ASSERT(FuncDeriv2(f,1.5)==0);
	CU_ASSERT(FuncDeriv2(f,-1.5)==0);
	CU_ASSERT(0==CmpDimen(FuncDimens(f),WildDimension()));
	CU_ASSERT(F_ABS==FuncId(f));

	f = LookupFunc("sqrt");
	CU_ASSERT(NULL != f);	
	CU_ASSERT(FuncEval(f,15*15)==15);
	CU_ASSERT_DOUBLE_EQUAL(FuncEval(f,2),1.41421356237309504880168872,EPS);
	CU_ASSERT(FuncEval(f,1)==1);
	CU_ASSERT(FuncEval(f,0)==0);
	CU_ASSERT_DOUBLE_EQUAL(FuncDeriv(f,2),1./2./1.41421356237309504880168872,EPS);
	CU_ASSERT_DOUBLE_EQUAL(FuncDeriv2(f,2),-1.41421356237309504880168872/16.,EPS);
	CU_ASSERT(0==CmpDimen(FuncDimens(f),WildDimension()));
	CU_ASSERT(F_SQRT==FuncId(f));

	f = LookupFunc("sqrt");
	CU_ASSERT(NULL != f);	
	CU_ASSERT(FuncEval(f,15*15)==15);
	CU_ASSERT_DOUBLE_EQUAL(FuncEval(f,2),1.41421356237309504880168872,EPS);
	CU_ASSERT(FuncEval(f,1)==1);
	CU_ASSERT(FuncEval(f,0)==0);
	CU_ASSERT_DOUBLE_EQUAL(FuncDeriv(f,2),1./2./1.41421356237309504880168872,EPS);
	CU_ASSERT_DOUBLE_EQUAL(FuncDeriv2(f,2),-1.41421356237309504880168872/16.,EPS);
	CU_ASSERT(0==CmpDimen(FuncDimens(f),WildDimension()));
	CU_ASSERT(F_SQRT==FuncId(f));

	f = LookupFunc("log10");
	CU_ASSERT(NULL != f);	
	CU_ASSERT_DOUBLE_EQUAL(FuncEval(f,1000.),3.,EPS);
	CU_ASSERT_DOUBLE_EQUAL(FuncEval(f,1e6),6.,EPS);
	CU_ASSERT_DOUBLE_EQUAL(FuncDeriv(f,100),1./100./log(10),EPS);
	CU_ASSERT_DOUBLE_EQUAL(FuncDeriv2(f,1/log(10)),-log(10),EPS);
	CU_ASSERT_DOUBLE_EQUAL(FuncDeriv2(f,1),-1/log(10),EPS);
	CU_ASSERT(0==CmpDimen(FuncDimens(f),Dimensionless()));

#ifdef HAVE_ERF
	f = LookupFunc("erfc_scaled");
	CU_ASSERT(NULL != f);
	CU_ASSERT_DOUBLE_EQUAL(FuncEval(f,0),1,EPS);
	CU_ASSERT_DOUBLE_EQUAL(FuncDeriv(f,0),-F_ERF_COEF,EPS);
	CU_ASSERT_DOUBLE_EQUAL(FuncDeriv2(f,0),2,EPS);
	CU_ASSERT_DOUBLE_EQUAL(FuncEval(f,1),0.427583576155807,EPS);
	CU_ASSERT_DOUBLE_EQUAL(FuncDeriv(f,1),-0.273212014783899,EPS);
	CU_ASSERT_DOUBLE_EQUAL(FuncDeriv2(f,1),0.308743122743817,EPS);
	CU_ASSERT_DOUBLE_EQUAL(FuncEval(f,30),0.018795888861417,1e-12);
	CU_ASSERT_DOUBLE_EQUAL(FuncDeriv(f,30),-0.000625835410507,1e-12);
	CU_ASSERT_DOUBLE_EQUAL(FuncDeriv2(f,30),4.165309239468e-05,1e-12);
	CU_ASSERT(0==CmpDimen(FuncDimens(f),Dimensionless()));
	CU_ASSERT(F_ERFC_SCALED==FuncId(f));
#endif

	// trig

	f = LookupFunc("sin");
	CU_ASSERT(NULL != f);	
	CU_ASSERT_DOUBLE_EQUAL(FuncEval(f,0),0,EPS);
	CU_ASSERT_DOUBLE_EQUAL(FuncEval(f,2*M_PI),0,EPS);
	CU_ASSERT_DOUBLE_EQUAL(FuncEval(f,M_PI/2),1,EPS);
	CU_ASSERT_DOUBLE_EQUAL(FuncEval(f,M_PI),0,EPS);
	CU_ASSERT_DOUBLE_EQUAL(FuncEval(f,-M_PI),0,EPS);
	CU_ASSERT_DOUBLE_EQUAL(FuncEval(f,3./2*M_PI),-1,EPS);
	CU_ASSERT_DOUBLE_EQUAL(FuncEval(f,-1./2*M_PI),-1,EPS);
	CU_ASSERT_DOUBLE_EQUAL(FuncDeriv(f,0),1,EPS);
	CU_ASSERT_DOUBLE_EQUAL(FuncDeriv(f,M_PI/2),0,EPS);
	CU_ASSERT_DOUBLE_EQUAL(FuncDeriv(f,M_PI),-1,EPS);
	CU_ASSERT_DOUBLE_EQUAL(FuncDeriv(f,-M_PI/2),0,EPS);
	CU_ASSERT_DOUBLE_EQUAL(FuncDeriv2(f,M_PI/2),-1,EPS);
	CU_ASSERT_DOUBLE_EQUAL(FuncDeriv2(f,-M_PI/2),+1,EPS);
	CU_ASSERT_DOUBLE_EQUAL(FuncDeriv2(f,M_PI),0,EPS);
	CU_ASSERT_DOUBLE_EQUAL(FuncEval(f,M_PI/4),1/sqrt(2),EPS);
	CU_ASSERT(0==CmpDimen(FuncDimens(f),TrigDimension()));

	f = LookupFunc("tan");
	CU_ASSERT(NULL != f);	
	CU_ASSERT_DOUBLE_EQUAL(FuncEval(f,0),0,EPS);
	CU_ASSERT_DOUBLE_EQUAL(FuncEval(f,M_PI/4),1,EPS);
	CU_ASSERT_DOUBLE_EQUAL(FuncEval(f,M_PI),0,EPS);
	CU_ASSERT_DOUBLE_EQUAL(FuncEval(f,-M_PI),0,EPS);
	CU_ASSERT_DOUBLE_EQUAL(FuncEval(f,3./4*M_PI),-1,EPS);
	CU_ASSERT_DOUBLE_EQUAL(FuncEval(f,-3./4*M_PI),1,EPS);
	CU_ASSERT_DOUBLE_EQUAL(FuncEval(f,-1./4*M_PI),-1,EPS);
	CU_ASSERT_DOUBLE_EQUAL(FuncDeriv(f,M_PI/4),2,EPS);
	CU_ASSERT_DOUBLE_EQUAL(FuncDeriv(f,3*M_PI/4),2,EPS);
	CU_ASSERT_DOUBLE_EQUAL(FuncDeriv(f,-3*M_PI/4),2,EPS);
	CU_ASSERT_DOUBLE_EQUAL(FuncDeriv2(f,M_PI/4),4,EPS);
	CU_ASSERT_DOUBLE_EQUAL(FuncDeriv2(f,3*M_PI/4.),-4,EPS);
	CU_ASSERT_DOUBLE_EQUAL(FuncDeriv2(f,-3*M_PI/4.),4,EPS);
	CU_ASSERT_DOUBLE_EQUAL(FuncDeriv2(f,0),0,EPS);
	CU_ASSERT(0==CmpDimen(FuncDimens(f),TrigDimension()));

	f = LookupFunc("cos");
	CU_ASSERT(NULL != f);	
	CU_ASSERT_DOUBLE_EQUAL(FuncEval(f,0),1,EPS);
	CU_ASSERT_DOUBLE_EQUAL(FuncEval(f,2*M_PI),1,EPS);
	CU_ASSERT_DOUBLE_EQUAL(FuncEval(f,M_PI/4),1./sqrt(2),EPS);
 	CU_ASSERT_DOUBLE_EQUAL(FuncEval(f,M_PI/2),0,EPS);
	CU_ASSERT_DOUBLE_EQUAL(FuncEval(f,3*M_PI/4),-1./sqrt(2),EPS);
	CU_ASSERT_DOUBLE_EQUAL(FuncEval(f,M_PI),-1,EPS);
	CU_ASSERT_DOUBLE_EQUAL(FuncEval(f,-3*M_PI/4),-1./sqrt(2),EPS);
	CU_ASSERT_DOUBLE_EQUAL(FuncEval(f,-M_PI/2),0,EPS);
	CU_ASSERT_DOUBLE_EQUAL(FuncEval(f,-M_PI/4),1./sqrt(2),EPS);
	CU_ASSERT_DOUBLE_EQUAL(FuncDeriv(f,M_PI/2),-1,EPS);
	CU_ASSERT_DOUBLE_EQUAL(FuncDeriv(f,-M_PI/2),+1,EPS);
	enum safe_err cos_err = safe_ok;
	CU_ASSERT_DOUBLE_EQUAL(f->safederiv(M_PI/2,&cos_err),-1,EPS);
	CU_ASSERT_DOUBLE_EQUAL(f->safederiv(-M_PI/2,&cos_err),+1,EPS);
	CU_ASSERT_EQUAL(cos_err,safe_ok);
	CU_ASSERT_DOUBLE_EQUAL(FuncDeriv(f,M_PI),0,EPS);
	CU_ASSERT_DOUBLE_EQUAL(FuncDeriv(f,0),0,EPS);
	CU_ASSERT_DOUBLE_EQUAL(FuncDeriv2(f,0),-1,EPS);
	CU_ASSERT_DOUBLE_EQUAL(FuncDeriv2(f,M_PI/4),-1/sqrt(2),EPS);
	CU_ASSERT_DOUBLE_EQUAL(FuncDeriv2(f,M_PI/2),0,EPS);
	CU_ASSERT_DOUBLE_EQUAL(FuncDeriv2(f,M_PI),1,EPS);
	CU_ASSERT(0==CmpDimen(FuncDimens(f),TrigDimension()));

	// inv trig

	f = LookupFunc("arcsin");
	CU_ASSERT(NULL != f);	
	CU_ASSERT_DOUBLE_EQUAL(FuncEval(f,0),0,EPS);
	CU_ASSERT_DOUBLE_EQUAL(FuncEval(f,1),M_PI/2,EPS);
	CU_ASSERT_DOUBLE_EQUAL(FuncEval(f,-1),-M_PI/2,EPS);
	CU_ASSERT_DOUBLE_EQUAL(FuncEval(f,1./sqrt(2)),M_PI/4,EPS);
	CU_ASSERT_DOUBLE_EQUAL(FuncEval(f,-1./sqrt(2)),-M_PI/4,EPS);
	CU_ASSERT_DOUBLE_EQUAL(FuncDeriv(f,0),1,EPS);
	CU_ASSERT_DOUBLE_EQUAL(FuncDeriv(f,1/sqrt(2)),sqrt(2),EPS);
	CU_ASSERT_DOUBLE_EQUAL(FuncDeriv(f,-1/sqrt(2)),sqrt(2),EPS);
	CU_ASSERT_DOUBLE_EQUAL(FuncDeriv2(f,1/sqrt(2)),2,EPS);
	CU_ASSERT_DOUBLE_EQUAL(FuncDeriv2(f,-1/sqrt(2)),-2,EPS);
	CU_ASSERT(0==CmpDimen(FuncDimens(f),Dimensionless()));

	f = LookupFunc("arccos");
	CU_ASSERT(NULL != f);	
	CU_ASSERT_DOUBLE_EQUAL(FuncEval(f,0),M_PI/2,EPS);
	CU_ASSERT_DOUBLE_EQUAL(FuncEval(f,1),0,EPS);
	CU_ASSERT_DOUBLE_EQUAL(FuncEval(f,-1),M_PI,EPS);
	CU_ASSERT_DOUBLE_EQUAL(FuncEval(f,1/sqrt(2)),M_PI/4,EPS);
	CU_ASSERT_DOUBLE_EQUAL(FuncEval(f,-1/sqrt(2)),3*M_PI/4,EPS);
	CU_ASSERT_DOUBLE_EQUAL(FuncDeriv(f,0),-1,EPS);
	CU_ASSERT_DOUBLE_EQUAL(FuncDeriv(f,1/sqrt(2)),-sqrt(2),EPS);
	CU_ASSERT_DOUBLE_EQUAL(FuncDeriv(f,-1/sqrt(2)),-sqrt(2),EPS);
	CU_ASSERT_DOUBLE_EQUAL(FuncDeriv2(f,0),0,EPS);
	CU_ASSERT_DOUBLE_EQUAL(FuncDeriv2(f,1/sqrt(2)),-2,EPS);
	CU_ASSERT_DOUBLE_EQUAL(FuncDeriv2(f,-1/sqrt(2)),2,EPS);
	CU_ASSERT(0==CmpDimen(FuncDimens(f),Dimensionless()));

	f = LookupFunc("arctan");
	CU_ASSERT(NULL != f);
	CU_ASSERT_DOUBLE_EQUAL(FuncEval(f,0),0,EPS);
	CU_ASSERT_DOUBLE_EQUAL(FuncEval(f,1),M_PI/4,EPS);
	CU_ASSERT_DOUBLE_EQUAL(FuncEval(f,-1),-M_PI/4,EPS);
	CU_ASSERT_DOUBLE_EQUAL(FuncEval(f,-1),-M_PI/4,EPS);
	CU_ASSERT_DOUBLE_EQUAL(FuncEval(f,100),1.56079666010823,EPS);
	CU_ASSERT_DOUBLE_EQUAL(FuncEval(f,-100),-1.56079666010823,EPS);
	CU_ASSERT_DOUBLE_EQUAL(FuncDeriv(f,0),1,EPS);
	CU_ASSERT_DOUBLE_EQUAL(FuncDeriv(f,1),0.5,EPS);
	CU_ASSERT_DOUBLE_EQUAL(FuncDeriv(f,-1),0.5,EPS);
	CU_ASSERT_DOUBLE_EQUAL(FuncDeriv(f,100),1/10001.,EPS);
	CU_ASSERT_DOUBLE_EQUAL(FuncDeriv2(f,0),0,EPS);
	CU_ASSERT_DOUBLE_EQUAL(FuncDeriv2(f,1),-0.5,EPS);
	CU_ASSERT_DOUBLE_EQUAL(FuncDeriv2(f,-1),0.5,EPS);
	CU_ASSERT_DOUBLE_EQUAL(FuncDeriv2(f,100),-200./100020001.,EPS);
	CU_ASSERT(0==CmpDimen(FuncDimens(f),Dimensionless()));
	
	// hyp trig

	f = LookupFunc("sinh");
	CU_ASSERT(NULL != f);	
	CU_ASSERT_DOUBLE_EQUAL(FuncEval(f,0),0,EPS);
	CU_ASSERT_DOUBLE_EQUAL(FuncEval(f,1.),1.1752011936438,EPS);
	CU_ASSERT_DOUBLE_EQUAL(FuncEval(f,1./2),0.521095305493747,EPS);
	CU_ASSERT_DOUBLE_EQUAL(FuncEval(f,2),3.62686040784702,EPS);
	CU_ASSERT_DOUBLE_EQUAL(FuncEval(f,-2),-3.62686040784702,EPS);
	CU_ASSERT_DOUBLE_EQUAL(FuncDeriv(f,-2),3.76219569108363,EPS);
	CU_ASSERT_DOUBLE_EQUAL(FuncDeriv2(f,-2),-3.62686040784702,EPS);

	f = LookupFunc("cosh");
	CU_ASSERT(NULL != f);	
	CU_ASSERT_DOUBLE_EQUAL(FuncEval(f,0),1,EPS);
	CU_ASSERT_DOUBLE_EQUAL(FuncEval(f,1),1.54308063481524,EPS);
	CU_ASSERT_DOUBLE_EQUAL(FuncEval(f,1./2),1.12762596520638,EPS);
	CU_ASSERT_DOUBLE_EQUAL(FuncEval(f,2),3.76219569108363,EPS);
	CU_ASSERT_DOUBLE_EQUAL(FuncEval(f,-2),3.76219569108363,EPS);
	CU_ASSERT_DOUBLE_EQUAL(FuncDeriv(f,-2),-3.62686040784702,EPS);
	CU_ASSERT_DOUBLE_EQUAL(FuncDeriv2(f,-2),3.76219569108363,EPS);

	f = LookupFunc("cosh");
	CU_ASSERT(NULL != f);
	CU_ASSERT_DOUBLE_EQUAL(FuncEval(f,0),1,EPS);
	CU_ASSERT_DOUBLE_EQUAL(FuncEval(f,1),1.54308063481524,EPS);
	CU_ASSERT_DOUBLE_EQUAL(FuncEval(f,1./2),1.12762596520638,EPS);
	CU_ASSERT_DOUBLE_EQUAL(FuncEval(f,2),3.76219569108363,EPS);
	CU_ASSERT_DOUBLE_EQUAL(FuncEval(f,-2),3.76219569108363,EPS);
	CU_ASSERT_DOUBLE_EQUAL(FuncDeriv(f,-2),-3.62686040784702,EPS);
	CU_ASSERT_DOUBLE_EQUAL(FuncDeriv2(f,-2),3.76219569108363,EPS);

	f = LookupFunc("tanh");
	CU_ASSERT(NULL != f);
	CU_ASSERT_DOUBLE_EQUAL(FuncEval(f,0),0,EPS);
	CU_ASSERT_DOUBLE_EQUAL(FuncEval(f,1),0.761594155955765,EPS);
	CU_ASSERT_DOUBLE_EQUAL(FuncEval(f,-1),-0.761594155955765,EPS);
	CU_ASSERT_DOUBLE_EQUAL(FuncDeriv(f,-1),0.419974341614026,EPS);
	CU_ASSERT_DOUBLE_EQUAL(FuncDeriv2(f,-1),0.639700008449225,EPS);

	// inv hyp trig

	f = LookupFunc("arcsinh");
	CU_ASSERT(NULL != f);	
	CU_ASSERT_DOUBLE_EQUAL(FuncEval(f,0),0,EPS);
	CU_ASSERT_DOUBLE_EQUAL(FuncEval(f,1.),log1p(sqrt(2)),EPS);
	CU_ASSERT_DOUBLE_EQUAL(FuncEval(f,-1.),-log1p(sqrt(2)),EPS);
	CU_ASSERT_DOUBLE_EQUAL(FuncDeriv(f,1),1/sqrt(2),EPS);
	CU_ASSERT_DOUBLE_EQUAL(FuncDeriv(f,-1),1/sqrt(2),EPS);
	CU_ASSERT_DOUBLE_EQUAL(FuncDeriv2(f,1),-1./2/sqrt(2),EPS);
	CU_ASSERT_DOUBLE_EQUAL(FuncDeriv2(f,1./2),-4./5/sqrt(5),EPS);

	f = LookupFunc("arccosh");
	CU_ASSERT(NULL != f);	
	CU_ASSERT_DOUBLE_EQUAL(FuncEval(f,1.),0,EPS);
	CU_ASSERT_DOUBLE_EQUAL(FuncEval(f,2),log(2+sqrt(3)),EPS);
	CU_ASSERT_DOUBLE_EQUAL(FuncEval(f,8),log(8+3*sqrt(7)),EPS);
	CU_ASSERT_DOUBLE_EQUAL(FuncDeriv(f,2),1/sqrt(3),EPS);
	CU_ASSERT_DOUBLE_EQUAL(FuncDeriv(f,3),sqrt(2)/4.,EPS);
	CU_ASSERT_DOUBLE_EQUAL(FuncDeriv2(f,2),-2*pow(3,-3./2),EPS);

	f = LookupFunc("arctanh");
	CU_ASSERT(NULL != f);	
	CU_ASSERT_DOUBLE_EQUAL(FuncEval(f,0),0,EPS);
	CU_ASSERT_DOUBLE_EQUAL(FuncEval(f,0.5),0.5*log(1.5)+0.5*log(2),EPS);
	CU_ASSERT_DOUBLE_EQUAL(FuncEval(f,-0.5),-0.5*log(1.5)-0.5*log(2),EPS);
	CU_ASSERT_DOUBLE_EQUAL(FuncEval(f,99/100.),0.5*log(199./100)+0.5*log(100),EPS);
	CU_ASSERT_DOUBLE_EQUAL(FuncDeriv(f,0),1,EPS);
	CU_ASSERT_DOUBLE_EQUAL(FuncDeriv(f,0.5),4./3,EPS);
	CU_ASSERT_DOUBLE_EQUAL(FuncDeriv(f,-0.5),4./3,EPS);
	CU_ASSERT_DOUBLE_EQUAL(FuncDeriv2(f,0),0,EPS);
	CU_ASSERT_DOUBLE_EQUAL(FuncDeriv2(f,99./100),198000000./39601,EPS);

	// powers

	f = LookupFunc("sqr");
	CU_ASSERT(NULL != f);
	CU_ASSERT_DOUBLE_EQUAL(FuncEval(f,0),0,EPS);
	CU_ASSERT_DOUBLE_EQUAL(FuncEval(f,1),1,EPS);
	CU_ASSERT_DOUBLE_EQUAL(FuncEval(f,9),81,EPS);
	CU_ASSERT_DOUBLE_EQUAL(FuncDeriv(f,9),18,EPS);
	CU_ASSERT_DOUBLE_EQUAL(FuncDeriv2(f,9),2,EPS);
	CU_ASSERT(0==CmpDimen(FuncDimens(f),WildDimension()));

	f = LookupFunc("cube");
	CU_ASSERT_DOUBLE_EQUAL(FuncEval(f,0),0,EPS);
	CU_ASSERT_DOUBLE_EQUAL(FuncEval(f,1),1,EPS);
	CU_ASSERT_DOUBLE_EQUAL(FuncEval(f,4),64,EPS);
	CU_ASSERT_DOUBLE_EQUAL(FuncDeriv(f,4),48,EPS);
	CU_ASSERT_DOUBLE_EQUAL(FuncDeriv2(f,4),24,EPS);
	CU_ASSERT(0==CmpDimen(FuncDimens(f),WildDimension()));

	f = LookupFunc("cbrt");
	CU_ASSERT_DOUBLE_EQUAL(FuncEval(f,0),0,EPS);
	CU_ASSERT_DOUBLE_EQUAL(FuncEval(f,1),1,EPS);
	CU_ASSERT_DOUBLE_EQUAL(FuncEval(f,64),4,EPS);
	CU_ASSERT_DOUBLE_EQUAL(FuncDeriv(f,64),1./48,EPS);
	CU_ASSERT_DOUBLE_EQUAL(FuncDeriv2(f,64),-1./48./96.,EPS);
	CU_ASSERT(0==CmpDimen(FuncDimens(f),WildDimension()));

	// hold

	f = LookupFunc("hold");
	CU_ASSERT(NULL != f);
	CU_ASSERT_DOUBLE_EQUAL(FuncEval(f,37),37,EPS);
	CU_ASSERT_DOUBLE_EQUAL(FuncDeriv(f,37),0,EPS);
	CU_ASSERT_DOUBLE_EQUAL(FuncDeriv2(f,37),0,EPS);
	CU_ASSERT(0==CmpDimen(FuncDimens(f),WildDimension()));

	// ipow

	CU_ASSERT_DOUBLE_EQUAL(asc_ipow(2.,10),1024.,EPS);
	CU_ASSERT_DOUBLE_EQUAL(asc_ipow(2.,8),256.,EPS);
	CU_ASSERT_DOUBLE_EQUAL(asc_ipow(2.,7),128.,EPS);
	CU_ASSERT_DOUBLE_EQUAL(asc_ipow(2.,9),512.,EPS);
	CU_ASSERT_DOUBLE_EQUAL(asc_ipow(2.,16),65536.,EPS);
	CU_ASSERT_DOUBLE_EQUAL(asc_ipow(1.5,22),7481.8276426792145,EPS);
	CU_ASSERT_DOUBLE_EQUAL(asc_d1ipow(2,10),10*512.,EPS);
	CU_ASSERT_DOUBLE_EQUAL(asc_d2ipow(2,10),10*9*256.,EPS);

	DestroyDimenList();
	gl_destroy_pool();
}

/* Check the registered safe callbacks against independent analytic values.
   Use relative tolerances so a small, representable derivative cannot pass as zero. */
static void check_safe_trig(const char *name, double x, double y, double d1, double d2){
	const struct Func *f = LookupFunc(name);
	enum safe_err err = safe_ok;
	CU_ASSERT_PTR_NOT_NULL_FATAL(f);
	CU_ASSERT_DOUBLE_EQUAL(f->safevalue(x,&err),y,1e-13*fabs(y));
	CU_ASSERT_DOUBLE_EQUAL(f->safederiv(x,&err),d1,1e-13*fabs(d1));
	CU_ASSERT_DOUBLE_EQUAL(f->safederiv2(x,&err),d2,1e-13*fabs(d2));
	CU_ASSERT_EQUAL(err,safe_ok);
}

static void test_safe_trig(void){
	/* At +/-1/sqrt(2), arcsin'' is exactly +/-2. Checking at zero
	   would miss an incorrect exponent in the denominator. */
	const double r = sqrt(0.5);
	const double h = log(2.0); /* sinh(h) = 3/4, cosh(h) = 5/4 */
	for(int s = -1; s <= 1; s += 2){
		check_safe_trig("sin",s*M_PI/4,s*r,r,-s*r);
		check_safe_trig("cos",s*M_PI/4,r,-s*r,-r);
		check_safe_trig("tan",s*M_PI/4,s,2,4*s);
		check_safe_trig("arcsin",s*r,s*M_PI/4,sqrt(2.0),2*s);
		check_safe_trig("arccos",s*r,(2-s)*M_PI/4,-sqrt(2.0),-2*s);
		check_safe_trig("arctan",s,s*M_PI/4,0.5,-0.5*s);
		check_safe_trig("sinh",s*h,s*0.75,1.25,s*0.75);
		check_safe_trig("cosh",s*h,1.25,s*0.75,1.25);
		check_safe_trig("tanh",s*h,s*0.6,16./25,-s*96./125);
		check_safe_trig("arcsinh",s*0.75,s*h,0.8,-s*48./125);
		check_safe_trig("arctanh",s*0.6,s*h,25./16,s*375./128);
	}
	check_safe_trig("arccosh",1.25,h,4./3,-80./27);
}

/* Some endpoints have a finite value but neither derivative exists. */
static void check_trig_domain(const char *name, double x, enum safe_err value_err, double value){
	const struct Func *f = LookupFunc(name);
	enum safe_err err = safe_ok;
	CU_ASSERT_PTR_NOT_NULL_FATAL(f);
	double y = f->safevalue(x,&err);
	CU_ASSERT(asc_finite(y));
	CU_ASSERT_EQUAL(err,value_err);
	if(value_err == safe_ok){
		CU_ASSERT_DOUBLE_EQUAL(y,value,1e-14);
	}
	err = safe_ok;
	CU_ASSERT(asc_finite(f->safederiv(x,&err)));
	CU_ASSERT_NOT_EQUAL(err,safe_ok);
	err = safe_ok;
	CU_ASSERT(asc_finite(f->safederiv2(x,&err)));
	CU_ASSERT_NOT_EQUAL(err,safe_ok);
}

static void test_safe_trig_domains(void){
	const char *names[] = {
		"sin","cos","tan","arcsin","arccos","arctan",
		"sinh","cosh","tanh","arcsinh","arccosh","arctanh"
	};
	for(size_t i = 0; i < sizeof(names)/sizeof(names[0]); ++i){
		check_trig_domain(names[i],NAN,safe_range_error,0);
		check_trig_domain(names[i],INFINITY,safe_range_error,0);
		check_trig_domain(names[i],-INFINITY,safe_range_error,0);

		/* A valid term must preserve an earlier error in the expression. */
		const struct Func *f = LookupFunc(names[i]);
		CU_ASSERT_PTR_NOT_NULL_FATAL(f);
		const double x = FuncId(f) == F_ARCCOSH ? 1.25 : 0.5;
		enum safe_err err = safe_problem;
		f->safevalue(x,&err);
		CU_ASSERT_EQUAL(err,safe_problem);
		f->safederiv(x,&err);
		CU_ASSERT_EQUAL(err,safe_problem);
		f->safederiv2(x,&err);
		CU_ASSERT_EQUAL(err,safe_problem);
	}
	for(int s = -1; s <= 1; s += 2){
		check_trig_domain("arcsin",s,safe_ok,s*M_PI/2);
		check_trig_domain("arccos",s,safe_ok,(1-s)*M_PI/2);
		check_trig_domain("arcsin",s*1.5,safe_range_error,0);
		check_trig_domain("arccos",s*1.5,safe_range_error,0);
		check_trig_domain("arctanh",s,safe_range_error,0);
		check_trig_domain("arctanh",s*1.5,safe_range_error,0);
		const double overflow = nextafter(F_LIM_SINH_COSH,INFINITY);
		check_trig_domain("sinh",s*overflow,safe_overflow,0);
		check_trig_domain("cosh",s*overflow,safe_overflow,0);
	}
	check_trig_domain("arccosh",1,safe_ok,0);
	check_trig_domain("arccosh",0.5,safe_range_error,0);
	check_trig_domain("arccosh",-2,safe_range_error,0);
}

static void test_safe_trig_extremes(void){
	/* Squaring 1 +/- u first would lose the u^2 term. */
	const double u = ldexp(1.0,-27);
	const double a = u*(2.0-u), b = u*(2.0+u);
	check_safe_trig("arcsin",1-u,asin(1-u),1/sqrt(a),(1-u)/pow(a,1.5));
	check_safe_trig("arccos",1-u,acos(1-u),-1/sqrt(a),-(1-u)/pow(a,1.5));
	check_safe_trig("arctanh",1-u,atanh(1-u),1/a,2*(1-u)/(a*a));
	check_safe_trig("arccosh",1+u,acosh(1+u),1/sqrt(b),-(1+u)/pow(b,1.5));

	/* tanh(205) rounds to one, yet sech^2(205) is still representable. */
	const double t = 4*exp(-410.);
	check_safe_trig("tanh",205.,1,t,-2*t);
	check_safe_trig("tanh",-1000.,-1,0,0);
	check_safe_trig("sinh",-710.,-sinh(710.),cosh(710.),-sinh(710.));
	const double lim = F_LIM_SINH_COSH;
	check_safe_trig("cosh",lim,cosh(lim),sinh(lim),cosh(lim));
	check_safe_trig("arctan",1e100,M_PI/2,1e-200,-2e-300);
	check_safe_trig("arctan",DBL_MAX,M_PI/2,0,0);
	check_safe_trig("arcsinh",-1e-18,-1e-18,1,1e-18);
	check_safe_trig("arctanh",1e-18,1e-18,1,2e-18);
	check_safe_trig("arcsinh",-1e100,-log(2e100),1e-100,1e-200);
	check_safe_trig("arccosh",1e100,log(2e100),1e-100,-1e-200);
	check_safe_trig("arcsinh",1e200,log(2e200),1e-200,0);
	check_safe_trig("arccosh",1e200,log(2e200),1e-200,0);
}

/*===========================================================================*/
/* Registration information */

/* the list of tests */

#define TESTS(T) \
	T(test1) \
	T(safe_trig) \
	T(safe_trig_domains) \
	T(safe_trig_extremes)

REGISTER_TESTS_SIMPLE(compiler_func, TESTS)
