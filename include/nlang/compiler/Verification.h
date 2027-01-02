/*---
    Owned, solver-independent scalar proof obligations for a resolved function.
---*/
#pragma once
#include <nlang/compiler/SnData.h>
#include <cstddef>
#include <optional>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <vector>
#include <variant>

namespace nlang { class SnClassDecl; class ModuleRegistry; }
namespace nlang::verification {

using TermId = std::size_t;
struct Site {
    std::string file;
    std::size_t line, column, endLine, endColumn;
};

struct Symbol {
    std::size_t declaration;
    std::size_t version;
    std::string name;
    Site declaredAt;
};

struct Operation {
    SnBinaryExpr::Operator op;
    TermId left;
    std::optional<TermId> right;
};
struct Conversion { TermId operand; };
struct Literal { std::string decimal; };
//v0.16.34 sec1: the per-dimension wrap of a multi-dimensional subscript
//(a negative position counts from the end, VM v0.14.22 D-2) needs a
//conditional term: (ite index<0 index+dim index).
struct If { TermId condition, thenTerm, elseTerm; };
using Expression = std::variant<Symbol, Operation, Conversion, Literal, If>;

enum class Domain { Machine, Mathematical };
struct Term {
    Site site;
    NodeKind type;
    Domain domain;
    Expression expression;
};

struct Decision {
    TermId condition;
    bool truth;
    Site site;
};
struct Definition {
    TermId variable;
    TermId value;
};

enum class GoalKind { Assertion, Postcondition, NonzeroDivisor, RuntimeAssert, CallPrecondition, ArrayNonnull, ArrayBounds,
    NullReceiver, ExceptionEscape, ClassInvariant, LoopEntry, LoopPreservation, MeasureNonnegative, MeasureDecrease,
    StringRange };
//v0.16.34 sec1: a string or an object reference binds as an opaque whole
//(a numeral ID the equality comparison carries) — the machine range,
//wrap and width facts of integers would invent claims the language has
//none of.
inline bool Opaque(NodeKind type)
{
    return type == NK_String || type == NK_ClassDecl;
}
struct Goal {
    GoalKind kind;
    Site site;
    std::optional<Site> exit;
    std::vector<Decision> path;
    std::vector<Definition> definitions;
    TermId predicate;
    std::optional<Site> clause;
    bool tainted = false;
};

struct Diagnostic {
    Site site;
    std::string message;
    std::string category = "unsupported_construct";
    std::string property = "statement";
};
struct Precondition { Site site; TermId predicate; };
struct RangeCheck {
    Site site;
    std::vector<Decision> path;
    std::vector<Definition> definitions;
    TermId operation;
    bool tainted = false;
};
struct ArrayWrite { TermId before, after, index, value; };
struct ArrayRead { TermId array, index, value; };
struct ProtectedField {
    std::string name;
    std::vector<std::string> constructors, writers;
};
struct BoundaryAssumption {
    Site site;
    std::string symbol;
    std::vector<std::string> invalidated;
    std::string heldMutex;
    std::vector<ProtectedField> protectedFields;
};
//A call whose proof rests on the callee's contract clauses instead of its
//statements: an imported stub or native declaration has no body to walk,
//and a body-carrying face with clauses is a separate target proven on its
//own (callees before callers) while this site still consumes the clauses.
//Uncontracted bodies never appear here — they are inlined and proved
//where the call stands. Requires is checked at the site, ensures is
//assumed on the path; the report names these so a reviewer sees what was
//assumed, not only what was checked.
struct TrustedDependency {
    Site site;
    std::string callee;
    std::vector<std::string> requires, ensures;
};
//An explicit throw that leaves the function on some path (v0.16.32 §2):
//idiomatic exceptional exits are listed, not proven — the row-free
//counterpart of runtime faults, which stay defect-bearing goals.
struct EscapedThrow {
    Site site;
    std::string exception;
};
//v0.16.34 sec1: locally created arrays start zero-filled (int[n]) and
//bracket literals pin their element values at known indices. Both ride
//the plan so the encoding declares the generation with its facts.
struct ArrayFill {
    TermId generation;
    TermId value;
};
struct ArrayPin {
    TermId generation;
    TermId index;
    TermId value;
};
struct ProofPlan {
    std::vector<ArrayRead> reads;
    std::vector<ArrayWrite> writes;
    std::vector<ArrayFill> fills;
    std::vector<ArrayPin> pins;
    std::vector<Term> terms;
    std::vector<TermId> inputs;
    std::vector<Precondition> preconditions;
    //v0.16.34 sec1: one term per distinct string content in the plan;
    //the encoding asserts them pairwise distinct. The content→ID map
    //rides the plan so a copied plan (contract pairs re-read clauses
    //against the baseline plan) mints the SAME ID for the same content.
    std::vector<TermId> distinctLiterals;
    std::unordered_map<std::string, TermId> stringContents;
    //v0.16.34 sec1: read values minted without content evidence — a read
    //after a call refreshed the row away. They carry no claims; the goals
    //whose support reaches one report Unknown (无法判定), not Failed —
    //a counterexample the VM could never produce is a false alarm.
    std::unordered_set<TermId> unevidenced;
    //v0.16.34 sec4: the length face of an opaque string value — one
    //Machine input row per value term. Strings are immutable, so the row
    //is global to the plan: every alias of the value reads the same row,
    //and a copied plan (contract pairs re-read clauses) reproduces rows
    //only by re-walking the same binding order.
    std::unordered_map<TermId, TermId> lengths;
    //v0.16.34 sec4: the mutable counterpart for created lists — one row
    //per list value, advanced by add, its evidence taken away by any
    //call (a callee can reach the list through an alias). Claims past
    //such a call answer Unknown, never a stale count.
    std::unordered_map<TermId, TermId> listLengths;
    std::vector<Goal> goals;
    std::vector<RangeCheck> ranges;
    // Unsupported constructs no longer abort generation: each diagnostic
    // names the site, category and check property; goals and ranges after
    // the poison point are marked tainted and reported as Unknown.
    std::vector<Diagnostic> diagnostics;
    bool entryUnknown = false;
    std::vector<BoundaryAssumption> boundaries;
    std::vector<TrustedDependency> trustedDependencies;
    std::vector<EscapedThrow> throws;
};

struct Limits {
    std::size_t paths = 1024;
    std::size_t terms = 65536;
    // Opt in only for resolved declarations from this exact builder.
    const ModuleRegistry* nvm = nullptr;
    // Caller has checked the reviewed NVM, native I/O and stdlib files.
    bool ioHasInput = false;
};

NLANG_COMPILER_API ProofPlan GenerateForReceiver(const SnFunction&, const SnClassDecl&, Limits = {});
NLANG_COMPILER_API ProofPlan GenerateImplementation(const SnFunction&, const SnFunction&, Limits = {});
NLANG_COMPILER_API ProofPlan Generate(const SnFunction&, Limits = {});

} // namespace nlang::verification
