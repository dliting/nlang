/*---
test_exception_unwind.cpp - cause-chain walk helpers for the v0.13.23
unwind-time replacement junction (spec section 5).

The junction consults two free functions before linking a replacement
exception: CauseChainContains answers whether one chain already reaches
a node (the bidirectional cycle guard - replacing X with Y must never
append X under Y when Y already reaches X), and AppendCauseChainTail
hangs the replaced exception under the tail of the replacement's own
chain when that chain is non-empty. These tests pin the walk semantics
directly on a raw cell heap (the cause slot is cell[5]); the e2e
defer_* corpora pin the junction's end-to-end shape through the VM.
The v0.13.23 Task 7 table pins the handler-table matcher
(CatchTypeIndicesMatch) on a raw class table — same white-box style.
---*/
#include "VmExecutor.h"
#include <cstdint>
#include <iostream>
#include <vector>

using namespace nlang;

static int g_pass = 0, g_fail = 0;

#define TEST(name) \
    do { std::cerr << "  " << #name << " ... "; } while(0)
#define PASS() \
    do { std::cerr << "ok\n"; g_pass++; } while(0)
#define CHECK(cond, msg) \
    do { \
        if (!(cond)) { \
            std::cerr << "FAILED: " << msg << "\n"; g_fail++; return; \
        } \
    } while(0)

namespace {

using CellHeap = std::vector<std::vector<int32_t>>;

// Cell width covers the Exception layout (classIdx .. backtrace ..
// cause); only the cause slot cell[5] is meaningful in these tests.
// Index 0 is reserved (the walk treats heapIdx <= 0 as the chain
// terminator), so the first allocated cell sits at index 1.
constexpr int32_t kCellWidth = 6;
constexpr size_t kCauseSlot = 5;
constexpr int32_t kNoCause = 0;

int32_t allocCell(CellHeap& heap, int32_t cause) {
    heap.push_back(std::vector<int32_t>(kCellWidth, 0));
    heap.back()[kCauseSlot] = cause;
    return static_cast<int32_t>(heap.size()) - 1;
}

CellHeap makeHeap() {
    CellHeap heap;
    allocCell(heap, kNoCause);  // index 0: reserved terminator
    return heap;
}

int32_t causeOf(const CellHeap& heap, int32_t idx) {
    return heap[static_cast<size_t>(idx)][kCauseSlot];
}

// Identity: the walk starts at fromHead inclusive, so a chain always
// contains its own head.
void test_contains_identity() {
    TEST(contains_identity);
    CellHeap heap = makeHeap();
    const int32_t a = allocCell(heap, kNoCause);
    CHECK(CauseChainContains(heap, a, a), "head must be a member of its own chain");
    CHECK(!CauseChainContains(heap, a, kNoCause), "null is never a member");
    PASS();
}

// Direct cause: one hop reaches the parent.
void test_contains_direct_cause() {
    TEST(contains_direct_cause);
    CellHeap heap = makeHeap();
    const int32_t a = allocCell(heap, kNoCause);
    const int32_t b = allocCell(heap, a);
    CHECK(CauseChainContains(heap, b, a), "b reaches its direct cause a");
    CHECK(!CauseChainContains(heap, a, b), "the walk is one-directional");
    PASS();
}

// Multi-level: the walk follows several hops; the bidirectional guard
// call sites (ancestor and multi forms) resolve through this shape.
void test_contains_multi_level() {
    TEST(contains_multi_level);
    CellHeap heap = makeHeap();
    const int32_t a = allocCell(heap, kNoCause);
    const int32_t b = allocCell(heap, a);
    const int32_t c = allocCell(heap, b);
    CHECK(CauseChainContains(heap, c, a), "c reaches the depth-2 cause a");
    CHECK(CauseChainContains(heap, c, b), "c reaches the depth-1 cause b");
    CHECK(!CauseChainContains(heap, a, c), "a does not reach c");
    PASS();
}

// No intersection: two disjoint chains never contain each other, so
// the junction falls through to the append path.
void test_contains_disjoint() {
    TEST(contains_disjoint);
    CellHeap heap = makeHeap();
    const int32_t a = allocCell(heap, kNoCause);
    const int32_t u = allocCell(heap, kNoCause);
    const int32_t v = allocCell(heap, u);
    CHECK(!CauseChainContains(heap, a, v), "a does not reach v");
    CHECK(!CauseChainContains(heap, v, a), "v does not reach a");
    PASS();
}

// Out-of-range indices (negative, past the heap) terminate the walk as
// misses instead of crashing - defensive against corrupted cells.
void test_contains_out_of_range() {
    TEST(contains_out_of_range);
    CellHeap heap = makeHeap();
    const int32_t a = allocCell(heap, kNoCause);
    CHECK(!CauseChainContains(heap, -1, a), "negative start misses");
    CHECK(!CauseChainContains(heap, a, -1), "negative target misses");
    CHECK(!CauseChainContains(heap, a, static_cast<int32_t>(heap.size()) + 10),
          "out-of-range target misses");
    PASS();
}

// Cycle safety: a cyclic chain must not make the walk hang. The walk
// is capped (kMaxCauseChainWalk), so the guard call returns within a
// bounded number of hops.
void test_contains_cycle_terminates() {
    TEST(contains_cycle_terminates);
    CellHeap heap = makeHeap();
    const int32_t a = allocCell(heap, kNoCause);
    const int32_t b = allocCell(heap, a);
    heap[static_cast<size_t>(a)][kCauseSlot] = b;  // a -> b -> a cycle
    CHECK(CauseChainContains(heap, a, b), "cycle still reaches b");
    CHECK(!CauseChainContains(heap, a, static_cast<int32_t>(heap.size()) + 1),
          "unreachable target in a cycle misses without hanging");
    PASS();
}

// Append onto a single-node chain: the tail is the head, so the older
// exception becomes the direct cause.
void test_append_single_node() {
    TEST(append_single_node);
    CellHeap heap = makeHeap();
    const int32_t older = allocCell(heap, kNoCause);
    const int32_t newer = allocCell(heap, kNoCause);
    AppendCauseChainTail(heap, newer, older);
    CHECK(causeOf(heap, newer) == older, "single-node tail takes the older exception");
    CHECK(causeOf(heap, older) == kNoCause, "older side stays untouched");
    PASS();
}

// Append onto a multi-node chain: walking from the newer head follows
// the cause links to the terminal cell (head here, the cell whose cause
// slot is null); only that cell is written, intermediate links stay
// intact.
void test_append_multi_node() {
    TEST(append_multi_node);
    CellHeap heap = makeHeap();
    const int32_t older = allocCell(heap, kNoCause);
    const int32_t head = allocCell(heap, kNoCause);
    const int32_t mid = allocCell(heap, head);
    const int32_t tail = allocCell(heap, mid);
    AppendCauseChainTail(heap, tail, older);
    CHECK(causeOf(heap, head) == older, "chain terminal cell gains the older exception");
    CHECK(causeOf(heap, mid) == head, "intermediate link untouched");
    CHECK(causeOf(heap, tail) == mid, "start link untouched");
    PASS();
}

// Cap defense: a cyclic newer-chain cannot find a null-terminated tail,
// so the walk stops at kMaxCauseChainWalk and the append is skipped
// rather than corrupting the cycle or hanging.
void test_append_cycle_skips_write() {
    TEST(append_cycle_skips_write);
    CellHeap heap = makeHeap();
    const int32_t older = allocCell(heap, kNoCause);
    const int32_t a = allocCell(heap, kNoCause);
    const int32_t b = allocCell(heap, a);
    heap[static_cast<size_t>(a)][kCauseSlot] = b;  // a -> b -> a cycle
    AppendCauseChainTail(heap, a, older);
    CHECK(causeOf(heap, a) == b, "cap hit leaves the cycle intact");
    CHECK(causeOf(heap, b) == a, "cap hit leaves the cycle intact (b)");
    PASS();
}

// Invalid indices: a non-positive or out-of-range newer head is a
// no-op (defensive against a malformed junction call, never a crash).
void test_append_invalid_newer() {
    TEST(append_invalid_newer);
    CellHeap heap = makeHeap();
    const int32_t older = allocCell(heap, kNoCause);
    AppendCauseChainTail(heap, kNoCause, older);
    AppendCauseChainTail(heap, -3, older);
    AppendCauseChainTail(heap, static_cast<int32_t>(heap.size()) + 10, older);
    CHECK(causeOf(heap, older) == kNoCause, "older side untouched");
    PASS();
}

// v0.13.23 Task 7 (D-6): the handler-table matcher over a hand-built
// class table (rows carry only superClassIdx — names play no part):
//   0 Exception (root)  1 E1 -> 0  2 E2 -> 0  3 D2 -> 2  4 Standalone
// The table drives CatchTypeIndicesMatch: the {0xFFFF} guard row
// admits anything, each arm row admits its own class and every
// subclass, several arms admit on any single hit, and malformed rows
// or slots miss without hanging.
void test_catch_type_match_table() {
    TEST(catch_type_match_table);
    std::vector<CompiledClass> classes(5);
    classes[1].superClassIdx = 0;
    classes[2].superClassIdx = 0;
    classes[3].superClassIdx = 2;
    classes[4].superClassIdx = -1;
    classes[0].superClassIdx = -1;
    struct MatchCase {
        const char* what;
        int32_t actual;
        std::vector<uint16_t> rows;
        bool expected;
    };
    const MatchCase cases[] = {
        {"guard row admits anything", 4, {0xFFFF}, true},
        {"guard row admits malformed slot", 99, {0xFFFF}, true},
        {"first arm direct hit", 1, {1, 2}, true},
        {"second arm direct hit", 2, {1, 2}, true},
        {"subclass under second arm", 3, {1, 2}, true},
        {"unrelated row misses", 4, {1, 2}, false},
        {"root arm admits deep subclass", 3, {0}, true},
        {"subclass arm does not admit base", 0, {1, 2}, false},
        {"single-element row keeps the old shape", 2, {2}, true},
        {"arm row outside the table misses", 1, {9}, false},
        {"actual row outside the table misses", 99, {1}, false},
        {"empty row list misses", 1, {}, false},
    };
    for (const auto& c : cases)
        CHECK(CatchTypeIndicesMatch(classes, c.actual, c.rows) == c.expected,
              c.what);
    PASS();
}

} // namespace

int main()
{
    std::cerr << "=== NLang Exception Unwind Unit Tests ===\n\n";

    try { test_contains_identity(); }
    catch (const std::exception& e) {
        std::cerr << "FAILED (exception: " << e.what() << ")\n"; g_fail++;
    }
    try { test_contains_direct_cause(); }
    catch (const std::exception& e) {
        std::cerr << "FAILED (exception: " << e.what() << ")\n"; g_fail++;
    }
    try { test_contains_multi_level(); }
    catch (const std::exception& e) {
        std::cerr << "FAILED (exception: " << e.what() << ")\n"; g_fail++;
    }
    try { test_contains_disjoint(); }
    catch (const std::exception& e) {
        std::cerr << "FAILED (exception: " << e.what() << ")\n"; g_fail++;
    }
    try { test_contains_out_of_range(); }
    catch (const std::exception& e) {
        std::cerr << "FAILED (exception: " << e.what() << ")\n"; g_fail++;
    }
    try { test_contains_cycle_terminates(); }
    catch (const std::exception& e) {
        std::cerr << "FAILED (exception: " << e.what() << ")\n"; g_fail++;
    }
    try { test_append_single_node(); }
    catch (const std::exception& e) {
        std::cerr << "FAILED (exception: " << e.what() << ")\n"; g_fail++;
    }
    try { test_append_multi_node(); }
    catch (const std::exception& e) {
        std::cerr << "FAILED (exception: " << e.what() << ")\n"; g_fail++;
    }
    try { test_append_cycle_skips_write(); }
    catch (const std::exception& e) {
        std::cerr << "FAILED (exception: " << e.what() << ")\n"; g_fail++;
    }
    try { test_append_invalid_newer(); }
    catch (const std::exception& e) {
        std::cerr << "FAILED (exception: " << e.what() << ")\n"; g_fail++;
    }
    try { test_catch_type_match_table(); }
    catch (const std::exception& e) {
        std::cerr << "FAILED (exception: " << e.what() << ")\n"; g_fail++;
    }

    std::cerr << "\n=== Results: " << g_pass << " passed, "
              << g_fail << " failed ===\n";
    return g_fail > 0 ? 1 : 0;
}
