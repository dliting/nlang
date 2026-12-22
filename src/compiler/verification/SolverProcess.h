/*---
    Bounded, shell-free execution of Z3.
---*/
#pragma once
#include <nlang/compiler/Solver.h>
namespace nlang::verification {
struct ToolTimeout {};
std::string RunSolver(const SolverOptions&, const std::string&);
}
