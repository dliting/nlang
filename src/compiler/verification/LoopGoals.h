#pragma once
#include "RuntimeBoundaries.h"
#include <utility>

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

//The measure prologue: read the variant before the body and demand it
//start nonnegative — the decrease goal then compares across iterations.
template<class G>
TermId MeasurePrologue(G& g, State& head, const LoopSpec& spec,
                       const SyntaxNode& node)
{
    if (!spec.measure) return 0;
    auto before = g.Read(head, *spec.measure->Cond(), Domain::Mathematical);
    auto zero = g.Add(node, NK_Int32, Domain::Mathematical, Literal{"0"});
    auto valid = g.Add(node, NK_Bool, Domain::Mathematical,
        Operation{Op::OP_GreaterEqual, before, zero});
    g.GoalAt(head, GoalKind::MeasureNonnegative, *spec.measure, valid);
    return before;
}

//The NVM interference edge: an arbitrary iteration can start after
//another thread ran, so the receiver refreshes at the loop head — the
//pre-loop field values only justify entry, never the induction step.
template<class G>
bool LoopInterference(G& g, State& head, const SyntaxNode& node)
{
    if (!(g.limits.nvm && (HasReceiverFields(head) || !g.arrays.empty())))
        return false;
    BoundaryAssumption event{Source(node), "nvm.loop.backedge", {}};
    RefreshReceiver(g, head, node, "@loopHead", &event);
    g.plan.boundaries.push_back(std::move(event));
    return true;
}

template<class G>
void CheckLoop(G& g, State head, const LoopSpec& spec, States& out,
               SyntaxNode& node, SnExpression& cond, SnStatement& body,
               SnStatement* fini)
{
    if (head.guard) Reject(node, "loops in mutex classes require a lock invariant");
    //v0.16.34 sec3: a loop nests — save/restore the enclosing edge set.
    if (spec.invariants.empty()) Reject(node, "expected an annotated loop");
    if (++g.paths > g.limits.paths) Reject(node, "verification path limit reached");
    for (auto* clause : spec.invariants) {
        auto pred = g.Read(head, *clause->Cond(), Domain::Mathematical);
        g.GoalAt(head, GoalKind::LoopEntry, *clause, pred);
    }
    Freshen(g, head, body);
    if (fini) Freshen(g, head, *fini);
    const bool interference = LoopInterference(g, head, node);
    for (auto* clause : spec.invariants) {
        auto pred = g.Read(head, *clause->Cond(), Domain::Mathematical);
        head.path.push_back({pred, true, Source(*clause)});
    }
    LoopEdges edges;
    auto* outer = g.loop;
    auto* outerBreak = g.brk;
    g.loop = &edges;
    //v0.16.34 sec3: the innermost loop is the break scope.
    g.brk = nullptr;
    auto condition = g.Read(head, cond);
    head.path.push_back({condition, false, Source(cond)});
    out.push_back(head);
    head.path.back().truth = true;
    TermId before = MeasurePrologue(g, head, spec, node);
    g.Step(std::move(head), body, edges.backs);
    g.loop = outer;
    g.brk = outerBreak;
    if (fini) {
        //The per-iteration update runs on every back state before the
        //induction goals read it.
        States stepped;
        for (auto& back : edges.backs)
            g.Step(std::move(back), *fini, stepped);
        edges.backs = std::move(stepped);
    }
    for (auto& back : edges.backs) {
        // OpJump polls GC and the scheduler after cleanup, including continue.
        if (interference) RefreshReceiver(g, back, node, "@backedge");
        BackEdge(g, back, spec, before);
    }
    for (auto& exit : edges.exits) out.push_back(std::move(exit));
}

//v0.16.34 sec3: a for loop is a while with a prologue (init) and a
//per-iteration epilogue (fini) — the same emission shape the backend
//lowerers to. Init-declared heads scope to the loop: they leave the
//outgoing states when it exits.
template<class G>
void CheckFor(G& g, State head, SnForStmt& stmt, const LoopSpec& spec,
              States& out)
{
    if (!stmt.Cond()) Reject(stmt, "expected a loop condition");
    std::vector<const SnField*> heads;
    if (auto* decl = dynamic_cast<SnLocalDeclStmt*>(stmt.Init()))
        for (auto& d : decl->Decls())
            if (d.pNode) heads.push_back(d.pNode.get());
    States entered;
    if (stmt.Init()) g.Step(std::move(head), *stmt.Init(), entered);
    for (auto& extra : stmt.InitExtras())
        for (auto& one : std::exchange(entered, {}))
            g.Step(std::move(one), *extra, entered);
    for (auto& one : entered)
        CheckLoop(g, std::move(one), spec, out, stmt, *stmt.Cond(),
            *stmt.Body(), stmt.Fini());
    for (auto& state : out)
        for (auto* field : heads) {
            state.current.erase(field);
            state.arrayAliases.erase(field);
            state.receiverAliases.erase(field);
            state.callbacks.erase(field);
        }
}
} // namespace nlang::verification::generation
