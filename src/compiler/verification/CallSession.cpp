/*---
    Verify callees once per analysis, before using their guarantees.
---*/
#include "CallSession.h"

#include <nlang/compiler/SnMisc.h>

namespace nlang::verification {
std::string TargetKey(const SnFunction& fn)
{
    //Prepend the enclosing class names outermost first. A constructor's
    //ToString already starts with the class name, so the chain would double
    //it; skip the innermost class name for constructors. Free functions keep
    //the bare signature. Same-name overloads differ by signature.
    std::vector<const std::string*> owners;
    for (auto* node = fn.Parent(); node; node = node->Parent())
        if (auto* cls = dynamic_cast<const SnClassDecl*>(node))
            owners.push_back(&cls->Name());
    bool ctor = !owners.empty() && *owners.front() == fn.Name();
    if (ctor) owners.erase(owners.begin());
    std::string key;
    for (auto it = owners.rbegin(); it != owners.rend(); ++it)
        key += **it + ".";
    return key + fn.ToString();
}

bool HasAnalyzableBody(const SnFunction& fn)
{
    return fn.Body() && !fn.IsGenericDeclaration() &&
        !fn.ContainFlags(NF_Native);
}

bool HasProofBody(const SnFunction& fn)
{
    return HasAnalyzableBody(fn) &&
        dynamic_cast<const SnNamespace*>(fn.Parent()) != nullptr;
}

bool CallSession::Check(const SnFunction& fn)
{
    auto found = visits.find(&fn);
    if (found != visits.end()) return found->second == Visit::Verified;
    visits.emplace(&fn, Visit::Active);
    auto plan = GeneratePlan(fn, limits, this);
    auto report = Verify(plan, options);
    //A dependency whose plan carries diagnostics was only partially
    //encoded (a structural reject - recursion without a decreases
    //clause, loop calls, invalidating arrays - landed before any goal),
    //so its guarantees are not trustworthy: refuse it outright instead
    //of letting the empty goal list pass vacuously.
    bool ok = report.entry.status == Status::Feasible && report.goals.size() == plan.goals.size()
        && plan.diagnostics.empty();
    //A may-fail runtime assert is idiomatic, not a defect (v0.16.32 §2):
    //its counterexample lands in possibleAssertFailures and must not
    //veto the function's own proof or a caller's dependency on it — the
    //guarantees riding requires/ensures are independent of statement
    //assertions.
    for (size_t i = 0; i < report.goals.size(); ++i) {
        const auto& item = report.goals[i];
        ok = ok && (item.status == Status::Proved || item.status == Status::Unreachable ||
            (item.status == Status::Counterexample &&
             plan.goals[i].kind == GoalKind::RuntimeAssert));
    }
    for (const auto& item : report.ranges)
        ok = ok && (item.status == Status::Proved || item.status == Status::Unreachable ||
                    item.status == Status::Counterexample);
    result.functions.push_back({TargetKey(fn), std::move(plan), std::move(report)});
    visits[&fn] = ok ? Visit::Verified : Visit::Failed;
    return ok;
}

CallReport VerifyCalls(const SnFunction& fn, const SolverOptions& options, Limits limits)
{
    CallSession session{options, limits};
    session.result.complete = session.Check(fn);
    return std::move(session.result);
}

} // namespace nlang::verification
