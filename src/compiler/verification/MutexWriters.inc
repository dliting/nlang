// Internal generation checks the lock protocol on every path, without solving
// sibling value obligations or recursively requesting another writer audit.
ProofPlan BuildPlan(Generator gen)
{
    ProofPlan plan;
    bool generated = false;
    try {
        plan = gen.Run();
        generated = true;
        bool retains = false;
        for (const auto& event : plan.boundaries) retains |= !event.heldMutex.empty();
        if (!retains) return plan;

        auto* owner = dynamic_cast<const SnClassDecl*>(gen.function.Parent());
        if (!owner) Reject(gen.function, "missing mutex owner");
        std::vector<ProtectedField> fields;
        std::unordered_map<const SnField*, size_t> ids;
        for (const auto& member : owner->Members()) {
            if (member.Kind() != NK_ClassField || member.EvalDataType()->Name() == "Mutex") continue;
            ids.emplace(&member, fields.size());
            fields.push_back({"this." + member.Name(), {}, {}});
        }
        bool constructed = false;
        auto record = [&](const Generator& writer) {
            const auto& fn = writer.function;
            const bool ctor = fn.Name() == owner->Name();
            constructed |= ctor;
            for (auto* field : writer.fieldWrites) {
                auto it = ids.find(field);
                if (it == ids.end()) Reject(fn, "unknown mutex field");
                auto& entry = fields[it->second];
                (ctor ? entry.constructors : entry.writers).push_back(fn.ToString());
            }
        };
        for (const auto& member : owner->Members()) {
            if (member.Kind() != NK_Function) continue;
            auto& fn = static_cast<const SnFunction&>(member);
            if (&fn == &gen.function) record(gen);
            else {
                Generator sibling{fn, gen.limits, nullptr, &fn};
                sibling.Run();
                record(sibling);
            }
        }
        if (!constructed) Reject(*owner, "explicit mutex constructor required");
        for (auto& event : plan.boundaries)
            if (!event.heldMutex.empty()) event.protectedFields = fields;
        return plan;
    } catch (const Diagnostic& error) {
        if (!generated) plan = std::move(gen.plan);
        if (plan.diagnostics.empty()) plan.diagnostics.push_back(error);
        for (auto& goal : plan.goals) goal.tainted = true;
        for (auto& range : plan.ranges) range.tainted = true;
        plan.entryUnknown = true;
        return plan;
    }
}
