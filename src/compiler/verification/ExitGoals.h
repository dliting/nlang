#pragma once
#include "CallSession.h"
#include "InterfaceGoals.h"
#include <unordered_set>

namespace nlang::verification::generation {
template<class G>
void Branch(G& g, State state, SnIfStmt& stmt, States& out)
{
    if (++g.paths > g.limits.paths) Reject(stmt, "verification path limit reached");
    auto condition = g.Read(state, *stmt.Cond());
    for (bool truth : {true, false}) {
        State arm = state;
        arm.path.push_back({condition, truth, Source(*stmt.Cond())});
        auto* body = truth ? stmt.ThenStmt() : stmt.ElseStmt();
        if (body) g.Step(std::move(arm), *body, out);
        else out.push_back(std::move(arm));
    }
}

struct Pending {
    State state;
    SnStatement* site;
    std::optional<TermId> value;
    const SnClassDecl* exception;
};
struct Handler {
    LoopEdges* loop;
    std::vector<Pending> pending;
};

inline const SnClassDecl* ExceptionClass(SnThrowStmt& stmt)
{
    auto* call = dynamic_cast<SnInvokeExpr*>(stmt.Expr());
    if (!call || !call->CtorClass() || call->CtorClass()->Name() != "Exception")
        Reject(stmt, "expected a direct Exception construction");
    for (auto& arg : call->Params())
        if (arg.Kind() != NK_LiteralExpr) Reject(arg, "unsupported exception argument");
    return call->CtorClass();
}

template<class G>
void Transfer(G& g, Pending exit)
{
    auto& site = *exit.site;
    bool edge = site.Kind() == NK_BreakStmt || site.Kind() == NK_ContinueStmt;
    if (g.handler && (!edge || g.handler->loop == g.loop)) {
        g.handler->pending.push_back(std::move(exit));
    } else if (edge) {
        if (!g.loop) Reject(site, "loop edge outside annotated while");
        auto& states = site.Kind() == NK_BreakStmt ? g.loop->exits : g.loop->backs;
        states.push_back(std::move(exit.state));
    } else if (exit.exception) {
        MutexExit(exit.state, site);
        Invariants(g, exit.state, false);
        auto noEscape = g.Add(site, NK_Bool, Domain::Machine, Literal{"0"});
        g.GoalAt(exit.state, GoalKind::ExceptionEscape, site, noEscape);
    } else {
        g.Return(exit.state, site, exit.value);
    }
}

inline SnStatement* CatchBody(SnTryStmt& stmt, const SnClassDecl& type)
{
    for (auto* clause : stmt.Catches()) {
        if (clause->FilterExpr()) Reject(*clause, "catch filters are unsupported");
        for (auto* alternative : clause->AlternativeTypeNodes())
            for (auto* cls = &type; cls; cls = cls->SuperClass())
                if (alternative->Field() == cls) return clause->Body();
    }
    return nullptr;
}

template<class G>
void ProtectedBlock(G& g, State state, SnTryStmt& stmt, States& out)
{
    auto* outer = g.handler;
    Handler body{g.loop, {}}, leaving{g.loop, {}};
    States normal;
    g.handler = &body;
    g.Step(std::move(state), *stmt.TryBody(), normal);
    g.handler = &leaving;
    for (auto& exit : body.pending) {
        auto* target = exit.exception ? CatchBody(stmt, *exit.exception) : nullptr;
        if (target) g.Step(std::move(exit.state), *target, normal);
        else leaving.pending.push_back(std::move(exit));
    }
    g.handler = outer;
    for (auto& current : normal) {
        if (stmt.FinallyBody()) g.Step(std::move(current), *stmt.FinallyBody(), out);
        else out.push_back(std::move(current));
    }
    for (auto& exit : leaving.pending) {
        States cleaned;
        if (stmt.FinallyBody()) g.Step(std::move(exit.state), *stmt.FinallyBody(), cleaned);
        else cleaned.push_back(std::move(exit.state));
        for (auto& next : cleaned)
            Transfer(g, {std::move(next), exit.site, exit.value, exit.exception});
    }
}

inline bool Reaches(SyntaxNode& node, const SnFunction& target,
                    std::unordered_set<const SnFunction*>& visited)
{
    if (node.Kind() == NK_InvokeExpr) {
        auto* fn = static_cast<SnInvokeExpr&>(node).Callee();
        if (fn == &target) return true;
        if (fn && fn->Body() && visited.insert(fn).second && Reaches(*fn->Body(), target, visited))
            return true;
    }
    for (auto& child : node.Children())
        if (Reaches(static_cast<SyntaxNode&>(child), target, visited)) return true;
    return false;
}

inline SnAssertStmt& Measure(const SnFunction& fn)
{
    for (auto& clause : fn.Contracts())
        if (clause->AssertionMode() == SnAssertStmt::Mode::Decreases) return *clause;
    Reject(fn, "recursive calls require a decreases clause");
}

template<class G>
void Dependency(G& g, State& state, SnInvokeExpr& call, const SnFunction& fn, const Store& args)
{
    //v2.37: a body-less callee reaching here is a trusted imported face
    //(Invoke admits only faces with attached contracts) — no body to
    //reach for recursion, no dependency session to check: the verdict
    //rides the assumed clauses.
    if (!fn.Body()) return;
    std::unordered_set<const SnFunction*> visited;
    bool recursive = &fn == &g.function || Reaches(*fn.Body(), g.function, visited);
    if (recursive) {
        auto& caller = Measure(g.function);
        auto& callee = Measure(fn);
        State before = state, after = state;
        before.current = g.entry;
        after.current = args;
        auto rank = g.Read(before, *caller.Cond(), Domain::Mathematical);
        auto next = g.Read(after, *callee.Cond(), Domain::Mathematical);
        auto zero = g.Add(call, NK_Int32, Domain::Mathematical, Literal{"0"});
        auto valid = g.Add(call, NK_Bool, Domain::Mathematical, Operation{Op::OP_GreaterEqual, rank, zero});
        auto less = g.Add(call, NK_Bool, Domain::Mathematical, Operation{Op::OP_Less, next, rank});
        g.GoalAt(state, GoalKind::MeasureNonnegative, call, valid);
        g.GoalAt(state, GoalKind::MeasureDecrease, call, less);
        auto it = g.calls->visits.find(&fn);
        if (it != g.calls->visits.end() && it->second == CallSession::Visit::Active) return;
    }
    if (!g.calls->Check(fn)) Reject(call, "unverified dependency");
}
} // namespace nlang::verification::generation
