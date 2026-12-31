/*---
    ncc --verify command line: the option set, the project-manifest
    mapping and the parse loop, split out of VerifyCommand.cpp for the
    source-size guard (file <= 500, function <= 50).
---*/
#pragma once
#include <chrono>
#include <filesystem>
#include <set>
#include <string>
#include <vector>
#include <nlang/compiler/Solver.h>

namespace nlang::verifyopt {

struct Options {
    std::filesystem::path source, policy, runtime, ioReference, ioNative;
    std::filesystem::path projectFile;
    std::vector<std::filesystem::path> dependencies;
    verification::SolverOptions solver;
    std::set<std::string> deferred;
    bool strict = false;
    bool nvm = false;
    //v0.16.33 §1: contract-diff review mode (policy + baseline required).
    bool review = false;
};

Options Parse(int argc, char** argv, bool preview);

}
