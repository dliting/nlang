#pragma once
#include "RuntimeBoundaries.h"

namespace nlang::verification::generation {
struct LoopEdges {
    States exits, backs;
};

struct LoopSpec {
    std::vector<SnAssertStmt*> invariants;
    SnAssertStmt* measure = nullptr;

    bool Collect(SnStatement& stmt)
    {
        if (stmt.Kind() != NK_AssertStmt) return false;
        auto& check = static_cast<SnAssertStmt&>(stmt);
        using Mode = SnAssertStmt::Mode;
        if (check.AssertionMode() == Mode::Invariant) invariants.push_back(&check);
        else if (check.AssertionMode() == Mode::Decreases) measure = &check;
        else return false;
        return true;
    }
};

//Forget the incoming version of every scalar potentially assigned on a back edge.
//Existing definitions still constrain the entry state, never the fresh head symbols.
template<class G>
void Freshen(G& g, State& head, SyntaxNode& node)
{
    SnExpression* lhs = nullptr;
    if (node.Kind() == NK_AssignStmt) lhs = static_cast<SnAssignStmt&>(node).Left();
    if (node.Kind() == NK_CompoundAssignStmt) lhs = static_cast<SnCompoundAssignStmt&>(node).Left();
    if (lhs && lhs->Kind() == NK_IdentifierExpr) {
        auto* field = static_cast<SnIdentifierExpr*>(lhs)->Field();
        auto it = head.current.find(field);
        if (it != head.current.end()) {
            const auto& term = g.plan.terms.at(it->second);
            auto symbol = std::get<Symbol>(term.expression);
            symbol.version = ++g.versions[field];
            it->second = g.Add(node, term.type, Domain::Machine, std::move(symbol));
            g.plan.inputs.push_back(it->second);
        }
    }
    for (auto& child : node.Children()) Freshen(g, head, static_cast<SyntaxNode&>(child));
}

template<class G>
void BackEdge(G& g, State& state, const LoopSpec& spec, TermId before)
{
    for (auto* clause : spec.invariants) {
        auto pred = g.Read(state, *clause->Cond(), Domain::Mathematical);
        g.GoalAt(state, GoalKind::LoopPreservation, *clause, pred);
    }
    if (!spec.measure) return;
    auto after = g.Read(state, *spec.measure->Cond(), Domain::Mathematical);
    auto less = g.Add(*spec.measure, NK_Bool, Domain::Mathematical,
        Operation{Op::OP_Less, after, before});
    g.GoalAt(state, GoalKind::MeasureDecrease, *spec.measure, less);
}

template<class G>
void CheckLoop(G& g, State head, SnWhileStmt& stmt, const LoopSpec& spec, States& out)
{
    if (head.guard) Reject(stmt, "loops in mutex classes require a lock invariant");
    if (g.loop || spec.invariants.empty()) Reject(stmt, "expected a non-nested annotated while loop");
    if (++g.paths > g.limits.paths) Reject(stmt, "verification path limit reached");
    for (auto* clause : spec.invariants) {
        auto pred = g.Read(head, *clause->Cond(), Domain::Mathematical);
        g.GoalAt(head, GoalKind::LoopEntry, *clause, pred);
    }
    if (g.limits.nvm && !g.arrays.empty())
        Reject(stmt, "NVM loop back edges may invalidate array contents");
    Freshen(g, head, *stmt.Body());
    const bool interference = g.limits.nvm && HasReceiverFields(head);
    if (interference) {
        // An arbitrary iteration can start after another thread ran. The
        // pre-loop field values only justify entry, never the induction step.
        BoundaryAssumption event{Source(stmt), "nvm.loop.backedge", {}};
        RefreshReceiver(g, head, stmt, "@loopHead", &event);
        g.plan.boundaries.push_back(std::move(event));
    }
    for (auto* clause : spec.invariants) {
        auto pred = g.Read(head, *clause->Cond(), Domain::Mathematical);
        head.path.push_back({pred, true, Source(*clause)});
    }
    LoopEdges edges;
    g.loop = &edges;
    auto condition = g.Read(head, *stmt.Cond());
    head.path.push_back({condition, false, Source(*stmt.Cond())});
    out.push_back(head);
    head.path.back().truth = true;
    TermId before = 0;
    if (spec.measure) {
        before = g.Read(head, *spec.measure->Cond(), Domain::Mathematical);
        auto zero = g.Add(stmt, NK_Int32, Domain::Mathematical, Literal{"0"});
        auto valid = g.Add(stmt, NK_Bool, Domain::Mathematical,
            Operation{Op::OP_GreaterEqual, before, zero});
        g.GoalAt(head, GoalKind::MeasureNonnegative, *spec.measure, valid);
    }
    g.Step(std::move(head), *stmt.Body(), edges.backs);
    g.loop = nullptr;
    for (auto& back : edges.backs) {
        // OpJump polls GC and the scheduler after cleanup, including continue.
        if (interference) RefreshReceiver(g, back, stmt, "@backedge");
        BackEdge(g, back, spec, before);
    }
    for (auto& exit : edges.exits) out.push_back(std::move(exit));
}
} // namespace nlang::verification::generation
