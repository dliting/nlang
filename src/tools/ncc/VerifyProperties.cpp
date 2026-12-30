#include "VerifyProperties.h"
namespace nlang {
namespace {
using std::string;
size_t Assertions(const SnStatement* stmt)
{
    if (!stmt) return 0;
    if (stmt->Kind() == NK_AssertStmt)
        return static_cast<const SnAssertStmt*>(stmt)->IsVerification() ? 1 : 0;
    if (stmt->Kind() == NK_IfStmt) {
        const auto& branch = *static_cast<const SnIfStmt*>(stmt);
        return Assertions(branch.ThenStmt()) + Assertions(branch.ElseStmt());
    }
    size_t count = 0;
    if (stmt->Kind() == NK_Paragraph)
        for (auto& child : static_cast<const SnParagraph*>(stmt)->Statements())
            count += Assertions(&child);
    return count;
}
} // namespace
std::map<string, size_t> Properties(const SnFunction& fn)
{
    std::map<string, size_t> counts;
    for (const auto& clause : fn.Contracts())
        ++counts[clause->AssertionMode() == SnAssertStmt::Mode::Decreases ? "decreases" :
            clause->AssertionMode() == SnAssertStmt::Mode::Requires ? "requires" : "ensures"];
    const auto assertions = Assertions(fn.Body());
    if (assertions) counts["assertion"] = assertions;
    return counts;
}
} // namespace nlang
