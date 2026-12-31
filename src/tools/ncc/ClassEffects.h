#pragma once
#include <set>
#include <stdexcept>
#include <string>
#include <nlang/compiler/SnMisc.h>

namespace nlang {
//Method-ness by the tree, not by the target key's spelling (C-1): a
//function is a class-effect target when a class declaration encloses
//it — the same chain TargetKey() walks when it dots the key. One
//predicate for both call sites (baseline adoption and the auto-target
//sweep); the name-shape guess (key contains '.') happened to agree
//only because the lexer's Name rule cannot put a dot in an identifier
//(grammar/nlang.l), which is exactly the kind of coincidence this
//helper retires.
inline bool IsClassMember(const SnFunction& fn)
{
    for (auto* node = fn.Parent(); node; node = node->Parent())
        if (dynamic_cast<const SnClassDecl*>(node)) return true;
    return false;
}

struct ClassEffects {
    std::set<std::string> writes;
    std::multiset<std::string> promises;

    void Collect(SyntaxNode& node)
    {
        SnExpression* lhs = nullptr;
        if (node.Kind() == NK_AssignStmt) lhs = static_cast<SnAssignStmt&>(node).Left();
        if (node.Kind() == NK_CompoundAssignStmt) lhs = static_cast<SnCompoundAssignStmt&>(node).Left();
        if (lhs) {
            auto* ref = dynamic_cast<SnFieldExpr*>(lhs);
            if (lhs->Kind() == NK_MemberExpr) ref = static_cast<SnMemberExpr*>(lhs)->Inner();
            auto* field = ref ? ref->Field() : nullptr;
            if (!field) throw std::runtime_error("unresolved write in protected method");
            if (field->Kind() == NK_ClassField) writes.insert(field->Name());
        }
        for (auto& child : node.Children()) Collect(static_cast<SyntaxNode&>(child));
    }

    explicit ClassEffects(const SnFunction& method)
    {
        auto* owner = dynamic_cast<const SnClassDecl*>(method.Parent());
        if (!owner || owner->Invariants().empty() || !method.Body() || method.ContainFlags(NF_Static))
            throw std::runtime_error("protected method needs an invariant and a body");
        for (auto* cls = owner; cls; cls = cls->SuperClass()) {
            for (auto& inv : cls->Invariants()) promises.insert(cls->Name() + ":" + inv->ToString());
            for (auto* iface : cls->ImplementsList()) {
                auto* spec = dynamic_cast<const SnFunction*>(iface->FindField(method.Name()));
                if (spec) for (auto& clause : spec->Contracts())
                    promises.insert(iface->Name() + ":" + clause->ToString());
            }
        }
        for (auto& clause : method.Contracts()) promises.insert(clause->ToString());
        Collect(*method.Body());
    }
};
} // namespace nlang
