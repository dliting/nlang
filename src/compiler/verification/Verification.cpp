/*---
    Generate proof goals from the resolved tree, before bytecode emission.
---*/
#include "ContractPair.h"
#include "CallSession.h"
#include "ExitGoals.h"
#include "CallbackGoals.h"
#include "StringListGoals.h"
#include "RuntimeBoundaries.h"
#include <nlang/compiler/SnMisc.h>
#include <nlang/compiler/ScriptLocation.h>
#include <nlang/compiler/TranslationUnit.h>
#include <nlang/runtime/PrimitiveTypes.h>
#include <type_traits>
#include <unordered_map>

namespace nlang::verification {
#include "VerificationCore.inc"

Baseline CaptureBaseline(const SnFunction& fn, Limits limits)
{
    auto snapshot = std::make_shared<ContractBaseline>();
    snapshot->name = fn.Name();
    snapshot->interfaceMethod = dynamic_cast<const SnInterfaceDecl*>(fn.Parent()) != nullptr;
    auto& pair = snapshot->pair;
    Generator gen{fn, limits};
    try {
        const auto type = Scalar(fn, fn.EvalDataType());
        if (fn.ContainFlags(NF_Ref)) Reject(fn, "reference result is unsupported");
        State state;
        for (const auto& param : fn.Params()) {
            //v0.16.34 sec1: array params bind through the same declare the
            //body walk uses, so clauses can stand next to them (the pair
            //audit reuses this plan for both faces).
            if (param.IsArrayType() && !param.ContainFlags(NF_Ref))
                DeclareArray(gen, state, param);
            else
                gen.plan.inputs.push_back(gen.Declare(state, param, param));
        }
        pair.result = gen.Add(fn, type, Domain::Machine,
            Symbol{gen.nextDeclaration++, 0, "result", Source(fn)});
        pair.baseline = Contract(gen, fn, pair.result);
        pair.plan = std::move(gen.plan);
    } catch (const Diagnostic& error) {
        pair.plan = std::move(gen.plan);
        if (pair.plan.diagnostics.empty()) pair.plan.diagnostics.push_back(error);
        pair.plan.entryUnknown = true;
    }
    return snapshot;
}

ContractPair ExtractContracts(const Baseline& baseline, const SnFunction& current, Limits limits)
{
    if (!baseline) Reject(current, "missing contract baseline");
    const auto& pair = baseline->pair;
    if (!pair.plan.diagnostics.empty()) throw pair.plan.diagnostics.front();
    if (baseline->name != current.Name() || current.ContainFlags(NF_Ref) ||
        Scalar(current, current.EvalDataType()) != pair.plan.terms.at(pair.result).type)
        Reject(current, "incompatible function signature");
    if (pair.plan.terms.size() > limits.terms) Reject(current, "baseline exceeds term limit");
    Generator gen{current, limits};
    gen.plan = pair.plan;
    auto now = Contract(gen, current, pair.result, baseline->interfaceMethod);
    return {std::move(gen.plan), pair.result, pair.baseline, std::move(now)};
}
} // namespace nlang::verification
