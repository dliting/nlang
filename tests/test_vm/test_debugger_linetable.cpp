// --- v0.13.22: the per-function line table ---
// Source positions become function metadata: one (pc, line) record per
// statement start plus the synthetic intervals (exception handler
// entries, the finally rethrow, the catch filter trampolines), sorted
// by non-descending pc (docs/dev/debugger_position_metadata_design.md,
// §三 "行号表"). This TU pins the lookup rules, the record shape of
// the handler and loop forms the design names, the uncapped line, the
// wire round trip, the loader's and the linker's corrupt-image rejects
// and the stripped build's empty table. The statement anchors are
// still in the bytecode in this step: a numbered record must sit
// exactly where an OP_DebugInfo sits.
#include "test_debugger_common.h"
#include <nlang/core/LineTable.h>
#include <algorithm>

using namespace nlang;

namespace {

//Every handler entry the design names: the catch clause (line 19) and
//its `when` filter trampoline, the finally exception path (line 21)
//and its rethrow, the class initializer's failure handler (line 5)
//and the static local's failure handler (line 11).
const char* kHandlersSource =
    "int risky() {\n"                                   //1
    "    return 1;\n"                                   //2
    "}\n"                                               //3
    "class Cfg {\n"                                     //4
    "    public static int value = risky();\n"          //5
    "}\n"                                               //6
    "bool keep() {\n"                                   //7
    "    return true;\n"                                //8
    "}\n"                                               //9
    "int holder() {\n"                                  //10
    "    static int x = risky();\n"                     //11
    "    return x;\n"                                   //12
    "}\n"                                               //13
    "int main() {\n"                                    //14
    "    int r = 0;\n"                                  //15
    "    try {\n"                                       //16
    "        r = risky();\n"                            //17
    "    } catch (Exception e) when (keep()) {\n"       //18
    "        r = 2;\n"                                  //19
    "    } finally {\n"                                 //20
    "        r = 3;\n"                                  //21
    "    }\n"                                           //22
    "    return r + Cfg.value + holder();\n"            //23
    "}\n";                                              //24

const char* kForeachSource =
    "int loop(string s) {\n"                            //1
    "    int n = 0;\n"                                  //2
    "    foreach (char ch in s) {\n"                    //3
    "        n = n + 1;\n"                              //4
    "    }\n"                                           //5
    "    return n;\n"                                   //6
    "}\n";                                              //7

//The numbered records (line != 0) of `table`.
std::vector<LineTableEntry> Numbered(const std::vector<LineTableEntry>& table)
{
    std::vector<LineTableEntry> numbered;
    for (const LineTableEntry& e : table)
        if (e.line != 0)
            numbered.push_back(e);
    return numbered;
}

//The record lines in table order, e.g. "15 16 17 19 21 0 21 23 0".
std::string LinesOf(const std::vector<LineTableEntry>& table)
{
    std::string text;
    for (const LineTableEntry& e : table) {
        if (!text.empty())
            text += ' ';
        text += std::to_string(e.line);
    }
    return text;
}

//Instruction boundaries of `fn`, by stride walk.
std::vector<uint32_t> BoundariesOf(const CompiledFunction& fn)
{
    std::vector<uint32_t> offsets;
    size_t pc = 0;
    while (pc < fn.bytecode.size()) {
        offsets.push_back(static_cast<uint32_t>(pc));
        pc += InstructionStride(static_cast<OpCode>(fn.bytecode[pc]));
    }
    return offsets;
}

//Offsets of `fn`'s OP_Rethrow instructions.
std::vector<uint32_t> RethrowsOf(const CompiledFunction& fn)
{
    std::vector<uint32_t> offsets;
    for (uint32_t pc : BoundariesOf(fn))
        if (fn.bytecode[pc] == static_cast<uint8_t>(OpCode::OP_Rethrow))
            offsets.push_back(pc);
    return offsets;
}

bool HasRecordAt(const std::vector<LineTableEntry>& table, uint32_t pc)
{
    for (const LineTableEntry& e : table)
        if (e.pc == pc)
            return true;
    return false;
}

//The lines of the statement checkpoints and of the throw pauses, as
//the debugger is told them.
class LineHooks : public IDebugHooks {
public:
    std::vector<uint32_t> statements;
    std::vector<uint32_t> throws;
    void OnStatement(const DebugStopInfo& s, IVmDebugView&) override {
        statements.push_back(s.line);
    }
    void OnThrow(const DebugStopInfo& s, IVmDebugView&) override {
        throws.push_back(s.line);
    }
};

std::string Join(const std::vector<uint32_t>& values)
{
    std::string text;
    for (uint32_t v : values) {
        if (!text.empty())
            text += ' ';
        text += std::to_string(v);
    }
    return text;
}

//Write `mod` to <tag>.ncu in the scratch directory: the round trip's
//second half, and the forge step of the corrupt-image tests (they edit
//the loaded module first).
void StoreModule(const CompiledModule& mod, const std::string& tag)
{
    std::ofstream out(scratchDir() / (tag + ".ncu"), std::ios::binary);
    const bool written = WriteCompiledModule(out, mod, "");
    CHECK(written, "WriteCompiledModule refused the module");
}

//The plain loader's verdict on <tag>.ncu: the thrown text, or empty.
std::string LoadError(const std::string& tag)
{
    try {
        (void)ModuleLoader::Load((scratchDir() / (tag + ".ncu")).string());
    } catch (const std::exception& e) {
        return e.what();
    }
    return "";
}

//The linker's verdict on <tag>.ncu: the thrown text, or empty.
std::string LinkError(const std::string& tag)
{
    try {
        NcuLoader::Options loaderOpts;
        loaderOpts.searchDirs = {scratchDir().string(), STDLIB_DIR};
        NcuLoader::Result loaded = NcuLoader::LoadClosure(
            (scratchDir() / (tag + ".ncu")).string(), loaderOpts);
        (void)NcuLinker::Link(std::move(loaded.units), loaded.entryKey);
    } catch (const std::exception& e) {
        return e.what();
    }
    return "";
}

//Test-local anchor walk: the OP_DebugInfo operands name the statement
//starts the line table must mirror. (The production reader is the line
//table itself; Task 6 removes the instruction and this helper dies
//with it.)
struct TestAnchor { uint16_t line; uint32_t pc; };
std::vector<TestAnchor> AnchorsOf(const CompiledFunction& fn)
{
    std::vector<TestAnchor> out;
    const std::vector<uint8_t>& bc = fn.bytecode;
    size_t pc = 0;
    while (pc < bc.size()) {
        const auto op = static_cast<OpCode>(bc[pc]);
        if (op == OpCode::OP_DebugInfo && pc + 2 < bc.size()) {
            out.push_back({static_cast<uint16_t>(
                               bc[pc + 1] | (bc[pc + 2] << 8)),
                           static_cast<uint32_t>(pc)});
        }
        pc += InstructionStride(op);
    }
    return out;
}

} // namespace

//Before the first record an instruction has no position; a record
//covers the instructions up to the next record; a lone line=0 record
//opens a synthetic interval.
void TestLookupIntervals() {
    TEST(lookup_intervals);
    const std::vector<LineTableEntry> table = {{10, 3}, {20, 0}, {30, 5}};
    CHECK(!LookupLineTable(table, 0).hasRecord, "pc 0 has a position");
    CHECK(!LookupLineTable(table, 9).hasRecord, "pc 9 precedes the first record");
    LineTablePosition pos = LookupLineTable(table, 10);
    CHECK(pos.hasRecord && pos.intervalStart == 10 && pos.line == 3,
          "pc 10: interval 10, line 3");
    pos = LookupLineTable(table, 19);
    CHECK(pos.intervalStart == 10 && pos.line == 3,
          "pc 19 belongs to the interval of 10");
    pos = LookupLineTable(table, 25);
    CHECK(pos.intervalStart == 20 && pos.line == 0,
          "pc 25: the synthetic interval of 20");
    pos = LookupLineTable(table, 30);
    CHECK(pos.intervalStart == 30 && pos.line == 5, "pc 30: line 5");
    pos = LookupLineTable(table, 4000);
    CHECK(pos.intervalStart == 30 && pos.line == 5,
          "the last record covers the function's tail");
    PASS();
}

//Several records at one offset are one position, and its line is the
//last numbered record's: the multi-line `try {` and the block's first
//statement.
void TestLookupSharedOffset() {
    TEST(lookup_shared_offset);
    const std::vector<LineTableEntry> table = {{8, 5}, {8, 6}, {20, 7}};
    LineTablePosition pos = LookupLineTable(table, 8);
    CHECK(pos.hasRecord && pos.intervalStart == 8 && pos.line == 6,
          "the group's line is its last numbered record's");
    pos = LookupLineTable(table, 9);
    CHECK(pos.intervalStart == 8 && pos.line == 6,
          "the group's instructions report the same position");
    PASS();
}

//A breakpoint on a line binds to the offsets of that line's numbered
//records, deduped: the try line and the first statement's line share
//one position.
void TestOffsetsForLine() {
    TEST(offsets_for_line);
    const std::vector<LineTableEntry> table = {
        {8, 5}, {8, 6}, {20, 0}, {20, 6}, {30, 5}};
    CHECK(LineTableOffsetsForLine(table, 5)
              == std::vector<uint32_t>({8, 30}),
          "line 5 sits at the offsets 8 and 30");
    CHECK(LineTableOffsetsForLine(table, 6)
              == std::vector<uint32_t>({8, 20}),
          "line 6 sits at the offsets 8 and 20, once each");
    CHECK(LineTableOffsetsForLine(table, 0).empty(),
          "the synthetic line binds nothing");
    CHECK(LineTableOffsetsForLine(table, 4).empty(),
          "a line without records binds nothing");
    PASS();
}

//Every numbered record sits on an OP_DebugInfo and carries its line
//uncapped; every record, synthetic ones included, sits on an
//instruction boundary.
void TestRecordsMatchAnchors() {
    TEST(records_match_anchors);
    BuildOutcome b = buildSource("lt_handlers", kHandlersSource);
    CHECK(b.ok, b.diagnostics);
    CompiledModule mod = loadBuilt("lt_handlers");
    bool agreed = true;
    for (const CompiledFunction& fn : mod.functions) {
        if (fn.bytecode.empty())
            continue;   //native/stub
        const std::vector<TestAnchor> anchors = AnchorsOf(fn);
        const std::vector<LineTableEntry> numbered = Numbered(fn.lineTable);
        if (anchors.size() != numbered.size()) {
            FAIL(fn.name + ": " + std::to_string(numbered.size())
                 + " numbered records for " + std::to_string(anchors.size())
                 + " statement anchors");
            agreed = false;
            continue;
        }
        const std::vector<uint32_t> boundaries = BoundariesOf(fn);
        for (size_t i = 0; i < numbered.size(); ++i) {
            if (anchors[i].pc != numbered[i].pc
                || anchors[i].line != (numbered[i].line & 0xFFFFu)) {
                FAIL(fn.name + ": record " + std::to_string(i) + " is (pc "
                     + std::to_string(numbered[i].pc) + ", line "
                     + std::to_string(numbered[i].line) + "), the anchor (pc "
                     + std::to_string(anchors[i].pc) + ", line "
                     + std::to_string(anchors[i].line) + ")");
                agreed = false;
            }
        }
        for (const LineTableEntry& e : fn.lineTable) {
            if (!std::binary_search(boundaries.begin(), boundaries.end(),
                                    e.pc)) {
                FAIL(fn.name + ": record (pc " + std::to_string(e.pc)
                     + ") is not on an instruction boundary");
                agreed = false;
            }
        }
    }
    CHECK(agreed, "the line table and the statement anchors diverged");
    PASS();
}

//main of kHandlersSource. The try statement and its first statement
//each keep a record; a handler entry that is a statement start uses
//that statement's record (the catch clause, the finally exception
//path); the rethrow and the filter trampoline open synthetic
//intervals; the normal finally copy keeps its own record.
void TestHandlerShape() {
    TEST(handler_shape);
    BuildOutcome b = buildSource("lt_handlers", kHandlersSource);
    CHECK(b.ok, b.diagnostics);
    CompiledModule mod = loadBuilt("lt_handlers");
    const int mainIdx = mod.FindFunction("lt_handlers.main");
    REQUIRE(mainIdx >= 0);
    const CompiledFunction& fn = mod.functions[mainIdx];
    REQUIRE(fn.lineTable.size() == 9);
    const std::string want = "15 16 17 19 21 0 21 23 0";
    CHECK(LinesOf(fn.lineTable) == want,
          "main's records are [" + LinesOf(fn.lineTable) + "] (want ["
          + want + "])");
    bool ordered = true;
    for (size_t i = 1; i < fn.lineTable.size(); ++i)
        ordered = ordered && fn.lineTable[i - 1].pc < fn.lineTable[i].pc;
    CHECK(ordered, "main's records ascend by pc");
    const int holderIdx = mod.FindFunction("lt_handlers.holder");
    REQUIRE(holderIdx >= 0);
    const std::string holderWant = "11 0 12";
    CHECK(LinesOf(mod.functions[holderIdx].lineTable) == holderWant,
          "holder's records are ["
          + LinesOf(mod.functions[holderIdx].lineTable) + "] (want ["
          + holderWant + "])");
    PASS();
}

//Every exception handler entry and every catch filter trampoline has
//a record at its offset, whichever of the four handler kinds it is.
void TestHandlerEntriesHaveRecords() {
    TEST(handler_entries_have_records);
    BuildOutcome b = buildSource("lt_handlers", kHandlersSource);
    CHECK(b.ok, b.diagnostics);
    CompiledModule mod = loadBuilt("lt_handlers");
    size_t handlers = 0, filters = 0;
    bool covered = true;
    for (const CompiledFunction& fn : mod.functions) {
        for (const TryBlock& tb : fn.tryBlocks) {
            ++handlers;
            if (tb.filterPc != 0)
                ++filters;
            if (!HasRecordAt(fn.lineTable, tb.handlerPc)) {
                FAIL(fn.name + ": no record at the handler entry pc "
                     + std::to_string(tb.handlerPc));
                covered = false;
            }
            if (tb.filterPc != 0
                && !HasRecordAt(fn.lineTable, tb.filterPc)) {
                FAIL(fn.name + ": no record at the filter trampoline pc "
                     + std::to_string(tb.filterPc));
                covered = false;
            }
        }
    }
    CHECK(handlers == 4, "the sample holds four handlers (found "
          + std::to_string(handlers) + ")");
    CHECK(filters == 1, "the sample holds one catch filter (found "
          + std::to_string(filters) + ")");
    CHECK(covered, "a handler entry has no record");
    PASS();
}

//The finally exception path ends in a rethrow that no statement owns:
//a line=0 record separates it from the finally body's last statement.
void TestRethrowSeparated() {
    TEST(rethrow_separated);
    BuildOutcome b = buildSource("lt_handlers", kHandlersSource);
    CHECK(b.ok, b.diagnostics);
    CompiledModule mod = loadBuilt("lt_handlers");
    const int mainIdx = mod.FindFunction("lt_handlers.main");
    REQUIRE(mainIdx >= 0);
    const CompiledFunction& fn = mod.functions[mainIdx];
    const std::vector<uint32_t> rethrows = RethrowsOf(fn);
    REQUIRE(rethrows.size() == 1);
    const LineTablePosition at = LookupLineTable(fn.lineTable, rethrows[0]);
    CHECK(at.hasRecord && at.intervalStart == rethrows[0] && at.line == 0,
          "the rethrow at pc " + std::to_string(rethrows[0])
          + " opens a synthetic interval");
    const LineTablePosition ahead =
        LookupLineTable(fn.lineTable, rethrows[0] - 1);
    CHECK(ahead.line == 21, "the instruction ahead of the rethrow is the "
          "finally statement's (line "
          + std::to_string(ahead.line) + ")");
    PASS();
}

//The foreach line keeps its entry record and gains one at the loop
//head, the back-edge's landing: the statement's own anchor sits at
//the entry only.
void TestForeachLoopHeadRecord() {
    TEST(foreach_loop_head_record);
    BuildOutcome b = buildSource("lt_foreach", kForeachSource);
    CHECK(b.ok, b.diagnostics);
    CompiledModule mod = loadBuilt("lt_foreach");
    const int idx = mod.FindFunction("lt_foreach.loop");
    REQUIRE(idx >= 0);
    const CompiledFunction& fn = mod.functions[idx];
    const std::vector<TestAnchor> anchors = AnchorsOf(fn);
    const std::vector<LineTableEntry> numbered = Numbered(fn.lineTable);
    REQUIRE(numbered.size() == anchors.size() + 1);
    std::vector<LineTableEntry> extra;
    size_t n = 0;
    bool agreed = true;
    for (const TestAnchor& anchor : anchors) {
        while (n < numbered.size() && numbered[n].pc != anchor.pc) {
            extra.push_back(numbered[n]);
            ++n;
        }
        agreed = agreed && n < numbered.size()
            && numbered[n].line == anchor.line;
        ++n;
    }
    for (; n < numbered.size(); ++n)
        extra.push_back(numbered[n]);
    CHECK(agreed, "the statement records sit on the statement anchors");
    REQUIRE(extra.size() == 1);
    CHECK(extra[0].line == 3, "the loop-head record's line is "
          + std::to_string(extra[0].line) + " (want the foreach line 3)");
    CHECK(fn.bytecode[extra[0].pc]
              == static_cast<uint8_t>(OpCode::OP_StrForeachStep),
          "the loop-head record sits on the string loop's head");
    PASS();
}

//The table rides the function record: a saved module loads back with
//every record intact.
void TestRoundTripKeepsTable() {
    TEST(round_trip_keeps_table);
    BuildOutcome b = buildSource("lt_handlers", kHandlersSource);
    CHECK(b.ok, b.diagnostics);
    CompiledModule mod = loadBuilt("lt_handlers");
    StoreModule(mod, "lt_roundtrip");
    const std::string error = LoadError("lt_roundtrip");
    CHECK(error.empty(), "the saved module failed to load: " + error);
    CompiledModule again = loadBuilt("lt_roundtrip");
    CHECK(again.functions.size() == mod.functions.size(),
          "the function table changed size");
    bool same = true;
    for (size_t i = 0; i < mod.functions.size() && i < again.functions.size();
         ++i) {
        if (again.functions[i].lineTable != mod.functions[i].lineTable)
            same = false;
    }
    CHECK(same, "a function's line table changed across the round trip");
    PASS();
}

//--no-debug-info: no records at all, as it strips every anchor; the
//default build keeps both.
void TestStripYieldsEmptyTable() {
    TEST(strip_yields_empty_table);
    const auto dir = scratchDir();
    const auto nPath = dir / "lt_strip.n";
    {
        std::ofstream out(nPath, std::ios::binary);
        out << kHandlersSource;
    }
    //Mirror buildSource (test_debugger_common.cpp) with the flag set.
    BuildParams params;
    params.m_SourceFiles.push_back(nPath.string());
    params.m_sOutputModule = "lt_strip";
    params.m_sOutputDir = dir.string();
    params.m_sTempDir = dir.string();
    params.m_sStdLibDir = STDLIB_DIR;
    params.m_bStripDebugInfo = true;   //the flag under test
    ListCompileLogger logger;
    ModuleBuilder builder(params, logger);
    REQUIRE(builder.BuildArtifacts()
            && std::filesystem::exists(dir / "lt_strip.ncu"));
    CompiledModule mod = ModuleLoader::Load((dir / "lt_strip.ncu").string());
    bool empty = true;
    for (const CompiledFunction& fn : mod.functions)
        empty = empty && fn.lineTable.empty();
    CHECK(empty, "a stripped artifact carries line table records");

    BuildOutcome plain = buildSource("lt_plain", kHandlersSource);
    CHECK(plain.ok, plain.diagnostics);
    CompiledModule modPlain = loadBuilt("lt_plain");
    const int mainIdx = modPlain.FindFunction("lt_plain.main");
    REQUIRE(mainIdx >= 0);
    CHECK(!modPlain.functions[mainIdx].lineTable.empty(),
          "the default build keeps its line table");
    PASS();
}

//A record behind an earlier one is a corrupt image: the loader
//refuses it and names the function and the record.
void TestLoaderRejectsDescending() {
    TEST(loader_rejects_descending);
    BuildOutcome b = buildSource("lt_descend", kHandlersSource);
    CHECK(b.ok, b.diagnostics);
    CompiledModule mod = loadBuilt("lt_descend");
    const int mainIdx = mod.FindFunction("lt_descend.main");
    REQUIRE(mainIdx >= 0 && mod.functions[mainIdx].lineTable.size() >= 2);
    std::vector<LineTableEntry>& table = mod.functions[mainIdx].lineTable;
    REQUIRE(table[0].pc < table[1].pc);
    std::swap(table[0], table[1]);
    StoreModule(mod, "lt_descend_forged");
    const std::string error = LoadError("lt_descend_forged");
    CHECK(error.find("Invalid module: line table entry 1 (pc ")
              != std::string::npos
              && error.find(") is descending or outside the bytecode in '"
                            "lt_descend.main'")
                  != std::string::npos,
          "the loader accepted a descending record (or misnamed it): "
          + error);
    PASS();
}

//A record past the bytecode is a corrupt image.
void TestLoaderRejectsPcBeyondBytecode() {
    TEST(loader_rejects_pc_beyond_bytecode);
    BuildOutcome b = buildSource("lt_beyond", kHandlersSource);
    CHECK(b.ok, b.diagnostics);
    CompiledModule mod = loadBuilt("lt_beyond");
    const int mainIdx = mod.FindFunction("lt_beyond.main");
    REQUIRE(mainIdx >= 0 && !mod.functions[mainIdx].lineTable.empty());
    CompiledFunction& fn = mod.functions[mainIdx];
    fn.lineTable.back().pc = static_cast<uint32_t>(fn.bytecode.size());
    StoreModule(mod, "lt_beyond_forged");
    const std::string error = LoadError("lt_beyond_forged");
    CHECK(error.find("Invalid module: line table entry ")
              != std::string::npos
              && error.find(") is descending or outside the bytecode in '"
                            "lt_beyond.main'")
                  != std::string::npos,
          "the loader accepted a record past the bytecode (or misnamed "
          "it): " + error);
    PASS();
}

//A record inside an instruction passes the loader's two checks; the
//linker's stride walk refuses it.
void TestLinkerRejectsOffBoundary() {
    TEST(linker_rejects_off_boundary);
    BuildOutcome b = buildSource("lt_offboundary", kHandlersSource);
    CHECK(b.ok, b.diagnostics);
    CompiledModule mod = loadBuilt("lt_offboundary");
    const int mainIdx = mod.FindFunction("lt_offboundary.main");
    REQUIRE(mainIdx >= 0 && mod.functions[mainIdx].lineTable.size() >= 2);
    CompiledFunction& fn = mod.functions[mainIdx];
    //The first record sits on main's first anchor (3 bytes): one byte
    //further is inside that instruction and still ahead of nothing.
    REQUIRE(fn.bytecode[fn.lineTable[0].pc]
            == static_cast<uint8_t>(OpCode::OP_DebugInfo));
    fn.lineTable[0].pc += 1;
    StoreModule(mod, "lt_offboundary_forged");
    const std::string error = LinkError("lt_offboundary_forged");
    CHECK(error.find("nlink: function 'lt_offboundary.main': line table "
                    "entry 0 (pc "
                    + std::to_string(fn.lineTable[0].pc)
                    + ") is not on an instruction boundary (corrupt image)")
              != std::string::npos,
          "the linker accepted a record off an instruction boundary (or "
          "misnamed it): " + error);
    PASS();
}

//A source past 65,535 lines. The records carry the true lines, and so
//does everything the VM reads from the table: the statement
//checkpoints, the throw pause and the uncaught backtrace. The anchor
//instruction wraps its operand to 16 bits — before the table that
//operand was the debugger's only line source, and the reports said 8
//and 9.
void TestLineBeyondSixteenBits() {
    TEST(line_beyond_sixteen_bits);
    const uint32_t bigLine = 65544;   //the line `int z = 0;` sits on
    std::string src(bigLine - 2, '\n');
    src += "int main() {\n    int z = 0;\n    return 1 / z;\n}\n";
    BuildOutcome b = buildSource("lt_big", src);
    CHECK(b.ok, b.diagnostics);
    CompiledModule mod = loadBuilt("lt_big");
    const int mainIdx = mod.FindFunction("lt_big.main");
    REQUIRE(mainIdx >= 0);
    const CompiledFunction& fn = mod.functions[mainIdx];
    const std::vector<LineTableEntry> numbered = Numbered(fn.lineTable);
    REQUIRE(numbered.size() == 2);
    CHECK(numbered[0].line == bigLine && numbered[1].line == bigLine + 1,
          "the records' lines are [" + Join({numbered[0].line,
          numbered[1].line}) + "] (want " + std::to_string(bigLine) + " "
          + std::to_string(bigLine + 1) + ")");
    const std::vector<TestAnchor> anchors = AnchorsOf(fn);
    REQUIRE(anchors.size() == 2);
    CHECK(anchors[0].line == 8 && anchors[1].line == 9,
          "the anchors wrap the lines to 8 and 9");
    LineHooks hooks;
    VmExecutor exec;
    exec.SetDebugHooks(&hooks);
    bool escaped = false;
    try {
        exec.Execute(mod);
    } catch (const std::exception&) {
        escaped = true;   //the division by zero leaves main uncaught
    }
    CHECK(escaped, "the division by zero escapes main");
    CHECK(hooks.statements.size() == 2 && hooks.statements[0] == bigLine
          && hooks.statements[1] == bigLine + 1,
          "statement lines [" + Join(hooks.statements) + "] (want "
          + std::to_string(bigLine) + " " + std::to_string(bigLine + 1)
          + ")");
    CHECK(hooks.throws.size() == 1 && hooks.throws[0] == bigLine + 1,
          "throw pause line [" + Join(hooks.throws) + "] (want "
          + std::to_string(bigLine + 1) + ")");
    const std::string frame = "lt_big.main (" + fn.sourceFile + ":"
        + std::to_string(bigLine + 1) + ")";
    CHECK(exec.Backtrace().find(frame) != std::string::npos,
          "backtrace [" + exec.Backtrace() + "] lacks " + frame);
    PASS();
}

void run_debugger_linetable_tests() {
    TestLookupIntervals();
    TestLookupSharedOffset();
    TestOffsetsForLine();
    TestRecordsMatchAnchors();
    TestHandlerShape();
    TestHandlerEntriesHaveRecords();
    TestRethrowSeparated();
    TestForeachLoopHeadRecord();
    TestRoundTripKeepsTable();
    TestStripYieldsEmptyTable();
    TestLoaderRejectsDescending();
    TestLoaderRejectsPcBeyondBytecode();
    TestLinkerRejectsOffBoundary();
    TestLineBeyondSixteenBits();
}
