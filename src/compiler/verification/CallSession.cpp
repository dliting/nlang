/*---
    Verify callees once per analysis, before using their guarantees.
---*/
#include "CallSession.h"

namespace nlang::verification {
bool CallSession::Check(const SnFunction& fn)
{
    auto found = visits.find(&fn);
    if (found != visits.end()) return found->second == Visit::Verified;
    visits.emplace(&fn, Visit::Active);
    auto plan = GeneratePlan(fn, limits, this);
    auto report = Verify(plan, options);
    bool ok = report.entry.status == Status::Feasible && report.goals.size() == plan.goals.size();
    for (const auto& item : report.goals)
        ok = ok && (item.status == Status::Proved || item.status == Status::Unreachable);
    for (const auto& item : report.ranges)
        ok = ok && (item.status == Status::Proved || item.status == Status::Unreachable ||
                    item.status == Status::Counterexample);
    result.functions.push_back({fn.Name(), std::move(plan), std::move(report)});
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
