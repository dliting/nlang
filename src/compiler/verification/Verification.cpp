/*---
    Generate proof goals from the resolved tree, before bytecode emission.
---*/
#include "ContractPair.h"
#include "CallSession.h"
#include "ExitGoals.h"
#include "CallbackGoals.h"
#include "RuntimeBoundaries.h"
#include <nlang/compiler/SnMisc.h>
#include <nlang/compiler/ScriptLocation.h>
#include <nlang/compiler/TranslationUnit.h>
#include <nlang/runtime/PrimitiveTypes.h>
#include <type_traits>
#include <unordered_map>

namespace nlang::verification {
namespace {

using namespace generation;

struct Generator {
    const SnFunction& function;
    Limits limits;
    CallSession* calls = nullptr;
    const SnFunction* inherited = nullptr;
    const SnClassDecl* receiver = nullptr;
    ProofPlan plan;
    std::unordered_set<const SnField*> fieldWrites;
    Store entry;
    Arrays arrays;
    TermId nextContents = 0;
    LoopEdges* loop = nullptr;
    Handler* handler = nullptr;
    std::unordered_set<const SyntaxNode*> expanding;
    std::unordered_map<const SnField*, std::size_t> declarations, versions;
    std::size_t paths = 1;
    std::size_t snapshots = 0;
    std::size_t nextDeclaration = 0;

    TermId Add(const SyntaxNode& node, NodeKind type, Domain domain, Expression value)
    {
        if (plan.terms.size() >= limits.terms)
            Reject(node, "verification term limit reached");
        plan.terms.push_back({Source(node), type, domain, std::move(value)});
        return plan.terms.size() - 1;
    }

    void ReserveSnapshot(const State& state, const SyntaxNode& node)
    {
        //Bound the aggregate size of snapshots, not just expression count.
        snapshots += 1 + state.path.size() + state.definitions.size();
        if (snapshots > limits.terms)
            Reject(node, "verification snapshot limit reached");
    }

    TermId Arithmetic(State& state, const SyntaxNode& node, NodeKind type,
                      Domain domain, Operation operation)
    {
        const auto id = Add(node, type, domain, operation);
        const auto op = operation.op;
        if (domain == Domain::Machine && (op == Op::OP_Add || op == Op::OP_Sub ||
            op == Op::OP_Mul || op == Op::OP_Neg || op == Op::OP_Div)) {
            ReserveSnapshot(state, node);
            plan.ranges.push_back({Source(node), state.path, state.definitions, id, state.tainted});
        }
        return id;
    }

    void GoalAt(State& state, GoalKind kind, const SyntaxNode& node,
                TermId predicate, std::optional<Site> exit = {})
    {
        ReserveSnapshot(state, node);
        plan.goals.push_back({kind, Source(node), exit, state.path,
            state.definitions, predicate, {}, state.tainted});
    }

    TermId Declare(State& state, const SnField& field, const SyntaxNode& node)
    {
        if (field.ContainFlags(NF_Ref) || field.IsArrayType())
            Reject(node, "reference and array storage is unsupported");
        auto [found, inserted] = declarations.emplace(&field, nextDeclaration);
        if (inserted) ++nextDeclaration;
        const auto id = found->second;
        const auto type = Scalar(node, field.EvalDataType());
        auto symbol = Add(node, type, Domain::Machine, Symbol{id, 0, field.Name(), Source(field)});
        state.current[&field] = symbol;
        return symbol;
    }

    TermId Bind(State& state, SnIdentifierExpr& expr, Domain domain,
                std::optional<TermId> result)
    {
        TermId id;
        if (result && (expr.Field() == &function || (inherited && expr.Field() == inherited))) {
            id = *result;
        } else {
            const auto& store = state.current;
            auto it = store.find(expr.Field());
            if (it == store.end()) Reject(expr, "unbound or nonlocal value", "unbound_scalar");
            id = it->second;
        }
        const NodeKind type = plan.terms.at(id).type;
        if (domain == Domain::Mathematical && type != NK_Bool)
            return Add(expr, type, domain, Conversion{id});
        return id;
    }

    TermId Binary(State& state, SnBinaryExpr& expr, Domain domain,
                  std::optional<TermId> result)
    {
        const auto op = expr.Op();
        if (auto test = NullComparison(*this, state, expr)) return *test;
        const auto left = Read(state, *expr.Left(), domain, result);
        std::optional<TermId> right;
        const bool guarded = op == Op::OP_LogicalAnd || op == Op::OP_LogicalOr;
        const auto guardIndex = state.path.size();
        if (guarded)
            state.path.push_back({left, op == Op::OP_LogicalAnd, Source(*expr.Left())});
        if (expr.Right()) right = Read(state, *expr.Right(), domain, result);
        if (guarded) {
            //Right-hand safety conditions apply only when the operand ran.
            state.path.erase(state.path.begin() + guardIndex);
            if (state.path.size() > guardIndex) {
                const auto skipped = op == Op::OP_LogicalOr ? left :
                    Add(expr, NK_Bool, Domain::Machine, Operation{Op::OP_LogicalNot, left, {}});
                for (auto i = guardIndex; i < state.path.size(); ++i) {
                    auto& decision = state.path[i];
                    decision.condition = Add(expr, NK_Bool, Domain::Machine,
                        Operation{Op::OP_LogicalOr, skipped, decision.condition});
                }
            }
        }
        if (op == Op::OP_Div || op == Op::OP_Mod)
            Divisor(state, expr, *right);
        if (op == Op::OP_Shl || op == Op::OP_Shr)
            Reject(expr, "shift semantics are unsupported");
        NodeKind type = NK_Bool;
        if (domain == Domain::Machine)
            type = Scalar(expr, expr.EvalDataType());
        else if (op == Op::OP_Add || op == Op::OP_Sub || op == Op::OP_Neg)
            type = plan.terms[left].type;
        return Arithmetic(state, expr, type, domain, Operation{op, left, right});
    }

    void Divisor(State& state, const SyntaxNode& node, TermId divisor)
    {
        const auto type = plan.terms[divisor].type;
        auto zero = Add(node, type, Domain::Machine, Literal{"0"});
        auto predicate = Add(node, NK_Bool, Domain::Machine,
            Operation{Op::OP_NotEqual, divisor, zero});
        GoalAt(state, GoalKind::NonzeroDivisor, node, predicate);
        state.path.push_back({predicate, true, Source(node)});
    }

    std::optional<TermId> Invoke(State& state, SnInvokeExpr& call)
    {
        if (state.guard) Reject(call, "mutex receiver cannot call unverified functions");
        if (loop) Reject(call, "loop calls require a termination summary");
        if (!arrays.empty()) Reject(call, "calls may invalidate stable array contents");
        auto* fn = call.Callee();
        if (limits.nvm && HasReceiverFields(state))
            Reject(call, "NVM call entry may invalidate receiver fields");
        auto callback = state.callbacks.find(call.Field());
        if (!fn && callback != state.callbacks.end() && callback->second)
            return InlineClosure(*this, state, call, *callback->second);
        if (!calls || !fn || call.CalleeExpr() || !dynamic_cast<const SnNamespace*>(fn->Parent()) ||
            fn->ContainFlags(NF_Native) || !fn->Body())
            Reject(call, "expected a direct call to a local function with a body");
        bool expand = fn->IsGenericDeclaration();
        for (auto& formal : fn->Params()) expand |= FunctionValue(formal);
        if (expand) return InlineBody(*this, state, call, *fn);
        auto args = Arguments(*this, state, call, *fn);
        Dependency(*this, state, call, *fn, args);
        std::optional<TermId> result;
        if (fn->EvalDataType() && fn->EvalDataType()->Kind() != NK_Void) {
            const auto type = Scalar(call, fn->EvalDataType());
            result = Add(call, type, Domain::Machine,
                Symbol{nextDeclaration++, 0, fn->Name(), Source(*fn)});
            args.emplace(fn, *result);
        }
        //Bind the callee clauses in the caller's current path, with no access
        //to caller locals. The solver checks prerequisites before later goals.
        state.current.swap(args);
        for (const auto& clause : fn->Contracts()) {
            if (clause->AssertionMode() != SnAssertStmt::Mode::Requires) continue;
            auto pred = Read(state, *clause->Cond(), Domain::Mathematical);
            GoalAt(state, GoalKind::CallPrecondition, call, pred);
            plan.goals.back().clause = Source(*clause);
        }
        for (const auto& clause : fn->Contracts()) {
            if (clause->AssertionMode() != SnAssertStmt::Mode::Ensures) continue;
            auto pred = Read(state, *clause->Cond(), Domain::Mathematical);
            state.path.push_back({pred, true, Source(*clause)});
        }
        state.current.swap(args);
        return result;
    }

    TermId Read(State& state, SnExpression& expr, Domain domain = Domain::Machine,
                std::optional<TermId> result = {})
    {
        //The expression entry is the one place an unsupported operand turns
        //into a poisoned path: report once per clean path, keep going with a
        //fresh unconstrained symbol, and let later obligations become Unknown.
        try {
            switch (expr.Kind()) {
            case NK_MemberExpr:
                if (domain == Domain::Machine && QualifiedCall(static_cast<SnMemberExpr&>(expr)))
                    return Read(state, *static_cast<SnMemberExpr&>(expr).Inner(), domain, result);
                if (inherited && IsReceiver(*static_cast<SnMemberExpr&>(expr).Outer(), &state)) {
                    auto* field = ReceiverField(static_cast<SnMemberExpr&>(expr), &state);
                    auto it = state.current.find(field);
                    if (it == state.current.end()) Reject(expr, "unavailable receiver field");
                    return it->second;
                }
                return Length(*this, state, static_cast<SnMemberExpr&>(expr), domain);
            case NK_SubscriptExpr:
                return Element(*this, state, static_cast<SnSubscriptExpr&>(expr), domain);
            case NK_InvokeExpr: {
                if (domain != Domain::Machine) return Observe(*this, state, static_cast<SnInvokeExpr&>(expr));
                auto value = Invoke(state, static_cast<SnInvokeExpr&>(expr));
                if (!value) Reject(expr, "void call used as value");
                return *value;
            }
            case NK_IdentifierExpr:
                return Bind(state, static_cast<SnIdentifierExpr&>(expr), domain, result);
            case NK_LiteralExpr:
                return Constant(*this, static_cast<SnLiteralExpr&>(expr), domain);
            case NK_BinaryExpr:
                return Binary(state, static_cast<SnBinaryExpr&>(expr), domain, result);
            case NK_CastExpr: case NK_AsExpr: {
                auto* inner = expr.Kind() == NK_CastExpr ?
                    static_cast<SnCastExpr&>(expr).Source() : static_cast<SnAsExpr&>(expr).Operand();
                const auto operand = Read(state, *inner);
                return Add(expr, Scalar(expr, expr.EvalDataType()), domain, Conversion{operand});
            }
            default:
                Reject(expr, "unsupported expression in verification");
            }
        } catch (const Diagnostic& error) {
            if (!state.tainted) {
                Diagnostic reported = error;
                reported.property = "expression";
                plan.diagnostics.push_back(std::move(reported));
            }
            state.tainted = true;
            auto kind = expr.EvalDataType() ? expr.EvalDataType()->Kind() : NK_Int32;
            if (kind != NK_Bool && !PrimKindIsInteger(kind)) kind = NK_Int32;
            return Add(expr, kind, Domain::Machine,
                Symbol{nextDeclaration++, 0, "<unsupported>", Source(expr)});
        }
        return Add(expr, NK_Int32, Domain::Machine, Literal{"0"}); //unreachable
    }

    template<class Assignment>
    void Assign(State& state, Assignment& stmt)
    {
        auto* field = AssignedField(*stmt.Left(), inherited && !loop ? &state : nullptr);
        auto alias = state.arrayAliases.find(field);
        if (alias != state.arrayAliases.end()) {
            auto* key = ArrayKey(state, stmt.Right());
            if (loop || alias->second || !arrays.count(key) || !std::is_same_v<Assignment, SnAssignStmt>)
                Reject(stmt, "expected a single array alias binding");
            alias->second = key;
            return;
        }
        if (MutexWrite(state, field, *stmt.Right(), std::is_same_v<Assignment, SnAssignStmt>)) return;
        if (state.guard && field && field->Kind() == NK_ClassField) fieldWrites.insert(field);
        if (!loop && BindAlias(state, field, *stmt.Right())) return;
        if (!loop && state.callbacks.count(field)) {
            state.callbacks[field] = Closure(state, *stmt.Right());
            return;
        }
        auto it = state.current.find(field);
        if (it == state.current.end()) Reject(stmt, "nonlocal assignment");
        const auto type = plan.terms[it->second].type;
        std::optional<TermId> input;
        if constexpr (std::is_same_v<Assignment, SnAssignStmt>) {
            if (type == NK_Bool && dynamic_cast<const SnLocalVar*>(field))
                input = IoInput(*this, state, *stmt.Right());
        }
        auto value = input ? *input : Read(state, *stmt.Right());
        if (plan.terms[value].type != type)
            Reject(stmt, "unsupported implicit assignment conversion");
        if constexpr (std::is_same_v<Assignment, SnCompoundAssignStmt>) {
            const auto op = stmt.Op();
            if (type != NK_Int32 || (op != Op::OP_Add && op != Op::OP_Sub &&
                op != Op::OP_Mul && op != Op::OP_Div && op != Op::OP_Mod))
                Reject(stmt, "unsupported compound assignment");
            if (op == Op::OP_Div || op == Op::OP_Mod) Divisor(state, stmt, value);
            value = Arithmetic(state, stmt, type, Domain::Machine, Operation{op, it->second, value});
        }
        auto symbol = std::get<Symbol>(plan.terms[it->second].expression);
        symbol.version = ++versions[field];
        it->second = Add(stmt, type, Domain::Machine, std::move(symbol));
        state.definitions.push_back({it->second, value});
    }

    void Return(State& state, const SyntaxNode& site, std::optional<TermId> result)
    {
        //The path ends here. Postconditions refer to the entry parameters.
        MutexExit(state, site);
        Invariants(*this, state, false);
        RestoreParameters(state, entry);
        for (const auto& clause : (inherited ? *inherited : function).Contracts()) {
            if (clause->AssertionMode() != SnAssertStmt::Mode::Ensures) continue;
            auto predicate = Read(state, *clause->Cond(), Domain::Mathematical, result);
            GoalAt(state, GoalKind::Postcondition, *clause, predicate, Source(site));
        }
    }

    void Step(State state, SnStatement& stmt, States& out)
    {
        switch (stmt.Kind()) {
        case NK_TryStmt:
            ProtectedBlock(*this, std::move(state), static_cast<SnTryStmt&>(stmt), out);
            return;
        case NK_ThrowStmt:
            if (limits.nvm && HasReceiverFields(state) && !state.held)
                Reject(stmt, "NVM exception construction may invalidate receiver fields");
            Transfer(*this, {std::move(state), &stmt, {}, ExceptionClass(static_cast<SnThrowStmt&>(stmt))});
            return;
        case NK_BreakStmt: case NK_ContinueStmt:
            Transfer(*this, {std::move(state), &stmt, {}, nullptr});
            return;
        case NK_Paragraph:
            Block(std::move(state), static_cast<SnParagraph&>(stmt), out);
            return;
        case NK_IfStmt:
            Branch(*this, std::move(state), static_cast<SnIfStmt&>(stmt), out);
            return;
        case NK_ReturnStmt: {
            std::optional<TermId> result;
            if (auto* value = static_cast<SnReturnStmt&>(stmt).Result()) result = Read(state, *value);
            Transfer(*this, {std::move(state), &stmt, result, nullptr});
            return;
        }
        case NK_LocalDeclStmt:
            for (const auto& decl : static_cast<SnLocalDeclStmt&>(stmt).Decls()) {
                if (!decl.pNode) Reject(stmt, "unbound local");
                if (limits.nvm && !loop && decl.pNode->IsArrayType() && !arrays.empty()) {
                    state.arrayAliases.emplace(decl.pNode.get(), nullptr);
                    continue;
                }
                if (!loop && FunctionValue(*decl.pNode)) {
                    state.callbacks[decl.pNode.get()] = nullptr;
                    continue;
                }
                if (inherited && !loop && decl.pNode->EvalDataType() == function.Parent()) {
                    state.receiverAliases[decl.pNode.get()] = false;
                    continue;
                }
                auto id = Declare(state, *decl.pNode, stmt);
                //Initializers have been lowered to following assignments.
                auto zero = Add(stmt, plan.terms[id].type, Domain::Machine, Literal{"0"});
                state.definitions.push_back({id, zero});
            }
            break;
        case NK_InvokeStmt:
            CallStatement(*this, state, static_cast<SnInvokeStmt&>(stmt));
            break;
        case NK_CompoundAssignStmt:
            Assign(state, static_cast<SnCompoundAssignStmt&>(stmt));
            break;
        case NK_SubscriptAssignStmt:
            StoreElement(*this, state, static_cast<SnSubscriptAssignStmt&>(stmt));
            break;
        case NK_AssignStmt:
            Assign(state, static_cast<SnAssignStmt&>(stmt));
            break;
        case NK_AssertStmt: {
            auto& check = static_cast<SnAssertStmt&>(stmt);
            const bool spec = check.IsVerification();
            auto predicate = Read(state, *check.Cond(), spec ? Domain::Mathematical : Domain::Machine);
            GoalAt(state, spec ? GoalKind::Assertion : GoalKind::RuntimeAssert, stmt, predicate);
            if (!spec) state.path.push_back({predicate, true, Source(stmt)});
            break;
        }
        default: Reject(stmt, "unsupported statement in verification", "unsupported_statement");
        }
        out.push_back(std::move(state));
    }

    void Block(State state, SnParagraph& block, States& out)
    {
        States active;
        active.push_back(std::move(state));
        std::vector<const SnField*> locals;
        LoopSpec spec;
        for (auto& stmt : block.Statements()) {
            if (active.empty()) break;
            if (spec.Collect(stmt)) continue;
            if (!spec.invariants.empty() && stmt.Kind() != NK_WhileStmt)
                Reject(stmt, "loop annotation requires a while statement");
            if (stmt.Kind() == NK_LocalDeclStmt)
                for (auto& decl : static_cast<SnLocalDeclStmt&>(stmt).Decls())
                    locals.push_back(decl.pNode.get());
            States next;
            for (auto& current : active) {
                //The statement entry is the choke point: a rejected construct
                //discards the partial states of this statement and continues
                //with the pre-statement state poisoned. A diagnostic already
                //reported from its expression is not repeated.
                State backup = current;
                const auto mark = next.size();
                const auto reported = plan.diagnostics.size();
                try {
                    if (stmt.Kind() == NK_WhileStmt)
                        CheckLoop(*this, std::move(current), static_cast<SnWhileStmt&>(stmt), spec, next);
                    else Step(std::move(current), stmt, next);
                } catch (const Diagnostic& error) {
                    next.resize(mark);
                    if (!backup.tainted && plan.diagnostics.size() == reported) {
                        Diagnostic item = error;
                        item.property = "statement";
                        plan.diagnostics.push_back(std::move(item));
                    }
                    backup.tainted = true;
                    next.push_back(std::move(backup));
                }
            }
            spec = {};
            active = std::move(next);
        }
        for (auto& current : active) {
            for (auto* local : locals) { current.arrayAliases.erase(local); current.current.erase(local); current.receiverAliases.erase(local); current.callbacks.erase(local); }
            out.push_back(std::move(current));
        }
    }

    ProofPlan Run()
    {
        try {
            if (!function.Body() || function.ContainFlags(NF_Ref))
                Reject(function, "expected a function body with value semantics");
            State state;
            for (auto& param : function.Params()) {
                if (param.IsArrayType()) DeclareArray(*this, state, param);
                else plan.inputs.push_back(Declare(state, param, param));
            }
            if (inherited) {
                if (inherited != &function) BindInterface(*this, state, *inherited);
                ReceiverInputs(*this, state);
            }
            entry = state.current;
            Invariants(*this, state, true);
            for (const auto& clause : (inherited ? *inherited : function).Contracts())
                if (clause->AssertionMode() == SnAssertStmt::Mode::Requires)
                    plan.preconditions.push_back({Source(*clause), Read(state, *clause->Cond(), Domain::Mathematical)});
            plan.entryUnknown = state.tainted;
            States exits;
            Block(std::move(state), *function.Body(), exits);
            for (auto& exit : exits) {
                if (function.EvalDataType() && function.EvalDataType()->Kind() != NK_Void)
                    Reject(function, "non-void fallthrough");
                Return(exit, *function.Body(), {});
            }
            return std::move(plan);
        } catch (const Diagnostic& error) {
            if (plan.diagnostics.empty()) {
                Diagnostic item = error;
                item.property = "function";
                plan.diagnostics.push_back(std::move(item));
            }
            plan.entryUnknown = true;
            return std::move(plan);
        }
    }
};

#include "MutexWriters.inc"
} // namespace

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
        for (const auto& param : fn.Params())
            gen.plan.inputs.push_back(gen.Declare(state, param, param));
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
