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

//Conclusion-rule statuses: these four carry the per-function verdict;
//entry probes, range probes and scope rows do not.
bool ObligationStatus(const string& status)
{
    return status == "Verified" || status == "Failed" ||
           status == "Unsupported" || status == "Unknown";
}

struct FunctionChecks {
    //Indices into Output::checks — the vector reallocates as rows land,
    //so stored pointers would dangle.
    std::vector<size_t> rows;
    string conclusion = "passed";

    void Add(size_t index, const Check& row)
    {
        rows.push_back(index);
        //A may-fail runtime assert is idiomatic (v0.16.32 §2): it lands
        //in possibleAssertFailures instead of poisoning the conclusion.
        if (row.status == "Failed" && row.property == "runtime_assert") return;
        if (row.status == "Failed") conclusion = "defective";
        else if (!Successful(row.status) && conclusion == "passed") conclusion = "incomplete";
    }
};

void PrintFunctions(const std::map<string, FunctionChecks>& groups,
                    const std::vector<Check>& checks, bool json)
{
    std::map<string, size_t> totals{{"Verified", 0}, {"Failed", 0}, {"Unsupported", 0}, {"Unknown", 0}};
    for (const auto& item : checks) ++totals[item.status];
    if (json) std::cout << ",\"functions\":[";
    bool first = true;
    for (const auto& [name, group] : groups) {
        if (json) {
            if (!first) std::cout << ',';
            std::cout << "{\"function\":" << Quote(name) << ",\"conclusion\":"
                      << Quote(group.conclusion) << ",\"checks\":[";
        } else std::cout << name << " " << group.conclusion << "\n";
        first = false;
        for (size_t i = 0; i < group.rows.size(); ++i) {
            const Check& row = checks[group.rows[i]];
            if (json) {
                if (i) std::cout << ',';
                PrintCheck(row);
            } else {
                std::cout << row.function << " " << row.property << " " << row.status << " "
                          << row.category << " " << row.reason << " " << row.location.file
                          << ":" << row.location.line << "\n";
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

//Idiomatic exits collected outside the check rows, shaped like trusted
//dependencies: the JSON arrays are always present so drivers can rely
//on them (v0.16.32 §2), text prints only when there is something to name.
struct ExceptionListing {
    string function, exception;
    Site location{};
};
struct AssertListing {
    string function;
    Site location{};
};

//v0.16.33 §1: one integrated specification-diff entry per contract
//change a policy-mode run finds against its baseline. kind names the
//comparison that fired (strengthened/weakened/excluded/conflicting/
//removed/contradictory); evidence points at the underlying check row.
struct ReviewEntry {
    string function, kind, property, status;
    std::vector<string> callers;
};

//v0.16.33 §2: the written repair assignment for one Failed row — the
//function, the failing input, where, and the exact rerun line.
struct RepairTask {
    string function, property;
    std::map<string, string> values;
    Site location{};
    string reverify;
};

struct Output {
    BoundaryReport assumptions;
    TrustedReport trusted;
    string summary;
    bool toolError = false;
    bool refused = false;
    size_t obligations = 0;
    string mode = "invalid";
    string target;
    //The original command line, echoed into repair tasks so the written
    //assignment reproduces itself (v0.16.33 §2).
    string command;
    std::vector<Check> checks;
    std::map<string, FunctionChecks> grouped;
    std::vector<ExceptionListing> exceptions;
    std::vector<AssertListing> assertFailures;
    std::vector<ReviewEntry> review;
    std::vector<RepairTask> repairTasks;
    //Same-unit call graph as the --verification-index face (name ->
    //callers), filled by Analyze for the review caller lists.
    std::map<string, std::set<string>> callers;
    //Functions whose contract clauses (or policy selection) make their
    //checks claims: an unproven check on one of these blocks the merge
    //gate. Default-sweep functions without clauses report the same rows
    //as 未能检查完, which is not a defect and does not block (v0.16.32
    //§2: verification result and merge verdict are independent).
    std::set<string> claiming;
    void Add(Check item) {
        //A tool error means the tool's own machinery failed: the solver
        //layer emits Status::ToolError there (a missing z3, a solver
        //crash). A configuration row carrying an ordinary source
        //diagnostic — an unresolved field, a parse error — is a refusal
        //to verify, not a tool error and not a verdict; it keeps exit 1.
        if (item.status == "ToolError") toolError = true;
        if (item.property == "configuration" && item.status == "Error") refused = true;
        if (ObligationStatus(item.status)) ++obligations;
        if (item.status == "Failed" && item.property == "runtime_assert")
            assertFailures.push_back({item.function, item.location});
        if (item.category.empty()) item.category = item.property.substr(0, item.property.find(':'));
        item.target = target.empty() ? item.function : target;
        grouped[item.function].Add(checks.size(), item);
        checks.push_back(std::move(item));
    }

    //Merge gate: a tool error or a refusal blocks by itself; a defect
    //(any Failed row the assert exemption does not cover) blocks; any
    //other unproven row blocks only on a claiming function. Unsupported
    //sweep rows on contract-less functions leave the gate open.
    bool GateBlocked() const {
        if (toolError || refused) return true;
        //A specification change needs human review (v0.16.33 §1): the
        //report being non-empty blocks the gate by itself.
        if (!review.empty()) return true;
        for (const auto& item : checks) {
            if (Successful(item.status)) continue;
            const bool exempt = item.status == "Failed" && item.property == "runtime_assert";
            if (exempt) continue;
            if (item.status == "Failed" || claiming.count(item.function)) return true;
        }
        return false;
    }

    //总体设计 conclusion rules, activated for all functions by v0.16.32
    //§2: per-function verdicts come from FunctionChecks; overall, any
    //defect outranks any incompleteness outranks passed, and an empty
    //obligation set cannot pass. Tool errors override the exit code
    //separately (3) without claiming a defect.
    string Conclusion() const {
        string verdict = obligations ? "passed" : "incomplete";
        for (const auto& [name, group] : grouped) {
            if (group.conclusion == "defective") return "defective";
            if (group.conclusion == "incomplete") verdict = "incomplete";
        }
        return verdict;
    }

    int ExitCode() const {
        string overall = Conclusion();
        if (!review.empty() && !toolError && !refused) return 1;
        return toolError ? 3 : refused ? 1
             : overall == "defective" ? 1 : overall == "incomplete" ? 2 : 0;
    }

    void PrintListings(bool json) const {
        if (json) {
            std::cout << ",\"possibleExceptions\":[";
            for (size_t i = 0; i < exceptions.size(); ++i) {
                if (i) std::cout << ',';
                std::cout << "{\"function\":" << Quote(exceptions[i].function)
                          << ",\"exception\":" << Quote(exceptions[i].exception)
                          << ",\"file\":" << Quote(exceptions[i].location.file)
                          << ",\"line\":" << exceptions[i].location.line
                          << ",\"column\":" << exceptions[i].location.column << "}";
            }
            std::cout << "],\"possibleAssertFailures\":[";
            for (size_t i = 0; i < assertFailures.size(); ++i) {
                if (i) std::cout << ',';
                std::cout << "{\"function\":" << Quote(assertFailures[i].function)
                          << ",\"file\":" << Quote(assertFailures[i].location.file)
                          << ",\"line\":" << assertFailures[i].location.line
                          << ",\"column\":" << assertFailures[i].location.column << "}";
            }
            std::cout << ']';
        } else {
            if (!exceptions.empty()) {
                std::cout << "Possible exceptions (" << exceptions.size() << ")\n";
                for (const auto& item : exceptions)
                    std::cout << "  " << item.function << " " << item.exception << " "
                              << item.location.file << ":" << item.location.line << "\n";
            }
            if (!assertFailures.empty()) {
                std::cout << "Assertions that may fail (" << assertFailures.size() << ")\n";
                for (const auto& item : assertFailures)
                    std::cout << "  " << item.function << " "
                              << item.location.file << ":" << item.location.line << "\n";
            }
        }
    }

    //v0.16.33 §2: one repair task per Failed row. A may-fail runtime
    //assert is idiomatic (it lands in possibleAssertFailures), not a
    //defect, so it never becomes an assignment.
    void BuildRepairTasks() {
        for (const auto& row : checks) {
            if (row.status != "Failed" || row.property == "runtime_assert") continue;
            repairTasks.push_back({row.function, row.property, row.values,
                                   row.location, command});
        }
    }

    void PrintRepair(bool json) const {
        if (json) {
            std::cout << ",\"repairTasks\":[";
            for (size_t i = 0; i < repairTasks.size(); ++i) {
                const auto& item = repairTasks[i];
                if (i) std::cout << ',';
                std::cout << "{\"function\":" << Quote(item.function)
                          << ",\"property\":" << Quote(item.property)
                          << ",\"values\":{";
                bool first = true;
                for (const auto& entry : item.values) {
                    if (!first) std::cout << ',';
                    first = false;
                    std::cout << Quote(entry.first) << ':' << Quote(entry.second);
                }
                std::cout << "},\"location\":{\"file\":" << Quote(item.location.file)
                          << ",\"line\":" << item.location.line
                          << ",\"column\":" << item.location.column
                          << "},\"reverify\":" << Quote(item.reverify) << "}";
            }
            std::cout << ']';
        } else if (!repairTasks.empty()) {
            std::cout << "Repair tasks (" << repairTasks.size() << ")\n";
            for (const auto& item : repairTasks) {
                std::cout << "Repair function " << item.function << ".\n";
                for (const auto& entry : item.values)
                    std::cout << "Input " << entry.first << " = " << entry.second << " ";
                std::cout << "fails " << item.property << " at "
                          << item.location.file << ":" << item.location.line
                          << ":" << item.location.column << ".\n";
                std::cout << "Keep contracts and acceptance examples unchanged.\n";
                std::cout << "Fix the function body, then rerun: " << item.reverify << "\n";
            }
        }
    }

    //Review section: the JSON key is always present so drivers can rely
    //on it (same rule as the two idiom listings); text prints only when
    //there is something to review.
    void PrintReview(bool json) const {
        if (json) {
            std::cout << ",\"review\":[";
            for (size_t i = 0; i < review.size(); ++i) {
                const auto& item = review[i];
                if (i) std::cout << ',';
                std::cout << "{\"function\":" << Quote(item.function)
                          << ",\"kind\":" << Quote(item.kind)
                          << ",\"evidence\":{\"property\":" << Quote(item.property)
                          << ",\"status\":" << Quote(item.status)
                          << "},\"callers\":[";
                for (size_t j = 0; j < item.callers.size(); ++j) {
                    if (j) std::cout << ',';
                    std::cout << Quote(item.callers[j]);
                }
                std::cout << "]}";
            }
            std::cout << ']';
        } else if (!review.empty()) {
            std::cout << "Specification changes (" << review.size() << ")\n";
            for (const auto& item : review) {
                std::cout << "  " << item.function << " " << item.kind
                          << " (" << item.property << " " << item.status << ")";
                if (!item.callers.empty()) {
                    std::cout << " callers=";
                    for (size_t j = 0; j < item.callers.size(); ++j)
                        std::cout << (j ? "," : "") << item.callers[j];
                }
                std::cout << "\n";
            }
        }
    }

    //A preview run reports partial evidence for the non-deferred targets,
    //so the §2 conclusion axis does not apply to it: an all-deferred run
    //has zero obligations and must still exit 0 (the session reuse path
    //depends on it). Preview keeps the legacy blocked-based exit code.
    int PreviewExitCode() const {
        return GateBlocked() ? 1 : 0;
    }

    int Print(bool json, const std::set<string>* deferred = nullptr, bool repair = false) {
        if (checks.empty() && (!deferred || deferred->empty())) Add({"", "scope", "MissingTarget", "no verification targets"});
        if (repair) BuildRepairTasks();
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
                std::cout << "{\"gate\":\"" << (GateBlocked() ? "blocked" : "passed")
                          << "\",\"mode\":" << Quote(mode)
                          << ",\"conclusion\":" << Quote(Conclusion());
            }
            std::cout << ",\"assumptionCount\":" << assumptions.events.size()
                      << ",\"trustedCount\":" << trusted.calls.size();
            PrintFunctions(grouped, checks, true);
            assumptions.Print(true);
            trusted.Print(true);
            PrintListings(true);
            PrintReview(true);
            if (repair) PrintRepair(true);
            if (!summary.empty()) std::cout << ",\"summary\":" << summary;
            std::cout << "}\n";
        } else {
            assumptions.Print(false);
            trusted.Print(false);
            PrintFunctions(grouped, checks, false);
            PrintListings(false);
            PrintReview(false);
            if (repair) PrintRepair(false);
            std::cout << "Overall conclusion: " << Conclusion() << "\n";
        }
        return deferred ? PreviewExitCode() : ExitCode();
    }
};
