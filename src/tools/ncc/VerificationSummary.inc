string Origin(const SyntaxNode& node)
{
    auto* loc = dynamic_cast<const ScriptLocation*>(node.Location());
    if (!loc) return "null";
    const auto& file = loc->m_pTransUnit ? loc->m_pTransUnit->FilePath() : loc->m_sFileName;
    return "{\"file\":" + Quote(file) + ",\"line\":" + std::to_string(loc->m_nStartLine) + "}";
}

struct VerificationSummary {
    string declarations, calls, implementations;

    void Visit(const SyntaxNode& node, string owner = {})
    {
        if (auto* field = dynamic_cast<const SnField*>(&node); field && field->IsImported()) return;
        if (auto* cls = dynamic_cast<const SnClassDecl*>(&node)) {
            owner = cls->Name() + ".";
            for (auto* iface : cls->ImplementsList()) {
                if (!implementations.empty()) implementations += ",";
                implementations += "{\"class\":" + Quote(cls->Name()) + ",\"interface\":" +
                    Quote(iface->Name()) + ",\"at\":" + Origin(node) + "}";
            }
        }
        if (auto* fn = dynamic_cast<const SnFunction*>(&node)) {
            owner += fn->Name();
            if (!declarations.empty()) declarations += ",";
            declarations += "{\"name\":" + Quote(owner) + ",\"signature\":" + Quote(fn->ToString()) +
                ",\"at\":" + Origin(node) + ",\"contracts\":[";
            bool first = true;
            for (const auto& clause : fn->Contracts()) {
                if (!first) declarations += ",";
                declarations += Quote(clause->ToString());
                first = false;
            }
            declarations += "]}";
        }
        if (auto* call = dynamic_cast<const SnInvokeExpr*>(&node)) {
            auto* target = call->Callee();
            if (!calls.empty()) calls += ",";
            calls += "{\"caller\":" + Quote(owner) + ",\"callee\":" +
                (target ? Quote(target->Name()) : "null") + ",\"at\":" + Origin(node) +
                ",\"definition\":" + (target ? Origin(*target) : "null") + "}";
        }
        for (auto it = node.Children().cbegin(); it != node.Children().cend(); ++it)
            Visit(static_cast<const SyntaxNode&>(*it), owner);
    }

    string Json() const
    {
        return "{\"declarations\":[" + declarations + "],\"calls\":[" + calls +
            "],\"implementations\":[" + implementations + "]}";
    }
};
