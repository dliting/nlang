/*---
    Emit malformed or delayed solver responses for process boundary tests.
    Legacy mode (`exe -smt2 file`): one-shot, answers from the script file.
    Interactive mode (`exe -smt2 -in`): answers each check-sat on the pipe
    (a plain assert stays satisfiable - the preamble - only an
    "(assert (not ...)" refutation turns the verdict unsat), serves
    get-value with a scalar per name, one pair per line the way real Z3
    prints models.
    Every process start appends a line to $NLANG_SESSION_LOG when set, so
    a test can pin how many solver processes one verification spawns.
---*/
#include <cstdlib>
#include <chrono>
#include <fstream>
#include <iostream>
#include <filesystem>
#include <string>
#include <thread>

static void LogStart() {
    const char* log = std::getenv("NLANG_SESSION_LOG");
    if (!log) return;
    std::ofstream out(log, std::ios::app);
    out << "start\n";
}

int main(int argc, char** argv) {
    if (argc != 3) return 1;
    auto mode = std::filesystem::path(argv[0]).stem().string();
    LogStart();
    bool interactive = false;
    for (int i = 2; i < argc; ++i)
        if (std::string(argv[i]) == "-in") interactive = true;
    if (interactive) {
        if (mode == "fail") return 3;
        if (mode == "slow")
            std::this_thread::sleep_for(std::chrono::milliseconds(80));
        bool refuted = false;
        std::string line;
        while (std::getline(std::cin, line)) {
            if (line.find("(check-sat)") != std::string::npos) {
                if (mode == "stderr") { std::cerr << "unsat\n"; return 0; }
                if (mode == "unknown")
                    std::cout << "unknown\n";
                else if (mode == "broken")
                    std::cout << "sat junk\n";
                else if (mode == "garbage")
                    std::cout << (refuted ? "unknown garbage" : "sat") << "\n";
                else if (mode == "overflow" || mode == "model")
                    std::cout << "sat\n";
                else
                    std::cout << (refuted ? "unsat" : "sat") << "\n";
                std::cout.flush();
            } else if (line.find("(assert (not ") != std::string::npos) {
                refuted = true;
            } else if (line.find("(get-value") != std::string::npos) {
                const auto open = line.find("(get-value (") + 12;
                const auto close = line.rfind("))");
                const std::string body =
                    line.substr(open, close - open);
                std::cout << "(";
                bool first = true;
                for (size_t pos = 0; pos < body.size();) {
                    while (pos < body.size() && body[pos] == ' ') ++pos;
                    auto end = body.find(' ', pos);
                    if (end == std::string::npos) end = body.size();
                    const std::string sym = body.substr(pos, end - pos);
                    if (!sym.empty()) {
                        //One pair per line, the way real Z3 prints
                        //models; a line-framed read truncates the list.
                        if (!first) std::cout << "\n ";
                        first = false;
                        if (mode == "overflow")
                            std::cout << "(" << sym
                                << " 99999999999999999999999)";
                        else
                            std::cout << "(" << sym << " 0)";
                    }
                    pos = end + 1;
                }
                std::cout << ")\n";
                std::cout.flush();
            }
        }
        return 0;
    }
    if (mode == "fail") return 3;
    if (mode == "stderr") { std::cerr << "unsat\n"; return 0; }
    if (mode == "slow") std::this_thread::sleep_for(std::chrono::milliseconds(80));
    if (mode == "unknown") { std::cout << "unknown\n"; return 0; }
    if (mode == "broken") { std::cout << "sat junk\n"; return 0; }
    std::ifstream input(argv[2]);
    std::string script((std::istreambuf_iterator<char>(input)), {});
    if (script.find("get-value") == std::string::npos) std::cout << "sat\n";
    else if (mode == "garbage") std::cout << "unknown garbage\n";
    else std::cout << "sat\n((v0 99999999999999999999999))\n";
}
