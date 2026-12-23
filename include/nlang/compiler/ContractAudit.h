/*---
    Compare a resolved scalar function with an independently accepted contract.
---*/
#pragma once
#include <nlang/compiler/Solver.h>
#include <memory>

namespace nlang::verification {

struct Example {
    std::string name;
    std::vector<std::string> inputs;
    //No expected result means the contract must reject this input.
    std::optional<std::string> expected;
};

enum class ExampleStatus {
    Matched, Excluded, UnexpectedlyAccepted, WrongExpectation, Ambiguous, Invalid, Inconclusive
};

struct ExampleCheck {
    std::string name;
    ExampleStatus status;
    Outcome evidence;
};

struct ContractAudit {
    bool compatible = false;
    Outcome baselineEntry{Status::Unknown};
    Outcome entry{Status::Unknown};
    Outcome domain{Status::Unknown};
    Outcome guarantee{Status::Unknown};
    std::vector<ExampleCheck> examples;
    //Model IDs refer to this owned table, including the independent result.
    ProofPlan symbols;
    std::optional<TermId> result;
};

struct ContractBaseline;
using Baseline = std::shared_ptr<const ContractBaseline>;
//Capture before another source analysis replaces the compiler's syntax tree.
NLANG_COMPILER_API Baseline CaptureBaseline(const SnFunction&, Limits limits = {});
NLANG_COMPILER_API ContractAudit AuditContracts(const Baseline& baseline, const SnFunction& current,
    const std::vector<Example>& examples, const SolverOptions& options, Limits limits = {});

} // namespace nlang::verification
