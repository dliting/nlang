/*---
    Internal SMT-LIB encoding for resolved scalar expressions.
---*/
#pragma once
#include <nlang/compiler/Verification.h>
#include <stdexcept>
namespace nlang::verification {
struct Unsupported : std::runtime_error { using std::runtime_error::runtime_error; };
struct Encoding {
    std::string preamble;
    std::vector<std::string> exact;
};
std::string Name(TermId);
std::string Context(const std::vector<Decision>&, const std::vector<Definition>&);
std::string InRange(NodeKind, const std::string&);
bool Fits(NodeKind, const std::string&);
Encoding Encode(const ProofPlan&);
}
