//nlink unit tests: synthetic per-unit module images drive the load-time
//linker (peer merge by qualified name, placeholder-slot resolution,
//uniform operand remap) with no codegen and no I/O — the design's
//"先立后切" isolation (docs/dev/phase6_loader_design.md §7).
#include <nlang/core/BytecodeEmitter.h>
#include <nlang/core/BytecodeOps.h>
#include <nlang/core/BytecodeReader.h>
#include "NcuLinker.h"
#include "builder/SymbolSlots.hpp"
#include "nlang/core/CompiledModule.h"
#include <iostream>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

#ifdef _WIN32
#include <windows.h>
#endif

using namespace nlang;

static int g_pass = 0, g_fail = 0;

#define TEST(name) \
    do { \
        std::cerr << "  " << #name << " ... "; \
    } while(0)

#define PASS() \
    do { ++g_pass; std::cerr << "OK\n"; } while(0)

#define FAIL(msg) \
    do { ++g_fail; std::cerr << "FAIL: " << msg << "\n"; } while(0)

#define CHECK(cond, msg) \
    do { if (!(cond)) { FAIL(msg); return; } } while(0)

// --- helpers ---

static CompiledModule MakeUnit(const std::string& modulePath) {
    CompiledModule u;
    u.modulePath = modulePath;
    u.name = modulePath;
    return u;
}

static CompiledStruct MakeStruct(const std::string& name) {
    CompiledStruct s;
    s.name = name;
    return s;
}

static CompiledClass MakeClass(const std::string& name) {
    CompiledClass c;
    c.name = name;
    return c;  //empty constructorIndices = no ctor (v2.6)
}

static CompiledFunction MakeFunc(const std::string& name, uint32_t paramCount) {
    CompiledFunction f;
    f.name = name;
    f.paramCount = static_cast<uint16_t>(paramCount);
    return f;
}

static bool LinkThrows(std::vector<CompiledModule> units,
                       const std::string& entryKey, std::string* pMsg) {
    try {
        NcuLinker::Link(std::move(units), entryKey);
    } catch (const std::exception& e) {
        *pMsg = e.what();
        return true;
    }
    return false;
}

static bool Contains(const std::string& hay, const std::string& needle) {
    return hay.find(needle) != std::string::npos;
}

// --- peer merge across two units, one import of every table kind ---

static void test_link_two_units() {
    TEST(link_two_units);

    //lib: every imported symbol sits behind one extra own entry, so each
    //slot remap below is non-identity (slot N -> merged N+1).
    CompiledModule lib = MakeUnit("lib");
    lib.stringConstants = {"lib-str", "dv"};
    CompiledStruct point;
    point.name = "lib.Point";
    point.fieldCount = 1;
    point.fieldNames = {"x"};
    point.fieldTypeKinds = {RTK_Int32};
    point.fieldStructIndices = {0xFFFF};
    point.fieldClassIndices = {0xFFFF};
    //v2.6 dense invariant: one fieldDefaults entry per field
    //(default-constructed tag = RTK_Void = no default).
    point.fieldDefaults = {DefaultValueDesc{}};
    lib.structs.push_back(MakeStruct("lib.Point0"));  //own 0
    lib.structs.push_back(point);                     //own 1
    CompiledClass rec;
    rec.name = "lib.Rec";
    rec.fieldCount = 1;
    rec.fieldNames = {"v"};
    rec.fieldTypeKinds = {RTK_Int32};
    rec.fieldStructIndices = {0xFFFF};
    rec.fieldClassIndices = {0xFFFF};
    lib.classes.push_back(MakeClass("lib.Rec0"));     //own 0
    lib.classes.push_back(rec);                       //own 1
    lib.enumNames.push_back({"A0"});                  //own 0
    lib.enumKeys.push_back("lib.ColorA");
    lib.enumMethodIndices.push_back({});
    lib.enumMethodAccess.push_back({});
    lib.enumAccess.push_back(FA_Public);
    lib.enumNames.push_back({"Red", "Green"});        //own 1
    lib.enumKeys.push_back("lib.Color");
    lib.enumMethodIndices.push_back({});
    lib.enumMethodAccess.push_back({});
    lib.enumAccess.push_back(FA_Private);
    lib.functions.push_back(MakeFunc("lib.g", 0));    //own 0
    CompiledFunction lf = MakeFunc("lib.f", 1);       //own 1
    {
        BytecodeEmitter em;
        em.Emit(OpCode::OP_ConstString); em.EmitUint16(0);
        em.Emit(OpCode::OP_Return);
        lf.bytecode = em.TakeBytes();
    }
    lib.functions.push_back(std::move(lf));

    //app: own main + placeholder slots for every lib symbol. Bytecode uses
    //the REAL operand layouts (dst first, table index second — see
    //BytecodeOps.h); both operands of each instruction are asserted below.
    CompiledModule app = MakeUnit("app");
    app.stringConstants = {"app-str", "hello"};
    CompiledFunction mainf = MakeFunc("app.main", 0);
    {
        BytecodeEmitter em;
        em.Emit(OpCode::OP_ConstString); em.EmitUint16(0);
        em.Emit(OpCode::OP_CallStatic);    em.EmitUint16(1); em.EmitUint16(0);
        em.EmitUint16(0xFFFF);  //0.13.1a: descIdx operand (none here)
        em.EmitUint16(0xFFFF);  //v0.13.20: ownDescIdx operand (none here)
        em.Emit(OpCode::OP_New);         em.EmitUint16(2); em.EmitUint16(0);
        em.EmitUint16(0xFFFF);  //v0.13.1: descIdx operand (none here)
        em.Emit(OpCode::OP_AllocStruct); em.EmitUint16(3);
        em.EmitUint16(0); em.EmitUint16(1);
        em.EmitUint16(0xFFFF);  //v0.13.21: descIdx operand (none here)
        em.Emit(OpCode::OP_Enum_to_str); em.EmitUint16(0);
        em.Emit(OpCode::OP_Return);
        mainf.bytecode = em.TakeBytes();
    }
    app.functions.push_back(std::move(mainf));
    app.functions.push_back(MakeFunc("lib.f", 1));   //slot 1
    app.functionImports.push_back({"lib", "lib.f", 1});
    CompiledClass clsSlot;
    clsSlot.name = "lib.Rec";
    app.classes.push_back(std::move(clsSlot));       //slot 0
    app.classImports.push_back({"lib", "lib.Rec", 0});
    CompiledStruct stSlot;
    stSlot.name = "lib.Point";
    app.structs.push_back(std::move(stSlot));        //slot 0
    app.structImports.push_back({"lib", "lib.Point", 0});
    app.enumNames.push_back({});                     //slot 0: empty names
    app.enumKeys.push_back("lib.Color");
    app.enumMethodIndices.push_back({});
    app.enumMethodAccess.push_back({});
    app.enumAccess.push_back(FA_Public);
    app.enumImports.push_back({"lib", "lib.Color", 0});

    std::vector<CompiledModule> units;
    units.push_back(std::move(app));
    units.push_back(std::move(lib));
    CompiledModule merged = NcuLinker::Link(std::move(units), "app.main");

    CHECK(merged.modulePath == "app", "units[0] modulePath becomes identity");
    //Placeholder records are never copied; lib's real records land once
    //(merged: main + lib.g + lib.f; lib.Point0/lib.Rec0/lib.ColorA first).
    CHECK(merged.functions.size() == 3, "main + lib.g + lib.f only");
    CHECK(merged.functions[1].name == "lib.g"
       && merged.functions[2].name == "lib.f", "function merge order");
    CHECK(merged.classes.size() == 2 && merged.classes[1].name == "lib.Rec",
          "class table");
    CHECK(merged.structs.size() == 2
       && merged.structs[1].name == "lib.Point", "struct table");
    CHECK(merged.enumKeys.size() == 2 && merged.enumKeys[1] == "lib.Color",
          "enum table");
    CHECK(merged.enumNames[1].size() == 2
       && merged.enumNames[1][1] == "Green", "enum names merged");
    //v2.20: the type-level access table rides the merge (the provider's
    //row wins; the placeholder's default is never copied).
    CHECK(merged.enumAccess.size() == 2
       && merged.enumAccess[0] == FA_Public
       && merged.enumAccess[1] == FA_Private, "enum access merged");
    CHECK(merged.stringConstants.size() == 4, "string dedup union");
    CHECK(merged.stringConstants[2] == "lib-str", "lib strings appended");

    BytecodeReader rd(merged.functions[0].bytecode.data(),
                      merged.functions[0].bytecode.size());
    CHECK(rd.ReadOp() == OpCode::OP_ConstString && rd.ReadUint16() == 0,
          "own string stays 0");
    CHECK(rd.ReadOp() == OpCode::OP_CallStatic, "CallFunc opcode");
    CHECK(rd.ReadUint16() == 2, "function slot 1 -> merged lib.f at 2");
    rd.ReadUint16();   //callParamBase
    CHECK(rd.ReadUint16() == 0xFFFF, "descIdx sentinel untouched by remap");
    CHECK(rd.ReadUint16() == 0xFFFF, "ownDescIdx sentinel untouched by remap");
    CHECK(rd.ReadOp() == OpCode::OP_New, "New opcode");
    CHECK(rd.ReadUint16() == 2, "New dst operand untouched by remap");
    CHECK(rd.ReadUint16() == 1, "class slot 0 -> merged lib.Rec at 1");
    CHECK(rd.ReadUint16() == 0xFFFF, "descIdx sentinel untouched by remap");
    CHECK(rd.ReadOp() == OpCode::OP_AllocStruct, "AllocStruct opcode");
    CHECK(rd.ReadUint16() == 3, "AllocStruct dst operand untouched");
    CHECK(rd.ReadUint16() == 1, "struct slot 0 -> merged lib.Point at 1");
    CHECK(rd.ReadUint16() == 1, "fieldCount operand untouched");
    CHECK(rd.ReadUint16() == 0xFFFF, "AllocStruct descIdx sentinel untouched");
    CHECK(rd.ReadOp() == OpCode::OP_Enum_to_str && rd.ReadUint16() == 1,
          "enum slot 0 -> merged lib.Color at 1");
    CHECK(rd.ReadOp() == OpCode::OP_Return && rd.Eof(), "Return terminator");

    BytecodeReader rf(merged.functions[2].bytecode.data(),
                      merged.functions[2].bytecode.size());
    CHECK(rf.ReadOp() == OpCode::OP_ConstString && rf.ReadUint16() == 2,
          "lib's own string remapped into merged numbering");
    CHECK(merged.entryPoint == 0, "entryKey resolves to app.main");

    PASS();
}

//0.10.14 (v2.9): merging remaps enumMethodIndices through the unit's
//function map — the merged enum must point at the merged function
//record, not the producer-local index.
static void test_enum_method_index_remap_on_merge() {
    TEST(enum_method_index_remap_on_merge);
    CompiledModule lib = MakeUnit("lib");
    lib.enumNames.push_back({"Red", "Green"});
    lib.enumKeys.push_back("lib.Color");
    lib.enumMethodIndices.push_back({0});    //lib's own function 0
    lib.enumMethodAccess.push_back({0});
    lib.enumAccess.push_back(FA_Public);
    lib.functions.push_back(MakeFunc("lib.Color.rank", 1));  //own 0

    CompiledModule app = MakeUnit("app");
    app.functions.push_back(MakeFunc("app.main", 0));
    //The import record rides WITH its placeholder tail entry (the
    //table invariant test_link_two_units mirrors).
    app.functions.push_back(MakeFunc("lib.Color.rank", 1));  //slot 1
    app.functionImports.push_back({"lib", "lib.Color.rank", 1});
    app.enumNames.push_back({});             //placeholder enum slot
    app.enumKeys.push_back("lib.Color");
    app.enumImports.push_back({"lib", "lib.Color", 0});
    app.enumMethodIndices.push_back({});
    app.enumMethodAccess.push_back({});
    app.enumAccess.push_back(FA_Public);

    std::vector<CompiledModule> units;
    units.push_back(std::move(app));
    units.push_back(std::move(lib));
    CompiledModule merged = NcuLinker::Link(std::move(units), "app.main");

    int en = merged.FindEnum("lib.Color");
    CHECK(en >= 0, "merged enum present");
    CHECK(merged.enumMethodIndices[en].size() == 1, "method table merged");
    //Producer-local 0 must land on the merged record. app.main owns
    //merged index 0, so a missed remap reads the wrong name — the
    //assertion discriminates, it cannot pass on a stale index.
    uint16_t remapped = merged.enumMethodIndices[en][0];
    CHECK(remapped < merged.functions.size()
        && merged.functions[remapped].name == "lib.Color.rank",
        "method index remapped to the merged record");
    PASS();
}

// --- builtin class/stub dedup + method/ctor/super index remap ---

static void test_link_builtin_stub_dedup() {
    TEST(link_builtin_stub_dedup);
    //Both units register the Object builtin (identical class + intrinsic
    //method stub): the peer merge must dedup both and remap app.A's super,
    //method and constructor indices into merged numbering.
    CompiledModule app = MakeUnit("app");
    CompiledClass object = MakeClass("Object");
    CompiledFunction ts = MakeFunc("toString", 1);
    ts.intrinsicId = INTR_Object_toString;
    app.functions.push_back(std::move(ts));      //app function 0
    object.methodIndices = {0};
    app.classes.push_back(std::move(object));    //app class 0
    CompiledClass a = MakeClass("app.A");
    a.superClassIdx = 0;                          //app-local Object
    app.functions.push_back(MakeFunc("A", 0));   //app function 1 (ctor)
    a.methodIndices = {1};
    a.constructorIndices = {1};
    app.classes.push_back(std::move(a));         //app class 1
    app.functions.push_back(MakeFunc("app.main", 0));  //app function 2

    CompiledModule lib = MakeUnit("lib");
    CompiledClass libObject = MakeClass("Object");
    CompiledFunction libTs = MakeFunc("toString", 1);
    libTs.intrinsicId = INTR_Object_toString;
    lib.functions.push_back(std::move(libTs));   //lib function 0
    libObject.methodIndices = {0};
    lib.classes.push_back(std::move(libObject)); //lib class 0
    lib.functions.push_back(MakeFunc("lib.f", 0));  //lib function 1

    std::vector<CompiledModule> units;
    units.push_back(std::move(app));
    units.push_back(std::move(lib));
    CompiledModule merged = NcuLinker::Link(std::move(units), "app.main");

    CHECK(merged.classes.size() == 2, "lib's Object dedups onto app's");
    CHECK(merged.classes[1].name == "app.A", "class merge order");
    CHECK(merged.classes[1].superClassIdx == 0, "super remapped to merged Object");
    CHECK(merged.classes[0].methodIndices.size() == 1
        && merged.classes[0].methodIndices[0] == 0, "Object methodIndices");
    CHECK(merged.classes[1].methodIndices[0] == 1, "app.A method index");
    CHECK(merged.classes[1].constructorIndices.size() == 1
        && merged.classes[1].constructorIndices[0] == 1, "app.A ctor index");
    int stubCount = 0;
    for (const auto& f : merged.functions)
        if (f.name == "toString")
            ++stubCount;
    CHECK(stubCount == 1, "intrinsic stub deduped across units");
    CHECK(merged.functions.size() == 4,
          "toString + ctor + app.main + lib.f only");
    CHECK(merged.FindFunction("lib.f") == 3, "lib.f after the app block");

    PASS();
}

// --- unresolved imports are all reported in one throw ---

static void test_link_unresolved_all_at_once() {
    TEST(link_unresolved_all_at_once);
    CompiledModule app = MakeUnit("app");
    app.functions.push_back(MakeFunc("app.main", 0));
    //Slot 1: a symbol the claimed module could never provide; slot 2: a
    //module path that is not in the closure at all.
    app.functions.push_back(MakeFunc("nope.g", 0));   //slot 1
    app.functionImports.push_back({"nope", "nope.g", 0});
    app.functions.push_back(MakeFunc("ghost.x", 2));  //slot 2
    app.functionImports.push_back({"ghost", "ghost.x", 2});
    app.classes.push_back(MakeClass("nope.C"));
    app.classImports.push_back({"nope", "nope.C", 0});
    app.structs.push_back(MakeStruct("nope.S"));
    app.structImports.push_back({"nope", "nope.S", 0});
    app.enumNames.push_back({});
    app.enumKeys.push_back("nope.E");
    app.enumMethodIndices.push_back({});
    app.enumMethodAccess.push_back({});
    app.enumAccess.push_back(FA_Public);
    app.enumImports.push_back({"nope", "nope.E", 0});

    std::vector<CompiledModule> units;
    units.push_back(std::move(app));
    std::string msg;
    CHECK(LinkThrows(std::move(units), "", &msg),
          "an unresolved closure throws");
    CHECK(Contains(msg, "nope.g"), "diagnostic names the function");
    CHECK(Contains(msg, "nope.C"), "diagnostic names the class");
    CHECK(Contains(msg, "nope.S"), "diagnostic names the struct");
    CHECK(Contains(msg, "nope.E"), "diagnostic names the enum");
    CHECK(Contains(msg, "ghost"), "diagnostic names the missing module");
    CHECK(Contains(msg, "'app'"), "diagnostic names the referencing unit");
    CHECK(Contains(msg, "closure"), "missing-module wording");

    PASS();
}

// --- bare method keys with matching arity must be refused, not guessed ---

static void test_link_ambiguous_function_import() {
    TEST(link_ambiguous_function_import);
    //Two same-named same-arity records in lib (method-style bare keys):
    //(modulePath, name, paramCount) cannot pick one — refuse loudly.
    CompiledModule lib = MakeUnit("lib");
    lib.functions.push_back(MakeFunc("Add", 1));
    lib.functions.push_back(MakeFunc("Add", 1));
    CompiledModule app = MakeUnit("app");
    app.functions.push_back(MakeFunc("app.main", 0));
    app.functions.push_back(MakeFunc("Add", 1));   //slot 1
    app.functionImports.push_back({"lib", "Add", 1});

    std::vector<CompiledModule> units;
    units.push_back(std::move(app));
    units.push_back(std::move(lib));
    std::string msg;
    CHECK(LinkThrows(std::move(units), "", &msg), "ambiguous import throws");
    CHECK(Contains(msg, "ambiguous"), "diagnostic wording");
    CHECK(Contains(msg, "Add"), "diagnostic names the symbol");

    PASS();
}

// --- per-function metadata: defaultValues, tryBlocks, type descriptors ---

static void test_link_function_metadata_remap() {
    TEST(link_function_metadata_remap);
    CompiledModule lib = MakeUnit("lib");
    lib.stringConstants = {"dv"};
    lib.structs.push_back(MakeStruct("lib.S"));
    lib.structs.push_back(MakeStruct("lib.S2"));
    lib.classes.push_back(MakeClass("lib.Ex"));
    lib.classes.push_back(MakeClass("lib.Ex2"));
    //v0.13.20 Task 9: the catch row's instantiation-identity descriptor —
    //one static row, lib-local index 0, remapped through the merge below.
    lib.descriptorTable.push_back({"lib.Ex<int>", {}});
    CompiledFunction lf = MakeFunc("lib.f", 1);
    DefaultValueDesc dv;
    dv.tag = RTK_String;
    dv.stringIdx = 0;               //producer-side string index
    lf.defaultValues.push_back(dv);
    TryBlock tb;
    tb.typeIndices = {0, 1};      //lib.Ex + lib.Ex2 (lib-local indices)
    //Arm 0 rides the lib-local descriptor row (closed instantiation),
    //arm 1 is a plain class arm (the sentinel must survive remap).
    tb.armDescRowIdxs = {0, kInstDescNone};
    lf.tryBlocks.push_back(tb);
    ParamTypeDesc pd;
    pd.type.kind = RTK_Struct;
    pd.type.typeIdx = 1;            //lib.S2
    lf.paramTypeDescs.push_back(pd);
    lf.returnTypeDesc.kind = RTK_Class;
    lf.returnTypeDesc.typeIdx = 1;  //lib.Ex2
    lib.functions.push_back(std::move(lf));

    //app owns one struct + one class, so every lib index shifts by one —
    //the assertions below would pass trivially on identity remaps.
    CompiledModule app = MakeUnit("app");
    app.stringConstants = {"app-str"};
    app.structs.push_back(MakeStruct("app.PS"));
    app.classes.push_back(MakeClass("app.PC"));
    //Distinct spelling: app's row merges first (merged 0), so lib's
    //catch row must land at 1 — the assertion would pass trivially on
    //an identity remap.
    app.descriptorTable.push_back({"app.PC<long>", {}});
    app.functions.push_back(MakeFunc("app.main", 0));
    app.functions.push_back(MakeFunc("lib.f", 1));   //slot 1
    app.functionImports.push_back({"lib", "lib.f", 1});

    std::vector<CompiledModule> units;
    units.push_back(std::move(app));
    units.push_back(std::move(lib));
    CompiledModule merged = NcuLinker::Link(std::move(units), "");

    const CompiledFunction& f = merged.functions[1];
    CHECK(f.defaultValues[0].tag == RTK_String
       && f.defaultValues[0].stringIdx == 1,
          "defaultValues stringIdx remapped via the string table");
    CHECK(f.tryBlocks[0].typeIndices == std::vector<uint16_t>({1, 2}),
          "tryBlock typeIndices remapped arm by arm (lib.Ex lands at 1, "
          "lib.Ex2 at 2)");
    CHECK(f.tryBlocks[0].armDescRowIdxs == std::vector<uint16_t>({1, kInstDescNone}),
          "tryBlock armDescRowIdxs remapped arm by arm (lib.Ex<int> "
          "lands at 1, the plain arm keeps the sentinel)");
    CHECK(f.paramTypeDescs[0].type.typeIdx == 2,
          "param type descriptor remapped (lib.S2 lands at 2)");
    CHECK(f.returnTypeDesc.typeIdx == 2,
          "return type descriptor remapped (lib.Ex2 lands at 2)");
    CHECK(merged.entryPoint == -1, "empty entryKey => -1");

    PASS();
}

// --- array types: slot-referencing element indices dedup after remap ---

static void test_link_array_types_dedup() {
    TEST(link_array_types_dedup);
    //Both units express "array of lib.Point": lib's elemTypeIdx is an own
    //index, app's is a PLACEHOLDER slot. After slot resolution both must
    //land on one merged array-type entry. lib also owns int[] first, so
    //its Point[] operand (unit-local 1) remaps non-identity to merged 0.
    CompiledModule lib = MakeUnit("lib");
    lib.structs.push_back(MakeStruct("lib.Point"));
    CompiledArrayType intAt;
    intAt.elemKind = RTK_Int32;
    intAt.elemTypeIdx = 0xFFFF;
    lib.arrayTypes.push_back(intAt);                  //own 0
    CompiledArrayType at;
    at.elemKind = RTK_Struct;
    at.elemTypeIdx = 0;
    lib.arrayTypes.push_back(at);                     //own 1
    CompiledFunction lf = MakeFunc("lib.f", 0);
    {
        BytecodeEmitter em;
        //v0.13.1: five operands — dst, typeIdx, rank, dimsBase, descIdx
        //(0xFFFF: no element instantiation here).
        em.Emit(OpCode::OP_AllocArrayN);
        em.EmitUint16(2); em.EmitUint16(1); em.EmitUint16(1);
        em.EmitUint16(0); em.EmitUint16(0xFFFF);
        em.Emit(OpCode::OP_Return);
        lf.bytecode = em.TakeBytes();
    }
    lib.functions.push_back(std::move(lf));

    CompiledModule app = MakeUnit("app");
    app.structs.push_back(MakeStruct("lib.Point"));   //placeholder slot 0
    app.structImports.push_back({"lib", "lib.Point", 0});
    CompiledArrayType appAt;
    appAt.elemKind = RTK_Struct;
    appAt.elemTypeIdx = 0;                             //the slot index
    app.arrayTypes.push_back(appAt);
    CompiledFunction mainf = MakeFunc("app.main", 0);
    {
        BytecodeEmitter em;
        em.Emit(OpCode::OP_AllocArrayN);
        em.EmitUint16(1); em.EmitUint16(0); em.EmitUint16(1);
        em.EmitUint16(0); em.EmitUint16(0xFFFF);
        em.Emit(OpCode::OP_Return);
        mainf.bytecode = em.TakeBytes();
    }
    app.functions.push_back(std::move(mainf));

    std::vector<CompiledModule> units;
    units.push_back(std::move(app));
    units.push_back(std::move(lib));
    CompiledModule merged = NcuLinker::Link(std::move(units), "app.main");

    CHECK(merged.arrayTypes.size() == 2, "Point[] dedups; int[] survives");
    CHECK(merged.structs.size() == 1, "struct placeholder not copied");
    BytecodeReader r0(merged.functions[0].bytecode.data(),
                      merged.functions[0].bytecode.size());
    CHECK(r0.ReadOp() == OpCode::OP_AllocArrayN, "AllocArray opcode");
    CHECK(r0.ReadUint16() == 1, "app dst operand untouched");
    CHECK(r0.ReadUint16() == 0, "app array operand -> merged Point[] 0");
    BytecodeReader r1(merged.functions[1].bytecode.data(),
                      merged.functions[1].bytecode.size());
    CHECK(r1.ReadOp() == OpCode::OP_AllocArrayN, "AllocArray opcode");
    CHECK(r1.ReadUint16() == 2, "lib dst operand untouched");
    CHECK(r1.ReadUint16() == 0, "lib Point[] operand 1 -> merged 0");

    PASS();
}

// --- degenerate closure: one unit, no imports, identity remap ---

static void test_link_single_unit_identity() {
    TEST(link_single_unit_identity);
    CompiledModule u = MakeUnit("u");
    u.stringConstants = {"s"};
    CompiledFunction mainf = MakeFunc("u.main", 0);
    {
        BytecodeEmitter em;
        em.Emit(OpCode::OP_ConstString); em.EmitUint16(0);
        //v2.23: the handle's operand pair — funcIdx + descIdx (the
        //no-descriptor sentinel for a non-generic target).
        em.Emit(OpCode::OP_MakeFunc);    em.EmitUint16(1);
        em.EmitUint16(0xFFFF);
        em.Emit(OpCode::OP_Return);
        mainf.bytecode = em.TakeBytes();
    }
    u.functions.push_back(std::move(mainf));
    u.functions.push_back(MakeFunc("u.f", 0));

    std::vector<CompiledModule> units;
    units.push_back(std::move(u));
    CompiledModule merged = NcuLinker::Link(std::move(units), "u.main");

    CHECK(merged.functions.size() == 2, "records unchanged");
    CHECK(merged.entryPoint == 0, "entry resolved");
    BytecodeReader rd(merged.functions[0].bytecode.data(),
                      merged.functions[0].bytecode.size());
    CHECK(rd.ReadOp() == OpCode::OP_ConstString && rd.ReadUint16() == 0,
          "identity string operand");
    CHECK(rd.ReadOp() == OpCode::OP_MakeFunc && rd.ReadUint16() == 1,
          "identity function operand");
    CHECK(rd.ReadUint16() == 0xFFFF, "identity descIdx sentinel");
    CHECK(rd.ReadOp() == OpCode::OP_Return && rd.Eof(), "end of bytecode");

    PASS();
}

// --- lambda/closure plan Task 5 (review M5): the MakeFunc descIdx word
// is a descriptor-table operand — the remap walk must patch it like
// OP_CallStatic's trailing word, or a cross-NCU generic function value
// silently reads the wrong merged row. The producer unit (app) spells
// the instantiation row at its OWN index; the provider unit (lib) also
// carries the same spelling (its own call sites). lib merges first, so
// app's row index is non-identity after the merge — the single place a
// single-module roundtrip cannot catch.

static void test_link_makefunc_desc_remap() {
    TEST(link_makefunc_desc_remap);
    CompiledModule lib = MakeUnit("lib");
    lib.stringConstants = {"lib-str"};
    lib.functions.push_back(MakeFunc("lib.main", 0));   //own 0
    //Padding own function: without it lib.make lands at merged index 1
    //while the placeholder slot is also 1 — an accidental identity the
    //assertion could not distinguish from a missed remap.
    lib.functions.push_back(MakeFunc("lib.helper", 0)); //own 1
    CompiledFunction gf = MakeFunc("lib.make", 2);
    gf.isGeneric = true;
    gf.typeParamNames = {"T"};
    lib.functions.push_back(std::move(gf));             //own 2
    lib.descriptorTable.push_back({"lib.make<int>", {}});  //lib row 0

    CompiledModule app = MakeUnit("app");
    CompiledFunction mainf = MakeFunc("app.main", 0);
    {
        BytecodeEmitter em;
        //funcIdx = the import placeholder slot for lib.make (app slot
        //1); descIdx = app's OWN row for the instantiation spelling
        //(row 1, so the merged index is provably non-identity).
        em.Emit(OpCode::OP_MakeFunc); em.EmitUint16(1);
        em.EmitUint16(1);
        em.Emit(OpCode::OP_Return);
        mainf.bytecode = em.TakeBytes();
    }
    app.functions.push_back(std::move(mainf));           //slot 0
    app.functions.push_back(MakeFunc("lib.make", 2));    //slot 1 placeholder
    app.functionImports.push_back({"lib", "lib.make", 2});
    app.descriptorTable.push_back({"app.early<int>", {}});  //row 0
    app.descriptorTable.push_back({"lib.make<int>", {}});   //row 1

    std::vector<CompiledModule> units;
    units.push_back(std::move(lib));
    units.push_back(std::move(app));
    CompiledModule merged = NcuLinker::Link(std::move(units), "app.main");

    //Merged functions: lib.main=0, lib.helper=1, lib.make=2, app.main=3
    //(placeholders never copy). Merged descriptors: lib row 0 first,
    //then app's own row 0 — app's spelling row dedups into lib's, so
    //app's descIdx 1 must remap to 0.
    CHECK(merged.functions.size() == 4,
          "records: lib.main + lib.helper + lib.make + app.main");
    CHECK(merged.descriptorTable.size() == 2, "descriptor rows dedup");
    BytecodeReader rd(merged.functions[3].bytecode.data(),
                      merged.functions[3].bytecode.size());
    CHECK(rd.ReadOp() == OpCode::OP_MakeFunc, "opcode");
    const uint16_t funcIdx = rd.ReadUint16();
    const uint16_t descIdx = rd.ReadUint16();
    CHECK(rd.ReadOp() == OpCode::OP_Return && rd.Eof(), "end of bytecode");
    CHECK(funcIdx == 2, "funcIdx placeholder slot 1 -> merged lib.make at 2");
    CHECK(descIdx == 0, "descIdx app row 1 -> merged lib spelling row 0");

    PASS();
}

// --- input invariants: closure shape and slot-table consistency ---

static void test_link_input_invariants() {
    TEST(link_input_invariants);
    std::string msg;
    {
        CHECK(LinkThrows({}, "", &msg) && Contains(msg, "empty"),
              "empty closure refused");
    }
    {
        std::vector<CompiledModule> units;
        units.push_back(MakeUnit("dup"));
        units.push_back(MakeUnit("dup"));
        CHECK(LinkThrows(std::move(units), "", &msg) && Contains(msg, "duplicate"),
              "duplicate module path refused");
    }
    {
        std::vector<CompiledModule> units;
        units.push_back(MakeUnit(""));
        CHECK(LinkThrows(std::move(units), "", &msg)
                  && Contains(msg, "module path"),
              "unit without a module path refused");
    }
    {
        CompiledModule app = MakeUnit("app");
        app.functionImports.push_back({"x", "x.f", 0});
        std::vector<CompiledModule> units;
        units.push_back(std::move(app));
        CHECK(LinkThrows(std::move(units), "", &msg) && Contains(msg, "exceed"),
              "import section larger than its table refused");
    }
    {
        CompiledModule u = MakeUnit("u");
        u.functions.push_back(MakeFunc("u.main", 0));
        std::vector<CompiledModule> units;
        units.push_back(std::move(u));
        CHECK(LinkThrows(std::move(units), "u.gone", &msg)
                  && Contains(msg, "u.gone"),
              "dangling entry key refused");
    }

    PASS();
}

// --- cyclic closure: a imports from b while b imports from a ---

static void test_link_cyclic_closure() {
    TEST(link_cyclic_closure);
    //nlink merges only after every image is in hand (design section 4:
    //先全量装载、后统一合并), so a dependency cycle resolves naturally.
    //Each unit keeps an extra own function ahead of the imported target so
    //both call remaps below are non-identity.
    CompiledModule a = MakeUnit("a");
    a.functions.push_back(MakeFunc("a.main", 0));    //own 0
    a.functions.push_back(MakeFunc("a.helper", 0));  //own 1
    a.functions.push_back(MakeFunc("b.f", 0));       //slot 2
    a.functionImports.push_back({"b", "b.f", 0});
    {
        BytecodeEmitter em;
        em.Emit(OpCode::OP_CallStatic); em.EmitUint16(2); em.EmitUint16(0);
        em.EmitUint16(0xFFFF);   //0.13.1a: descIdx operand (none)
        em.EmitUint16(0xFFFF);   //v0.13.20: ownDescIdx operand (none)
        em.Emit(OpCode::OP_Return);
        a.functions[0].bytecode = em.TakeBytes();
    }

    CompiledModule b = MakeUnit("b");
    b.functions.push_back(MakeFunc("b.pre", 0));     //own 0
    b.functions.push_back(MakeFunc("b.f", 0));       //own 1
    b.functions.push_back(MakeFunc("a.helper", 0));  //slot 2
    b.functionImports.push_back({"a", "a.helper", 0});
    {
        BytecodeEmitter em;
        em.Emit(OpCode::OP_CallStatic); em.EmitUint16(2); em.EmitUint16(0);
        em.EmitUint16(0xFFFF);   //0.13.1a: descIdx operand (none)
        em.EmitUint16(0xFFFF);   //v0.13.20: ownDescIdx operand (none)
        em.Emit(OpCode::OP_Return);
        b.functions[1].bytecode = em.TakeBytes();
    }

    std::vector<CompiledModule> units;
    units.push_back(std::move(a));
    units.push_back(std::move(b));
    CompiledModule merged = NcuLinker::Link(std::move(units), "a.main");

    //merged: a.main=0, a.helper=1, b.pre=2, b.f=3.
    CHECK(merged.functions.size() == 4, "cycle merges all four functions");
    BytecodeReader r0(merged.functions[0].bytecode.data(),
                      merged.functions[0].bytecode.size());
    CHECK(r0.ReadOp() == OpCode::OP_CallStatic && r0.ReadUint16() == 3,
          "a.main's b.f slot 2 -> merged 3");
    BytecodeReader r3(merged.functions[3].bytecode.data(),
                      merged.functions[3].bytecode.size());
    CHECK(r3.ReadOp() == OpCode::OP_CallStatic && r3.ReadUint16() == 1,
          "b.f's a.helper slot 2 -> merged 1");

    PASS();
}

// --- producer contract: the slot key must include the target module path ---

static void test_function_slot_keyed_by_module() {
    TEST(function_slot_keyed_by_module);
    //FunctionSymbolSlot is the producer side of the placeholder-slot model.
    //Its dedup key must include the target module path: the same key text
    //(here the bare "run", as method-style records legally repeat across
    //packages) from two packages must occupy two slots — collapsing them
    //would bind the second caller to the first package's function.
    {
        CompiledModule app = MakeUnit("app");
        app.functions.push_back(MakeFunc("app.main", 0));
        const uint32_t gfxSlot = FunctionSymbolSlot(app, "gfx", "run", 1);
        const uint32_t ioSlot = FunctionSymbolSlot(app, "io", "run", 1);
        const uint32_t gfxAgain = FunctionSymbolSlot(app, "gfx", "run", 1);
        CHECK(gfxSlot != ioSlot, "same key text from two packages: two slots");
        CHECK(gfxAgain == gfxSlot, "same package + key dedups to one slot");
        CHECK(app.functionImports.size() == 2,
              "one import per distinct package");
        CHECK(app.functionImports[gfxSlot - 1].modulePath == "gfx"
           && app.functionImports[ioSlot - 1].modulePath == "io",
              "slot/import correspondence");
    }

    //The dedup key must also carry the owner-class key: the same bare
    //method name and arity exported by TWO classes of ONE package must
    //occupy two slots — collapsing them would bind the second caller
    //to the first class's method.
    {
        CompiledModule meth = MakeUnit("app");
        meth.functions.push_back(MakeFunc("app.main", 0));
        const uint32_t aSlot = FunctionSymbolSlot(meth, "lib", "add", 1, "lib.A");
        const uint32_t bSlot = FunctionSymbolSlot(meth, "lib", "add", 1, "lib.B");
        const uint32_t aAgain = FunctionSymbolSlot(meth, "lib", "add", 1, "lib.A");
        CHECK(aSlot != bSlot, "one package, two owner classes: two slots");
        CHECK(aAgain == aSlot, "same owner-class key dedups to one slot");
        CHECK(meth.functionImports.size() == 2,
              "one import per distinct owner-class key");
        CHECK(meth.functionImports[aSlot - 1].ownerClassKey == "lib.A"
           && meth.functionImports[bSlot - 1].ownerClassKey == "lib.B",
              "owner-class keys ride on their slot records");
    }

    //Link-level: cross-package functions are referenced by qualified name;
    //each slot must resolve into its own owning unit's region.
    CompiledModule app = MakeUnit("app");
    app.functions.push_back(MakeFunc("app.main", 0));
    const uint32_t gfxSlot = FunctionSymbolSlot(app, "gfx", "gfx.run", 1);
    const uint32_t ioSlot = FunctionSymbolSlot(app, "io", "io.run", 1);
    CompiledModule gfx = MakeUnit("gfx");
    gfx.functions.push_back(MakeFunc("gfx.util", 0));  //own 0
    gfx.functions.push_back(MakeFunc("gfx.run", 1));   //own 1
    CompiledModule io = MakeUnit("io");
    io.functions.push_back(MakeFunc("io.run", 1));
    {
        BytecodeEmitter em;
        em.Emit(OpCode::OP_CallStatic);
        em.EmitUint16(gfxSlot); em.EmitUint16(0); em.EmitUint16(0xFFFF);
        em.EmitUint16(0xFFFF);   //v0.13.20: ownDescIdx (none)
        em.Emit(OpCode::OP_CallStatic);
        em.EmitUint16(ioSlot); em.EmitUint16(0); em.EmitUint16(0xFFFF);
        em.EmitUint16(0xFFFF);   //v0.13.20: ownDescIdx (none)
        em.Emit(OpCode::OP_Return);
        app.functions[0].bytecode = em.TakeBytes();
    }

    std::vector<CompiledModule> units;
    units.push_back(std::move(app));
    units.push_back(std::move(gfx));
    units.push_back(std::move(io));
    CompiledModule merged = NcuLinker::Link(std::move(units), "app.main");

    //merged: app.main=0, gfx.util=1, gfx.run=2, io.run=3.
    BytecodeReader r0(merged.functions[0].bytecode.data(),
                      merged.functions[0].bytecode.size());
    CHECK(r0.ReadOp() == OpCode::OP_CallStatic && r0.ReadUint16() == 2,
          "gfx slot resolves into the gfx unit's own region");
    r0.ReadUint16();   //callParamBase
    r0.ReadUint16();   //descIdx sentinel
    r0.ReadUint16();   //ownDescIdx sentinel
    CHECK(r0.ReadOp() == OpCode::OP_CallStatic && r0.ReadUint16() == 3,
          "io slot resolves into the io unit's own region");
    CHECK(merged.functions[2].name == "gfx.run"
       && merged.functions[3].name == "io.run", "owning unit records");

    PASS();
}

// --- owner-keyed method/ctor imports resolve inside the owning class ---

static void test_link_owner_keyed_methods() {
    TEST(link_owner_keyed_methods);
    //Two classes in ONE unit each own add(int) — the same bare key and
    //arity the namespace-level scan must refuse. Owner-class keys
    //disambiguate; the ctor import resolves through its v2.6 ownerOrdinal
    //record into the owner's constructorIndices.
    CompiledModule lib = MakeUnit("lib");
    lib.functions.push_back(MakeFunc("add", 1));   //own 0 (lib.A.add)
    lib.functions.push_back(MakeFunc("A", 0));     //own 1 (lib.A ctor)
    lib.functions.push_back(MakeFunc("add", 1));   //own 2 (lib.B.add)
    lib.functions.push_back(MakeFunc("B", 0));     //own 3 (lib.B ctor)
    lib.functions.push_back(MakeFunc("lib.f", 0)); //own 4
    CompiledClass a = MakeClass("lib.A");
    a.methodIndices = {0};
    a.constructorIndices = {1};
    lib.classes.push_back(a);
    CompiledClass b = MakeClass("lib.B");
    b.methodIndices = {2};
    b.constructorIndices = {3};
    lib.classes.push_back(b);

    CompiledModule app = MakeUnit("app");
    CompiledFunction mainf = MakeFunc("app.main", 0);
    {
        BytecodeEmitter em;
        em.Emit(OpCode::OP_CallStatic); em.EmitUint16(1); em.EmitUint16(0);
        em.EmitUint16(0xFFFF); em.EmitUint16(0xFFFF);
        em.Emit(OpCode::OP_CallStatic); em.EmitUint16(2); em.EmitUint16(0);
        em.EmitUint16(0xFFFF); em.EmitUint16(0xFFFF);
        em.Emit(OpCode::OP_CallStatic); em.EmitUint16(3); em.EmitUint16(0);
        em.EmitUint16(0xFFFF); em.EmitUint16(0xFFFF);
        em.Emit(OpCode::OP_Return);
        mainf.bytecode = em.TakeBytes();
    }
    app.functions.push_back(std::move(mainf));     //own 0
    app.functions.push_back(MakeFunc("add", 1));   //slot 1
    app.functionImports.push_back({"lib", "add", 1, "lib.A", false, 1});
    app.functions.push_back(MakeFunc("add", 1));   //slot 2
    app.functionImports.push_back({"lib", "add", 1, "lib.B", false, 1});
    app.functions.push_back(MakeFunc("B", 0));     //slot 3 (ctor)
    //v2.6 ctor record: ownerKind 1 = class, ownerOrdinal 0 = lib.B's
    //constructorIndices[0] (function 3).
    app.functionImports.push_back({"lib", "B", 0, "lib.B", false, 1, 0});

    std::vector<CompiledModule> units;
    units.push_back(std::move(app));
    units.push_back(std::move(lib));
    CompiledModule merged = NcuLinker::Link(std::move(units), "app.main");

    //merged functions: app.main=0, addA=1, ctorA=2, addB=3, ctorB=4.
    BytecodeReader r0(merged.functions[0].bytecode.data(),
                      merged.functions[0].bytecode.size());
    CHECK(r0.ReadOp() == OpCode::OP_CallStatic && r0.ReadUint16() == 1,
          "lib.A.add slot 1 -> merged 1");
    r0.ReadUint16();   //callParamBase
    r0.ReadUint16();   //descIdx sentinel
    r0.ReadUint16();   //ownDescIdx sentinel
    CHECK(r0.ReadOp() == OpCode::OP_CallStatic && r0.ReadUint16() == 3,
          "lib.B.add slot 2 -> merged 3");
    r0.ReadUint16();   //callParamBase
    r0.ReadUint16();   //descIdx sentinel
    r0.ReadUint16();   //ownDescIdx sentinel
    CHECK(r0.ReadOp() == OpCode::OP_CallStatic && r0.ReadUint16() == 4,
          "lib.B ctor slot 3 -> merged 4 (ownerOrdinal path)");
    CHECK(merged.classes.size() == 2, "both classes merged");
    CHECK(merged.classes[0].methodIndices.size() == 1
       && merged.classes[0].methodIndices[0] == 1, "lib.A method remap");
    CHECK(merged.classes[0].constructorIndices.size() == 1
       && merged.classes[0].constructorIndices[0] == 2, "lib.A ctor remap");
    CHECK(merged.classes[1].methodIndices[0] == 3, "lib.B method remap");
    CHECK(merged.classes[1].constructorIndices.size() == 1
       && merged.classes[1].constructorIndices[0] == 4, "lib.B ctor remap");

    //An owner class missing from the owning unit is reported with the
    //owner key named.
    {
        CompiledModule libg = MakeUnit("lib");
        libg.functions.push_back(MakeFunc("lib.g", 0));
        CompiledModule app2 = MakeUnit("app2");
        app2.functions.push_back(MakeFunc("app2.main", 0));
        app2.functions.push_back(MakeFunc("add", 1));
        app2.functionImports.push_back({"lib", "add", 1, "lib.Ghost",
                                        false, 1});
        std::vector<CompiledModule> u2;
        u2.push_back(std::move(app2));
        u2.push_back(std::move(libg));
        std::string msg;
        CHECK(LinkThrows(std::move(u2), "", &msg), "owner-class miss throws");
        CHECK(Contains(msg, "lib.Ghost"),
              "diagnostic names the owner class");
    }

    //The class exists but no member matches the imported signature —
    //the diagnosis names the class and the arity mismatch (the
    //owner-class-found arm, distinct from the Ghost class-miss arm).
    {
        CompiledModule libs = MakeUnit("lib");
        libs.functions.push_back(MakeFunc("add", 1));   //lib.A.add(int)
        libs.functions.push_back(MakeFunc("A", 0));     //lib.A ctor
        CompiledClass a = MakeClass("lib.A");
        a.methodIndices = {0};
        a.constructorIndices = {1};
        libs.classes.push_back(a);
        CompiledModule app3 = MakeUnit("app3");
        app3.functions.push_back(MakeFunc("app3.main", 0));
        app3.functions.push_back(MakeFunc("add", 2));
        app3.functionImports.push_back({"lib", "add", 2, "lib.A",
                                        false, 1});
        std::vector<CompiledModule> u3;
        u3.push_back(std::move(app3));
        u3.push_back(std::move(libs));
        std::string msg;
        CHECK(LinkThrows(std::move(u3), "", &msg),
              "owner-class signature miss throws");
        CHECK(Contains(msg, "lib.A")
              && Contains(msg, "provides no member"),
              "diagnosis names the class and the signature miss");
    }

    PASS();
}

// --- v2.6 struct ctor metadata: slot resolve, default remap, corrupt rejects ---

static void test_link_struct_ctor_metadata() {
    TEST(link_struct_ctor_metadata);

    //Happy path: a struct ctor import (ownerKind 2, ownerOrdinal 0) resolves
    //through the owner's constructorIndices, and the struct's fieldDefaults
    //ride the merge with their producer-pool string indices remapped.
    {
        CompiledModule lib = MakeUnit("lib");
        lib.stringConstants = {"ctor-str", "default-tag"};
        lib.functions.push_back(MakeFunc("Vec", 1));  //own 0 (lib.Vec ctor)
        CompiledStruct vec;
        vec.name = "lib.Vec";
        vec.fieldCount = 1;
        vec.fieldNames = {"tag"};
        vec.fieldTypeKinds = {RTK_String};
        vec.fieldStructIndices = {0xFFFF};
        vec.fieldClassIndices = {0xFFFF};
        DefaultValueDesc dv;                    //RTK_String "default-tag"
        dv.tag = RTK_String;
        dv.stringIdx = 1;                       //lib-local pool index
        vec.fieldDefaults = {dv};
        vec.constructorIndices = {0};
        lib.structs.push_back(vec);

        CompiledModule app = MakeUnit("app");
        app.stringConstants = {"app-str"};
        CompiledFunction mainf = MakeFunc("app.main", 0);
        {
            BytecodeEmitter em;
            em.Emit(OpCode::OP_CallStatic); em.EmitUint16(1); em.EmitUint16(0);
            em.EmitUint16(0xFFFF); em.EmitUint16(0xFFFF);
            em.Emit(OpCode::OP_Return);
            mainf.bytecode = em.TakeBytes();
        }
        app.functions.push_back(std::move(mainf));  //own 0
        app.functions.push_back(MakeFunc("Vec", 1));  //slot 1 (ctor)
        //ownerKind 2 = struct, ownerOrdinal 0 = lib.Vec's ctor #0.
        app.functionImports.push_back({"lib", "Vec", 1, "lib.Vec",
                                       false, 2, 0});
        CompiledStruct stSlot;
        stSlot.name = "lib.Vec";
        app.structs.push_back(std::move(stSlot));   //slot 0 (placeholder)
        app.structImports.push_back({"lib", "lib.Vec", 0});

        std::vector<CompiledModule> units;
        units.push_back(std::move(app));
        units.push_back(std::move(lib));
        CompiledModule merged = NcuLinker::Link(std::move(units), "app.main");

        //merged functions: app.main=0, lib.Vec ctor=1.
        BytecodeReader r0(merged.functions[0].bytecode.data(),
                          merged.functions[0].bytecode.size());
        CHECK(r0.ReadOp() == OpCode::OP_CallStatic && r0.ReadUint16() == 1,
              "struct ctor slot resolves through ownerOrdinal");
        CHECK(merged.structs.size() == 1
           && merged.structs[0].constructorIndices.size() == 1
           && merged.structs[0].constructorIndices[0] == 1,
              "struct ctor index remapped into the merged table");
        //merged strings: app-str=0, ctor-str=1, default-tag=2.
        CHECK(merged.structs[0].fieldDefaults.size() == 1
           && merged.structs[0].fieldDefaults[0].tag == RTK_String
           && merged.structs[0].fieldDefaults[0].stringIdx == 2
           && merged.stringConstants.size() == 3
           && merged.stringConstants[2] == "default-tag",
              "field default string index remapped to the merged pool");
    }

    //Corrupt: a struct ctor index naming the import tail or past the own
    //function table cannot name a constructor.
    {
        CompiledModule lib = MakeUnit("lib");
        lib.functions.push_back(MakeFunc("Vec", 1));  //own 0 only
        CompiledStruct vec = MakeStruct("lib.Vec");
        vec.constructorIndices = {5};
        lib.structs.push_back(vec);
        CompiledModule app = MakeUnit("app");
        app.functions.push_back(MakeFunc("app.main", 0));
        std::vector<CompiledModule> units;
        units.push_back(std::move(app));
        units.push_back(std::move(lib));
        std::string msg;
        CHECK(LinkThrows(std::move(units), "app.main", &msg),
              "struct ctor index outside the own table throws");
        CHECK(Contains(msg, "constructor index 5")
           && Contains(msg, "corrupt image"),
              "diagnostic names the index and the corrupt-image cause");
    }

    //Corrupt: the fieldDefaults block is dense by contract — a short one
    //means the record was truncated or hand-mangled.
    {
        CompiledModule lib = MakeUnit("lib");
        lib.functions.push_back(MakeFunc("lib.g", 0));
        CompiledStruct vec = MakeStruct("lib.Vec");
        vec.fieldCount = 2;
        vec.fieldDefaults = {DefaultValueDesc{}};  //size 1 != fieldCount 2
        lib.structs.push_back(vec);
        CompiledModule app = MakeUnit("app");
        app.functions.push_back(MakeFunc("app.main", 0));
        std::vector<CompiledModule> units;
        units.push_back(std::move(app));
        units.push_back(std::move(lib));
        std::string msg;
        CHECK(LinkThrows(std::move(units), "app.main", &msg),
              "short fieldDefaults block throws");
        CHECK(Contains(msg, "fieldDefaults size 1 != fieldCount 2")
           && Contains(msg, "corrupt image"),
              "diagnostic names both counts and the corrupt-image cause");
    }

    //Malicious import record: ownerOrdinal beyond the owner's ctor list is
    //a signature miss on the found struct (not a missing unit) — the
    //diagnostic uses the struct wording.
    {
        CompiledModule lib = MakeUnit("lib");
        lib.functions.push_back(MakeFunc("Vec", 1));  //own 0 (the only ctor)
        CompiledStruct vec = MakeStruct("lib.Vec");
        vec.constructorIndices = {0};
        lib.structs.push_back(vec);
        CompiledModule app = MakeUnit("app");
        app.functions.push_back(MakeFunc("app.main", 0));
        app.functions.push_back(MakeFunc("Vec", 1));  //slot 1
        app.functionImports.push_back({"lib", "Vec", 1, "lib.Vec",
                                       false, 2, 1});  //ownerOrdinal 1: none
        std::vector<CompiledModule> units;
        units.push_back(std::move(app));
        units.push_back(std::move(lib));
        std::string msg;
        CHECK(LinkThrows(std::move(units), "app.main", &msg),
              "ownerOrdinal past the owner's ctor list throws");
        CHECK(Contains(msg, "struct 'lib.Vec'")
           && Contains(msg, "provides no member with that signature"),
              "diagnostic names the struct and the signature miss");
    }

    PASS();
}

// --- v2.7 interface instance signatures: cross-unit descriptor + default remap ---

static void test_link_interface_signature_remap() {
    TEST(link_interface_signature_remap);

    //lib: one class + one struct (the descriptor targets) and one
    //interface whose instance signature references both by UNIT-LOCAL
    //indices, with a pooled string default.
    CompiledModule lib = MakeUnit("lib");
    lib.stringConstants = {"greet-tag"};             //lib-local pool index 0
    lib.classes.push_back(MakeClass("lib.Widget"));  //own 0
    lib.structs.push_back(MakeStruct("lib.Point"));  //own 0
    CompiledInterface iface;
    iface.name = "lib.Greeter";
    CompiledInterfaceMethod sig;
    sig.name = "greet";
    sig.paramCount = 2;
    ParamTypeDesc clsParam;
    clsParam.type.kind = RTK_Class;
    clsParam.type.typeIdx = 0;                       //lib-local class 0
    ParamTypeDesc structParam;
    structParam.type.kind = RTK_Struct;
    structParam.type.typeIdx = 0;                    //lib-local struct 0
    structParam.flags = PTDF_Ref;
    sig.paramTypeDescs = {clsParam, structParam};
    sig.returnType.kind = RTK_Class;
    sig.returnType.typeIdx = 0;                      //lib-local class 0
    DefaultValueDesc dv;                             //RTK_String "greet-tag"
    dv.tag = RTK_String;
    dv.stringIdx = 0;                                //lib-local pool index
    sig.defaultValues = {dv, DefaultValueDesc{}};    //2nd slot: no default
    iface.instanceMethods.push_back(std::move(sig));
    lib.interfaces.push_back(std::move(iface));

    //app: its own class + string shift every lib index by one on merge,
    //so the class-channel remap is non-identity and genuinely pinned.
    CompiledModule app = MakeUnit("app");
    app.stringConstants = {"app-str"};
    app.classes.push_back(MakeClass("app.Host"));    //own 0 -> merged 0
    CompiledFunction mainf = MakeFunc("app.main", 0);
    {
        BytecodeEmitter em;
        em.Emit(OpCode::OP_Return);
        mainf.bytecode = em.TakeBytes();
    }
    app.functions.push_back(std::move(mainf));       //own 0

    std::vector<CompiledModule> units;
    units.push_back(std::move(app));
    units.push_back(std::move(lib));
    CompiledModule merged = NcuLinker::Link(std::move(units), "app.main");

    //merged classes: app.Host=0, lib.Widget=1; merged strings:
    //app-str=0, greet-tag=1. The signature's unit-local indices must
    //have been remapped through the lib unit's maps.
    CHECK(merged.interfaces.size() == 1
       && merged.interfaces[0].name == "lib.Greeter"
       && merged.interfaces[0].instanceMethods.size() == 1,
          "interface signature reaches the merged table");
    const CompiledInterfaceMethod& m =
        merged.interfaces[0].instanceMethods[0];
    CHECK(m.paramTypeDescs.size() == 2
       && m.paramTypeDescs[0].type.kind == RTK_Class
       && m.paramTypeDescs[0].type.typeIdx == 1,
          "class-typed formal remapped to the merged class table");
    CHECK(m.paramTypeDescs[1].type.kind == RTK_Struct
       && m.paramTypeDescs[1].type.typeIdx == 0
       && m.paramTypeDescs[1].flags == PTDF_Ref,
          "struct-typed formal remapped and its ref flag preserved");
    CHECK(m.returnType.kind == RTK_Class && m.returnType.typeIdx == 1,
          "class-typed return remapped to the merged class table");
    CHECK(m.defaultValues.size() == 2
       && m.defaultValues[0].tag == RTK_String
       && m.defaultValues[0].stringIdx == 1
       && merged.stringConstants.size() == 2
       && merged.stringConstants[1] == "greet-tag",
          "default string index remapped to the merged pool");
    CHECK(m.defaultValues[1].tag == RTK_Void,
          "the no-default slot stays RTK_Void through the remap");

    PASS();
}

//v0.13.14 (T8): an implements edge whose row index names no interface
//row of its own unit — the loader-side bounds pass refuses it first in
//the real pipeline, but the merge must never carry an unmappable row
//into the linked image silently either (the .at() remap doctrine: a
//miss is an upstream construction bug, so the map lookup throws). The
//clean control link first attributes the refusal to the forged edge,
//not to the minimal-unit shape. The exception text itself is the
//standard library's (implementation-defined); the VERDICT pinned here
//is the refusal.
static void test_link_implements_edge_oob_refused() {
    TEST(link_implements_edge_oob_refused);

    //lib: one interface (the non-empty map the remap doctrine needs) and
    //one class carrying the edge.
    auto makeLib = [](uint16_t edgeRow) {
        CompiledModule lib = MakeUnit("lib");
        lib.interfaces.push_back(CompiledInterface{});
        lib.interfaces.back().name = "lib.Shape";
        CompiledClass host = MakeClass("lib.Host");
        TypeDesc edge;
        edge.kind = RTK_Interface;
        edge.typeIdx = edgeRow;
        host.implementsEdges.push_back(edge);
        lib.classes.push_back(std::move(host));
        return lib;
    };

    //app: the entry function only — its empty tables keep every lib
    //index identity on merge, so the control isolates the edge itself.
    auto makeApp = []() {
        CompiledModule app = MakeUnit("app");
        CompiledFunction mainf = MakeFunc("app.main", 0);
        BytecodeEmitter em;
        em.Emit(OpCode::OP_Return);
        mainf.bytecode = em.TakeBytes();
        app.functions.push_back(std::move(mainf));
        return app;
    };

    //Control: the in-bounds edge (row 0 of one) links clean and lands
    //in the merged table with the remapped row.
    {
        std::vector<CompiledModule> units;
        units.push_back(makeApp());
        units.push_back(makeLib(0));
        CompiledModule merged = NcuLinker::Link(std::move(units), "app.main");
        const int hostIdx = merged.FindClass("lib.Host");
        CHECK(hostIdx >= 0, "the edge-carrying class reaches the merged image");
        CHECK(merged.classes[hostIdx].implementsEdges.size() == 1
           && merged.classes[hostIdx].implementsEdges[0].kind == RTK_Interface
           && merged.classes[hostIdx].implementsEdges[0].typeIdx == 0,
              "the in-bounds edge survives the merge remapped");
    }

    //Forged: row 5 names no lib interface — the remap must refuse the
    //link rather than carry the stale index into the merged image.
    {
        std::vector<CompiledModule> units;
        units.push_back(makeApp());
        units.push_back(makeLib(5));
        std::string msg;
        CHECK(LinkThrows(std::move(units), "app.main", &msg),
              "an implements edge past the unit's interface table is refused at the merge");
    }

    PASS();
}

//v2.27 (0.13.15): the generic-base edge rides the same recursive remap
//machine as the implements edges — the anchor row must land on the
//merged class table, and the erased superClassIdx link beside it must
//move with the same map (the loader's anchor==link verdict re-fires on
//the merged image). The clean control shifts both rows by the app's own
//class count; the forged arm names no row and is refused at the merge.
static void test_link_superclass_edge_remapped() {
    TEST(link_superclass_edge_remapped);

    //lib: the base template at unit-local row 0 and the subclass at row
    //1; the subclass's erased link and its edge anchor both name row 0
    //(the unit-local row space owns first, import placeholders tail).
    auto makeLib = [](uint16_t edgeRow) {
        CompiledModule lib = MakeUnit("lib");
        CompiledClass box = MakeClass("lib.Box");
        box.isTemplate = true;
        box.typeParamNames = {"T"};
        lib.classes.push_back(std::move(box));
        CompiledClass sub = MakeClass("lib.Sub");
        sub.superClassIdx = 0;
        TypeDesc edge;
        edge.kind = RTK_GenericClassInst;
        edge.typeIdx = edgeRow;
        edge.headSpelling = "lib.Box";
        edge.elems.push_back(TypeDesc{RTK_Int32});
        sub.superClassEdge = edge;
        lib.classes.push_back(std::move(sub));
        return lib;
    };

    //app: one own class shifts every lib class row by one on merge.
    auto makeApp = []() {
        CompiledModule app = MakeUnit("app");
        app.classes.push_back(MakeClass("app.Host"));
        CompiledFunction mainf = MakeFunc("app.main", 0);
        BytecodeEmitter em;
        em.Emit(OpCode::OP_Return);
        mainf.bytecode = em.TakeBytes();
        app.functions.push_back(std::move(mainf));
        return app;
    };

    //Control: in-bounds edge — lib's own rows 0/1 land at merged 1/2,
    //so both the erased link and the edge anchor must move 0→1.
    {
        std::vector<CompiledModule> units;
        units.push_back(makeApp());
        units.push_back(makeLib(0));
        CompiledModule merged = NcuLinker::Link(std::move(units), "app.main");
        const int boxIdx = merged.FindClass("lib.Box");
        const int subIdx = merged.FindClass("lib.Sub");
        CHECK(boxIdx == 1 && subIdx == 2,
              "lib rows land shifted by the app's own class count");
        CHECK(merged.classes[subIdx].superClassIdx == boxIdx,
              "the erased superclass link rides the merge map");
        const TypeDesc& edge = merged.classes[subIdx].superClassEdge;
        CHECK(edge.kind == RTK_GenericClassInst
           && edge.typeIdx == static_cast<uint16_t>(boxIdx)
           && edge.headSpelling == "lib.Box"
           && edge.elems.size() == 1
           && edge.elems[0].kind == RTK_Int32,
              "the generic-base edge survives the merge remapped");
    }

    //Forged: row 5 names no lib class — the remap must refuse the link
    //rather than carry the stale anchor into the merged image.
    {
        std::vector<CompiledModule> units;
        units.push_back(makeApp());
        units.push_back(makeLib(5));
        std::string msg;
        CHECK(LinkThrows(std::move(units), "app.main", &msg),
              "a base edge past the unit's class table is refused at the merge");
    }

    PASS();
}

//v2.29 (0.13.15): the TypeDesc constant pool merges remap-first and
//dedups by the REMAPPED row's wire bytes — the merge ORDER is the pin.
//Two raw-byte-identical rows that name different structs (each unit's
//local index 0) must stay two rows; two raw-byte-different rows that
//remap onto the same struct (app's import placeholder vs lib's own row)
//must collapse to one, and both units' OP_CheckCastFunc operands must
//land on it. The OP_CheckCastInterface operand rides the interface
//table's map like any other face reference (its v2.31 second word is
//the 0xFFFF bare-face skip here; real descriptor rows ride the
//descriptor map).
static void test_link_type_desc_constants_remapped() {
    TEST(link_type_desc_constants_remapped);

    //lib: two filler structs force the shared struct to local row 2, so
    //lib's pool row for it carries a leaf index that differs from app's
    //raw bytes for the same type. One rich face (the CheckCastInterface
    //target) and one function whose operands name both pool rows and
    //the face.
    auto makeLib = []() {
        CompiledModule lib = MakeUnit("lib");
        lib.structs.push_back(MakeStruct("lib.F"));      //own 0 -> merged 1
        lib.structs.push_back(MakeStruct("lib.G"));      //own 1 -> merged 2
        lib.structs.push_back(MakeStruct("lib.Point"));  //own 2 -> merged 3
        CompiledInterface face;
        face.name = "lib.Face";
        CompiledInterfaceMethod sig;
        sig.name = "hi";
        sig.paramCount = 0;
        sig.returnType.kind = RTK_Int32;
        face.instanceMethods.push_back(std::move(sig));
        lib.interfaces.push_back(std::move(face));      //own 0 -> merged 1
        TypeDesc leafF;        //names lib.F (unit-local struct 0)
        leafF.kind = RTK_Struct;
        leafF.typeIdx = 0;
        lib.typeDescConstants.push_back(leafF);          //pool row 0
        TypeDesc leafPoint;    //names lib.Point (unit-local struct 2)
        leafPoint.kind = RTK_Struct;
        leafPoint.typeIdx = 2;
        lib.typeDescConstants.push_back(leafPoint);      //pool row 1
        CompiledFunction f = MakeFunc("lib.f", 0);
        {
            BytecodeEmitter em;
            em.Emit(OpCode::OP_CheckCastFunc);      em.EmitUint16(0);
            em.Emit(OpCode::OP_CheckCastFunc);      em.EmitUint16(1);
            em.Emit(OpCode::OP_CheckCastInterface);
            em.EmitUint16(0);       //face row
            em.EmitUint16(0xFFFF);  //v2.31: the bare-face skip word
            em.Emit(OpCode::OP_Return);
            f.bytecode = em.TakeBytes();
        }
        lib.functions.push_back(std::move(f));
        return lib;
    };

    //app: its own struct shifts every lib struct row by one; its own
    //rich face shifts lib's face the same way. The import placeholder
    //for lib.Point names the same type lib's own row 2 does — through
    //a different local index, so only a remap-first dedup can see the
    //identity.
    auto makeApp = []() {
        CompiledModule app = MakeUnit("app");
        app.structs.push_back(MakeStruct("app.Point"));  //own 0 -> merged 0
        app.structs.push_back(MakeStruct("lib.Point"));  //import slot 1
        app.structImports.push_back({"lib", "lib.Point", 1});
        CompiledInterface ownFace;
        ownFace.name = "app.OwnFace";
        CompiledInterfaceMethod sig;
        sig.name = "hey";
        sig.paramCount = 0;
        sig.returnType.kind = RTK_Int32;
        ownFace.instanceMethods.push_back(std::move(sig));
        app.interfaces.push_back(std::move(ownFace));   //own 0 -> merged 0
        app.interfaces.push_back(CompiledInterface{}); //placeholder row 1
        app.interfaces.back().name = "lib.Face";        //rich-swapped in place
        TypeDesc leafOwn;      //names app.Point (unit-local struct 0)
        leafOwn.kind = RTK_Struct;
        leafOwn.typeIdx = 0;
        app.typeDescConstants.push_back(leafOwn);       //pool row 0
        TypeDesc leafImport;  //names lib.Point through the import slot
        leafImport.kind = RTK_Struct;
        leafImport.typeIdx = 1;
        app.typeDescConstants.push_back(leafImport);   //pool row 1
        CompiledFunction mainf = MakeFunc("app.main", 0);
        {
            BytecodeEmitter em;
            em.Emit(OpCode::OP_CheckCastFunc);      em.EmitUint16(0);
            em.Emit(OpCode::OP_CheckCastFunc);      em.EmitUint16(1);
            em.Emit(OpCode::OP_Return);
            mainf.bytecode = em.TakeBytes();
        }
        app.functions.push_back(std::move(mainf));
        return app;
    };

    std::vector<CompiledModule> units;
    units.push_back(makeApp());
    units.push_back(makeLib());
    CompiledModule merged = NcuLinker::Link(std::move(units), "app.main");

    //Struct merge order: app.Point 0, lib.F 1, lib.G 2, lib.Point 3
    //(the import slot never copies).
    CHECK(merged.structs.size() == 4, "import slot never copies");
    CHECK(merged.structs[3].name == "lib.Point", "shared struct lands once");

    //The pool: app row 0 ({Struct,0} -> merged 0 = app.Point) and lib
    //row 0 ({Struct,0} -> merged 1 = lib.F) spell byte-identical rows
    //that name DIFFERENT types — they must stay two rows. App row 1
    //({Struct,1} -> merged 3) and lib row 1 ({Struct,2} -> merged 3)
    //spell different bytes for the SAME type — they must collapse.
    CHECK(merged.typeDescConstants.size() == 3,
          "raw-identical rows naming different structs stay; same-type rows dedup");
    CHECK(merged.typeDescConstants[0].kind == RTK_Struct
       && merged.typeDescConstants[0].typeIdx == 0,
          "pool row 0 keeps app.Point");
    CHECK(merged.typeDescConstants[1].kind == RTK_Struct
       && merged.typeDescConstants[1].typeIdx == 3,
          "pool row 1 is the shared lib.Point leaf");
    CHECK(merged.typeDescConstants[2].kind == RTK_Struct
       && merged.typeDescConstants[2].typeIdx == 1,
          "pool row 2 is lib.F — the raw-identical stranger stays separate");

    //Interface merge: app's placeholder row is swapped in place, so the
    //rich lib.Face sits at merged 1 beside app.OwnFace at 0.
    CHECK(merged.interfaces.size() == 2
       && merged.interfaces[1].name == "lib.Face"
       && merged.interfaces[1].instanceMethods.size() == 1,
          "the rich provider row wins the placeholder slot in place");

    //app.main: pool operands keep their unit numbering (identity
    //merge), but the rows they name now carry merged struct leaves.
    BytecodeReader rm(merged.functions[0].bytecode.data(),
                      merged.functions[0].bytecode.size());
    CHECK(rm.ReadOp() == OpCode::OP_CheckCastFunc && rm.ReadUint16() == 0,
          "app pool row 0 stays merged row 0");
    CHECK(rm.ReadOp() == OpCode::OP_CheckCastFunc && rm.ReadUint16() == 1,
          "app pool row 1 stays merged row 1");
    CHECK(rm.ReadOp() == OpCode::OP_Return && rm.Eof(), "Return terminator");

    //lib.f: the dedup hit — lib's operand 1 must land on pool row 1
    //(app's row), not a fourth row; operand 0 lands on the stranger at
    //row 2; the face operand rides the interface map onto merged row 1.
    BytecodeReader rf(merged.functions[1].bytecode.data(),
                      merged.functions[1].bytecode.size());
    CHECK(rf.ReadOp() == OpCode::OP_CheckCastFunc && rf.ReadUint16() == 2,
          "lib pool row 0 remaps onto the stranger row 2");
    CHECK(rf.ReadOp() == OpCode::OP_CheckCastFunc && rf.ReadUint16() == 1,
          "lib pool row 1 dedups onto app's shared row 1");
    CHECK(rf.ReadOp() == OpCode::OP_CheckCastInterface
              && rf.ReadUint16() == 1 && rf.ReadUint16() == 0xFFFF,
          "lib face 0 remaps onto the merged placeholder row 1");
    CHECK(rf.ReadOp() == OpCode::OP_Return && rf.Eof(), "Return terminator");

    PASS();
}

//v0.13.16 Task 12 (D-4): a func-element array row references its
//signature's TypeDesc pool row, so the link pass must remap that pool
//reference through the unit's typeDescs map before the row-key dedup —
//the pool merge first, the array merge second (the mirror of the
//remap-first discipline the pool itself applies). Two units registering
//the same two signatures in OPPOSITE pool orders pin the remap: without
//the func arm each row would keep its raw producer index and the second
//unit's rows would pair with the wrong signatures while still deduping
//(the silent mispairing the inverted order exists to expose).
static void test_link_array_func_rows_remapped() {
    TEST(link_array_func_rows_remapped);

    //The two signatures: func<int,int> and func<int,string> (one param,
    //return last on the wire — TypeDesc.h's RTK_Func arm).
    auto sigIntInt = []() {
        TypeDesc sig;
        sig.kind = RTK_Func;
        sig.elems = {TypeDesc{RTK_Int32}, TypeDesc{RTK_Int32}};
        return sig;
    };
    auto sigIntString = []() {
        TypeDesc sig;
        sig.kind = RTK_Func;
        sig.elems = {TypeDesc{RTK_Int32}, TypeDesc{RTK_String}};
        return sig;
    };

    //app: pool order [int,string; int,int]; rows reference them raw;
    //main allocates from its own row 1 (the func<int,int> row).
    auto makeApp = [&]() {
        CompiledModule app = MakeUnit("app");
        app.typeDescConstants.push_back(sigIntString());  //pool row 0
        app.typeDescConstants.push_back(sigIntInt());    //pool row 1
        app.arrayTypes.push_back({RTK_Func, 0, 1});      //func<int,string>[]
        app.arrayTypes.push_back({RTK_Func, 1, 1});      //func<int,int>[]
        CompiledFunction mainf = MakeFunc("app.main", 0);
        {
            BytecodeEmitter em;
            em.Emit(OpCode::OP_AllocArrayN);
            em.EmitUint16(0);    //dst
            em.EmitUint16(1);    //type: app's func<int,int> row
            em.EmitUint16(1);    //rank
            em.EmitUint16(0);    //dimsBase
            em.EmitUint16(0xFFFF);   //no element descriptor
            em.Emit(OpCode::OP_Return);
            mainf.bytecode = em.TakeBytes();
        }
        app.functions.push_back(std::move(mainf));
        return app;
    };

    //lib: the OPPOSITE pool order [int,int; int,string] — its row 0 is
    //func<int,int>, whose merged pool index is 1, not 0.
    auto makeLib = [&]() {
        CompiledModule lib = MakeUnit("lib");
        lib.typeDescConstants.push_back(sigIntInt());    //pool row 0
        lib.typeDescConstants.push_back(sigIntString());  //pool row 1
        lib.arrayTypes.push_back({RTK_Func, 0, 1});      //func<int,int>[]
        lib.arrayTypes.push_back({RTK_Func, 1, 1});      //func<int,string>[]
        CompiledFunction f = MakeFunc("lib.f", 0);
        {
            BytecodeEmitter em;
            em.Emit(OpCode::OP_AllocArrayN);
            em.EmitUint16(0);    //dst
            em.EmitUint16(0);    //type: lib's func<int,int> row
            em.EmitUint16(1);    //rank
            em.EmitUint16(0);    //dimsBase
            em.EmitUint16(0xFFFF);   //no element descriptor
            em.Emit(OpCode::OP_Return);
            f.bytecode = em.TakeBytes();
        }
        lib.functions.push_back(std::move(f));
        return lib;
    };

    std::vector<CompiledModule> units;
    units.push_back(makeApp());
    units.push_back(makeLib());
    CompiledModule merged = NcuLinker::Link(std::move(units), "app.main");

    //The pool: byte-identical signatures across units collapse to one
    //row each, in app's order (app row 0 = func<int,string>, row 1 =
    //func<int,int>).
    CHECK(merged.typeDescConstants.size() == 2,
          "the two signatures dedup to two pool rows");
    CHECK(merged.typeDescConstants[0].kind == RTK_Func
              && merged.typeDescConstants[0].elems.size() == 2
              && merged.typeDescConstants[0].elems[1].kind == RTK_String,
          "merged pool row 0 is func<int,string>");
    CHECK(merged.typeDescConstants[1].kind == RTK_Func
              && merged.typeDescConstants[1].elems.size() == 2
              && merged.typeDescConstants[1].elems[1].kind == RTK_Int32,
          "merged pool row 1 is func<int,int>");

    //The array rows: app's two rows land first; lib's remap through the
    //pool map and fold onto them (no third or fourth row).
    CHECK(merged.arrayTypes.size() == 2,
          "the func array rows dedup across units");
    CHECK(merged.arrayTypes[0].elemKind == RTK_Func
              && merged.arrayTypes[0].elemTypeIdx == 0
              && merged.arrayTypes[0].rank == 1,
          "merged array row 0 references pool row 0 (func<int,string>)");
    CHECK(merged.arrayTypes[1].elemKind == RTK_Func
              && merged.arrayTypes[1].elemTypeIdx == 1
              && merged.arrayTypes[1].rank == 1,
          "merged array row 1 references pool row 1 (func<int,int>)");

    //app.main: the operand already addresses merged row 1.
    BytecodeReader rm(merged.functions[0].bytecode.data(),
                      merged.functions[0].bytecode.size());
    CHECK(rm.ReadOp() == OpCode::OP_AllocArrayN
              && rm.ReadUint16() == 0 && rm.ReadUint16() == 1,
          "app's func<int,int> operand stays merged row 1");

    //lib.f: the pin — lib's raw row 0 (func<int,int>) must land on
    //merged row 1, proving the elemTypeIdx remapped through the pool
    //map (a kept-raw 0 would silently allocate the func<int,string>
    //row instead).
    BytecodeReader rf(merged.functions[1].bytecode.data(),
                      merged.functions[1].bytecode.size());
    CHECK(rf.ReadOp() == OpCode::OP_AllocArrayN
              && rf.ReadUint16() == 0 && rf.ReadUint16() == 1,
          "lib's func<int,int> row remaps onto merged row 1");

    PASS();
}

//0.12.6 (v2.13): the lazy static-initialization channel — a class's
//staticInitFuncIdx (and an interface's reserved twin) addresses the
//merged FUNCTION table, and OP_ClassInitGate/Done/Fail carry a merged
//CLASS-table index as their first operand. Cross-unit merges shift both
//tables; a missed remap silently gates the wrong class or calls the
//wrong initializer record.
static void test_link_static_init_remap() {
    TEST(link_static_init_remap);

    //lib: $staticInit = own function 0, lib.f = own function 1; the
    //initializing class is own class 1 (a filler class forces the
    //class-channel remap non-identity too).
    CompiledModule lib = MakeUnit("lib");
    lib.functions.push_back(MakeFunc("$staticInit", 0)); //own 0
    CompiledFunction f = MakeFunc("lib.f", 0);            //own 1
    {
        BytecodeEmitter em;
        em.Emit(OpCode::OP_ClassInitGate); em.EmitUint16(1);
        em.EmitUint16(7); em.EmitUint16(0);   //donePc -> the Done below
        em.Emit(OpCode::OP_ClassInitDone); em.EmitUint16(1); em.EmitUint16(0);
        em.Emit(OpCode::OP_ClassInitFail); em.EmitUint16(1); em.EmitUint16(0);
        em.Emit(OpCode::OP_Return);
        f.bytecode = em.TakeBytes();
    }
    lib.functions.push_back(std::move(f));
    lib.classes.push_back(MakeClass("lib.Filler"));       //own 0
    CompiledClass cfg = MakeClass("lib.Cfg");             //own 1
    cfg.staticInitFuncIdx = 0;
    cfg.methodIndices = {1};
    lib.classes.push_back(cfg);
    CompiledInterface iface;
    iface.name = "lib.Iface";
    iface.staticMethodIndices = {1};
    iface.staticInitFuncIdx = 0;
    lib.interfaces.push_back(std::move(iface));

    //app: one own class and one own function ahead of the merge, so
    //every lib index shifts by one (functions) or one/two (classes).
    CompiledModule app = MakeUnit("app");
    app.classes.push_back(MakeClass("app.Host"));         //own 0 -> merged 0
    CompiledFunction mainf = MakeFunc("app.main", 0);
    {
        BytecodeEmitter em;
        em.Emit(OpCode::OP_Return);
        mainf.bytecode = em.TakeBytes();
    }
    app.functions.push_back(std::move(mainf));            //own 0

    std::vector<CompiledModule> units;
    units.push_back(std::move(app));
    units.push_back(std::move(lib));
    CompiledModule merged = NcuLinker::Link(std::move(units), "app.main");

    //merged classes: app.Host=0, lib.Filler=1, lib.Cfg=2; merged
    //functions: app.main=0, $staticInit=1, lib.f=2.
    CHECK(merged.classes.size() == 3 && merged.functions.size() == 3,
          "app+lib records merged");
    CHECK(merged.classes[2].name == "lib.Cfg"
       && merged.classes[2].staticInitFuncIdx == 1,
          "class staticInitFuncIdx remapped to the merged function table");
    CHECK(merged.interfaces.size() == 1
       && merged.interfaces[0].staticInitFuncIdx == 1
       && merged.interfaces[0].staticMethodIndices.size() == 1
       && merged.interfaces[0].staticMethodIndices[0] == 2,
          "interface initializer and static-method indices remapped");

    //The protocol opcodes inside lib.f (merged function 2) must address
    //the merged class table; donePc and kind are function-local and
    //stay untouched.
    BytecodeReader rd(merged.functions[2].bytecode.data(),
                      merged.functions[2].bytecode.size());
    CHECK(rd.ReadOp() == OpCode::OP_ClassInitGate
       && rd.ReadUint16() == 2,
          "gate classIdx remapped to the merged class table");
    CHECK(rd.ReadUint16() == 7, "gate donePc stays function-local");
    CHECK(rd.ReadUint16() == 0, "gate kind tag untouched");
    CHECK(rd.ReadOp() == OpCode::OP_ClassInitDone
       && rd.ReadUint16() == 2,
          "done classIdx remapped to the merged class table");
    rd.ReadUint16();
    CHECK(rd.ReadOp() == OpCode::OP_ClassInitFail
       && rd.ReadUint16() == 2,
          "fail classIdx remapped to the merged class table");
    rd.ReadUint16();
    CHECK(rd.ReadOp() == OpCode::OP_Return, "trailing return intact");

    PASS();
}

//0.12.6 Task 8 (v2.13): cross-unit static-slot placeholders — the
//consumer's import tail rides staticSlotImports (that table's own
//ownerKind domain: 0 = class owner, 1 = interface owner; ownerOrdinal =
//the producer's own slot row), and nlink resolves the tail to the
//producer's pushed row. A missed resolution leaves the LoadStatic/
//StoreStatic slot operand unmapped and the link throws; a wrong
//resolution lands on the filler row. The link-time merge itself stays
//cycle-tolerant (test_link_cyclic_closure above) — the D13 cycle ban
//lives in the compiler's import prelude, not here.
static void test_link_static_slot_import_remap() {
    TEST(link_static_slot_import_remap);

    //lib: own slot rows 0 (filler, so the resolution is non-identity)
    //and 1 ("value", owned by class lib.Util, initializer-backed).
    CompiledModule lib = MakeUnit("lib");
    CompiledStaticSlot pad;
    pad.name = "pad";
    pad.ownerKey = "lib.Filler";
    CompiledStaticSlot value;
    value.name = "value";
    value.ownerKey = "lib.Util";
    value.hasInitializer = 1;
    value.type.kind = RTK_Int32;
    lib.staticSlots.push_back(pad);                   //own 0
    lib.staticSlots.push_back(std::move(value));      //own 1
    lib.classes.push_back(MakeClass("lib.Filler"));
    lib.classes.push_back(MakeClass("lib.Util"));
    lib.functions.push_back(MakeFunc("$staticInit", 0));  //own 0
    CompiledFunction getf = MakeFunc("lib.get", 0);        //own 1
    {
        BytecodeEmitter em;
        em.Emit(OpCode::OP_LoadStatic); em.EmitUint16(1); em.EmitUint16(1);
        em.Emit(OpCode::OP_Return);
        getf.bytecode = em.TakeBytes();
    }
    lib.functions.push_back(std::move(getf));

    //app: no own slot rows, so the placeholder tail sits at index 0.
    //main loads AND stores through the placeholder — LoadStatic's slot
    //is the second operand, StoreStatic's the first (BytecodeOps.h) —
    //both must land on the producer's merged row 1.
    CompiledModule app = MakeUnit("app");
    CompiledFunction mainf = MakeFunc("app.main", 0);
    {
        BytecodeEmitter em;
        em.Emit(OpCode::OP_LoadStatic);  em.EmitUint16(0); em.EmitUint16(0);
        em.Emit(OpCode::OP_StoreStatic); em.EmitUint16(0); em.EmitUint16(0);
        em.Emit(OpCode::OP_Return);
        mainf.bytecode = em.TakeBytes();
    }
    app.functions.push_back(std::move(mainf));
    CompiledStaticSlot ph;   //placeholder tail row mirrors the target
    ph.name = "value";
    ph.ownerKey = "lib.Util";
    app.staticSlots.push_back(std::move(ph));
    //Brace order: modulePath, name, paramCount, ownerClassKey, isStatic,
    //ownerKind (this table's domain: 0 = class), ownerOrdinal (= the
    //producer's own row index of "value").
    app.staticSlotImports.push_back({"lib", "value", 0, "lib.Util",
                                     false, 0, 1});

    std::vector<CompiledModule> units;
    units.push_back(std::move(app));
    units.push_back(std::move(lib));
    CompiledModule merged = NcuLinker::Link(std::move(units), "app.main");

    //Producer rows push once (filler 0, value 1); the consumer's
    //placeholder row is never copied into the merged table.
    CHECK(merged.staticSlots.size() == 2
       && merged.staticSlots[1].name == "value"
       && merged.staticSlots[1].ownerKey == "lib.Util"
       && merged.staticSlots[1].hasInitializer == 1,
          "producer slot row survives the merge, placeholder dropped");

    BytecodeReader rd(merged.functions[0].bytecode.data(),
                      merged.functions[0].bytecode.size());
    CHECK(rd.ReadOp() == OpCode::OP_LoadStatic
       && rd.ReadUint16() == 0    //dst frame offset untouched
       && rd.ReadUint16() == 1,   //placeholder 0 -> producer row 1
          "LoadStatic slot operand resolved to the producer's row");
    CHECK(rd.ReadOp() == OpCode::OP_StoreStatic
       && rd.ReadUint16() == 1    //slot operand is the FIRST uint16
       && rd.ReadUint16() == 0,   //src frame offset untouched
          "StoreStatic slot operand resolved to the producer's row");
    CHECK(rd.ReadOp() == OpCode::OP_Return && rd.Eof(), "Return terminator");
    PASS();
}

//0.10.14: a namespace-branch import record with an ownerOrdinal
//single-selects the target record by index — two same-name same-arity
//candidates no longer collide (the old ambiguity error is gone). The
//remapped call operand pins WHICH record was chosen, not just "no
//error": a wrong single-select would land on the other merged index.
static void test_namespace_ordinal_single_select() {
    TEST(namespace_ordinal_single_select);
    CompiledModule lib = MakeUnit("lib");
    lib.functions.push_back(MakeFunc("lib.f", 1));  //own 0: int shape
    lib.functions.push_back(MakeFunc("lib.f", 1));  //own 1: float shape
    CompiledModule app = MakeUnit("app");
    CompiledFunction mainf = MakeFunc("app.main", 0);
    {
        BytecodeEmitter em;
        em.Emit(OpCode::OP_CallStatic); em.EmitUint16(1); em.EmitUint16(0);
        em.EmitUint16(0xFFFF); em.EmitUint16(0xFFFF);
        em.Emit(OpCode::OP_Return);
        mainf.bytecode = em.TakeBytes();
    }
    app.functions.push_back(std::move(mainf));       //own 0
    app.functions.push_back(MakeFunc("lib.f", 1));   //slot 1 (placeholder)
    //The record names the SECOND candidate (producer index 1).
    app.functionImports.push_back({"lib", "lib.f", 1, "", false, 0, 1});
    std::vector<CompiledModule> units;
    units.push_back(std::move(app));
    units.push_back(std::move(lib));
    CompiledModule merged = NcuLinker::Link(std::move(units), "app.main");
    CHECK(merged.functions.size() == 3, "main + both lib.f records");
    //Merged layout: app.main=0, lib own 0->1, lib own 1->2. The slot
    //operand must have been remapped to 2 (the ordinal-1 record).
    BytecodeReader rd(merged.functions[0].bytecode.data(),
                      merged.functions[0].bytecode.size());
    CHECK(rd.ReadOp() == OpCode::OP_CallStatic, "CallFunc opcode");
    CHECK(rd.ReadUint16() == 2, "ordinal 1 -> merged record of producer 1");
    PASS();
}

//0.10.14 (Review Focus #1): a stale consumer record whose ordinal
//points at a drifted signature reports a named error, never a silent
//mislink.
static void test_namespace_ordinal_recheck_mismatch() {
    TEST(namespace_ordinal_recheck_mismatch);
    CompiledModule lib = MakeUnit("lib");
    lib.functions.push_back(MakeFunc("lib.g", 2));  //ordinal 0 exists,
                                                    //arity differs
    CompiledModule app = MakeUnit("app");
    app.functions.push_back(MakeFunc("app.main", 0));
    app.functions.push_back(MakeFunc("lib.g", 1));  //slot 1
    app.functionImports.push_back({"lib", "lib.g", 1, "", false, 0, 0});
    std::vector<CompiledModule> units;
    units.push_back(std::move(app));
    units.push_back(std::move(lib));
    std::string msg;
    CHECK(LinkThrows(std::move(units), "", &msg),
          "a drifted ordinal throws");
    CHECK(Contains(msg, "does not match its record"),
          "named stale-artifact diagnostic");
    CHECK(Contains(msg, "lib.g"), "diagnostic names the import");
    PASS();
}

//0.10.14: the 0xFFFF fallback keeps today's scan semantics — a single
//match still links through the scan.
static void test_namespace_fallback_scan_unchanged() {
    TEST(namespace_fallback_scan_unchanged);
    CompiledModule lib = MakeUnit("lib");
    lib.functions.push_back(MakeFunc("lib.h", 1));
    CompiledModule app = MakeUnit("app");
    app.functions.push_back(MakeFunc("app.main", 0));
    app.functions.push_back(MakeFunc("lib.h", 1));  //slot 1
    //0xFFFF ordinal: the legacy scan path stays live.
    app.functionImports.push_back(
        {"lib", "lib.h", 1, "", false, 0, 0xFFFF});
    std::vector<CompiledModule> units;
    units.push_back(std::move(app));
    units.push_back(std::move(lib));
    CompiledModule merged = NcuLinker::Link(std::move(units), "app.main");
    CHECK(merged.functions.size() == 2, "main + lib.h");
    PASS();
}

//0.10.14 (Review Focus #5): two same-arity overload records with
//distinct ordinals coexist and each resolves to its own callee (the
//dedup key already carries ownerOrdinal — no collapse).
static void test_two_namespace_records_same_arity() {
    TEST(two_namespace_records_same_arity);
    CompiledModule lib = MakeUnit("lib");
    lib.functions.push_back(MakeFunc("lib.k", 1));  //own 0
    lib.functions.push_back(MakeFunc("lib.k", 1));  //own 1
    CompiledModule app = MakeUnit("app");
    CompiledFunction mainf = MakeFunc("app.main", 0);
    {
        BytecodeEmitter em;
        em.Emit(OpCode::OP_CallStatic); em.EmitUint16(1); em.EmitUint16(0);
        em.EmitUint16(0xFFFF); em.EmitUint16(0xFFFF);
        em.Emit(OpCode::OP_CallStatic); em.EmitUint16(2); em.EmitUint16(0);
        em.EmitUint16(0xFFFF); em.EmitUint16(0xFFFF);
        em.Emit(OpCode::OP_Return);
        mainf.bytecode = em.TakeBytes();
    }
    app.functions.push_back(std::move(mainf));        //own 0
    app.functions.push_back(MakeFunc("lib.k", 1));    //slot 1
    app.functionImports.push_back({"lib", "lib.k", 1, "", false, 0, 0});
    app.functions.push_back(MakeFunc("lib.k", 1));    //slot 2
    app.functionImports.push_back({"lib", "lib.k", 1, "", false, 0, 1});
    std::vector<CompiledModule> units;
    units.push_back(std::move(app));
    units.push_back(std::move(lib));
    CompiledModule merged = NcuLinker::Link(std::move(units), "app.main");
    CHECK(merged.functions.size() == 3, "main + both records");
    BytecodeReader rd(merged.functions[0].bytecode.data(),
                      merged.functions[0].bytecode.size());
    CHECK(rd.ReadOp() == OpCode::OP_CallStatic, "first call");
    CHECK(rd.ReadUint16() == 1, "ordinal 0 -> merged record 1");
    rd.ReadUint16();   //callParamBase
    rd.ReadUint16();   //descIdx sentinel
    rd.ReadUint16();   //ownDescIdx sentinel
    CHECK(rd.ReadOp() == OpCode::OP_CallStatic, "second call");
    CHECK(rd.ReadUint16() == 2, "ordinal 1 -> merged record 2");
    PASS();
}

//v0.13.1 (v2.15): the descriptor table merges like the string table —
//dedup by full entry (spelling + composition record bytes): a static entry's identity
//is its spelling (the intern contract), and composition entries share an empty
//spelling, so the composition record bytes join the key. Byte-identical compositions from
//two units compiling the same template merge; divergence keeps both (the
//intern pool still folds the composed descriptors at runtime).
static void test_descriptor_table_merge() {
    TEST(descriptor_table_merge);
    CompiledModule lib = MakeUnit("lib");
    lib.descriptorTable.push_back({"Box<int>", {}});            //own 0
    lib.descriptorTable.push_back({"Pair<int,string>", {}});    //own 1
    DescriptorEntry libComposition;
    libComposition.spelling = "";
    libComposition.composition = {0x01, 0x00, 0x03, 'B', 'x', 0x02, 0x00};
    lib.descriptorTable.push_back(std::move(libComposition));        //own 2
    CompiledModule app = MakeUnit("app");
    app.functions.push_back(MakeFunc("app.main", 0));
    app.descriptorTable.push_back({"Box<int>", {}});            //own 0 (dedup)
    DescriptorEntry appComposition;
    appComposition.spelling = "";
    appComposition.composition = {0x01, 0x00, 0x03, 'B', 'x', 0x02, 0x00};
    app.descriptorTable.push_back(std::move(appComposition));        //own 1 (dedup)
    app.descriptorTable.push_back({"Hold<int>", {}});           //own 2 (new)
    std::vector<CompiledModule> units;
    units.push_back(std::move(app));
    units.push_back(std::move(lib));
    CompiledModule merged = NcuLinker::Link(std::move(units), "app.main");
    CHECK(merged.descriptorTable.size() == 4,
          "Box<int>, Pair, composition, Hold — duplicates fold");
    CHECK(merged.descriptorTable[0].spelling == "Box<int>",
          "app's static entry lands first");
    CHECK(merged.descriptorTable[1].composition.size() == 7,
          "app's composition record row lands second");
    CHECK(merged.descriptorTable[2].spelling == "Hold<int>",
          "app's Hold appends");
    CHECK(merged.descriptorTable[3].spelling == "Pair<int,string>",
          "lib's Pair appends; identical compositions folded");
    PASS();
}

// --- input invariant: the bytecode stream must end on an instruction
// boundary ---
//v0.13.20 Task 5 (live incident root cause): the remap walk reads
//operand bytes by raw vector index up to each instruction's full
//stride, so a stream ending mid-instruction walks off the vector — a
//Debug assert dialog, a silent out-of-bounds read in Release. The walk
//must refuse it with the named corrupt-image error instead.
static void test_truncated_operand_stream_refused() {
    TEST(truncated_operand_stream_refused);
    CompiledModule app = MakeUnit("app");
    CompiledFunction mainf = MakeFunc("app.main", 0);
    {
        BytecodeEmitter em;
        //OP_CallStatic's full extent is nine bytes (funcIdx,
        //callParamBase, descIdx, ownDescIdx); emit the opcode and one
        //word so the stream ends mid-instruction.
        em.Emit(OpCode::OP_CallStatic); em.EmitUint16(0);
        mainf.bytecode = em.TakeBytes();
    }
    app.functions.push_back(std::move(mainf));
    std::vector<CompiledModule> units;
    units.push_back(std::move(app));
    std::string msg;
    CHECK(LinkThrows(std::move(units), "app.main", &msg)
          && Contains(msg, "mid-instruction")
          && Contains(msg, "app.main"),
          "truncated operand stream refused with the named error");
    PASS();
}

int main() {
#ifdef _WIN32
    //Prevent CRT abort/error dialogs from blocking the test runner.
    SetErrorMode(GetErrorMode() | SEM_FAILCRITICALERRORS
                             | SEM_NOGPFAULTERRORBOX);
    _set_abort_behavior(0, _WRITE_ABORT_MSG | _CALL_REPORTFAULT);
#endif

    std::cerr << "=== NLang nlink Unit Tests ===\n\n";

    try { test_link_two_units(); }
    catch (const std::exception& e) {
        std::cerr << "FAILED (exception: " << e.what() << ")\n";
        g_fail++;
    }
    try { test_enum_method_index_remap_on_merge(); }
    catch (const std::exception& e) {
        std::cerr << "FAILED (exception: " << e.what() << ")\n";
        g_fail++;
    }
    try { test_link_builtin_stub_dedup(); }
    catch (const std::exception& e) {
        std::cerr << "FAILED (exception: " << e.what() << ")\n";
        g_fail++;
    }
    try { test_link_unresolved_all_at_once(); }
    catch (const std::exception& e) {
        std::cerr << "FAILED (exception: " << e.what() << ")\n";
        g_fail++;
    }
    try { test_link_ambiguous_function_import(); }
    catch (const std::exception& e) {
        std::cerr << "FAILED (exception: " << e.what() << ")\n";
        g_fail++;
    }
    try { test_link_function_metadata_remap(); }
    catch (const std::exception& e) {
        std::cerr << "FAILED (exception: " << e.what() << ")\n";
        g_fail++;
    }
    try { test_link_array_types_dedup(); }
    catch (const std::exception& e) {
        std::cerr << "FAILED (exception: " << e.what() << ")\n";
        g_fail++;
    }
    try { test_link_single_unit_identity(); }
    catch (const std::exception& e) {
        std::cerr << "FAILED (exception: " << e.what() << ")\n";
        g_fail++;
    }
    try { test_link_makefunc_desc_remap(); }
    catch (const std::exception& e) {
        std::cerr << "FAILED (exception: " << e.what() << ")\n";
        g_fail++;
    }
    try { test_link_input_invariants(); }
    catch (const std::exception& e) {
        std::cerr << "FAILED (exception: " << e.what() << ")\n";
        g_fail++;
    }
    try { test_link_cyclic_closure(); }
    catch (const std::exception& e) {
        std::cerr << "FAILED (exception: " << e.what() << ")\n";
        g_fail++;
    }
    try { test_function_slot_keyed_by_module(); }
    catch (const std::exception& e) {
        std::cerr << "FAILED (exception: " << e.what() << ")\n";
        g_fail++;
    }
    try { test_link_owner_keyed_methods(); }
    catch (const std::exception& e) {
        std::cerr << "FAILED (exception: " << e.what() << ")\n";
        g_fail++;
    }
    try { test_link_struct_ctor_metadata(); }
    catch (const std::exception& e) {
        std::cerr << "FAILED (exception: " << e.what() << ")\n";
        g_fail++;
    }
    try { test_link_interface_signature_remap(); }
    catch (const std::exception& e) {
        std::cerr << "FAILED (exception: " << e.what() << ")\n";
        g_fail++;
    }
    try { test_link_implements_edge_oob_refused(); }
    catch (const std::exception& e) {
        std::cerr << "FAILED (exception: " << e.what() << ")\n";
        g_fail++;
    }
    try { test_link_superclass_edge_remapped(); }
    catch (const std::exception& e) {
        std::cerr << "FAILED (exception: " << e.what() << ")\n";
        g_fail++;
    }
    try { test_link_type_desc_constants_remapped(); }
    catch (const std::exception& e) {
        std::cerr << "FAILED (exception: " << e.what() << ")\n";
        g_fail++;
    }
    try { test_link_array_func_rows_remapped(); }
    catch (const std::exception& e) {
        std::cerr << "FAILED (exception: " << e.what() << ")\n";
        g_fail++;
    }
    try { test_link_static_init_remap(); }
    catch (const std::exception& e) {
        std::cerr << "FAILED (exception: " << e.what() << ")\n";
        g_fail++;
    }
    try { test_link_static_slot_import_remap(); }
    catch (const std::exception& e) {
        std::cerr << "FAILED (exception: " << e.what() << ")\n";
        g_fail++;
    }
    try { test_namespace_ordinal_single_select(); }
    catch (const std::exception& e) {
        std::cerr << "FAILED (exception: " << e.what() << ")\n";
        g_fail++;
    }
    try { test_namespace_ordinal_recheck_mismatch(); }
    catch (const std::exception& e) {
        std::cerr << "FAILED (exception: " << e.what() << ")\n";
        g_fail++;
    }
    try { test_namespace_fallback_scan_unchanged(); }
    catch (const std::exception& e) {
        std::cerr << "FAILED (exception: " << e.what() << ")\n";
        g_fail++;
    }
    try { test_two_namespace_records_same_arity(); }
    catch (const std::exception& e) {
        std::cerr << "FAILED (exception: " << e.what() << ")\n";
        g_fail++;
    }
    try { test_truncated_operand_stream_refused(); }
    catch (const std::exception& e) {
        std::cerr << "FAILED (exception: " << e.what() << ")\n";
        g_fail++;
    }
    try { test_descriptor_table_merge(); }
    catch (const std::exception& e) {
        std::cerr << "FAILED (exception: " << e.what() << ")\n";
        g_fail++;
    }

    std::cerr << "\n=== Results: " << g_pass << " passed, "
              << g_fail << " failed ===\n";
    return g_fail > 0 ? 1 : 0;
}
