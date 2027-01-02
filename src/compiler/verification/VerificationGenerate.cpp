/*---
    VerificationGenerate.cpp — the Generate entry points, split from
    Verification.cpp to keep both translation units under the size guard.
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

ProofPlan Generate(const SnFunction& function, Limits limits)
{
    return GeneratePlan(function, limits, nullptr);
}

ProofPlan GeneratePlan(const SnFunction& function, Limits limits, CallSession* calls)
{
    return BuildPlan(Generator{function, limits, calls});
}

ProofPlan GenerateImplementation(const SnFunction& function, const SnFunction& spec, Limits limits)
{
    return BuildPlan(Generator{function, limits, nullptr, &spec});
}

ProofPlan GenerateForReceiver(const SnFunction& method, const SnClassDecl& receiver, Limits limits)
{
    return BuildPlan(Generator{method, limits, nullptr, &method, &receiver});
}
} // namespace nlang::verification
