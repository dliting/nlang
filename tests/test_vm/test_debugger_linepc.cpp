// --- ndb debugger tests: line-table breakpoint binding ---
#include "test_debugger_common.h"

using namespace nlang;

// --- v0.13.22: the line table answers breakpoint binding ---

//The function's numbered records (line != 0), in table order — the
//statement starts. (Synthetic intervals are excluded; the tests below
//pin the numbered stream each source compiles to.)
static std::vector<LineTableEntry> Numbered(
    const std::vector<LineTableEntry>& table) {
    std::vector<LineTableEntry> out;
    for (const LineTableEntry& e : table)
        if (e.line != 0) out.push_back(e);
    return out;
}

void test_linepc_map_first_pc()
{
    //The numbered records are the statement starts: lines ascend with
    //their pcs, and LineTableOffsetsForLine hands each line's offset
    //back as the breakpoint binding site.
    TEST(linepc_map_first_pc);
    BuildOutcome b = buildSource("linepc_map",
        "int main() {\n"        //1
        "    int a = 1;\n"      //2
        "    a = a + 1;\n"      //3
        "    return a;\n"       //4
        "}\n");
    CHECK(b.ok, "build should succeed: " + b.diagnostics);
    CompiledModule mod = loadBuilt("linepc_map");
    int mainIdx = mod.FindFunction("linepc_map.main");
    REQUIRE(mainIdx >= 0);
    const auto& mainf = mod.functions[static_cast<size_t>(mainIdx)];
    const std::vector<LineTableEntry> numbered = Numbered(mainf.lineTable);
    CHECK(numbered.size() == 3, "3 statement lines (2,3,4)");
    CHECK(numbered[0].line == 2 && numbered[1].line == 3
        && numbered[2].line == 4, "lines ascend in order");
    CHECK(numbered[0].pc < numbered[1].pc && numbered[1].pc < numbered[2].pc,
        "pcs ascend");
    //Each line binds at exactly its record's pc, and the lookup at that
    //offset answers the record itself.
    for (const LineTableEntry& e : numbered) {
        const std::vector<uint32_t> offs =
            LineTableOffsetsForLine(mainf.lineTable, e.line);
        REQUIRE(offs.size() == 1);
        CHECK(offs[0] == e.pc, "line " + std::to_string(e.line)
            + " binds at its record's pc");
        const LineTablePosition pos =
            LookupLineTable(mainf.lineTable, e.pc);
        CHECK(pos.hasRecord && pos.line == e.line
            && pos.intervalStart == e.pc,
            "the record is its own interval");
    }
    PASS();
}

void test_linepc_map_same_line_multi_anchor()
{
    //Every statement start is a record (gdb-style one line, multiple
    //locations): the multi-declarator line keeps both declarator
    //records, the one-line if/else keeps cond + both arms — `b LINE`
    //can cover each statement on the line, not just the first.
    TEST(linepc_map_same_line_multi_anchor);
    BuildOutcome b = buildSource("linepc_multi_anchor",
        "int main() {\n"                               //1
        "    int a = 1, b = 2;\n"                      //2 (two records)
        "    if (a > b) { a = 3; } else { b = 4; }\n"  //3 (three records)
        "    return a + b;\n"                          //4
        "}\n");
    CHECK(b.ok, "build should succeed: " + b.diagnostics);
    CompiledModule mod = loadBuilt("linepc_multi_anchor");
    int mainIdx = mod.FindFunction("linepc_multi_anchor.main");
    REQUIRE(mainIdx >= 0);
    const auto& mainf = mod.functions[static_cast<size_t>(mainIdx)];
    const std::vector<LineTableEntry> numbered = Numbered(mainf.lineTable);
    //2 (multidecl) + 3 (cond + both if/else arms) + 1 (return) = 6.
    CHECK(numbered.size() == 6, "one record per statement start");
    const uint32_t want[] = {2, 2, 3, 3, 3, 4};
    for (size_t i = 0; i < numbered.size(); ++i)
        CHECK(numbered[i].line == want[i],
            "record " + std::to_string(i) + " line");
    for (size_t i = 1; i < numbered.size(); ++i)
        CHECK(numbered[i - 1].pc < numbered[i].pc, "pcs ascend");
    //Line-level binding: every statement of the line under one id.
    CHECK(LineTableOffsetsForLine(mainf.lineTable, 2).size() == 2,
        "line 2 binds at both declarators");
    CHECK(LineTableOffsetsForLine(mainf.lineTable, 3).size() == 3,
        "line 3 binds at cond + both arms");
    CHECK(LineTableOffsetsForLine(mainf.lineTable, 4).size() == 1,
        "line 4 binds at its return");
    PASS();
}

void test_linepc_map_finally_duplicates()
{
    //try/finally emits each finally-body statement's record TWICE: the
    //exception-path copy in the handler region FIRST, then the
    //normal-path copy. Every copy is a record, so BOTH copies appear
    //for every finally-body statement and a breakpoint on the line
    //covers both execution paths (the single-statement body is pinned
    //by test_linepc_map_finally_single_two_copies below).
    TEST(linepc_map_finally_duplicates);
    BuildOutcome b = buildSource("linepc_finally_dup",
        "int main() {\n"          //1
        "    int a = 0;\n"        //2
        "    try {\n"             //3
        "        a = 1;\n"        //4
        "    } finally {\n"       //5
        "        a = a + 1;\n"    //6
        "        a = a + 2;\n"    //7
        "    }\n"                 //8
        "    return a;\n"         //9
        "}\n");
    CHECK(b.ok, "build should succeed: " + b.diagnostics);
    CompiledModule mod = loadBuilt("linepc_finally_dup");
    int mainIdx = mod.FindFunction("linepc_finally_dup.main");
    REQUIRE(mainIdx >= 0);
    const auto& mainf = mod.functions[static_cast<size_t>(mainIdx)];
    const std::vector<LineTableEntry> numbered = Numbered(mainf.lineTable);
    //Record stream: 2,3,4,6,7,6,7,9 — finally lines 6 and 7 each appear
    //twice, exception-path copies first.
    REQUIRE(numbered.size() == 8);
    const uint32_t want[] = {2, 3, 4, 6, 7, 6, 7, 9};
    for (size_t i = 0; i < numbered.size(); ++i)
        CHECK(numbered[i].line == want[i],
            "record " + std::to_string(i) + " line");
    CHECK(numbered[3].pc < numbered[5].pc,
        "line 6 exception copy precedes normal");
    CHECK(numbered[4].pc < numbered[6].pc,
        "line 7 exception copy precedes normal");
    for (size_t i = 1; i < numbered.size(); ++i)
        CHECK(numbered[i - 1].pc <= numbered[i].pc, "pcs do not descend");
    //A bare `try {` emits nothing before its body: the try line and
    //the first statement open at one offset, one record each, one
    //arrival reporting the statement. Equal pcs inside such a group
    //are legal; only a descent is corruption.
    CHECK(numbered[1].pc == numbered[2].pc,
        "the try line and its first statement share one offset");
    //Line binding collects both copies, ascending: a `b 6` covers the
    //exception path and the normal path alike.
    const std::vector<uint32_t> offs6 =
        LineTableOffsetsForLine(mainf.lineTable, 6);
    REQUIRE(offs6.size() == 2);
    CHECK(offs6[0] == numbered[3].pc && offs6[1] == numbered[5].pc,
        "line 6 binds at both copies");
    const std::vector<uint32_t> offs7 =
        LineTableOffsetsForLine(mainf.lineTable, 7);
    REQUIRE(offs7.size() == 2);
    CHECK(offs7[0] == numbered[4].pc && offs7[1] == numbered[6].pc,
        "line 7 binds at both copies");
    PASS();
}

void test_linepc_map_finally_single_two_copies()
{
    //try/finally compiles a single-statement finally body TWICE: the
    //exception-path copy (handler region) and the normal-path copy.
    //Both are records — under the old adjacent-collapse the normal-path
    //pc was dropped, so `b LINE` could never fire on the normal path.
    TEST(linepc_map_finally_single_two_copies);
    BuildOutcome b = buildSource("linepc_finally_single",
        "int main() {\n"          //1
        "    int a = 0;\n"        //2
        "    try {\n"             //3
        "        a = 1;\n"        //4
        "    } finally {\n"       //5
        "        a = a + 1;\n"    //6
        "    }\n"                 //7
        "    return a;\n"         //8
        "}\n");
    CHECK(b.ok, "build should succeed: " + b.diagnostics);
    CompiledModule mod = loadBuilt("linepc_finally_single");
    int mainIdx = mod.FindFunction("linepc_finally_single.main");
    REQUIRE(mainIdx >= 0);
    const auto& mainf = mod.functions[static_cast<size_t>(mainIdx)];
    const std::vector<LineTableEntry> numbered = Numbered(mainf.lineTable);
    //Record stream: 2,3,4,6,6,8 — the finally line twice.
    REQUIRE(numbered.size() == 6);
    const uint32_t want[] = {2, 3, 4, 6, 6, 8};
    for (size_t i = 0; i < numbered.size(); ++i)
        CHECK(numbered[i].line == want[i],
            "record " + std::to_string(i) + " line");
    CHECK(numbered[3].line == 6 && numbered[4].line == 6
        && numbered[3].pc < numbered[4].pc,
        "finally line twice, exception-path copy first");
    const std::vector<uint32_t> offs6 =
        LineTableOffsetsForLine(mainf.lineTable, 6);
    REQUIRE(offs6.size() == 2);
    CHECK(offs6[0] == numbered[3].pc && offs6[1] == numbered[4].pc,
        "line 6 binds at both copies");
    PASS();
}

void test_instruction_stride_exact_landing()
{
    //Equivalence guard: the read-side stride table must agree with the
    //compiler's emission — walking every function's bytecode must land
    //exactly on its end without hitting the unknown-opcode throw.
    TEST(instruction_stride_exact_landing);
    BuildOutcome b = buildSource("stride_landing",
        "int twice(int v) { return v * 2; }\n"  //1
        "int main() {\n"                        //2
        "    int sum = 0;\n"                    //3
        "    int[] xs = int[3];\n"          //4
        "    xs[0] = 1;\n"                      //5
        "    foreach (int x in xs) {\n"         //6
        "        sum = sum + x;\n"              //7
        "    }\n"                               //8
        "    int i = 0;\n"                      //9
        "    while (i < 2) {\n"                 //10
        "        i = i + 1;\n"                  //11
        "    }\n"                               //12
        "    try {\n"                           //13
        "        sum = twice(sum);\n"           //14
        "    } finally {\n"                     //15
        "        sum = sum + 1;\n"              //16
        "    }\n"                               //17
        "    string t = \"v\";\n"               //18
        "    string u = t + \"w\";\n"           //19
        "    if (u == \"vw\") {\n"              //20
        "        sum = sum + 10;\n"             //21
        "    }\n"                               //22
        "    return sum;\n"                     //23
        "}\n");
    CHECK(b.ok, "build should succeed: " + b.diagnostics);
    CompiledModule mod = loadBuilt("stride_landing");
    REQUIRE(mod.functions.size() >= 2);
    bool walked = false;
    for (const auto& f : mod.functions) {
        if (f.bytecode.empty()) continue;
        size_t pc = 0;
        try {
            while (pc < f.bytecode.size())
                pc += InstructionStride(
                    static_cast<OpCode>(f.bytecode[pc]));
        } catch (const std::exception&) {
            FAIL("unknown opcode at pc " + std::to_string(pc)
                + " in " + f.name);
            return;
        }
        CHECK(pc == f.bytecode.size(),
            "walk must land exactly on the end of " + f.name);
        walked = true;
    }
    CHECK(walked, "at least one function walked");
    PASS();
}

void run_debugger_linepc_tests()
{
    test_linepc_map_first_pc();
    test_linepc_map_same_line_multi_anchor();
    test_linepc_map_finally_duplicates();
    test_linepc_map_finally_single_two_copies();
    test_instruction_stride_exact_landing();
}
