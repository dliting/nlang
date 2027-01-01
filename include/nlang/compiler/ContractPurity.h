/*---
    Single source of the pure-contract-call judgment (v0.16.34 sec2):
    a clause may call a namespace function that carries a body, holds no
    reference formals, is not generic or native, consists of exactly one
    return statement, and whose expression calls nothing. The clause
    checker enforces it as a configuration gate; the plan generator
    inlines the body the checker approved.
---*/
#pragma once
#include <nlang/compiler/SnData.h>
#include <nlang/compiler/SnMisc.h>
#include <string>

namespace nlang {

//Same-name namespace function of the anchor's own translation unit,
//nearest scope wins. Imported faces are out of scope: a clause body is
//this TU's own claim.
NLANG_COMPILER_API SnFunction *FindContractFunction(SyntaxNode *anchor,
    const std::string &name);

//The purity judgment both faces consume.
NLANG_COMPILER_API bool IsPureExpressionFunction(SnFunction &fn);

} // namespace nlang
