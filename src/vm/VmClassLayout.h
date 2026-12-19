/*--- VmClassLayout: the runtime view of per-class instance field layout.

   Consumers (allocation, GC marking, serialization, debugger formatting,
   host field access) read a class's instance fields through this view
   instead of walking the CompiledClass parallel arrays directly. The
   view is owned by VmExecutor and rebuilt whenever InitializeForRun
   binds a module.

   0.9.12 T2 (NCU v2.7): wire records carry OWN fields only; Build joins
   the superClassIdx chain base-first once per class. The joined field
   order matches the pre-v2.7 flattened records exactly, so every heap
   offset stays put; the consumer API below never changed.

   Entry::name borrows the record's string — the module outlives the
   view (both are reset together on the next InitializeForRun).
---*/
#ifndef NLANG_VM_CLASS_LAYOUT_H
#define NLANG_VM_CLASS_LAYOUT_H

#include <cstdint>
#include <string>
#include <vector>

namespace nlang {

struct CompiledClass;

class VmClassLayout {
public:
    // One instance field: declared name plus the RTK kind and the
    // nested-type indices (0xFFFF when the field is not a struct/class).
    // declRow is the class row that declared the field — the joined
    // view flattens the super chain base-first, and a TypeParam field's
    // ordinal only means anything in its declaring row's parameter
    // namespace (the serializer's T-field arm resolves it there,
    // v0.13.15 D-E2).
    struct Entry {
        const std::string* name;
        uint16_t kind;
        uint16_t structIdx;
        uint16_t classIdx;
        uint16_t declRow;
    };

    void Build(const std::vector<CompiledClass>& classes);

    // Field order defines the heap layout: field i lives at cell 1 + 2i.
    // Callers pass an already-validated classIdx (the GC reads class
    // indices from heap cells with the same trust level today).
    const std::vector<Entry>& Fields(size_t classIdx) const { return m_perClass[classIdx]; }

private:
    std::vector<std::vector<Entry>> m_perClass;
};

} // namespace nlang

#endif // NLANG_VM_CLASS_LAYOUT_H
