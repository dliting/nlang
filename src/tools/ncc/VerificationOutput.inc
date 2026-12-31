// JSON and text rendering for verification checks and explicit assumptions.
void PrintCheck(const Check& check)
{
    std::cout << "{\"function\":" << Quote(check.function)
              << ",\"property\":" << Quote(check.property)
              << ",\"status\":" << Quote(check.status)
              << ",\"category\":" << Quote(check.category)
              << ",\"message\":" << Quote(check.reason)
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

// Trusted-face consumption (v2.37): per call site, which clauses the
// proof checked (requires) and assumed (ensures) without proving. The
// JSON key is always present so drivers can rely on it; text prints
// only when there is something to name.
struct TrustedReport {
    std::vector<std::pair<string, TrustedDependency>> calls;

    void Print(bool json) const {
        if (calls.empty() && !json) return;
        auto list = [](const std::vector<string>& values) {
            string text;
            for (auto& value : values) {
                if (!text.empty()) text += ",";
                //Clause ToString carries the source newline; the report
                //is prose, not a source excerpt.
                string item = value;
                while (!item.empty() && (item.back() == '\n' || item.back() == '\r' ||
                                         item.back() == ' ' || item.back() == '\t'))
                    item.pop_back();
                text += Quote(item);
            }
            return text;
        };
        if (json) std::cout << ",\"trusted\":[";
        else std::cout << "Trusted dependencies (" << calls.size() << ")\n";
        bool first = true;
        for (const auto& [caller, dep] : calls) {
            if (json) {
                if (!first) std::cout << ',';
                std::cout << "{\"caller\":" << Quote(caller)
                          << ",\"callee\":" << Quote(dep.callee)
                          << ",\"file\":" << Quote(dep.site.file)
                          << ",\"line\":" << dep.site.line
                          << ",\"column\":" << dep.site.column
                          << ",\"requires\":[" << list(dep.requires)
                          << "],\"ensures\":[" << list(dep.ensures) << "]}";
            } else {
                std::cout << "Trusted " << caller << " -> " << dep.callee
                          << " requires=[" << list(dep.requires)
                          << "] ensures=[" << list(dep.ensures) << "] "
                          << dep.site.file << ":" << dep.site.line << "\n";
            }
            first = false;
        }
        if (json) std::cout << ']';
    }
};

// Group observations by the function being checked. Keep the initiating
// target on each observation so repeated callee obligations are not lost.
bool Successful(const string& status)
{
    return status == "Verified" || status == "Feasible" ||
           status == "Unreachable" || status == "MayWrap";
}

struct FunctionChecks {
    std::vector<const Check*> rows;
    string conclusion = "passed";

    void Add(const Check& row)
    {
        rows.push_back(&row);
        if (row.status == "Failed") conclusion = "defective";
        else if (!Successful(row.status) && conclusion == "passed") conclusion = "incomplete";
    }
};

void PrintFunctions(const std::vector<Check>& checks, bool json)
{
    std::map<string, FunctionChecks> groups;
    std::map<string, size_t> totals{{"Verified", 0}, {"Failed", 0}, {"Unsupported", 0}, {"Unknown", 0}};
    for (const auto& item : checks) {
        groups[item.function].Add(item);
        ++totals[item.status];
    }
    if (json) std::cout << ",\"functions\":[";
    bool first = true;
    for (const auto& [name, group] : groups) {
        if (json) {
            if (!first) std::cout << ',';
            std::cout << "{\"function\":" << Quote(name) << ",\"conclusion\":"
                      << Quote(group.conclusion) << ",\"checks\":[";
        } else std::cout << name << " " << group.conclusion << "\n";
        first = false;
        for (const auto* row : group.rows) {
            if (json) {
                if (row != group.rows.front()) std::cout << ',';
                PrintCheck(*row);
            } else {
                std::cout << row->function << " " << row->property << " " << row->status << " "
                          << row->category << " " << row->reason << " " << row->location.file
                          << ":" << row->location.line << "\n";
            }
        }
        if (json) std::cout << "]}";
    }
    if (json) std::cout << "],\"totals\":{";
    first = true;
    for (const auto& [status, count] : totals) {
        if (json) std::cout << (first ? "" : ",") << Quote(status) << ":" << count;
        else std::cout << status << " " << count << "\n";
        first = false;
    }
    if (json) std::cout << "}";
}

struct Output {
    BoundaryReport assumptions;
    TrustedReport trusted;
    string summary;
    bool blocked = false;
    string mode = "invalid";
    string target;
    std::vector<Check> checks;
    void Add(Check item) {
        if (!Successful(item.status)) blocked = true;
        if (item.category.empty()) item.category = item.property.substr(0, item.property.find(':'));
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
            std::cout << ",\"assumptionCount\":" << assumptions.events.size()
                      << ",\"trustedCount\":" << trusted.calls.size();
            PrintFunctions(checks, true);
            assumptions.Print(true);
            trusted.Print(true);
            if (!summary.empty()) std::cout << ",\"summary\":" << summary;
            std::cout << "}\n";
        } else {
            assumptions.Print(false);
            trusted.Print(false);
            PrintFunctions(checks, false);
        }
        return blocked ? 1 : 0;
    }
};
