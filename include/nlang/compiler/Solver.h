/*---
    Optional single-function verification with an external solver.
---*/
#pragma once
#include <nlang/compiler/Verification.h>
#include <chrono>
#include <filesystem>
namespace nlang::verification {
struct SolverOptions {
    std::filesystem::path executable;
    std::chrono::milliseconds timeout{5000};
};
enum class Status { Feasible, Contradictory, Proved, Counterexample, Unreachable,
                    Unsupported, Unknown, ToolError };
struct Value { TermId id; std::string decimal; };
struct Outcome {
    Status status;
    std::string detail;
    std::vector<Value> values;
    std::optional<std::string> exact, machine;
};
struct Report {
    Outcome entry;
    std::vector<Outcome> goals;
    std::vector<Outcome> ranges;
};
struct FunctionReport {
    std::string name;
    ProofPlan plan;
    Report report;
};
//The single spelling of a verification target: the enclosing class chain plus
// the full signature, so same-name overloads are distinct targets. Every
// consumer (policy files, --defer, the dependency index, report keys) uses it.
NLANG_COMPILER_API std::string TargetKey(const SnFunction&);
//A face with nothing to prove inside: no value-semantics body to walk
// (bodyless declaration, generic declaration, native implementation) or
// not a namespace-level function. Its contract still binds call sites —
// requires is checked there, ensures is assumed — but the face itself is
// a trusted dependency, never a verification target (0.16.31 design §4:
// contract-carrying stdlib native declarations stay out of the target
// set and the index flags them opaque).
NLANG_COMPILER_API bool HasProofBody(const SnFunction&);
//v0.16.32 design §2: the default range is every function and method
//defined in the analyzed sources. A body that is not a generic or
//native declaration can be walked — namespace-level or not — so the
//default targeting predicate drops both the namespace requirement and
//the contract-clause requirement HasProofBody callers keep. Faces
//without an analyzable body stay trusted dependencies.
NLANG_COMPILER_API bool HasAnalyzableBody(const SnFunction&);
struct CallReport {
    std::vector<FunctionReport> functions;
    bool complete = false;
};
NLANG_COMPILER_API CallReport VerifyCalls(const SnFunction&, const SolverOptions&, Limits = {});

//POSIX callers must leave the solver child waitable and not reap it externally.
NLANG_COMPILER_API Report Verify(const ProofPlan&, const SolverOptions&);
}
