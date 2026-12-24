// Included in the verification command namespace to share diagnostic formatting.
void ClassChecks(Output& out, const ModuleBuilder& builder, const SolverOptions& solver, Limits limits)
{
    for (const auto& field : builder.TreeRootView().Members()) {
        if (field.Kind() != NK_ClassDecl || field.IsImported()) continue;
        const auto& cls = static_cast<const SnClassDecl&>(field);
        const auto* base = &cls;
        while (base && base->Invariants().empty()) base = base->SuperClass();
        if (!base) continue;
        //Recheck base bodies with the stronger invariant of this receiver.
        for (auto* parent = cls.SuperClass(); parent && parent->SuperClass(); parent = parent->SuperClass()) {
            for (const auto& member : parent->Members()) {
                if (member.Kind() != NK_Function || member.ContainFlags(NF_Static)
                    || member.Name() == parent->Name()) continue;
                const auto& method = static_cast<const SnFunction&>(member);
                if (!method.Body() && method.ContainFlags(NF_Abstract)) continue;
                auto plan = GenerateForReceiver(method, cls, limits);
                auto proof = Verify(plan, solver);
                ReportFunction(out, {cls.Name() + "." + method.Name(), std::move(plan), std::move(proof)});
            }
        }
        bool constructed = false;
        for (auto& member : cls.Members()) {
            if (member.Kind() != NK_Function || member.ContainFlags(NF_Static)) continue;
            const auto& fn = static_cast<const SnFunction&>(member);
            const bool ctor = fn.Name() == cls.Name();
            constructed |= ctor;
            bool covered = false;
            for (auto* iface : cls.ImplementsList()) {
                auto* spec = dynamic_cast<const SnFunction*>(iface->FindField(fn.Name()));
                if (spec && !spec->Contracts().empty()) covered = true;
            }
            if (!ctor && covered && fn.Contracts().empty()) continue;
            auto plan = GenerateImplementation(fn, fn, limits);
            auto report = Verify(plan, solver);
            ReportFunction(out, {cls.Name() + "." + fn.Name(), std::move(plan), std::move(report)});
        }
        if (!constructed) out.Add({cls.Name(), "constructor", "Unsupported", "explicit constructor required"});
    }
}

void InterfaceChecks(Output& out, const ModuleBuilder& builder, const SolverOptions& solver, Limits limits)
{
    const auto& members = builder.TreeRootView().Members();
    ClassChecks(out, builder, solver, limits);
    for (const auto& field : members) {
        if (field.Kind() != NK_InterfaceDecl || field.IsImported()) continue;
        const auto& iface = static_cast<const SnInterfaceDecl&>(field);
        for (const auto& method : iface.Members()) {
            if (method.Kind() != NK_Function) continue;
            const auto& spec = static_cast<const SnFunction&>(method);
            if (spec.Contracts().empty()) continue;
            bool found = false;
            for (const auto& candidate : members) {
                if (candidate.Kind() != NK_ClassDecl || candidate.IsImported()) continue;
                const auto& cls = static_cast<const SnClassDecl&>(candidate);
                const auto* base = &cls;
                for (; base; base = base->SuperClass()) {
                    const auto& interfaces = base->ImplementsList();
                    if (std::find(interfaces.begin(), interfaces.end(), &iface) != interfaces.end()) break;
                }
                if (!base) continue;
                found = true;
                out.target = iface.Name() + "." + spec.Name();
                const auto* impl = cls.FindDispatchWinner(spec.Name());
                if (!impl) {
                    out.Add({cls.Name(), "implementation", "MissingTarget", "missing implementation"});
                } else if (impl->Parent() != &cls) {
                    out.Add({cls.Name(), "implementation", "Unsupported", "inherited dispatch needs a receiver summary"});
                } else {
                    if (!impl->Contracts().empty()) {
                        Target contract;
                        contract.baseline = CaptureBaseline(spec);
                        Compare(out, *impl, contract, solver);
                    }
                    auto plan = GenerateImplementation(*impl, spec, limits);
                    auto report = Verify(plan, solver);
                    ReportFunction(out, {cls.Name() + "." + impl->Name(), std::move(plan), std::move(report)});
                    if (!impl->Contracts().empty()) {
                        auto own = Generate(*impl, limits);
                        auto proof = Verify(own, solver);
                        ReportFunction(out, {cls.Name() + "." + impl->Name(), std::move(own), std::move(proof)});
                    }
                }
                out.target.clear();
            }
            if (!found) out.Add({iface.Name() + "." + spec.Name(), "scope", "MissingTarget", "no implementation"});
        }
    }
}
