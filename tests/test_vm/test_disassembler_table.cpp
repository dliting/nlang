// --- v0.13.22: the disassembler's per-opcode printer table ---
// DisassembleCode advances its cursor by InstructionStride and prints
// each instruction through the opcode's table row. Two properties
// follow, pinned here: (a) every instruction boundary of every
// function gets exactly one line naming the opcode at that offset, and
// (b) an opcode the old family switches forgot prints its operands
// like every other row — the eight static-slot opcodes (0.12.6) used
// to print "unknown_op" and leave the reader mid-instruction.
#include "test_debugger_common.h"
#include <cctype>
#include <cstdio>
#include <map>

using namespace nlang;

namespace {

//A class static field (the static-slot read/store, the class-init gate
//and its Done/Fail protocol) and a static local (the slot-init gate
//and its Done/Fail protocol): between them the eight opcodes no
//printer covered.
const char* kStaticSource =
    "class Cfg {\n"                                  //1
    "    public static int value = side() + 1;\n"   //2
    "}\n"                                            //3
    "int side() {\n"                                 //4
    "    return 40;\n"                               //5
    "}\n"                                            //6
    "int holder() {\n"                               //7
    "    static int x = side();\n"                   //8
    "    return x;\n"                                //9
    "}\n"                                            //10
    "int main() {\n"                                 //11
    "    Cfg.value = Cfg.value + 1;\n"               //12
    "    return holder();\n"                         //13
    "}\n";                                           //14

//The wide strides (8-byte immediates, five-word array records, string
//pairs) and the jump-shaped operands (switch/case, the defer tail copy).
const char* kWideSource =
    "void tick(int n) {\n"                                   //1
    "    int unused = n;\n"                                  //2
    "}\n"                                                    //3
    "int main() {\n"                                         //4
    "    double d = 1.5;\n"                                  //5
    "    long big = 1234567890123;\n"                        //6
    "    string s = \"ab\" + \"cd\";\n"                       //7
    "    int[] v = int[4];\n"                                //8
    "    v[2] = 9;\n"                                        //9
    "    int total = 0;\n"                                   //10
    "    defer tick(total);\n"                               //11
    "    switch (v[2]) {\n"                                  //12
    "        case 9: { total = total + 10; break; }\n"       //13
    "        default: { total = -1; break; }\n"              //14
    "    }\n"                                                //15
    "    return total;\n"                                    //16
    "}\n";                                                   //17

//Instruction boundaries a stride walk lands on.
std::vector<uint32_t> StrideOffsets(const CompiledFunction& fn) {
    std::vector<uint32_t> offsets;
    size_t pc = 0;
    while (pc < fn.bytecode.size()) {
        offsets.push_back(static_cast<uint32_t>(pc));
        pc += InstructionStride(static_cast<OpCode>(fn.bytecode[pc]));
    }
    return offsets;
}

//"0042: load_static dst=3 slot=0" -> "load_static dst=# slot=#":
//the offset column is dropped, every operand becomes '#', and a
//jump-shaped target ("->0021") becomes "->####" (table indices and
//code offsets shift with the source; the shape does not).
std::string ShapeOf(const std::string& text) {
    std::string shape;
    for (size_t i = 6; i < text.size();) {   //past "0042: "
        if (i + 1 < text.size() && text[i] == '-' && text[i + 1] == '>') {
            shape += "->####";
            i += 2;
            while (i < text.size()
                   && std::isxdigit(static_cast<unsigned char>(text[i])))
                ++i;
        } else if (std::isdigit(static_cast<unsigned char>(text[i]))) {
            shape += '#';
            while (i < text.size()
                   && std::isdigit(static_cast<unsigned char>(text[i])))
                ++i;
        } else {
            shape += text[i++];
        }
    }
    return shape;
}

//Build and disassemble `src`: every function's listing must carry one
//"offset: opcode" line per stride boundary. Returns the line shapes
//seen, by opcode name.
std::map<std::string, std::string> ListingShapes(const std::string& tag,
                                                 const char* src) {
    std::map<std::string, std::string> shapes;
    BuildOutcome b = buildSource(tag, src);
    if (!b.ok) {
        FAIL("build failed: " + b.diagnostics);
        return shapes;
    }
    CompiledModule mod = loadBuilt(tag);
    for (const CompiledFunction& fn : mod.functions) {
        if (fn.bytecode.empty())
            continue;   //native/stub
        const std::vector<uint32_t> offsets = StrideOffsets(fn);
        const std::vector<DisasmLine> lines = DisassembleCode(fn, mod);
        if (lines.size() != offsets.size()) {
            FAIL(fn.name + ": " + std::to_string(lines.size())
                 + " lines for " + std::to_string(offsets.size())
                 + " instructions");
            continue;
        }
        bool aligned = true;
        for (size_t i = 0; aligned && i < offsets.size(); ++i) {
            char head[32];
            std::snprintf(head, sizeof(head), "%04x: ", offsets[i]);
            const std::string name =
                OpCodeName(static_cast<OpCode>(fn.bytecode[offsets[i]]));
            const std::string want = head + name;
            if (lines[i].pc != offsets[i]
                || lines[i].text.compare(0, want.size(), want) != 0) {
                FAIL(fn.name + ": offset " + std::to_string(offsets[i])
                     + " prints [" + lines[i].text + "] (want opcode "
                     + name + ")");
                aligned = false;
            }
            shapes.emplace(name, ShapeOf(lines[i].text));
        }
    }
    return shapes;
}

} // namespace

//One line per instruction boundary, naming the opcode there (RED before
//the table: main held "unknown_op(...)" lines).
void TestListingFollowsStrideBoundaries() {
    TEST(listing_follows_stride_boundaries);
    ListingShapes("disasm_table_static", kStaticSource);
    ListingShapes("disasm_table_wide", kWideSource);
    PASS();
}

//The eight static-slot opcodes print their operands: slot read/store,
//the class-init gate with its absolute Done target and owner kind, the
//Done/Fail protocol pair of each state machine.
void TestStaticSlotOpcodesPrintOperands() {
    TEST(static_slot_opcodes_print_operands);
    const std::map<std::string, std::string> shapes =
        ListingShapes("disasm_table_pins", kStaticSource);
    struct Pin { const char* name; const char* shape; };
    const Pin pins[] = {
        {"load_static", "load_static dst=# slot=#"},
        {"store_static", "store_static slot=# src=#"},
        {"class_init_gate", "class_init_gate class=# ->#### kind=#"},
        {"class_init_done", "class_init_done class=# kind=#"},
        {"class_init_fail", "class_init_fail class=# kind=#"},
        {"slot_init_gate", "slot_init_gate slot=# ->####"},
        {"slot_init_done", "slot_init_done slot=#"},
        {"slot_init_fail", "slot_init_fail slot=#"},
    };
    for (const Pin& pin : pins) {
        const auto it = shapes.find(pin.name);
        CHECK(it != shapes.end(),
              std::string("the program prints no ") + pin.name + " line");
        CHECK(it->second == pin.shape,
              std::string(pin.name) + " prints [" + it->second
              + "] (want [" + pin.shape + "])");
    }
    PASS();
}

void run_disassembler_table_tests() {
    TestListingFollowsStrideBoundaries();
    TestStaticSlotOpcodesPrintOperands();
}
