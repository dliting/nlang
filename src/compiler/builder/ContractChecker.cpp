/*---
    Bind specification expressions without machine arithmetic or implicit casts.
---*/
#include "StatementResolver.h"
#include <nlang/runtime/PrimitiveTypes.h>

namespace nlang {

class ContractChecker
{
    using Mode = SnAssertStmt::Mode;
    enum class Type { Invalid, Integer, Boolean };
    BuildEnvironment &m_env;
    SnFunction *m_function;
    SnClassDecl *m_owner = nullptr;
    SnAssertStmt &m_clause;

    Type Error(SyntaxNode &node, const char *message)
    {
        m_env.Log(CLL_Error, node.Location(), "%s", message);
        return Type::Invalid;
    }

    Type Scalar(SyntaxNode &node, NodeKind kind)
    {
        if (kind == NK_Bool)
            return Type::Boolean;
        //v0.16.34 sec1: an enum value is its int32 constant (spec 4.6.2),
        //so enum-typed contract operands bind as integers. A string or an
        //object reference binds the same way — an opaque ID the equality
        //comparison carries; other operators answer Unknown at generation.
        if (kind == NK_EnumDecl || kind == NK_String || kind == NK_ClassDecl ||
            PrimKindIsInteger(kind))
            return Type::Integer;
        return Error(node, "contract expressions require integer or bool values");
    }

    SnField *Lookup(const std::string &name)
    {
        if (m_clause.AssertionMode() == Mode::Verify || m_clause.AssertionMode() == Mode::Invariant ||
            m_clause.AssertionMode() == Mode::Decreases) {
            // Only block locals already registered at this statement are visible.
            for (auto *scope = m_clause.Parent(); scope && scope != m_function;
                 scope = scope->Parent()) {
                if (scope->Kind() == NK_Paragraph) {
                    if (auto *local = static_cast<SnParagraph *>(scope)->FindLocal(name))
                        return local;
                }
            }
        }
        if (m_function) {
            if (auto *param = m_function->Params().find(name)) return param;
            if (m_clause.AssertionMode() != Mode::Verify) return nullptr;
        }
        auto *owner = m_owner ? m_owner : dynamic_cast<SnClassDecl *>(m_function->Parent());
        auto *field = owner ? owner->FindField(name) : nullptr;
        return field && field->Kind() == NK_ClassField && !field->ContainFlags(NF_Static) ? field : nullptr;
    }

    Type Bind(SnIdentifierExpr &id)
    {
        const auto name = id.Name();
        const bool result = m_clause.AssertionMode() == Mode::Ensures && name == "result";
        SnField *field = result ? m_function : Lookup(name);
        if (!field) {
            m_env.Log(CLL_Error, id.Location(), "unknown contract name '%s'", name.c_str());
            return Type::Invalid;
        }
        auto *type = field->EvalDataType();
        if (result && (!type || type->Kind() == NK_Void))
            return Error(id, "result requires a non-void return type");
        if (!type || (result ? m_function->ReturnType()->IsArrayType() : field->IsArrayType()))
            return Error(id, "contract name must have a scalar type");
        id.m_pField = field;
        return Scalar(id, type->Kind());
    }

    Type Observation(SnInvokeExpr &call)
    {
        if (!m_function) return Error(call, "class invariants require field expressions");
        auto *owner = dynamic_cast<SnFunctionParentField *>(m_function->Parent());
        if (!owner || (owner->Kind() != NK_InterfaceDecl && owner->Kind() != NK_ClassDecl)
            || call.CalleeExpr()) return Error(call, "expected an interface observation");
        auto first = call.Params().begin();
        if (call.CalleeName() == "old") {
            if (m_clause.AssertionMode() != Mode::Ensures || first == call.Params().end())
                return Error(call, "old requires one observation in a postcondition");
            auto &arg = *first;
            if (++first != call.Params().end() || arg.Kind() != NK_InvokeExpr)
                return Error(call, "expected one observation");
            auto &inner = static_cast<SnInvokeExpr &>(arg);
            if (inner.CalleeExpr() || inner.CalleeName() == "old") return Error(call, "invalid old");
            return Observation(inner);
        }
        auto *method = dynamic_cast<SnFunction *>(owner->FindField(call.CalleeName()));
        if (!method || first != call.Params().end() || method->Params().begin() != method->Params().end()
            || method->ContainFlags(NF_Static) || !method->EvalDataType())
            return Error(call, "expected a parameterless observation");
        return Scalar(call, method->EvalDataType()->Kind());
    }

    Type Check(SnExpression &expr)
    {
        if (expr.Kind() == NK_SubscriptExpr && m_function &&
            (m_clause.AssertionMode() == Mode::Verify || m_clause.AssertionMode() == Mode::Invariant)) {
            auto& read = static_cast<SnSubscriptExpr&>(expr);
            auto* id = dynamic_cast<SnIdentifierExpr*>(read.Array());
            auto* param = id ? dynamic_cast<SnDataField*>(Lookup(id->Name())) : nullptr;
            auto* array = param ? dynamic_cast<SnArrayTypeExpr*>(param->Type()) : nullptr;
            auto* index = dynamic_cast<SnLiteralExpr*>(read.Index());
            if (!array || array->Rank() != 1 || !array->ElementType()->Field() ||
                array->ElementType()->Field()->Kind() != NK_Int32 || param->Kind() != NK_FormalParam ||
                param->ContainFlags(NF_Ref) || read.NewArrayElem() || read.Indices().size() != 1 ||
                !index || index->ContainFlags(NF_NullLiteral) || index->Value().Type()->Kind() != NK_Int32)
                return Error(expr, "expected an int array parameter and literal int index");
            id->m_pField = param;
            return Type::Integer;
        }
        if (expr.Kind() == NK_InvokeExpr)
            return Observation(static_cast<SnInvokeExpr &>(expr));
        if (expr.Kind() == NK_IdentifierExpr)
            return Bind(static_cast<SnIdentifierExpr &>(expr));
        //v0.16.34 sec1: a qualified enum member (Color.Red) binds as its
        //int constant. Body resolution has already bound the outer name
        //to the enum declaration; only an unresolved outer falls back to
        //the ancestor-children walk (imported enums excluded).
        if (expr.Kind() == NK_MemberExpr) {
            auto &read = static_cast<SnMemberExpr &>(expr);
            auto *outer = read.Outer() ?
                dynamic_cast<SnIdentifierExpr *>(read.Outer()) : nullptr;
            if (!outer)
                return Error(expr, "expected a qualified enum member");
            SnEnumDecl *decl = nullptr;
            if (auto *field = outer->Field()) {
                if (field->Kind() == NK_EnumDecl)
                    decl = static_cast<SnEnumDecl *>(field);
            } else if (m_function) {
                //Attached requires/ensures clauses resolve before tree
                //attachment, so the walk anchors at the function, not the
                //clause (whose Parent() is still null here).
                for (auto *scope = static_cast<SyntaxNode *>(m_function);
                     scope && !decl; scope = scope->Parent()) {
                    for (auto &node : scope->Children()) {
                        if (node.Kind() != NK_EnumDecl)
                            continue;
                        auto &candidate = static_cast<SnEnumDecl &>(node);
                        if (!candidate.IsImported() &&
                            candidate.Name() == outer->Name()) {
                            decl = &candidate;
                            break;
                        }
                    }
                }
            }
            auto *inner = decl ?
                dynamic_cast<SnIdentifierExpr *>(read.Inner()) : nullptr;
            auto *member = decl && inner ?
                static_cast<SnEnumMember *>(decl->FindField(inner->Name())) : nullptr;
            //v0.16.34 sec1: p.f on a class-typed local binds as the field's
            //value — the same whole-value clause face the generator reads.
            if (!member) {
                auto *local = outer ? Lookup(outer->Name()) : nullptr;
                //A class-typed local's EvalDataType row IS the class decl.
                auto *owner = local && local->EvalDataType() &&
                    local->EvalDataType()->Kind() == NK_ClassDecl ?
                    static_cast<SnClassDecl *>(local->EvalDataType()) : nullptr;
                auto *fieldId = owner ?
                    dynamic_cast<SnIdentifierExpr *>(read.Inner()) : nullptr;
                auto *field = fieldId ?
                    owner->FindField(fieldId->Name()) : nullptr;
                if (!field || field->Kind() != NK_ClassField ||
                    field->ContainFlags(NF_Static) || field->IsArrayType() ||
                    field->ContainFlags(NF_Ref) || !field->EvalDataType())
                    return Error(expr, "expression is not permitted in a contract");
                if (Scalar(expr, field->EvalDataType()->Kind()) != Type::Integer)
                    return Type::Invalid;
                outer->m_pField = local;
                fieldId->m_pField = field;
                return Type::Integer;
            }
            read.m_pField = member;
            return Type::Integer;
        }
        if (expr.Kind() == NK_LiteralExpr && !expr.ContainFlags(NF_NullLiteral))
            return Scalar(expr, static_cast<SnLiteralExpr &>(expr).Value().Type()->Kind());
        if (expr.Kind() != NK_BinaryExpr)
            return Error(expr, "expression is not permitted in a contract");

        using Op = SnBinaryExpr;
        auto &op = static_cast<Op &>(expr);
        const Type left = Check(*op.Left());
        const Type right = op.Right() ? Check(*op.Right()) : left;
        if (left == Type::Invalid || right == Type::Invalid)
            return Type::Invalid;
        if (left != right)
            return Error(expr, "contract operands must have matching types");
        switch (op.Op()) {
        case Op::OP_Equal: case Op::OP_NotEqual:
            return Type::Boolean;
        case Op::OP_LogicalNot: case Op::OP_LogicalAnd: case Op::OP_LogicalOr:
            return left == Type::Boolean ? Type::Boolean :
                Error(expr, "contract logical operators require bool");
        case Op::OP_Neg: case Op::OP_Add: case Op::OP_Sub:
            return left == Type::Integer ? Type::Integer :
                Error(expr, "contract arithmetic requires integers");
        case Op::OP_Less: case Op::OP_LessEqual:
        case Op::OP_Greater: case Op::OP_GreaterEqual:
            return left == Type::Integer ? Type::Boolean :
                Error(expr, "contract ordering requires integers");
        default:
            return Error(expr, "operator is not permitted in a contract");
        }
    }

public:
    ContractChecker(BuildEnvironment &env, SnFunction &function, SnAssertStmt &clause)
        : m_env(env), m_function(&function), m_clause(clause) {}

    ContractChecker(BuildEnvironment &env, SnClassDecl &owner, SnAssertStmt &clause)
        : m_env(env), m_function(nullptr), m_owner(&owner), m_clause(clause) {}

    void Run()
    {
        if (m_clause.AssertionMode() == Mode::Ensures && m_function->Params().find("result")) {
            Error(m_clause, "parameter 'result' conflicts with the postcondition return value");
            return;
        }
        auto type = Check(*m_clause.Cond());
        if (m_clause.AssertionMode() == Mode::Decreases) {
            if (type == Type::Boolean) Error(*m_clause.Cond(), "loop measure must be an integer");
        } else if (type == Type::Integer)
            Error(*m_clause.Cond(), "contract condition must be bool");
    }
};

void StatementResolveAccessor::CheckInvariant(SnClassDecl &owner, SnAssertStmt &clause)
{
    ContractChecker(m_Env, owner, clause).Run();
    clause.AddFlags(NF_Resolved);
}

void StatementResolveAccessor::CheckContract(SnAssertStmt &clause)
{
    if (!m_pCurrType || m_pCurrType->Kind() != NK_Function ||
        m_pCurrType->ContainFlags(NF_ScriptEntry) || m_pCurrLambda) {
        m_Env.Log(CLL_Error, clause.Location(), "contract requires a named function");
        return;
    }
    ContractChecker(m_Env, static_cast<SnFunction &>(*m_pCurrType), clause).Run();
    clause.AddFlags(NF_Resolved);
}

} // namespace nlang
