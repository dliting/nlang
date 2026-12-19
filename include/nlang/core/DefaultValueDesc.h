/*---
    DefaultValueDesc.h — the cross-module default-value descriptor
    (public header). Split out of CompiledModuleRecords.h (v0.13.21
    source-size maintainability refactor, zero behavior change): the
    records header keeps the per-table record structs; this header
    carries the shared default-value channel that the function, struct,
    class and interface records all embed. Consumers keep including
    CompiledModuleRecords.h alone — it includes this one.
---*/
#pragma once
#include <nlang/runtime/RuntimeTypeCodes.h>
#include <cstdint>
#include <vector>

namespace nlang {

//Option B: per-formal default-value descriptor for cross-module import.
//Tag determines which payload field is meaningful:
//  RTK_Null   — null literal for any reference type (class/string/array). No payload.
//  RTK_Int32  — intValue holds the int32 default.
//  RTK_Float  — floatValue holds the float default.
//  RTK_String — stringIdx is an index into the PRODUCER module's stringConstants.
//               The consumer loader remaps this into its own stringConstants.
//  RTK_Long   — longValue holds the long default (0.7.5).
//  RTK_ULong  — longValue holds the ulong default's bit pattern (0.7.5).
//  RTK_Double — doubleValue holds the double default (0.7.5; payloads
//               exist ahead of double literals landing in Task 7).
//  RTK_Void   — sentinel: this formal has no default. Used to keep the vector
//               dense (always == paramCount entries; entries without defaults
//               carry RTK_Void so positional alignment is preserved).
//
//Constant-foldable negative int literals (`-5`) are folded at write time into
//a single RTK_Int32 with negative intValue — no separate tag needed.
//
//v2.3: defaults outside the constant-foldable subset ride RTK_Expr — the
//wire carries a serialized ExprDesc tree in exprBytes (u16 length prefix;
//grammar and reader in ExprDesc.h). The consumer rebuilds an unresolved
//AST from it and lets
//the normal declaration-side resolution pass bind it (formal references,
//module-qualified calls). RTK_Unfoldable remains the reject stamp for
//expressions outside the ExprDesc subset (casts, …).
//
//0.9.11 D4: struct field defaults (v2.6) ride the same descriptor — the
//declaration-side check admits only the constant-foldable subset, so
//field entries never carry RTK_Expr/RTK_Unfoldable tags.
struct DefaultValueDesc {
    uint8_t  tag = RTK_Void;
    uint32_t intValue = 0;     // RTK_Int32 / RTK_Bool / RTK_Char
    float    floatValue = 0.0f;// RTK_Float
    uint32_t stringIdx = 0;    // RTK_String (producer-side index)
    //0.7.5: 8-byte scalar channels (RTK_Long/RTK_ULong/RTK_Double).
    int64_t  longValue = 0;
    double   doubleValue = 0.0;
    //v2.3: non-empty only when tag == RTK_Expr. ED_Literal_String arms
    //hold PRODUCER-side stringConstants indices — the import merge
    //remaps them (NcuLinker::FinalizeFunction, like stringIdx above).
    std::vector<uint8_t> exprBytes;

    bool hasDefault() const { return tag != RTK_Void; }
};

} // namespace nlang
