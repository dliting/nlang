/*---
    v0.16.34 sec4: the contracted string and container faces. substring
    and charAt consume their clauses through the same two-layer rule as
    the trusted function faces — requires checked at the call site,
    ensures assumed — while the runtime range faults stay model facts
    bound by the receiver's length row. A created list carries a length
    row; add advances it by one and any call takes the evidence away.
    Unmodeled faces fall through to the sec1 abstraction.
---*/
#pragma once
#include "ArrayGoals.h"
#include "CallbackGoals.h"

namespace nlang::verification::generation {

//The length face of an opaque string value: one Machine input row per
//value term, minted on first probe. The runtime invariant rides the
//path as an assumption at minting — the same by-construction evidence
//as an array's nonnegative dimension.
template<class G>
TermId StringLengthRow(G& g, State& state, const SyntaxNode& node, TermId value)
{
    auto it = g.plan.lengths.find(value);
    if (it != g.plan.lengths.end()) return it->second;
    //The row is a derived fact, not an argument: the encoder declares
    //every Symbol term, so it needs no inputs entry — and an inputs
    //entry would desync the baseline walk, which consumes exactly one
    //input per scalar formal (a string formal's eager row once landed
    //in the slot the formal's own symbol was expected in).
    auto row = g.Add(node, NK_Int32, Domain::Machine,
        Symbol{g.nextDeclaration++, 0, "<len>", Source(node)});
    auto zero = g.Add(node, NK_Int32, Domain::Machine, Literal{"0"});
    auto nonneg = g.Add(node, NK_Bool, Domain::Machine,
        Operation{Op::OP_GreaterEqual, row, zero});
    state.path.push_back({nonneg, true, Source(node)});
    return g.plan.lengths.emplace(value, row).first->second;
}

//The 2-argument sibling of an overloaded face method: the 1-argument
//substring spelling is the codegen staged lowering (end := receiver
//length), so it consumes the 2-arg face's clauses bound to that row.
inline std::size_t FormalCount(const SnFunction& fn)
{
    std::size_t count = 0;
    for (auto it = fn.Params().begin(); it != fn.Params().end(); ++it) ++count;
    return count;
}

inline const SnFunction* SiblingOverload(const SnFunction& fn, std::size_t count)
{
    auto* parent = fn.Parent();
    if (!parent) return nullptr;
    for (auto& child : parent->Children())
        if (child.Kind() == NK_Function) {
            auto& other = static_cast<SnFunction&>(child);
            if (&other != &fn && other.Name() == fn.Name() &&
                FormalCount(other) == count)
                return &other;
        }
    return nullptr;
}

//One clause face's two-layer consumption, bound to the caller's terms:
//requires checked at the site, ensures assumed on the path, the trusted
//section naming what rested on the face. The binding map carries the
//formals and the result key; the caller's own locals stay out of scope,
//exactly as for the trusted function faces.
template<class G>
void ConsumeFace(G& g, State& state, const SnFunction& face, Store args,
                 const SyntaxNode& site)
{
    TrustedDependency trusted;
    trusted.site = Source(site);
    trusted.callee = TargetKey(face);
    for (const auto& clause : face.Contracts()) {
        if (clause->AssertionMode() == SnAssertStmt::Mode::Requires)
            trusted.requires.push_back(clause->ToString());
        else if (clause->AssertionMode() == SnAssertStmt::Mode::Ensures)
            trusted.ensures.push_back(clause->ToString());
    }
    g.plan.trustedDependencies.push_back(std::move(trusted));
    state.current.swap(args);
    for (const auto& clause : face.Contracts()) {
        if (clause->AssertionMode() != SnAssertStmt::Mode::Requires) continue;
        auto pred = g.Read(state, *clause->Cond(), Domain::Mathematical);
        g.GoalAt(state, GoalKind::CallPrecondition, site, pred);
        g.plan.goals.back().clause = Source(*clause);
    }
    for (const auto& clause : face.Contracts()) {
        if (clause->AssertionMode() != SnAssertStmt::Mode::Ensures) continue;
        auto pred = g.Read(state, *clause->Cond(), Domain::Mathematical);
        state.path.push_back({pred, true, Source(*clause)});
    }
    state.current.swap(args);
}

//The substring face. The runtime raise is a model fact: start >= 0,
//start <= end, end <= receiver length — bound by the receiver's length
//row, discharged from the caller's own guards. The 2-arg face's clauses
//ride the staged lowering, so the 1-arg spelling consumes them with end
//bound to the same row.
template<class G>
std::optional<TermId> SubstringFace(G& g, State& state, SnMemberExpr& member,
                                    SnInvokeExpr& call, const SnFunction& fn,
                                    TermId value)
{
    const SnFunction* face = &fn;
    const auto paramCount = FormalCount(fn);
    Store args;
    if (paramCount == 1) {
        face = SiblingOverload(fn, 2);
        if (!face) return {};
        auto formal = face->Params().begin();
        args.emplace(&*formal, g.Read(state, *call.Params().begin()));
        args.emplace(&*++formal, StringLengthRow(g, state, member, value));
    } else if (paramCount == 2) {
        args = Arguments(g, state, call, const_cast<SnFunction&>(fn));
    } else return {};
    if (face->Contracts().empty()) return {};
    auto formal = face->Params().begin();
    auto start = args.at(&*formal);
    auto end = args.at(&*++formal);
    auto row = StringLengthRow(g, state, member, value);
    auto zero = g.Add(member, NK_Int32, Domain::Machine, Literal{"0"});
    auto nonneg = g.Add(member, NK_Bool, Domain::Machine,
        Operation{Op::OP_GreaterEqual, start, zero});
    auto ordered = g.Add(member, NK_Bool, Domain::Machine,
        Operation{Op::OP_GreaterEqual, end, start});
    auto within = g.Add(member, NK_Bool, Domain::Machine,
        Operation{Op::OP_LessEqual, end, row});
    auto lower = g.Add(member, NK_Bool, Domain::Machine,
        Operation{Op::OP_LogicalAnd, nonneg, ordered});
    auto inRange = g.Add(member, NK_Bool, Domain::Machine,
        Operation{Op::OP_LogicalAnd, lower, within});
    auto result = g.Add(member, NK_String, Domain::Machine,
        Symbol{g.nextDeclaration++, 0, "<substring>", Source(member)});
    StringLengthRow(g, state, member, result);
    args.emplace(face, result);
    //The face's requires precedes the range fault: a violated caller
    //obligation is the precise diagnosis, and the fault's no-fault
    //assumption would render it Unreachable when the arguments alone
    //refute the range.
    ConsumeFace(g, state, *face, std::move(args), member);
    Fault(g, state, member, GoalKind::StringRange, inRange, FaultSource::IndexBounds);
    return result;
}

//The charAt face: the caller's guard discharges the index bound; the
//character value itself carries no face claim, so it mints unevidenced
//and claims on it answer Unknown, never a counterexample.
template<class G>
std::optional<TermId> CharAtFace(G& g, State& state, SnMemberExpr& member,
                                 SnInvokeExpr& call, const SnFunction& fn,
                                 TermId value)
{
    if (fn.Contracts().empty()) return {};
    auto args = Arguments(g, state, call, const_cast<SnFunction&>(fn));
    auto index = args[&*fn.Params().begin()];
    auto row = StringLengthRow(g, state, member, value);
    auto zero = g.Add(member, NK_Int32, Domain::Machine, Literal{"0"});
    auto nonneg = g.Add(member, NK_Bool, Domain::Machine,
        Operation{Op::OP_GreaterEqual, index, zero});
    auto within = g.Add(member, NK_Bool, Domain::Machine,
        Operation{Op::OP_Less, index, row});
    auto inRange = g.Add(member, NK_Bool, Domain::Machine,
        Operation{Op::OP_LogicalAnd, nonneg, within});
    auto result = g.Add(member, NK_Int32, Domain::Machine,
        Symbol{g.nextDeclaration++, 0, "<char>", Source(member)});
    g.plan.unevidenced.insert(result);
    args.emplace(&fn, result); //SnFunction is an SnField — the result key.
    //Same ordering as the substring face: the requires goal precedes
    //the fault whose no-fault assumption would mask it.
    ConsumeFace(g, state, fn, std::move(args), member);
    Fault(g, state, member, GoalKind::StringRange, inRange, FaultSource::IndexBounds);
    return result;
}

//The list length face on a created list: the row reads exactly, in
//either domain (contract clauses read Mathematical — the S3-10
//conversion).
template<class G>
std::optional<TermId> ListLengthFace(G& g, State& state, SnMemberExpr& member,
                                     TermId value, Domain domain)
{
    auto it = g.plan.listLengths.find(value);
    if (it == g.plan.listLengths.end()) return {};
    if (domain == Domain::Mathematical)
        return g.Add(member, NK_Int32, Domain::Mathematical, Conversion{it->second});
    return it->second;
}

//One minting rule for the modeled container, shared by both creation
//spellings — the bare invoke `List<int>()` and the direct-init
//decomposition `T x = List<int>();` (a new-expression). A fresh opaque
//object whose length face starts at zero.
template<class G>
TermId MintListCreation(G& g, const SyntaxNode& node)
{
    auto object = g.Add(node, NK_ClassDecl, Domain::Machine,
        Literal{std::to_string(++g.nextObject)});
    auto zero = g.Add(node, NK_Int32, Domain::Machine, Literal{"0"});
    g.plan.listLengths.emplace(object, zero);
    return object;
}

//A definition `slot := value` carries the value's modeled rows to the
//slot: the versioned symbol is the observation the next read sees, and
//the row is a fact about the same object. Absent rows stay absent — an
//unmodeled value keeps its honest miss.
template<class Plan>
void TransferRows(Plan& plan, TermId value, TermId slot)
{
    if (auto row = plan.lengths.find(value); row != plan.lengths.end())
        plan.lengths.insert_or_assign(slot, row->second);
    if (auto row = plan.listLengths.find(value); row != plan.listLengths.end())
        plan.listLengths.insert_or_assign(slot, row->second);
}

//The add face as a call statement. Routing is the row map itself:
//only minted list creations carry rows, so map membership is the type
//gate — a generic List<int> clone's parent is no tree class to match,
//and any other add call misses the map and falls through honestly.
//The argument folds for effects, the row advances by one in the
//Machine domain (wrap machinery honest), and the mutation is total on
//this modeled shape.
template<class G>
bool ListAddFace(G& g, State& state, SnMemberExpr& member)
{
    auto* call = dynamic_cast<SnInvokeExpr*>(member.Inner());
    if (!call || call->CalleeName() != "add") return false;
    auto value = g.Read(state, *member.Outer());
    auto it = g.plan.listLengths.find(value);
    if (it == g.plan.listLengths.end()) return false;
    for (auto& arg : call->Params()) g.Read(state, arg);
    auto one = g.Add(member, NK_Int32, Domain::Machine, Literal{"1"});
    it->second = g.Arithmetic(state, member, NK_Int32, Domain::Machine,
        Operation{Op::OP_Add, it->second, one});
    return true;
}

//The member-call router. Routing must not read the receiver first: an
//array parameter has no scalar slot, and the poisoned read would shadow
//the honest array arm with a spurious diagnostic. The gate is
//syntactic — the resolved field of an identifier receiver (clause
//bindings set the same field, and EvalDataType is unstamped there), the
//value type of a literal — and only then reads the term, whose type
//distinguishes the string face (NK_String) from the list face
//(NK_ClassDecl). A member-chain receiver reads directly: a modeled
//inner face yields the term safely, anything else reports through its
//own arm. The result channel forwards so a postcondition's
//result.length() binds the returned value; the outer read stays
//Machine-domain either way, keeping length-row keys raw.
template<class G>
std::optional<TermId> StringListFace(G& g, State& state, SnMemberExpr& member,
                                     Domain domain,
                                     std::optional<TermId> result = {})
{
    auto* call = dynamic_cast<SnInvokeExpr*>(member.Inner());
    if (!call) return {};
    if (auto* outer = dynamic_cast<SnIdentifierExpr*>(member.Outer())) {
        const auto* field = outer->Field();
        //The result key is the function field itself (Bind's result
        //channel matches on it), so a postcondition's result.length()
        //routes here and the read below binds through the channel. The
        //declared type lives on the field's EvalDataType — the field
        //node's own kind is the binding kind (local, param, function),
        //not the type.
        const bool isResult = result && field && field->Kind() == NK_Function;
        const auto* typeField = field ? field->EvalDataType() : nullptr;
        const bool isString = isResult || (typeField &&
            (typeField->Kind() == NK_String ||
             (typeField->Kind() == NK_ClassDecl && typeField->Name() == "String")));
        const bool isList = typeField && typeField->Kind() == NK_ClassDecl &&
            typeField->Name() == "List";
        if (!isString && !isList) return {};
    } else if (auto* literal = dynamic_cast<SnLiteralExpr*>(member.Outer())) {
        if (literal->Value().Type()->Kind() != NK_String) return {};
    } else if (member.Outer()->Kind() != NK_MemberExpr) {
        return {};
    }
    auto value = g.Read(state, *member.Outer(), Domain::Machine, result);
    const auto type = g.plan.terms.at(value).type;
    if (type == NK_String) {
        const auto& name = call->CalleeName();
        if (name == "length" && call->Params().begin() == call->Params().end()) {
            auto row = StringLengthRow(g, state, member, value);
            if (domain == Domain::Mathematical)
                return g.Add(member, NK_Int32, Domain::Mathematical, Conversion{row});
            return row;
        }
        auto* fn = call->Callee();
        if (!fn) return {};
        if (name == "substring") return SubstringFace(g, state, member, *call, *fn, value);
        if (name == "charAt") return CharAtFace(g, state, member, *call, *fn, value);
        return {};
    }
    if (type == NK_ClassDecl && call->CalleeName() == "length" &&
        call->Params().begin() == call->Params().end())
        return ListLengthFace(g, state, member, value, domain);
    return {};
}

} // namespace nlang::verification::generation
