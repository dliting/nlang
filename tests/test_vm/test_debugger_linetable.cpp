// --- v0.13.22: the per-function line table ---
// Source positions become function metadata: one (pc, line) record per
// statement start plus the synthetic intervals (exception handler
// entries, the finally rethrow, the catch filter trampolines), sorted
// by non-descending pc (docs/dev/debugger_position_metadata_design.md,
// §三 "行号表"). This TU pins the lookup rules, the record shape of
// the handler and loop forms the design names, the uncapped line, the
// wire round trip, the loader's and the linker's corrupt-image rejects
// and the stripped build's empty table. The table is all there is:
// the debug opcode is gone, so a numbered record is its statement's
// position and checkpoint outright.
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

//Every record, numbered and synthetic, sits on an instruction boundary
//with a non-descending pc. The table is its own ground truth now: the
//debug opcode is gone, so no bytecode marker remains to cross-check.
void TestRecordsOnBoundaries() {
    TEST(records_on_boundaries);
    BuildOutcome b = buildSource("lt_handlers", kHandlersSource);
    CHECK(b.ok, b.diagnostics);
    CompiledModule mod = loadBuilt("lt_handlers");
    bool agreed = true;
    for (const CompiledFunction& fn : mod.functions) {
        if (fn.bytecode.empty())
            continue;   //native/stub
        const std::vector<uint32_t> boundaries = BoundariesOf(fn);
        uint32_t prevPc = 0;
        for (const LineTableEntry& e : fn.lineTable) {
            if (!std::binary_search(boundaries.begin(), boundaries.end(),
                                    e.pc)) {
                FAIL(fn.name + ": record (pc " + std::to_string(e.pc)
                     + ") is not on an instruction boundary");
                agreed = false;
            }
            if (e.pc < prevPc) {
                FAIL(fn.name + ": record (pc " + std::to_string(e.pc)
                     + ") descends below the previous record");
                agreed = false;
            }
            prevPc = e.pc;
        }
    }
    CHECK(agreed, "a record left an instruction boundary or the pc order");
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
    //Pcs never descend; equal pcs are a group (the bare `try {` line
    //and its first statement open at one offset). Only a descent —
    //what the loader rejects — is corruption.
    bool ordered = true;
    for (size_t i = 1; i < fn.lineTable.size(); ++i)
        ordered = ordered && fn.lineTable[i - 1].pc <= fn.lineTable[i].pc;
    CHECK(ordered, "main's records descend by pc");
    int groupAt = -1;
    for (size_t i = 1; i < fn.lineTable.size(); ++i) {
        if (fn.lineTable[i - 1].pc == fn.lineTable[i].pc) {
            if (groupAt >= 0) { groupAt = -2; break; }
            groupAt = static_cast<int>(i);
        }
    }
    CHECK(groupAt == 2 && fn.lineTable[1].line == 16
              && fn.lineTable[2].line == 17,
          "the table's one equal-pc group is the try line 16 with its "
          "first statement 17");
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
//head, the back-edge's landing: the arrival check fires there on
//every iteration, and the head record sits on the loop's own step.
void TestForeachLoopHeadRecord() {
    TEST(foreach_loop_head_record);
    BuildOutcome b = buildSource("lt_foreach", kForeachSource);
    CHECK(b.ok, b.diagnostics);
    CompiledModule mod = loadBuilt("lt_foreach");
    const int idx = mod.FindFunction("lt_foreach.loop");
    REQUIRE(idx >= 0);
    const CompiledFunction& fn = mod.functions[idx];
    std::vector<LineTableEntry> head;
    for (const LineTableEntry& e : Numbered(fn.lineTable))
        if (e.line == 3)
            head.push_back(e);
    REQUIRE(head.size() == 2);
    CHECK(head[0].pc < head[1].pc, "the entry record precedes the loop "
          "head's record");
    CHECK(fn.bytecode[head[1].pc]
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

//--no-debug-info: no records at all, as it skips every statement
//record; the default build keeps the table.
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

//The stripped artifact's locals-view outcome (design §五's
//`--no-debug-info` row): a stop still happens — throw stops fire — but
//the empty table makes the frame position read 0, and a local joins
//the list only once that reached position passes its declaration
//offset. The formals (entry anchors) stay; so does the first body
//statement's local, whose slot opens at offset 0 before any
//instruction. The local declared behind that assignment never clears
//the bar on an empty table — while the default build's same stop
//shows all three.
void TestStrippedLocalsShowFormalsOnly() {
    TEST(stripped_locals_formals_only);
    class ThrowLocalsHooks : public IDebugHooks {
    public:
        bool captured = false;
        std::vector<std::string> names;
        void OnStatement(const DebugStopInfo&, IVmDebugView&) override {}
        void OnThrow(const DebugStopInfo& s, IVmDebugView& view) override {
            if (captured) return;   //the first stop is f's throw frame
            captured = true;
            for (const auto& l : view.FrameLocals(s.contextId, 0))
                if (!DebugSessionController::IsHiddenLocalName(l.name))
                    names.push_back(l.name);
        }
    };
    auto joinNames = [](const std::vector<std::string>& v) {
        std::string j;
        for (const auto& n : v) { if (!j.empty()) j += ", "; j += n; }
        return j;
    };
    const char* src =
        "int f(int p) {\n"                      //1
        "    int a = p + 1;\n"                  //2
        "    int q = a + 1;\n"                  //3
        "    throw Exception(\"strip\");\n"     //4
        "}\n"                                   //5
        "int main() {\n"                        //6
        "    return f(2);\n"                    //7
        "}\n";                                  //8
    const auto dir = scratchDir();
    const auto nPath = dir / "lt_strip_locals.n";
    {
        std::ofstream out(nPath, std::ios::binary);
        out << src;
    }
    BuildParams params;
    params.m_SourceFiles.push_back(nPath.string());
    params.m_sOutputModule = "lt_strip_locals";
    params.m_sOutputDir = dir.string();
    params.m_sTempDir = dir.string();
    params.m_sStdLibDir = STDLIB_DIR;
    params.m_bStripDebugInfo = true;
    ListCompileLogger logger;
    ModuleBuilder builder(params, logger);
    REQUIRE(builder.BuildArtifacts()
            && std::filesystem::exists(dir / "lt_strip_locals.ncu"));
    {
        CompiledModule mod =
            ModuleLoader::Load((dir / "lt_strip_locals.ncu").string());
        VmExecutor exec;
        ThrowLocalsHooks hooks;
        exec.SetDebugHooks(&hooks);
        try {
            exec.Execute(mod);   //the throw escapes: Execute rethrows
        } catch (const std::exception&) {
        }
        CHECK(hooks.captured, "a throw stop fires even with empty tables");
        CHECK(hooks.names.size() == 2 && hooks.names[0] == "p"
              && hooks.names[1] == "a",
              "the stripped frame lists the formal and the entry-offset"
              " local only (got: [" + joinNames(hooks.names) + "])");
    }
    BuildOutcome plain = buildSource("lt_plain_locals", src);
    CHECK(plain.ok, plain.diagnostics);
    {
        CompiledModule mod = loadBuilt("lt_plain_locals");
        VmExecutor exec;
        ThrowLocalsHooks hooks;
        exec.SetDebugHooks(&hooks);
        try {
            exec.Execute(mod);   //the throw escapes: Execute rethrows
        } catch (const std::exception&) {
        }
        CHECK(hooks.captured, "the default build stops on the throw too");
        bool hasP = false, hasQ = false;
        for (const auto& s : hooks.names) {
            hasP = hasP || s == "p";
            hasQ = hasQ || s == "q";
        }
        CHECK(hasP && hasQ, "the default build shows the formal and the"
              " body local the pause has passed (got: ["
              + joinNames(hooks.names) + "])");
    }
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
    //A numbered record sits on its statement's first instruction: one
    //byte further is inside that instruction whenever the instruction
    //is multi-byte. The forged pc stays between its neighbours, so
    //only the linker's stride walk can catch it.
    size_t forged = 0;
    bool multiByte = false;
    for (size_t i = 0; i < fn.lineTable.size(); ++i) {
        const uint32_t pc = fn.lineTable[i].pc;
        if (InstructionStride(static_cast<OpCode>(fn.bytecode[pc]))
                >= 2) {
            forged = i;
            multiByte = true;
            break;
        }
    }
    REQUIRE(multiByte);
    fn.lineTable[forged].pc += 1;
    StoreModule(mod, "lt_offboundary_forged");
    const std::string error = LinkError("lt_offboundary_forged");
    CHECK(error.find("nlink: function 'lt_offboundary.main': line table "
                    "entry " + std::to_string(forged) + " (pc "
                    + std::to_string(fn.lineTable[forged].pc)
                    + ") is not on an instruction boundary (corrupt image)")
              != std::string::npos,
          "the linker accepted a record off an instruction boundary (or "
          "misnamed it): " + error);
    PASS();
}

//A source past 65,535 lines. The records carry the true lines, and so
//does everything the VM reads from the table: the arrival check's
//statement stops, the throw pause and the uncaught backtrace. Before
//the table the anchor operand was the debugger's only line source,
//and it wrapped its operand to 16 bits: the reports said 8 and 9.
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
    TestRecordsOnBoundaries();
    TestHandlerShape();
    TestHandlerEntriesHaveRecords();
    TestRethrowSeparated();
    TestForeachLoopHeadRecord();
    TestRoundTripKeepsTable();
    TestStripYieldsEmptyTable();
    TestStrippedLocalsShowFormalsOnly();
    TestLoaderRejectsDescending();
    TestLoaderRejectsPcBeyondBytecode();
    TestLinkerRejectsOffBoundary();
    TestLineBeyondSixteenBits();
}
