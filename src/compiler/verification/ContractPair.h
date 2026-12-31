/*---
    Shared vocabulary for old and new contract clauses.
---*/
#pragma once
#include "Encoding.h"
#include "SolverSession.h"
#include <nlang/compiler/ContractAudit.h>

namespace nlang::verification {
struct Clauses {
    std::vector<TermId> requiresIds, ensuresIds;
};
struct ContractPair {
    ProofPlan plan;
    TermId result = 0;
    Clauses baseline, current;
};

struct ContractBaseline {
    std::string name;
    bool interfaceMethod = false;
    ContractPair pair;
};
ContractPair ExtractContracts(const Baseline&, const SnFunction&, Limits);
//One audit = one solver session: every check runs in the session's own
//push/pop frame (design §2).
Outcome CheckFormula(const ProofPlan&, const Encoding&, SolverSession&,
    const std::string&, Status, Status, const std::vector<TermId>& = {});
}
