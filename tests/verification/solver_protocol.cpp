/*---
    Emit malformed or delayed solver responses for process boundary tests.
---*/
#include <iostream>
#include <fstream>
#include <filesystem>
#include <thread>
int main(int argc, char** argv) {
    if (argc != 3) return 1;
    auto mode = std::filesystem::path(argv[0]).stem().string();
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
