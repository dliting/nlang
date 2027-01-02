#include "nlang/compiler/SnExpressions.h"
#include "nlang/compiler/SnStatements.h"
#include "nlang/compiler/ScriptParser.h"
#include "nlang/compiler/ScriptLocation.h"
#include "nlang/compiler/BuildEnvironment.h"
#include "nlang/compiler/Logger.h"
#include "nlang/compiler/TranslationUnit.h"
#include "nlang/compiler/SyntaxTree.h"
#include "nlang/runtime/Runtime.h"
#include "nlang/compiler/CastInfo.h"
#include "nlang/runtime/RnData.h"
#include "nlang/runtime/Module.h"

#include "nlang/compiler/SnMisc.h"
#include <algorithm>
#include <filesystem>
#include <iostream>
#include <vector>

namespace fs = std::filesystem;

// Record child order and source ranges for differential runs. A source may
// deliberately be invalid, but an ambiguous parse is never a normal error.
static void Shape(nlang::SyntaxNode &node)
{
    std::cout << '(' << int(node.Kind());
    if (auto *loc = dynamic_cast<const nlang::ScriptLocation*>(node.Location()))
        std::cout << ':' << loc->m_nStartLine << ':' << loc->m_nStartCol
                  << '-' << loc->m_nEndLine << ':' << loc->m_nEndCol;
    for (auto &child : node.Children())
        Shape(static_cast<nlang::SyntaxNode&>(child));
    std::cout << ')';
}

static bool Check(const fs::path &path, bool snapshot, const char *source = nullptr)
{
    nlang::BuildParams params;
    nlang::ListCompileLogger logger;
    nlang::BuildEnvironment env(params, logger);
    std::unique_ptr<nlang::Module> module(
        nlang::ModuleManager::CreateUnregistered("__corpus"));
    if (!module) return false;
    auto *raw = module.get();
    env.OwnModule(std::move(module));
    env.CurrModule(*raw);
    const auto file = path.generic_u8string();
    bool valid = true;
    if (snapshot) std::cout << file << '\t';
    {
        nlang::ScriptParser parser(env);
        nlang::TranslationUnit unit(file);
        const bool ok = parser.ParseUnit(unit, false, source);
        // Files include expected syntax errors. The inline smoke test must
        // succeed, so a parser that rejects every file cannot pass the gate.
        if (source && !ok) valid = false;
        if (snapshot) {
            std::cout << ok;
            if (ok && unit.Root()) Shape(*unit.Root());
            if (ok && unit.ScriptParagraph()) Shape(*unit.ScriptParagraph());
        }
    }
    for (auto it = logger.cbegin(); it != logger.cend(); ++it) {
        auto msg = (*it)->FullMessage();
        if (snapshot) std::cout << '\t' << msg;
        if (source || msg.find("syntax is ambiguous") != std::string::npos ||
            msg.find("memory exhausted") != std::string::npos) {
            std::cerr << file << ": " << msg << '\n';
            valid = false;
        }
    }
    if (snapshot) std::cout << std::endl;
    return valid;
}

int main(int argc, char **argv)
{
    nlang::Runtime::StaticInit();
    nlang::TypeCastInfo::StaticInit();
    nlang::BuildParams params;
    nlang::ListCompileLogger logger;
    nlang::BuildEnvironment env(params, logger);
    //v0.16.29 stack form (design §1.3): a local tree under a
    //CurrentTreeGuard replaces the process singleton — literal
    //construction resolves against the guarded tree.
    nlang::SyntaxTree tree;
    nlang::CurrentTreeGuard treeGuard(tree);
    tree.BuildFromRuntime(env);
    bool snapshot = false;
    std::vector<fs::path> files;
    for (int i = 1; i < argc; ++i) {
        if (std::string(argv[i]) == "--snapshot") snapshot = true;
        else if (fs::is_regular_file(argv[i])) files.emplace_back(argv[i]);
        else for (const auto &entry : fs::recursive_directory_iterator(argv[i]))
            if (entry.is_regular_file() && entry.path().extension() == ".n")
                files.push_back(entry.path());
    }
    std::sort(files.begin(), files.end());
    // A plain less-than must not disable shifts later in the same unit.
    // Conversely a generic closer must still split when parse actions wait.
    constexpr auto smoke = R"(
        class Box<T> { public T value; }
        int twice(int x) { return x + x; }
        int main() {
            Box<Box<Box<int>>> nested;
            int a = 8;
            int b = 2;
            bool smaller = a < b;
            int shifted = a >> 1;
            shifted >>= 1;
            func<int,int> f = (x) -> twice(x) + shifted;
            return f(a);
        }
    )";
    if (!Check("glr_smoke.n", false, smoke)) return 1;
    int failed = 0;
    for (const auto &file : files)
        if (!Check(file, snapshot)) ++failed;
    std::cerr << files.size() << " files, " << failed << " parser failures\n";
    return files.empty() || failed ? 1 : 0;
}
