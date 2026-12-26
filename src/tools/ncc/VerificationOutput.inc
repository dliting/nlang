// JSON and text rendering for verification checks and explicit assumptions.
void PrintCheck(const Check& check)
{
    std::cout << "{\"function\":" << Quote(check.function)
              << ",\"property\":" << Quote(check.property)
              << ",\"status\":" << Quote(check.status)
              << ",\"reason\":" << Quote(check.reason)
              << ",\"location\":{\"file\":" << Quote(check.location.file)
              << ",\"line\":" << check.location.line << ",\"column\":" << check.location.column
              << "},\"values\":{";
    bool first = true;
    for (const auto& entry : check.values) {
        if (!first) std::cout << ',';
        first = false;
        std::cout << Quote(entry.first) << ':' << Quote(entry.second);
    }
    std::cout << "},\"target\":" << Quote(check.target) << ",\"related_lines\":[";
    for (size_t i = 0; i < check.related.size(); ++i) {
        if (i) std::cout << ',';
        std::cout << check.related[i];
    }
    std::cout << "],\"path\":[";
    for (size_t i = 0; i < check.path.size(); ++i) {
        if (i) std::cout << ',';
        const auto& decision = check.path[i];
        std::cout << "{\"line\":" << decision.site.line << ",\"truth\":"
                  << (decision.truth ? "true" : "false") << "}";
    }
    std::cout << "]}";
}

string ProtectedFields(const BoundaryAssumption& event)
{
    if (event.heldMutex.empty()) return {};
    auto names = [](const std::vector<string>& values) {
        string list;
        for (auto& value : values) {
            if (!list.empty()) list += ",";
            list += Quote(value);
        }
        return "[" + list + "]";
    };
    string fields;
    for (const auto& field : event.protectedFields) {
        if (!fields.empty()) fields += ",";
        fields += "{\"name\":" + Quote(field.name) + ",\"constructors\":" + names(field.constructors)
            + ",\"writers\":" + names(field.writers) + "}";
    }
    return ",\"protectedFields\":[" + fields + "]";
}

struct BoundaryReport {
    std::vector<std::pair<string, BoundaryAssumption>> events;

    void Print(bool json) const {
        if (events.empty() && !json) return;
        constexpr auto common = "normal return, isolated scalar locals, interference only at modeled "
                               "suspension points and loop back edges";
        if (json) std::cout << ",\"assumptions\":[";
        bool first = true;
        for (const auto& [caller, event] : events) {
            const bool io = event.symbol == "io.hasInput";
            const bool mutex = !event.heldMutex.empty() || event.symbol.find("concurrent.Mutex.") == 0;
            const auto model = mutex && !io ? "nvm-mutex-v1" : io ? "nvm-io-v1" : "nvm-scheduler-v2";
            string scope = common;
            if (!mutex) scope += ", no lock stability";
            if (mutex) scope += ", exclusive standard Mutex, private fields, closed writers";
            if (!event.heldMutex.empty()) scope += ", held " + event.heldMutex;
            if (io) scope += ", reviewed NVM and io files, original host callback and regBlocking, "
                             "fresh boolean, deployment not attested";
            std::ostringstream fields;
            for (const auto& name : event.invalidated) {
                if (fields.tellp() > 0) fields << ',';
                fields << Quote(name);
            }
            if (json) {
                if (!first) std::cout << ',';
                std::cout << "{\"caller\":" << Quote(caller) << ",\"symbol\":" << Quote(event.symbol)
                          << ",\"file\":" << Quote(event.site.file) << ",\"line\":" << event.site.line
                          << ",\"column\":" << event.site.column
                          << ",\"model\":" << Quote(model) << ",\"backend\":\"NVM\""
                          << (io ? ",\"registration\":\"regBlocking\",\"requiresTrustedHost\":true,"
                                   "\"result\":\"fresh-bool\"" : "")
                          << ",\"scope\":" << Quote(scope)
                          << ",\"maySuspend\":true,\"assumesLockStability\":"
                          << (!event.heldMutex.empty() ? "true" : "false")
                          << (mutex ? ",\"heldMutex\":" + Quote(event.heldMutex) : "")
                          << ProtectedFields(event)
                          << ",\"runtimeChecks\":\"preserved\""
                          << ",\"invalidated\":[" << fields.str() << "]}";
            } else {
                std::cout << "Assumption " << caller << " " << event.symbol
                          << " " << model << " " << scope << " runtime checks preserved"
                          << " invalidated=[" << fields.str() << "] "
                          << event.site.file << ":" << event.site.line << "\n";
            }
            first = false;
        }
        if (json) std::cout << ']';
    }
};

struct Output {
    BoundaryReport assumptions;
    string summary;
    bool blocked = false;
    string mode = "invalid";
    string target;
    std::vector<Check> checks;
    void Add(Check item) {
        if (item.status != "Verified" && item.status != "Feasible" &&
            item.status != "Unreachable" && item.status != "MayWrap") blocked = true;
        item.target = target.empty() ? item.function : target;
        checks.push_back(std::move(item));
    }

    int Print(bool json, const std::set<string>* deferred = nullptr) {
        if (checks.empty() && (!deferred || deferred->empty())) Add({"", "scope", "MissingTarget", "no verification targets"});
        if (json) {
            if (deferred) {
                std::cout << "{\"deferred\":[";
                string separator;
                for (const auto& name : *deferred) {
                    std::cout << separator << Quote(name);
                    separator = ",";
                }
                std::cout << "],\"mode\":\"preview\"";
            } else {
                std::cout << "{\"gate\":\"" << (blocked ? "blocked" : "passed") << "\",\"mode\":" << Quote(mode);
            }
            std::cout << ",\"assumptionCount\":" << assumptions.events.size() << ",\"checks\":[";
            for (size_t i = 0; i < checks.size(); ++i) {
                if (i) std::cout << ',';
                PrintCheck(checks[i]);
            }
            std::cout << "]";
            assumptions.Print(true);
            if (!summary.empty()) std::cout << ",\"summary\":" << summary;
            std::cout << "}\n";
        } else {
            assumptions.Print(false);
            for (const auto& item : checks)
                std::cout << item.function << " " << item.property << " " << item.status << " "
                          << item.reason << " " << item.location.file << ":" << item.location.line << "\n";
        }
        return blocked ? 1 : 0;
    }
};
