#pragma once
#include "ArrayGoals.h"

namespace nlang::verification::generation {

//The object-field content map: the same machinery as array elements with
//the object reference as index (v0.16.34 sec1). Split from ArrayGoals.h
//for the 500-line source guard; the family is self-contained — its
//primitives (Scalar, Fault, Input) all live in ArrayGoals.h.

//A field's content map starts as the constant zero every cell reads
//(the VM default-initializes) — seeded lazily on first touch, the same
//laziness that lets a creation store only the fields its body writes.
template<class G>
void SeedField(G& g, SyntaxNode& node, const SnField* field)
{
    if (g.fieldGenerations.count(field)) return;
    auto zero = g.Add(node, NK_Int32, Domain::Machine, Literal{"0"});
    const auto generation = g.nextContents++;
    g.plan.fills.push_back({generation, zero});
    g.evidenced.insert(generation);
    g.fieldGenerations.emplace(field, generation);
}

template<class G>
void NullGuard(G& g, State& state, SyntaxNode& node, TermId object)
{
    //A minted creation numeral is never the null reference — the guard
    //would be a vacuous goal on every creation-body store.
    if (std::holds_alternative<Literal>(g.plan.terms.at(object).expression)) return;
    auto zero = g.Add(node, NK_ClassDecl, Domain::Machine, Literal{"0"});
    auto present = g.Add(node, NK_Bool, Domain::Machine,
        Operation{Op::OP_NotEqual, object, zero});
    Fault(g, state, node, GoalKind::NullReceiver, present, FaultSource::NullPointer);
}

//A field read selects the object's row from the field's content map —
//exactly the array element machinery with the object reference as index.
template<class G>
TermId FieldRead(G& g, State& state, SyntaxNode& node, const SnField* field,
                 TermId object, Domain domain)
{
    if (Scalar(node, field->EvalDataType()) != NK_Int32)
        Reject(node, "expected an int field");
    NullGuard(g, state, node, object);
    SeedField(g, node, field);
    auto value = Input(g, node, NK_Int32, field->Name() + "[read]");
    //v0.16.34 sec1: no evidence behind this generation (a call refreshed
    //the observed rows away) — obligations built on this read answer
    //Unknown; the unused read taints nothing.
    if (!g.evidenced.count(g.fieldGenerations.at(field)))
        g.plan.unevidenced.insert(value);
    g.plan.reads.push_back({g.fieldGenerations.at(field), object, value});
    return domain == Domain::Machine ? value :
        g.Add(node, NK_Int32, domain, Conversion{value});
}

//A field store defines the next generation of the field's content map
//chained on the object's row. Only the stored field advances — two names
//for one object share the row exactly, and different fields never
//interfere. Nothing here is conservative: a locally created object has no
//alias the caller could reach, per the creation-point identity doctrine.
template<class G>
void FieldStore(G& g, State& state, SyntaxNode& node, const SnField* field,
                TermId object, TermId value)
{
    if (Scalar(node, field->EvalDataType()) != NK_Int32)
        Reject(node, "expected an int field");
    if (g.plan.terms.at(value).type != NK_Int32)
        Reject(node, "expected an int field value");
    NullGuard(g, state, node, object);
    SeedField(g, node, field);
    const auto before = g.fieldGenerations.at(field);
    const auto after = g.nextContents++;
    g.plan.writes.push_back({before, after, object, value});
    g.evidenced.insert(after);
    g.fieldGenerations.at(field) = after;
}

//The statement-shaped entry: read the right side, reject compound forms
//(a compound store would need a read-modify summary of the row).
template<class G, class Assignment>
void StoreField(G& g, State& state, Assignment& stmt, const SnField* field,
                TermId object)
{
    if (!std::is_same_v<Assignment, SnAssignStmt>)
        Reject(stmt, "expected a plain field store");
    auto value = g.Read(state, *stmt.Right());
    FieldStore(g, state, stmt, field, object, value);
}

} // namespace nlang::verification::generation
