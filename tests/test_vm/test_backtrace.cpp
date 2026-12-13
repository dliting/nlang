// --- runtime error reporting tests: backtrace file paths, throw
// messages, the InvalidCastException family, --no-debug-info anchors.
// Same in-process harness as the debugger tests (buildSource/loadBuilt).
#include "test_debugger_common.h"

using namespace nlang;

//FormatBacktraceFrame 的纯函数形状钉（单一定义，两位置共享）。
static void TestFormatBacktraceFrameShapes() {
    TEST(TestFormatBacktraceFrameShapes);
    {
        CHECK(FormatBacktraceFrame("f", "C:/x/a.n", 3, "mod")
                  == "f (C:/x/a.n:3)",
              "real file + line");
        CHECK(FormatBacktraceFrame("f", "C:/x/a.n", 0, "mod")
                  == "f (C:/x/a.n:?)",
              "zero line prints ? (existing convention)");
        CHECK(FormatBacktraceFrame("f", "", 7, "mod") == "f (mod.n:7)",
              "empty file falls back to the legacy module spelling");
    }
    PASS();
}

//跨帧回溯带本翻译单元的真实编译路径，非编造的 <module>.n。
static void TestBacktraceCarriesRealSourceFile() {
    TEST(TestBacktraceCarriesRealSourceFile);
    {
        BuildOutcome bo = buildSource("bt_real_src",
            "int helper() {\n"       // 1
            "    int[] a = int[1];\n"  // 2
            "    return a[5];\n"     // 3
            "}\n"                    // 4
            "int main() {\n"         // 5
            "    return helper();\n" // 6
            "}\n");                  // 7
        REQUIRE(bo.ok);
        CompiledModule mod = loadBuilt("bt_real_src");
        VmExecutor exec;
        std::string what;
        try {
            exec.Execute(mod);
        } catch (const std::exception& e) {
            what = e.what();
        }
        REQUIRE(!what.empty());   //the index-out-of-bounds escaped uncaught
        const std::string bt = exec.Backtrace();
        //module name == tag here, so "bt_real_src.n:3" alone cannot
        //discriminate; the scratch-dir prefix proves the path came from
        //CompiledFunction::sourceFile (absolute), not the module stem.
        CHECK(bt.find((scratchDir() / "bt_real_src.n").string())
                  != std::string::npos,
              "backtrace file is the absolute compiled path");
        CHECK(bt.find("bt_real_src.n:3") != std::string::npos,
              "helper frame carries the real file + line");
        CHECK(bt.find("bt_real_src.n:6") != std::string::npos,
              "main frame carries the real file + line");
    }
    PASS();
}

//未捕获用户 throw 的顶层消息＝异常自身 message（旧实现恒 "user throw"）。
//v0.12.4 D8: 顶层报告统一为 "<Type>: <message>" 链式格式（与 VM 抛出的
//异常一致），消息仍来自异常自身。
static void TestThrowMessagePassthrough() {
    TEST(TestThrowMessagePassthrough);
    {
        BuildOutcome bo = buildSource("bt_throw_msg",
            "int main() {\n"
            "    throw Exception(\"boom\");\n"
            "}\n");
        REQUIRE(bo.ok);
        CompiledModule mod = loadBuilt("bt_throw_msg");
        VmExecutor exec;
        std::string what;
        try {
            exec.Execute(mod);
        } catch (const std::exception& e) {
            what = e.what();
        }
        CHECK(what == "Exception: boom",
              "top-level report is the D8 \"<Type>: <message>\" line");
    }
    PASS();
}

//空消息兜底＝异常类叶名（类名恒可得），不再输出字面 "user throw"。
static void TestThrowEmptyMessageFallsBackToClassName() {
    TEST(TestThrowEmptyMessageFallsBackToClassName);
    {
        BuildOutcome bo = buildSource("bt_throw_empty",
            "int main() {\n"
            "    throw Exception(\"\");\n"
            "}\n");
        REQUIRE(bo.ok);
        CompiledModule mod = loadBuilt("bt_throw_empty");
        VmExecutor exec;
        std::string what;
        try {
            exec.Execute(mod);
        } catch (const std::exception& e) {
            what = e.what();
        }
        CHECK(what == "Exception", "empty message falls back to the leaf class name");
    }
    PASS();
}

//catch 后裸 rethrow 保留原消息。
static void TestRethrowKeepsMessage() {
    TEST(TestRethrowKeepsMessage);
    {
        BuildOutcome bo = buildSource("bt_rethrow_msg",
            "int main() {\n"
            "    try {\n"
            "        throw Exception(\"rethrown\");\n"
            "    } catch (Exception e) {\n"
            "        throw;\n"
            "    }\n"
            "}\n");
        REQUIRE(bo.ok);
        CompiledModule mod = loadBuilt("bt_rethrow_msg");
        VmExecutor exec;
        std::string what;
        try {
            exec.Execute(mod);
        } catch (const std::exception& e) {
            what = e.what();
        }
        CHECK(what == "Exception: rethrown",
              "rethrow keeps the original message (D8 top line)");
    }
    PASS();
}

//非法 as 强转抛 InvalidCastException——NLang catch 可捕获、message 可读。
static void TestInvalidCastIsCatchable() {
    TEST(TestInvalidCastIsCatchable);
    {
        BuildOutcome bo = buildSource("bt_cast_exc",
            "class Point {\n"
            "    public int x;\n"
            "}\n"
            "class Other {\n"
            "    public int z;\n"
            "}\n"
            "int main() {\n"
            "    Point p = Point();\n"
            "    Object o = p;\n"
            "    int code = 0;\n"
            "    try {\n"
            "        Other t = o as Other;\n"
            "        code = 1;\n"
            "    } catch (Exception e) {\n"
            "        if (e.message.contains(\"invalid cast\")) {\n"
            "            code = 42;\n"
            "        } else {\n"
            "            code = 2;\n"
            "        }\n"
            "    }\n"
            "    return code;\n"
            "}\n");
        REQUIRE(bo.ok);
        CompiledModule mod = loadBuilt("bt_cast_exc");
        VmExecutor exec;
        CHECK(exec.Execute(mod) == 42,
              "catch handles the failed cast and reads its message");
    }
    PASS();
}

//用户可直接构造 InvalidCastException 并 throw。
static void TestUserConstructedInvalidCast() {
    TEST(TestUserConstructedInvalidCast);
    {
        BuildOutcome bo = buildSource("bt_cast_user",
            "int main() {\n"
            "    InvalidCastException e = InvalidCastException(\"custom\");\n"
            "    throw e;\n"
            "}\n");
        REQUIRE(bo.ok);
        CompiledModule mod = loadBuilt("bt_cast_user");
        VmExecutor exec;
        std::string what;
        try {
            exec.Execute(mod);
        } catch (const std::exception& e) {
            what = e.what();
        }
        CHECK(what == "InvalidCastException: custom",
              "user-constructed InvalidCastException throws (D8 top line)");
    }
    PASS();
}

//--no-debug-info：锚点计数 0；默认构建与现状一致（非空）。
static void TestStripDebugInfoRemovesAnchors() {
    TEST(TestStripDebugInfoRemovesAnchors);
    {
        const char* src =
            "int main() {\n"
            "    int[] a = int[1];\n"
            "    return a[5];\n"
            "}\n";
        const auto dir = scratchDir();
        const auto nPath = dir / "bt_strip.n";
        const auto modPath = dir / "bt_strip.ncu";
        std::filesystem::remove(modPath);
        {
            std::ofstream out(nPath, std::ios::binary);
            out << src;
        }
        //Mirror buildSource (test_debugger_common.cpp) with the flag
        //set — same param shape, logger, and BuildArtifacts path.
        BuildParams params;
        params.m_SourceFiles.push_back(nPath.string());
        params.m_sOutputModule = "bt_strip";
        params.m_sOutputDir = dir.string();
        params.m_sTempDir = dir.string();
        params.m_sStdLibDir = STDLIB_DIR;
        params.m_bStripDebugInfo = true;   //the flag under test
        ListCompileLogger logger;
        ModuleBuilder builder(params, logger);
        REQUIRE(builder.BuildArtifacts()
            && std::filesystem::exists(modPath));
        CompiledModule mod = ModuleLoader::Load(modPath.string());
        bool anyAnchor = false;
        for (const auto& fn : mod.functions)
            if (!BuildLinePcMap(fn).empty()) { anyAnchor = true; break; }
        CHECK(!anyAnchor, "stripped artifact carries no statement anchors");

        BuildOutcome plain = buildSource("bt_plain", src);
        REQUIRE(plain.ok);
        CompiledModule modPlain = loadBuilt("bt_plain");
        bool plainAnchor = false;
        for (const auto& fn : modPlain.functions)
            if (!BuildLinePcMap(fn).empty()) { plainAnchor = true; break; }
        CHECK(plainAnchor, "default build keeps its statement anchors");
    }
    PASS();
}

// --- 帧机等价钉死（K1 Slice 2）：回溯仅有的两种可观测形态各一条字节级断言。
// 等价性论证：解退记录在 catch 命中时清空 → 文本回溯只在未捕获路径
// 可观测；字段回溯（RaiseNlangException 在抛出点从调用栈构造）是第二种。
// 两者逐字节钉死后，帧机与递归引擎的可观测行为收口于此。

//形态一：未捕获用户 throw 的整段文本回溯 —— 全等断言（非子串）钉死
//「最内帧在前、每帧一行、两空格 at 前缀、无多余/重复帧」。
static void TestUncaughtBacktraceTextByteExact() {
    TEST(TestUncaughtBacktraceTextByteExact);
    {
        BuildOutcome bo = buildSource("bt_pin_uncaught",
            "int inner() {\n"                    // 1
            "    throw Exception(\"deep\");\n"   // 2
            "}\n"                                // 3
            "int mid() {\n"                      // 4
            "    return inner();\n"              // 5
            "}\n"                                // 6
            "int main() {\n"                     // 7
            "    return mid();\n"                // 8
            "}\n");                              // 9
        REQUIRE(bo.ok);
        CompiledModule mod = loadBuilt("bt_pin_uncaught");
        VmExecutor exec;
        std::string what;
        try {
            exec.Execute(mod);
        } catch (const std::exception& e) {
            what = e.what();
        }
        REQUIRE(what == "Exception: deep");   //D8 top line, then the frames
        const std::string file = (scratchDir() / "bt_pin_uncaught.n").string();
        const std::string want =
            "  at bt_pin_uncaught.inner (" + file + ":2)\n"
            "  at bt_pin_uncaught.mid ("   + file + ":5)\n"
            "  at bt_pin_uncaught.main ("  + file + ":8)\n";
        CHECK(exec.Backtrace() == want,
              "uncaught backtrace text is byte-exact: innermost-first, "
              "one line per frame, no extra frames");
    }
    PASS();
}

//形态二：VM 抛出异常的 e.backtrace 字段 —— 源码内拼接本机真实源路径，
//在 NLang 侧做全等比较，钉死「帧数=活跃调用栈、逐字节条目、顺序」。
//（用户 throw 的字段恒空是既有设计，exception_backtrace_access.n 已覆盖。）
static void TestExceptionBacktraceFieldByteExact() {
    TEST(TestExceptionBacktraceFieldByteExact);
    {
        //NLang 字符串字面量里反斜杠要成对转义。
        const std::string file = (scratchDir() / "bt_pin_field.n").string();
        std::string escaped;
        for (char c : file) {
            if (c == '\\') escaped += "\\\\";
            else escaped += c;
        }
        const std::string src =
            "int helper() {\n"                                  // 1
            "    int x = 0;\n"                                  // 2
            "    return 1 / x;\n"                               // 3
            "}\n"                                               // 4
            "int main() {\n"                                    // 5
            "    try {\n"                                       // 6
            "        return helper();\n"                        // 7
            "    } catch (DivByZeroException e) {\n"            // 8
            "        if (e.backtrace.length() != 2) return 100;\n" // 9
            "        string f0 = e.backtrace.get(0);\n"         // 10
            "        string f1 = e.backtrace.get(1);\n"         // 11
            "        if (f0 == \"bt_pin_field.helper (\" + \"" + escaped + "\" + \":3)\") {\n" // 12
            "            if (f1 == \"bt_pin_field.main (\" + \"" + escaped + "\" + \":7)\") {\n" // 13
            "                return 7;\n"                       // 14
            "            }\n"                                   // 15
            "            return 102;\n"                         // 16
            "        }\n"                                       // 17
            "        return 101;\n"                             // 18
            "    }\n"                                           // 19
            "}\n";                                              // 20
        BuildOutcome bo = buildSource("bt_pin_field", src);
        REQUIRE(bo.ok);
        CompiledModule mod = loadBuilt("bt_pin_field");
        VmExecutor exec;
        CHECK(exec.Execute(mod) == 7,
              "backtrace field is byte-exact: exactly the two active "
              "frames, innermost-first, full path + line per entry");
    }
    PASS();
}

//v0.13.23 Task 9 (D-1): a user throw captures the f02 backtrace shape
//on the first throw — the field is byte-exact like the VM-raise form
//(entry[0] names the throw-site line, innermost-first).
static void TestUserThrowBacktraceCapturedAtThrowSite() {
    TEST(TestUserThrowBacktraceCapturedAtThrowSite);
    {
        //NLang string literals need backslashes doubled.
        const std::string file = (scratchDir() / "bt_user_first.n").string();
        std::string escaped;
        for (char c : file) {
            if (c == '\\') escaped += "\\\\";
            else escaped += c;
        }
        const std::string src =
            "int inner() {\n"                                   // 1
            "    throw Exception(\"site\");\n"                  // 2
            "}\n"                                               // 3
            "int main() {\n"                                    // 4
            "    try {\n"                                       // 5
            "        inner();\n"                                // 6
            "    } catch (Exception e) {\n"                     // 7
            "        if (e.backtrace.length() != 2) return 100;\n" // 8
            "        string f0 = e.backtrace.get(0);\n"         // 9
            "        string f1 = e.backtrace.get(1);\n"         // 10
            "        if (f0 == \"bt_user_first.inner (\" + \"" + escaped + "\" + \":2)\") {\n" // 11
            "            if (f1 == \"bt_user_first.main (\" + \"" + escaped + "\" + \":6)\") {\n" // 12
            "                return 7;\n"                       // 13
            "            }\n"                                   // 14
            "            return 102;\n"                         // 15
            "        }\n"                                       // 16
            "        return 101;\n"                             // 17
            "    }\n"                                           // 18
            "    return 0;\n"                                   // 19
            "}\n";                                              // 20
        BuildOutcome bo = buildSource("bt_user_first", src);
        REQUIRE(bo.ok);
        CompiledModule mod = loadBuilt("bt_user_first");
        VmExecutor exec;
        CHECK(exec.Execute(mod) == 7,
              "the user throw's backtrace field is byte-exact: the two "
              "active frames, innermost-first, throw-site line on entry 0");
    }
    PASS();
}

//v0.13.23 Task 9 (D-1): an exception that was constructed but never
//thrown keeps the empty backtrace the ctor intrinsic initializes — the
//capture rides the first throw, not the construction.
static void TestUnthrownExceptionBacktraceStaysEmpty() {
    TEST(TestUnthrownExceptionBacktraceStaysEmpty);
    {
        BuildOutcome bo = buildSource("bt_unthrown_empty",
            "int main() {\n"
            "    Exception e = Exception(\"never thrown\");\n"
            "    return e.backtrace.length();\n"
            "}\n");
        REQUIRE(bo.ok);
        CompiledModule mod = loadBuilt("bt_unthrown_empty");
        VmExecutor exec;
        CHECK(exec.Execute(mod) == 0,
              "a never-thrown instance still reads the empty backtrace");
    }
    PASS();
}

//v0.13.23 Task 9 (D-1): the second throw of the same instance reads
//back the first snapshot — the non-empty field is never re-shot (the
//two throws sit on different lines, so a re-shoot would move entry 0).
static void TestSameInstanceSecondThrowKeepsFirstShot() {
    TEST(TestSameInstanceSecondThrowKeepsFirstShot);
    {
        BuildOutcome bo = buildSource("bt_twice_first",
            "int main() {\n"
            "    Exception e = Exception(\"twice\");\n"
            "    string first = \"\";\n"
            "    try {\n"
            "        throw e;\n"
            "    } catch (Exception c) {\n"
            "        if (c.backtrace.length() >= 1) {\n"
            "            first = c.backtrace.get(0);\n"
            "        }\n"
            "    }\n"
            "    try {\n"
            "        throw e;\n"
            "    } catch (Exception c2) {\n"
            "        if (c2.backtrace.length() < 1) return 100;\n"
            "        if (first == c2.backtrace.get(0)) return 7;\n"
            "        return 101;\n"
            "    }\n"
            "    return 1;\n"
            "}\n");
        REQUIRE(bo.ok);
        CompiledModule mod = loadBuilt("bt_twice_first");
        VmExecutor exec;
        CHECK(exec.Execute(mod) == 7,
              "the second throw of the same instance reads back the "
              "first snapshot");
    }
    PASS();
}

//v0.13.23 Task 9 (D-1): a bare `throw;` rethrow leaves the backtrace
//exactly as the first throw shot it (the rethrow site never re-shoots).
static void TestBareRethrowKeepsBacktraceUnchanged() {
    TEST(TestBareRethrowKeepsBacktraceUnchanged);
    {
        BuildOutcome bo = buildSource("bt_rethrow_bt",
            "int main() {\n"
            "    string first = \"\";\n"
            "    try {\n"
            "        throw Exception(\"bare\");\n"
            "    } catch (Exception e) {\n"
            "        if (e.backtrace.length() >= 1) {\n"
            "            first = e.backtrace.get(0);\n"
            "        }\n"
            "        try {\n"
            "            throw;\n"
            "        } catch (Exception inner) {\n"
            "            if (inner.backtrace.length() != 1) return 100;\n"
            "            if (first == inner.backtrace.get(0)) return 7;\n"
            "            return 101;\n"
            "        }\n"
            "    }\n"
            "    return 1;\n"
            "}\n");
        REQUIRE(bo.ok);
        CompiledModule mod = loadBuilt("bt_rethrow_bt");
        VmExecutor exec;
        CHECK(exec.Execute(mod) == 7,
              "bare rethrow keeps the first snapshot's entry 0 unchanged");
    }
    PASS();
}

//v0.13.23 Task 9 (D-1): a cross-frame `throw e;` (one frame stores the
//instance, another frame rethrows it) reads back the first snapshot —
//the rethrow helper's own frame never joins the captured list.
static void TestCrossFrameRethrowKeepsFirstShot() {
    TEST(TestCrossFrameRethrowKeepsFirstShot);
    {
        BuildOutcome bo = buildSource("bt_crossframe_bt",
            "int rethrowFrom(Exception e) {\n"
            "    throw e;\n"
            "}\n"
            "int main() {\n"
            "    string first = \"\";\n"
            "    try {\n"
            "        try {\n"
            "            throw Exception(\"cross\");\n"
            "        } catch (Exception e) {\n"
            "            if (e.backtrace.length() >= 1) {\n"
            "                first = e.backtrace.get(0);\n"
            "            }\n"
            "            rethrowFrom(e);\n"
            "        }\n"
            "    } catch (Exception e2) {\n"
            "        if (e2.backtrace.length() != 1) return 100;\n"
            "        if (first == e2.backtrace.get(0)) return 7;\n"
            "        return 101;\n"
            "    }\n"
            "    return 1;\n"
            "}\n");
        REQUIRE(bo.ok);
        CompiledModule mod = loadBuilt("bt_crossframe_bt");
        VmExecutor exec;
        CHECK(exec.Execute(mod) == 7,
              "the cross-frame rethrow reads back the first snapshot "
              "untouched");
    }
    PASS();
}

void run_backtrace_tests() {
    TestFormatBacktraceFrameShapes();
    TestBacktraceCarriesRealSourceFile();
    TestThrowMessagePassthrough();
    TestThrowEmptyMessageFallsBackToClassName();
    TestRethrowKeepsMessage();
    TestInvalidCastIsCatchable();
    TestUserConstructedInvalidCast();
    TestStripDebugInfoRemovesAnchors();
    TestUncaughtBacktraceTextByteExact();
    TestExceptionBacktraceFieldByteExact();
    TestUserThrowBacktraceCapturedAtThrowSite();
    TestUnthrownExceptionBacktraceStaysEmpty();
    TestSameInstanceSecondThrowKeepsFirstShot();
    TestBareRethrowKeepsBacktraceUnchanged();
    TestCrossFrameRethrowKeepsFirstShot();
}
