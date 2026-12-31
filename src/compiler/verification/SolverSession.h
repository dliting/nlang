/*---
    One long-lived solver process per verification (v0.16.31 design §2).
    The preamble is asserted once, obligations are isolated by push/pop
    frames, and models come from get-value in the same session instead of
    a second process replaying the query. Protocol faults and process
    death throw std::runtime_error; blowing the per-obligation budget
    kills the process and throws ToolTimeout.
---*/
#pragma once
#include <nlang/compiler/Solver.h>
#include <string>

namespace nlang::verification {

struct ToolTimeout {};
struct SessionImpl;

class SolverSession {
public:
    //Spawns `exe -smt2 -in`, silences the success chatter and confirms
    //the process answers — a missing or instantly dying executable
    //throws here, never at first use.
    explicit SolverSession(const SolverOptions& options);
    ~SolverSession();
    SolverSession(const SolverSession&) = delete;
    SolverSession& operator=(const SolverSession&) = delete;
    //Feeds declarations, asserts, push/pop: with :print-success off the
    //solver answers none of these, so there is nothing to read.
    void Send(const std::string& commands);
    //One command-and-answer exchange under the options budget. Z3's own
    //:timeout fires 500ms early so "unknown" beats the wall clock; the
    //wall kill is the backstop for a solver that ignores the option.
    std::string Ask(const std::string& command);
    //Stops the process (timeout or teardown). Idempotent.
    void Kill();

private:
    SessionImpl* impl;
};
}
