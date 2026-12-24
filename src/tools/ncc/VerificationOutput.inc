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

struct BoundaryReport {
    std::vector<std::pair<string, BoundaryAssumption>> events;

    void Print(bool json) const {
        if (events.empty()) return;
        constexpr auto scope = "normal return, isolated scalar locals, interference only at modeled "
                               "suspension points and loop back edges, no lock stability";
        if (json) std::cout << ",\"assumptions\":[";
        bool first = true;
        for (const auto& [caller, event] : events) {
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
                          << ",\"model\":\"nvm-scheduler-v2\",\"backend\":\"NVM\""
                          << ",\"scope\":" << Quote(scope)
                          << ",\"maySuspend\":true,\"assumesLockStability\":false"
                          << ",\"runtimeChecks\":\"preserved\""
                          << ",\"invalidated\":[" << fields.str() << "]}";
            } else {
                std::cout << "Assumption " << caller << " " << event.symbol
                          << " nvm-scheduler-v2 " << scope << " runtime checks preserved"
                          << " invalidated=[" << fields.str() << "] "
                          << event.site.file << ":" << event.site.line << "\n";
            }
            first = false;
        }
        if (json) std::cout << ']';
    }
};
