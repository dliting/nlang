/*---
    Conservative reporting only. Never use a summary to admit a call.
---*/
struct CallEffects {
    struct Effect {
        string name;
        bool suspend = false;
        std::set<string> writes;
        std::set<const SnFunction*> calls;
        void Unknown() { suspend = true; writes = {"*"}; }
    };
    std::vector<const SnFunction*> order;
    std::map<const SnFunction*, Effect> graph;

    void Record(const SnFunction* fn, const string& name, const SyntaxNode& node)
    {
        if (!fn) return;
        auto& e = graph[fn];
        if (&node == fn) {
            order.push_back(fn);
            e.name = name;
            if (!fn->Body() || fn->ContainFlags(NF_Native)) e.Unknown();
        }
        if (auto* call = dynamic_cast<const SnInvokeExpr*>(&node)) {
            auto* to = call->Callee();
            e.suspend = true; // The call entry itself is a potential poll.
            if (!to || call->CalleeExpr() || !dynamic_cast<const SnNamespace*>(to->Parent()))
                e.Unknown();
            else e.calls.insert(to);
        }
        if (node.Kind() == NK_WhileStmt || node.Kind() == NK_ForStmt || node.Kind() == NK_ForeachStmt)
            e.suspend = true;
        if (node.Kind() == NK_ThrowStmt) e.Unknown();
        if (node.Kind() == NK_SubscriptAssignStmt) e.writes.insert("elements");
        SnExpression* lhs = nullptr;
        if (auto* a = dynamic_cast<const SnAssignStmt*>(&node)) lhs = a->Left();
        if (auto* a = dynamic_cast<const SnCompoundAssignStmt*>(&node)) lhs = a->Left();
        if (!lhs) return;
        auto* ref = dynamic_cast<SnFieldExpr*>(lhs);
        if (auto* member = dynamic_cast<SnMemberExpr*>(lhs)) {
            if (member->Outer()->Kind() != NK_ThisExpr) return e.Unknown();
            ref = member->Inner();
        }
        auto* field = ref ? ref->Field() : nullptr;
        if (!field || field->ContainFlags(NF_Ref) || field->ContainFlags(NF_Static)) e.Unknown();
        else if (field->Kind() == NK_ClassField) e.writes.insert("this." + field->Name());
        else if (field->Kind() != NK_FormalParam) e.Unknown();
    }

    string Json()
    {
        std::map<const SnFunction*, std::vector<const SnFunction*>> callers;
        for (auto& [fn, e] : graph) {
            for (auto* target : e.calls) {
                if (graph.count(target)) callers[target].push_back(fn);
                else e.Unknown();
            }
        }
        auto work = order;
        while (!work.empty()) {
            auto* fn = work.back();
            work.pop_back();
            const auto& source = graph.at(fn);
            for (auto* parent : callers[fn]) {
                if (parent == fn) continue;
                auto& e = graph.at(parent);
                if (e.writes.count("*")) continue;
                const auto size = e.writes.size();
                if (source.writes.count("*")) e.Unknown();
                else e.writes.insert(source.writes.begin(), source.writes.end());
                if (e.writes.size() != size || e.writes.count("*")) work.push_back(parent);
            }
        }
        string out = "[";
        for (auto* fn : order) {
            const auto& e = graph.at(fn);
            if (out.size() > 1) out += ",";
            out += "{\"name\":" + Quote(e.name) + ",\"signature\":" + Quote(fn->ToString()) +
                   ",\"at\":" + Origin(*fn) + ",\"maySuspend\":" + (e.suspend ? "true" : "false") +
                   ",\"writes\":[";
            for (auto& w : e.writes) {
                if (out.back() != '[') out += ",";
                out += Quote(w);
            }
            out += "]}";
        }
        return out + "]";
    }
};
