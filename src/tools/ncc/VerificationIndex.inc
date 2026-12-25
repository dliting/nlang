// Analysis only. Ordinals are local to this traversal and never identify a proof.
struct VerificationIndex {
    struct Entry {
        string name;
        bool opaque;
        std::vector<const SnFunction*> edges;
    };
    std::vector<const SnFunction*> order;
    std::map<const SnFunction*, size_t> ids;
    std::vector<Entry> entries;

    void Visit(const SyntaxNode& node, string owner = {}, const SnFunction* current = nullptr)
    {
        if (auto* field = dynamic_cast<const SnField*>(&node); field && field->IsImported()) return;
        if (auto* cls = dynamic_cast<const SnClassDecl*>(&node)) owner += cls->Name() + ".";
        if (auto* fn = dynamic_cast<const SnFunction*>(&node)) {
            current = fn;
            ids.emplace(fn, order.size());
            order.push_back(fn);
            entries.push_back({owner + fn->Name(), !fn->Body() || fn->IsGenericDeclaration() ||
                fn->ContainFlags(NF_Native) || !dynamic_cast<const SnNamespace*>(fn->Parent()), {}});
        }
        if (current) {
            auto& entry = entries.at(ids.at(current));
            if (node.Kind() == NK_LambdaExpr || node.Kind() == NK_SubscriptExpr ||
                node.Kind() == NK_SubscriptAssignStmt) entry.opaque = true;
            if (auto* ref = dynamic_cast<const SnFieldExpr*>(&node)) {
                auto* field = ref->Field();
                if (field && (field->Kind() == NK_ClassField || field->ContainFlags(NF_Ref) ||
                              field->ContainFlags(NF_Static))) entry.opaque = true;
            }
            if (auto* call = dynamic_cast<const SnInvokeExpr*>(&node)) {
                auto* target = call->Callee();
                if (!target || call->CalleeExpr() || !dynamic_cast<const SnNamespace*>(target->Parent()))
                    entry.opaque = true;
                else entry.edges.push_back(target);
            }
        }
        for (auto it = node.Children().cbegin(); it != node.Children().cend(); ++it)
            Visit(static_cast<const SyntaxNode&>(*it), owner, current);
    }

    static string Span(const SnFunction& fn)
    {
        if (!fn.Body() || !dynamic_cast<const SnNamespace*>(fn.Parent()) || fn.IsGenericDeclaration())
            return "null";
        auto* loc = dynamic_cast<const ScriptLocation*>(fn.Body()->Location());
        if (!loc) return "null";
        return "[" + std::to_string(loc->m_nStartLine) + "," + std::to_string(loc->m_nStartCol) +
            "," + std::to_string(loc->m_nEndLine) + "," + std::to_string(loc->m_nEndCol) + "]";
    }

    string Json(const Functions& functions) const
    {
        string out = "{\"version\":1,\"functions\":[";
        for (size_t i = 0; i < order.size(); ++i) {
            auto* fn = order[i];
            const auto& entry = entries[i];
            auto match = functions.find(entry.name);
            const bool target = match != functions.end() && match->second == fn &&
                entry.name.find('.') == string::npos && !Properties(*fn).empty();
            if (i) out += ",";
            out += "{\"name\":" + Quote(entry.name) + ",\"signature\":" + Quote(fn->ToString()) +
                ",\"at\":" + Origin(*fn) + ",\"body\":" + Span(*fn) + ",\"contracts\":[";
            string separator;
            for (const auto& clause : fn->Contracts()) {
                out += separator + Quote(clause->ToString());
                separator = ",";
            }
            out += target ? "],\"target\":true" : "],\"target\":false";
            out += ",\"calls\":[";
            separator.clear();
            bool opaque = entry.opaque;
            for (auto* target : entry.edges) {
                auto it = ids.find(target);
                if (it == ids.end()) opaque = true;
                else {
                    out += separator + std::to_string(it->second);
                    separator = ",";
                }
            }
            out += opaque ? "],\"opaque\":true}" : "],\"opaque\":false}";
        }
        return out + "]}";
    }
};
