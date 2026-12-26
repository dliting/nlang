# 包管理器（v0.16.25）实施计划

> 版本注记（2026-12-26交付时补记）：本计划写作时按当时预约记为v0.17.0；交付时按用户指示改盖0.16.x线首个空槽v0.16.25（0.16.21至0.16.24为验证线预约槽），0.17.x编号让出。文内各任务的v0.17.0字样系计划时既文，均按v0.16.25理解。

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development (recommended) or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking. 本计划按自主开发流程执行：执行方式裁定见文末，过程不交互。

**目标：** 交付 v0.17.0 包管理器首版：`.nproj` 依赖声明与内嵌 manifest（容器格式1.2）、本地目录注册表、npkg install/publish/list、锁文件与 ncc/nvm 锁消费。

**架构：** 新静态库 `nlang_pkg`（`src/pkg`，公共头 `include/nlang/pkg`，仅依赖 `nlang_core` 与 tinyxml2），按 D9 表承载 VersionRange/Manifest/ProjectFile/LockFile/Registry/Resolver 六个单元。npkg 是其上的薄 CLI。ncc/nvm 只读锁不解析。编译器对清单语义零知识：ncc main 把序列化好的 manifest 字节递给 `BuildParams.m_manifestMember`，ModuleBuilderUnits 按字节入容器。搜索路径在 Project 与 Local 之间新增 `project packages` 层。

**技术栈：** C++17、tinyxml2、FNV-1a 64（core 的 `NcuChecksum`，`include/nlang/core/NcuPackage.h:36`）、Python e2e（run.py 模型）、CMake＋ctest（build-dev，Visual Studio 生成器，测试可执行文件在 `build-dev/tests/Debug/`）。

**规格：** `docs/dev/package_manager_design.md`（D1-D10 裁决、§四落地顺序、§五验收面）。执行者须先读设计文档再读本计划。

## 全局约束

1. source size guard：每文件≤500行、每函数≤50行（`tools/source_size_guard/check_source_size.py`），不新增 allowlist 豁免；npkg 的 main 按命令拆 TU。
2. `nlang_pkg` 仅依赖 `nlang_core` 与 tinyxml2（PRIVATE 链接）；`nlang_compiler` 与 `nlang_vm` 不得依赖 `nlang_pkg`（layering guard 断言6/7 双面＋断言4补 `nlang_pkg` 模式）；工具（ncc/nvm/npkg）可链 `nlang_pkg`。
3. layering guard 全绿：仓库扫描＋`--selftest`；本计划新增断言6（pkg include 面）、断言7（pkg CMake 面）、断言4补 pkg 模式、fixture 对 `a6_src_pkg`/`a7_src_pkg`。
4. 确定性：同一输入产出同一 manifest 字节与同一锁字节；依赖按名排序、LF 行尾。
5. 失败一律 `EXIT_TOOL_FAILURE`（1，`include/nlang/core/ExitCodes.h`），诊断之外无第二个退出码面。
6. 用户可写文件（.nproj、锁、manifest 成员）一律过 `Utf8ContentCheck` 面或由工具自写（UTF-8、LF）。
7. 无向后兼容（项目既定）：容器读取器拒绝 `minor > 当前`；旧工程（无新节）零回归。
8. 手册中文文风：短句、不串联破折号、不堆分号；缩略语全称与括号缩略同行。中英手册树成对（`docs/user_manual/zh` 与 `/en`）；交付后跑 `tools/manual_sync_check.py --update` 更新基线。
9. Windows 大小写折叠沿 DedupKey 哲学；包名字符集 `[A-Za-z0-9_][A-Za-z0-9._-]*`（排除路径分隔与空白，杜绝目录逃逸）。
10. 工作区文件为 CRLF、仓库存 LF：新文件按 LF 写入；改动既有文件前核对字节；不用 `sed -i`。

## 审阅焦点

以下输入类无任何任务的既有测试覆盖，却最可能咬到真实使用者。每条已把钉死它的测试指派给拥有代码的任务：

1. **包名与 stdlib 领域包同名（如 `math`）**：合理预期是商店版压制 stdlib 同名包（D7 特性）。→ Task 9 在 `tests/test_vm/test_library_search_path.cpp` 加层序断言（packageDirs 条目位于 Project 与 Local 之间）；文档在 Task 10 明示该特性。
2. **锁在而商店文件被手删**：合理预期是报错指名缺失文件并指向 `npkg install`，不是神秘的加载失败。→ Task 4 `ValidateProjectLock` 单测（缺文件具名＋文案含 npkg install）＋ Task 10 e2e（改 .nproj 触发锁过期同面）。
3. **多注册表同名同版本不同字节**：合理预期是候选并集、取包先到先得、锁记 origin 与 checksum。→ Task 6 `LocateRegistryPackage` 首胜单测＋Task 10 e2e（双注册表断言锁 origin 与程序输出取前者）。
4. **手工把包拷错版本槽（路径 name@version 与内嵌 manifest 不符）**：合理预期是具名报错点名双方。→ Task 6 `ReadPackageManifest` 身份不符单测。
5. **manifest 成员键 `package.manifest` 与真实单元路径撞名**：合理预期是写入器重复键拒绝。→ Task 5 writer AddMember 同键 Unit＋Manifest 拒绝单测＋`HasUnitMember("package.manifest")` 为 false。

## 任务依赖

Task 1（VersionRange）→ 2（Manifest）→ 3（Utf8 下沉＋ProjectFile 迁入）→ 4（LockFile）→ 5（容器1.2）→ 6（Registry）→ 7（Resolver）→ 8（npkg）→ 9（ncc/nvm 锁消费）→ 10（e2e、文档、版本盖章）。Task 9 只依赖 3＋4，但因 e2e 闭环排在 8 后。每个任务独立可停靠、独立提交。

---

### Task 1：nlang_pkg 骨架＋VersionRange＋layering guard 的 pkg 面

**文件：**
- Create: `include/nlang/pkg/VersionRange.h`
- Create: `src/pkg/VersionRange.cpp`
- Create: `src/pkg/CMakeLists.txt`
- Create: `tests/test_npkg/test_version_range.cpp`
- Modify: `CMakeLists.txt:340`（根，`add_subdirectory(src/3rdparty/tinyxml2)` 之后插 `add_subdirectory(src/pkg)`）
- Modify: `tests/CMakeLists.txt`（test_projectfile 注册块之后，约2050行，新增 test_npkg 注册块）
- Modify: `tools/layering_guard.py`（PKG_ZONES、断言6/7、断言4补模式、FIXTURE_PAIRS）
- Create: `tests/fixtures/layering/a6_src_pkg/violation/{src/pkg/Bad.cpp, include/nlang/vm/Fake.h}`
- Create: `tests/fixtures/layering/a6_src_pkg/clean/{src/pkg/Ok.cpp, include/nlang/pkg/VersionRange.h, include/nlang/core/NcuPackage.h}`
- Create: `tests/fixtures/layering/a7_src_pkg/violation/src/pkg/CMakeLists.txt`
- Create: `tests/fixtures/layering/a7_src_pkg/clean/src/pkg/CMakeLists.txt`

**接口：**
- Consumes: 无（纯 STL）。
- Produces（命名空间 `nlang::pkg`，后续所有任务共用）：

```cpp
struct Version {
    uint32_t major = 0, minor = 0, patch = 0;
    static bool Parse(std::string_view text, Version& out,
                      std::string* error = nullptr);
    std::string ToString() const;
    int Compare(const Version& other) const;
    bool operator==(const Version& o) const { return Compare(o) == 0; }
    bool operator!=(const Version& o) const { return Compare(o) != 0; }
    bool operator<(const Version& o) const { return Compare(o) < 0; }
    bool operator>(const Version& o) const { return Compare(o) > 0; }
};
enum class RangeKind : uint8_t { Exact, Caret, Any };
struct VersionRange {
    RangeKind kind = RangeKind::Any;
    Version bound;  //Exact：目标版本；Caret：下界
    static bool Parse(std::string_view text, VersionRange& out,
                      std::string* error = nullptr);
    bool Satisfies(const Version& v) const;
    std::string ToString() const;
};
```

语义（D1）：版本为三段非负整数（u32 域、无前导零、恰好两点）；约束三形态 `1.2.3`（精确）、`^1.2.3`（兼容）、`*`（任意），其余报错。兼容段对齐 npm 含 0.x 特例：`^1.2.3` 即 `>=1.2.3 <2.0.0`；`^0.2.3` 即 `>=0.2.3 <0.3.0`；`^0.0.3` 即 `=0.0.3`。

- [ ] **步骤1：写失败测试** `tests/test_npkg/test_version_range.cpp`（沿 test_projectfile.cpp 的 CHECK/g_failures/plain-main 风格）：

```cpp
//tests/test_npkg/test_version_range.cpp - version/range parse matrix
//(design D1, acceptance §五: three legal forms, leading zeros, four
//segments, unknown symbols, the ^0.0.x and ^0.x.y special cases,
//satisfies boundaries).
#include "nlang/pkg/VersionRange.h"
#include <cstdio>
#include <string>

using nlang::pkg::Version;
using nlang::pkg::VersionRange;
using nlang::pkg::RangeKind;

static int g_failures = 0;
#define CHECK(cond) DoCheck((cond), #cond, __LINE__)
static void DoCheck(bool ok, const char* text, int line) {
    if (!ok) { ++g_failures; std::printf("FAIL line %d: %s\n", line, text); }
}

static Version V(const char* s) {
    Version v; std::string err;
    CHECK(Version::Parse(s, v, &err));
    return v;
}

static void GoodVersion(const char* s) {
    Version v; std::string err;
    CHECK(Version::Parse(s, v, &err));
    CHECK(v.ToString() == s);
}
static void BadVersion(const char* s) {
    Version v; std::string err;
    CHECK(!Version::Parse(s, v, &err));
    CHECK(!err.empty());
}
static void BadRange(const char* s) {
    VersionRange r; std::string err;
    CHECK(!VersionRange::Parse(s, r, &err));
    CHECK(!err.empty());
}
static void Satisfies(const char* range, const char* version, bool yes) {
    VersionRange r; std::string err;
    CHECK(VersionRange::Parse(range, r, &err));
    CHECK(r.Satisfies(V(version)) == yes);
}

int main() {
    GoodVersion("1.2.3"); GoodVersion("0.0.0"); GoodVersion("0.2.0");
    GoodVersion("4294967295.0.0");  //u32 域上界
    BadVersion("01.2.3");   //前导零
    BadVersion("1.02.3");
    BadVersion("1.2.3.4");  //四段
    BadVersion("1.2");      //两段
    BadVersion("1..3");     //空段
    BadVersion("1.2.");
    BadVersion("1.2.x");    //非数字
    BadVersion("1.2.-3");   //负号
    BadVersion("4294967296.0.0");  //u32 溢出
    BadVersion(" 1.2.3");   //空白
    BadVersion("1.2.3 ");
    BadVersion("");
    CHECK(V("1.2.3") < V("1.2.4"));
    CHECK(V("1.2.9") < V("1.3.0"));
    CHECK(V("1.9.9") < V("2.0.0"));
    CHECK(V("1.2.3") == V("1.2.3"));
    CHECK(V("2.0.0") > V("1.9.9"));

    VersionRange r; std::string err;
    CHECK(VersionRange::Parse("*", r, &err));  CHECK(r.kind == RangeKind::Any);
    CHECK(VersionRange::Parse("1.2.3", r, &err));
    CHECK(r.kind == RangeKind::Exact);  CHECK(r.bound == V("1.2.3"));
    CHECK(VersionRange::Parse("^1.2.3", r, &err));
    CHECK(r.kind == RangeKind::Caret);  CHECK(r.bound == V("1.2.3"));
    BadRange("^1.2");   BadRange("^");   BadRange("^*");
    BadRange("~1.2.3"); BadRange(">=1.0.0");  BadRange("1.*");
    BadRange("v1.2.3"); BadRange("");    BadRange(" 1.2.3");
    CHECK(VersionRange::Parse("^1.2.3", r, &err) && r.ToString() == "^1.2.3");
    CHECK(VersionRange::Parse("*", r, &err) && r.ToString() == "*");
    CHECK(VersionRange::Parse("1.2.3", r, &err) && r.ToString() == "1.2.3");

    Satisfies("*", "999.999.999", true);
    Satisfies("1.2.3", "1.2.3", true);
    Satisfies("1.2.3", "1.2.4", false);
    Satisfies("^1.2.3", "1.2.3", true);
    Satisfies("^1.2.3", "1.9.9", true);
    Satisfies("^1.2.3", "2.0.0", false);
    Satisfies("^1.2.3", "1.2.2", false);
    Satisfies("^0.2.3", "0.2.3", true);
    Satisfies("^0.2.3", "0.2.9", true);
    Satisfies("^0.2.3", "0.3.0", false);
    Satisfies("^0.0.3", "0.0.3", true);
    Satisfies("^0.0.3", "0.0.4", false);

    if (g_failures) { std::printf("%d failure(s)\n", g_failures); return 1; }
    std::printf("all tests passed\n");
    return 0;
}
```

- [ ] **步骤2：注册并确认失败**。`tests/CMakeLists.txt` 在 test_projectfile 块后新增：

```cmake
#Package-manager unit tests (v0.17.0): one small executable per pkg
#unit file, each linking the library under test plus nlang_core (the
#FNV checksum face) and tinyxml2.
foreach(pkg_test test_version_range)
    add_executable(test_pkg_${pkg_test} test_npkg/${pkg_test}.cpp)
    target_link_libraries(test_pkg_${pkg_test}
        PRIVATE nlang_pkg nlang_core tinyxml2)
    add_test(NAME pkg_${pkg_test}_tests COMMAND test_pkg_${pkg_test})
endforeach()
```

Run: `cmake --build build-dev --target test_pkg_version_range --config Debug`
预期：失败（找不到 `nlang/pkg/VersionRange.h`，nlang_pkg 目标不存在）。

- [ ] **步骤3：实现**。`include/nlang/pkg/VersionRange.h`（接口即上方 Produces 块，配头注释：三段版本、三形态约束、npm 兼容段规则、u32 域无前导零）。`src/pkg/VersionRange.cpp`：

```cpp
#include "nlang/pkg/VersionRange.h"
#include <cctype>
#include <cstdio>
#include <string>
#include <string_view>

namespace nlang::pkg
{
namespace
{
//One decimal number: u32 domain, no leading zeros ("0" itself legal).
//pos stops at the first non-digit.
bool ParseSegment(std::string_view text, size_t& pos, uint32_t& out)
{
    if (pos >= text.size()
        || !std::isdigit(static_cast<unsigned char>(text[pos])))
        return false;
    const size_t digitsStart = pos;
    uint64_t value = 0;
    while (pos < text.size()
        && std::isdigit(static_cast<unsigned char>(text[pos])))
    {
        value = value * 10 + static_cast<uint64_t>(text[pos] - '0');
        if (value > 4294967295ull)
            return false;
        ++pos;
    }
    if (pos - digitsStart > 1 && text[digitsStart] == '0')
        return false;
    out = static_cast<uint32_t>(value);
    return true;
}

void Fail(std::string* error, const char* what, std::string_view text)
{
    if (error)
        *error = std::string(what) + " '" + std::string(text) + "'";
}
} //namespace

int Version::Compare(const Version& other) const
{
    if (major != other.major)
        return major < other.major ? -1 : 1;
    if (minor != other.minor)
        return minor < other.minor ? -1 : 1;
    if (patch != other.patch)
        return patch < other.patch ? -1 : 1;
    return 0;
}

std::string Version::ToString() const
{
    char buffer[32];
    std::snprintf(buffer, sizeof(buffer), "%u.%u.%u", major, minor, patch);
    return buffer;
}

bool Version::Parse(std::string_view text, Version& out, std::string* error)
{
    static const char* kShape =
        "not a three-segment version (expected MAJOR.MINOR.PATCH)";
    Version parsed;
    size_t pos = 0;
    const char* fail = nullptr;
    if (!ParseSegment(text, pos, parsed.major))
        fail = kShape;
    else if (pos >= text.size() || text[pos] != '.')
        fail = kShape;
    else if (!ParseSegment(text, ++pos, parsed.minor))
        fail = kShape;
    else if (pos >= text.size() || text[pos] != '.')
        fail = kShape;
    else if (!ParseSegment(text, ++pos, parsed.patch))
        fail = kShape;
    else if (pos != text.size())
        fail = "trailing characters after the third segment";
    if (fail)
    {
        Fail(error, fail, text);
        return false;
    }
    out = parsed;
    return true;
}

bool VersionRange::Parse(std::string_view text, VersionRange& out,
    std::string* error)
{
    if (text == "*")
    {
        out.kind = RangeKind::Any;
        out.bound = Version();
        return true;
    }
    std::string_view number = text;
    if (!number.empty() && number[0] == '^')
    {
        number.remove_prefix(1);
        Version bound;
        if (!Version::Parse(number, bound, error))
        {
            if (error)
                *error = "not a valid range (after '^'): " + *error;
            return false;
        }
        out.kind = RangeKind::Caret;
        out.bound = bound;
        return true;
    }
    Version exact;
    if (!Version::Parse(number, exact, error))
    {
        if (error)
            *error = "not a valid range (expected *, ^X.Y.Z or X.Y.Z): "
                + *error;
        return false;
    }
    out.kind = RangeKind::Exact;
    out.bound = exact;
    return true;
}

bool VersionRange::Satisfies(const Version& v) const
{
    switch (kind)
    {
    case RangeKind::Any:
        return true;
    case RangeKind::Exact:
        return v.Compare(bound) == 0;
    case RangeKind::Caret:
        if (v.Compare(bound) < 0)
            return false;
        //npm 兼容段：首非零段之前的段全部钉住。
        if (bound.major > 0)
            return v.major == bound.major;
        if (bound.minor > 0)
            return v.minor == bound.minor;
        return v.Compare(bound) == 0;
    }
    return false;
}

std::string VersionRange::ToString() const
{
    switch (kind)
    {
    case RangeKind::Any: return "*";
    case RangeKind::Caret: return "^" + bound.ToString();
    case RangeKind::Exact: return bound.ToString();
    }
    return "*";
}

} //namespace nlang::pkg
```

`src/pkg/CMakeLists.txt`：

```cmake
#nlang_pkg — the package-manager library (v0.17.0, design D9): versions
#and ranges, the embedded manifest, the .nproj reader, the lock file,
#the local registry and the resolver. Sits above nlang_core (NcuChecksum,
#the .npkg reader) and beside the compiler/vm pair; they never link it.
add_library(nlang_pkg
    VersionRange.cpp
)
target_include_directories(nlang_pkg
    PUBLIC
        $<BUILD_INTERFACE:${PROJECT_SOURCE_DIR}/include>
    PRIVATE
        ${CMAKE_CURRENT_SOURCE_DIR}
)
```

根 `CMakeLists.txt` 在 `add_subdirectory(src/3rdparty/tinyxml2)`（340行）之后插 `add_subdirectory(src/pkg)`。

- [ ] **步骤4：跑测试确认通过**。Run: `cmake --build build-dev --target test_pkg_version_range --config Debug && build-dev/tests/Debug/test_pkg_version_range.exe`
预期：`all tests passed`。

- [ ] **步骤5：layering guard 的 pkg 面**。`tools/layering_guard.py`：

```python
PKG_ZONES = ("src/pkg", "include/nlang/pkg", "include/nlang/core",
             "src/3rdparty")
PKG_PRIVATE_DIRS = ("src/pkg",)
```
`SOURCE_ASSERTIONS` 追加 `(6, [("src/pkg", PKG_PRIVATE_DIRS), ("include/nlang/pkg", ())])`；`ZONES_BY_ASSERTION` 加 `6: PKG_ZONES`；`CMAKE_ASSERTIONS` 追加：

```python
    (7, [("src/pkg/CMakeLists.txt",
          ("nlang_compiler", "nlang_vm",
           "${PROJECT_SOURCE_DIR}/src/compiler",
           "${PROJECT_SOURCE_DIR}/src/vm"))]),
```
断言4的 `src/compiler/CMakeLists.txt` 模式元组补 `"nlang_pkg"`（编译器 CMake 面不得出现 pkg）。`FIXTURE_PAIRS` 追加 `(6, "a6_src_pkg"), (7, "a7_src_pkg")`。

fixture（镜像既有 fixture 的目录形态）：
- `a6_src_pkg/violation/src/pkg/Bad.cpp`：`#include "nlang/vm/Fake.h"`；`a6_src_pkg/violation/include/nlang/vm/Fake.h`：空 stub（`#pragma once`）。解析命中 zone 外 → ASSERT6。
- `a6_src_pkg/clean/src/pkg/Ok.cpp`：`#include "nlang/pkg/VersionRange.h"` 与 `#include "nlang/core/NcuPackage.h"`；两个被含文件为空 stub 放在 clean 树同路径 → 全在 zone 内。
- `a7_src_pkg/violation/src/pkg/CMakeLists.txt`：`target_link_libraries(nlang_pkg PRIVATE nlang_compiler)` → ASSERT7。
- `a7_src_pkg/clean/src/pkg/CMakeLists.txt`：`target_link_libraries(nlang_pkg PRIVATE nlang_core)` → 干净。

Run: `python tools/layering_guard.py && python tools/layering_guard.py --selftest`
预期：0 violation、全 fixture OK。

- [ ] **步骤6：提交**。

```bash
git add include/nlang/pkg/VersionRange.h src/pkg/ tests/test_npkg/ tests/CMakeLists.txt CMakeLists.txt tools/layering_guard.py tests/fixtures/layering/a6_src_pkg/ tests/fixtures/layering/a7_src_pkg/
git commit -m "feat(pkg): add nlang_pkg with the version and range parser plus its layering guard face"
```

---

### Task 2：Manifest（内嵌清单＋depsHash）

**文件：**
- Create: `include/nlang/pkg/Manifest.h`
- Create: `src/pkg/Manifest.cpp`
- Create: `tests/test_npkg/test_manifest.cpp`
- Modify: `src/pkg/CMakeLists.txt`（加 Manifest.cpp；`target_link_libraries(nlang_pkg PRIVATE nlang_core tinyxml2)`）
- Modify: `tests/CMakeLists.txt`（foreach 列表加 `test_manifest`）

**接口：**
- Consumes: VersionRange（Task 1）；`nlang::NcuChecksum`（`nlang/core/NcuPackage.h`）。
- Produces（Task 3/4/5/6/7/8/9 共用）：

```cpp
#include "nlang/pkg/VersionRange.h"
//…
namespace nlang::pkg {
struct ManifestDependency {
    std::string name;   //包名（IsValidPackageName 域）
    VersionRange range;
};
struct Manifest {
    std::string name;
    Version version;
    std::vector<ManifestDependency> dependencies;  //装载时按名排序
};
//确定化序列化（D2）：固定模板、依赖按名排序、LF、无 XML 声明行。
std::string SerializeManifest(const Manifest& manifest);
//严格解析内嵌形态：根必须 <Manifest> 且恰有 name/version 属性，子节
//只允许 <Dep name range>；任何偏差 false + *error。
bool ParseManifest(std::string_view bytes, Manifest& out, std::string* error);
//依赖块规范形的 FNV-1a 64：名排序后每行 `name@range\n` 连接；空依赖
//＝空串的哈希。工程名与 version 不入哈希（D6）。
uint64_t ComputeDepsHash(const std::vector<ManifestDependency>& deps);
//包名字符集 [A-Za-z0-9_][A-Za-z0-9._-]*。
bool IsValidPackageName(std::string_view name);
} //namespace nlang::pkg
```

序列化字节形（golden，测试钉死）：

```xml
<Manifest name="mylib" version="1.2.0">
    <Dependencies>
        <Dep name="json" range="^1.0.0"/>
    </Dependencies>
</Manifest>
```

自主微裁定（记录）：写入端用手写固定模板而非 tinyxml2 XMLPrinter，为的是把「同一输入两次写出字节全同」钉成模板级事实（验收面要求）；解析端 tinyxml2（与设计 D2「tinyxml2两端共用」的偏差仅为写入端的实现选择，形态仍是标准 XML）。

- [ ] **步骤1：写失败测试** `tests/test_npkg/test_manifest.cpp`（CHECK 风格同 Task 1）：

```cpp
#include "nlang/pkg/Manifest.h"
#include "nlang/core/NcuPackage.h"
#include <algorithm>
#include <cstdio>
#include <string>

using namespace nlang;
using namespace nlang::pkg;

//…CHECK/DoCheck/g_failures 同 Task 1…

int main() {
    // IsValidPackageName 矩阵
    CHECK(IsValidPackageName("a"));
    CHECK(IsValidPackageName("A_b.c-d9"));
    CHECK(IsValidPackageName("1st"));
    CHECK(!IsValidPackageName(""));
    CHECK(!IsValidPackageName("-x"));   //首字符不允许 '-'
    CHECK(!IsValidPackageName(".x"));
    CHECK(!IsValidPackageName("a b"));  //空白
    CHECK(!IsValidPackageName("a/b"));  //路径分隔
    CHECK(!IsValidPackageName("a\\b"));
    CHECK(!IsValidPackageName("包"));

    // 序列化 golden 与确定化
    Manifest m;
    m.name = "mylib";
    CHECK(Version::Parse("1.2.0", m.version));
    ManifestDependency d; d.name = "json";
    CHECK(VersionRange::Parse("^1.0.0", d.range));
    m.dependencies.push_back(d);
    const std::string expected =
        "<Manifest name=\"mylib\" version=\"1.2.0\">\n"
        "    <Dependencies>\n"
        "        <Dep name=\"json\" range=\"^1.0.0\"/>\n"
        "    </Dependencies>\n"
        "</Manifest>\n";
    const std::string once = SerializeManifest(m);
    CHECK(once == expected);
    CHECK(SerializeManifest(m) == once);  //两写字节全同

    // 依赖按名排序：倒序输入 → 排序输出
    Manifest m2;
    m2.name = "app"; Version::Parse("0.1.0", m2.version);
    ManifestDependency a, b; a.name = "zeta"; b.name = "alpha";
    VersionRange::Parse("^1.0.0", a.range); VersionRange::Parse("*", b.range);
    m2.dependencies = {a, b};
    const std::string sorted = SerializeManifest(m2);
    CHECK(sorted.find("alpha") < sorted.find("zeta"));
    Manifest round; std::string err;
    CHECK(ParseManifest(sorted, round, &err));
    CHECK(round.dependencies.size() == 2);
    CHECK(round.dependencies[0].name == "alpha");

    // 往返：序列化→解析→再序列化＝字节全同
    Manifest rt; std::string e2;
    CHECK(ParseManifest(SerializeManifest(m), rt, &e2));
    CHECK(SerializeManifest(rt) == expected);

    // 严格解析拒绝面
    Manifest bad; std::string why;
    CHECK(!ParseManifest("<M name=\"x\" version=\"1.0.0\"/>", bad, &why));
    CHECK(!ParseManifest("<Manifest version=\"1.0.0\"/>", bad, &why));
    CHECK(!ParseManifest("<Manifest name=\"x\" version=\"1.0\"/>", bad, &why));
    CHECK(!ParseManifest(
        "<Manifest name=\"x\" version=\"1.0.0\"><Dep name=\"a\" "
        "range=\"^1.0.0\"/></Manifest>", bad, &why));  //Dep 必须在 Dependencies 内
    CHECK(!ParseManifest(
        "<Manifest name=\"x\" version=\"1.0.0\"><Dependencies>"
        "<Dep name=\"a\" range=\"nope\"/></Dependencies></Manifest>",
        bad, &why));
    CHECK(!ParseManifest(
        "<Manifest name=\"x\" version=\"1.0.0\"><Dependencies>"
        "<Dep name=\"a b\" range=\"*\"/></Dependencies></Manifest>",
        bad, &why));
    CHECK(!ParseManifest(
        "<Manifest name=\"x\" version=\"1.0.0\"><Dependencies>"
        "<Dep name=\"a\" range=\"*\"/><Dep name=\"a\" range=\"^1\"/>"
        "</Dependencies></Manifest>", bad, &why));  //重名依赖
    CHECK(!ParseManifest(SerializeManifest(m) + "junk", bad, &why));
    CHECK(!ParseManifest("", bad, &why));

    // depsHash：序不敏感、range 敏感、名敏感、空依赖＝空串哈希
    ManifestDependency x, y; x.name = "a"; y.name = "b";
    VersionRange::Parse("^1.0.0", x.range); VersionRange::Parse("*", y.range);
    const uint64_t h1 = ComputeDepsHash({x, y});
    const uint64_t h2 = ComputeDepsHash({y, x});
    CHECK(h1 == h2);
    ManifestDependency x2; x2.name = "a";
    VersionRange::Parse("^2.0.0", x2.range);
    CHECK(ComputeDepsHash({x2, y}) != h1);   //改 range 即变
    ManifestDependency x3; x3.name = "c";
    x3.range = x.range;
    CHECK(ComputeDepsHash({x3, y}) != h1);   //改名即变
    CHECK(ComputeDepsHash({}) == NcuChecksum("", 0));
    //…g_failures 汇总返回同 Task 1…
}
```

- [ ] **步骤2：注册并确认失败**。Run: `cmake --build build-dev --target test_pkg_manifest --config Debug`。预期：失败（无 Manifest.h）。

- [ ] **步骤3：实现** `include/nlang/pkg/Manifest.h`（接口如上）＋ `src/pkg/Manifest.cpp`：
  - `SerializeManifest`：按名排序（拷贝局部 vector）后按 golden 模板逐行拼字符串；属性值经局部 `EscapeAttr`（包名/版本/range 字符集本就不含 XML 特殊字符，转义是纵深防御）。
  - `ParseManifest`：tinyxml2 `XMLDocument::Parse`（无 BOM 面，字节来自容器成员）→ 根元素名必须是 `Manifest`、属性恰 `name`/`version` → `IsValidPackageName` + `Version::Parse` → 子元素只允许 `Dependencies` 内的 `Dep`（属性恰 `name`/`range`），逐个校验并拒绝重名 → 读出后按名排序。
  - `ComputeDepsHash`：拷贝排序，拼 `name@range\n` 连接串，`NcuChecksum` 收尾。
  - `IsValidPackageName`：首字符 `[A-Za-z0-9_]`，其余 `[A-Za-z0-9._-]`，长度≥1。
- [ ] **步骤4：跑测试确认通过**。Run: `cmake --build build-dev --target test_pkg_manifest --config Debug && build-dev/tests/Debug/test_pkg_manifest.exe`。预期：`all tests passed`。
- [ ] **步骤5：提交** `git commit -m "feat(pkg): add the embedded manifest with deterministic serialization and the deps hash"`（含 CMake 两处）。

---

### Task 3：Utf8 下沉 core＋ProjectFile 迁入 nlang_pkg 并扩展

**背景裁定（自主记录）：** ProjectFile 迁入 nlang_pkg 后仍需 `Utf8ContentCheck`（现为 `nlang/compiler/Utf8.h`）。让 pkg 直接含编译器公共头会把编译器面引进 pkg zone（face 过宽），借编 Utf8.cpp 则是守卫哲学明确反对的 borrowed source。裁定：**Utf8 下沉 nlang_core**（`include/nlang/core/Utf8.h`＋`src/core/Utf8.cpp`）。「.n 与 .nproj 共享的 UTF-8 输入契约」本就是 scanner（编译器）与工程装载器（pkg）两个上层共用的字节级工具，放 core 与 DAG 一致（core ← {compiler, pkg}），现有消费者仅四处，全部机械更新。行为零变化，`tests/test_compiler/test_scanner.cpp` 的 `TestUtf8ContentCheck` 既有用例即回归护栏。

**文件：**
- Move: `include/nlang/compiler/Utf8.h` → `include/nlang/core/Utf8.h`（去 `NLANG_COMPILER_API` 与 `TypeDef.h`；core 无导出宏，NcuPackage.h 先例；头注释路径改 core/Utf8.h）
- Move: `src/compiler/Utf8.cpp` → `src/core/Utf8.cpp`（include 路径更新，去 API 宏）
- Modify: `src/compiler/ScriptScanner.cpp:11`（`"nlang/compiler/Utf8.h"` → `"nlang/core/Utf8.h"`）
- Modify: `src/compiler/CMakeLists.txt:72`（删 Utf8.cpp）；`src/core/CMakeLists.txt`（列表加 Utf8.cpp）
- Modify: `tests/test_compiler/test_scanner.cpp:12`（include 路径更新；其链接经 nlang_compiler→nlang_core 传递解析，无需其他改动）
- Move: `src/tools/ncc/ProjectFile.{h,cpp}` → `include/nlang/pkg/ProjectFile.h`＋`src/pkg/ProjectFile.cpp`（命名空间 `nlang::pkg`；include guard 改 `#pragma once`；`.cpp` 的 `nlang/compiler/Utf8.h` 改 `nlang/core/Utf8.h`）
- Modify: `src/tools/ncc/CMakeLists.txt`（源列表去 ProjectFile.cpp；`target_link_libraries` 加 `nlang_pkg`）
- Modify: `src/tools/ncc/main.cpp`（`ProjectFile.h` include 改 `nlang/pkg/ProjectFile.h`；`ProjectFile`/`ProjectFile::Load` 经 `using nlang::pkg::ProjectFile;` 局部别名或全限定，调用点不动）
- Move: `tests/test_ncc/test_projectfile.cpp` → `tests/test_npkg/test_projectfile.cpp`
- Modify: `tests/CMakeLists.txt`（删 2029-2049 的 test_projectfile 注册；foreach 列表加 `test_projectfile`）
- Modify: `src/pkg/CMakeLists.txt`（加 ProjectFile.cpp；链 tinyxml2 与 nlang_core）

**接口：**
- Consumes: VersionRange、Manifest（依赖项复用 `ManifestDependency`，不另立 ProjectDependency——.nproj 的 `<Dependencies>` 与 manifest 子节同形，D2）；tinyxml2；`nlang::Utf8ContentCheck`（core 新址）。
- Produces（Task 5/8/9 依赖）：

```cpp
namespace nlang::pkg {
struct ProjectFile {
    std::string name;        //既有：模块/产物名
    std::string projectDir;  //既有：.nproj 绝对目录
    std::string outputDir;   //既有
    std::string version;     //新增：""＝未声明（不内嵌 manifest、不可发布）
    std::vector<std::string> sources;        //既有
    std::vector<std::string> importPaths;    //既有
    std::vector<std::string> nativeMembers;  //既有
    std::vector<ManifestDependency> dependencies;  //新增：<Dep> 文件序
    static bool Load(const std::string& projectPath, ProjectFile& out,
                     std::string& errorMessage);
};
} //namespace nlang::pkg
```

Load 新校验（错误文案与既有风格同级具名）：`version` 属性出现则必须可解析为 Version；`<Dep>` 的 `name` 过 `IsValidPackageName`、`range` 过 `VersionRange::Parse`；同工程内 `<Dep>` 重名拒绝（与重复 `<File>` 同规则）；`<Dependencies>` 至多一个。

- [ ] **步骤1：迁移前基线**。Run: `cmake --build build-dev --config Debug --target test_projectfile test_scanner && build-dev/tests/Debug/test_projectfile.exe && build-dev/tests/Debug/test_scanner.exe`。预期：全绿（迁移前的行为基线）。
- [ ] **步骤2：Utf8 下沉**（纯移动＋机械更新，无行为变化）。按上方文件清单移动 Utf8.{h,cpp} 并更新三处消费者＋两个 CMake 源列表。Run: `cmake --build build-dev --config Debug --target test_scanner ncc`＋`build-dev/tests/Debug/test_scanner.exe`。预期：绿（TestUtf8ContentCheck 全过）。
- [ ] **步骤3：ProjectFile 迁移（先零扩展）**。移动两文件、改命名空间与 include、ncc 改链 nlang_pkg、测试文件移到 tests/test_npkg/ 并改 include（`nlang/pkg/ProjectFile.h`）、tests/CMakeLists 换注册。Run: `cmake --build build-dev --config Debug --target test_pkg_projectfile ncc && build-dev/tests/Debug/test_pkg_projectfile.exe`。预期：既有用例零改动全绿。
- [ ] **步骤4：写扩展的失败测试**。在 `tests/test_npkg/test_projectfile.cpp` 追加（沿用该文件既有 WriteFixture/ScratchDir 助手）：

```cpp
static void NewSectionTests() {
    // 合法：version＋Dependencies 装载
    //（write_project 为该文件既有助手：写 .nproj 进 scratch 目录）
    {
        const std::string dir = ScratchDir("deps_ok");
        write_project(dir, "app",
            "<Sources><File path=\"main.n\"/></Sources>"
            "<Dependencies><Dep name=\"json\" range=\"^1.0.0\"/></Dependencies>");
        ProjectFile pf; std::string err;
        CHECK(ProjectFile::Load(dir + "/app.nproj", pf, err));
        CHECK(pf.version.empty());
        CHECK(pf.dependencies.size() == 1);
        CHECK(pf.dependencies[0].name == "json");
        CHECK(pf.dependencies[0].range.ToString() == "^1.0.0");
    }
    // version 属性合法
    {
        const std::string dir = ScratchDir("version_ok");
        write_project(dir, "mylib",
            "<Sources><File path=\"main.n\"/></Sources>", " version=\"1.2.0\"");
        ProjectFile pf; std::string err;
        CHECK(ProjectFile::Load(dir + "/mylib.nproj", pf, err));
        CHECK(pf.version == "1.2.0");
    }
    // version 非法 → 具名诊断
    {
        const std::string dir = ScratchDir("version_bad");
        write_project(dir, "mylib",
            "<Sources><File path=\"main.n\"/></Sources>", " version=\"1.2\"");
        ProjectFile pf; std::string err;
        CHECK(!ProjectFile::Load(dir + "/mylib.nproj", pf, err));
        CHECK(err.find("version") != std::string::npos);
    }
    // range 非法 → 具名诊断
    {
        const std::string dir = ScratchDir("range_bad");
        write_project(dir, "app",
            "<Sources><File path=\"main.n\"/></Sources>"
            "<Dependencies><Dep name=\"json\" range=\"^1\"/></Dependencies>");
        ProjectFile pf; std::string err;
        CHECK(!ProjectFile::Load(dir + "/app.nproj", pf, err));
        CHECK(err.find("range") != std::string::npos);
    }
    // Dep 名非法（路径逃逸）→ 具名诊断
    {
        const std::string dir = ScratchDir("name_bad");
        write_project(dir, "app",
            "<Sources><File path=\"main.n\"/></Sources>"
            "<Dependencies><Dep name=\"../evil\" range=\"*\"/></Dependencies>");
        ProjectFile pf; std::string err;
        CHECK(!ProjectFile::Load(dir + "/app.nproj", pf, err));
        CHECK(err.find("name") != std::string::npos);
    }
    // 同名依赖重名 → 拒绝
    {
        const std::string dir = ScratchDir("dup_dep");
        write_project(dir, "app",
            "<Sources><File path=\"main.n\"/></Sources>"
            "<Dependencies><Dep name=\"json\" range=\"*\"/>"
            "<Dep name=\"json\" range=\"^1.0.0\"/></Dependencies>");
        ProjectFile pf; std::string err;
        CHECK(!ProjectFile::Load(dir + "/app.nproj", pf, err));
    }
    // 既有工程（无新节）零回归由该文件既有用例钉住
}
```

（`write_project` 的第三参为根元素追加属性串；若既有助手签名不同，扩展既有助手而非另立。）
- [ ] **步骤5：跑新测试确认失败**。Run: `cmake --build build-dev --config Debug --target test_pkg_projectfile && build-dev/tests/Debug/test_pkg_projectfile.exe`。预期：新用例 FAIL（version/dependencies 未实现），既有用例仍绿。
- [ ] **步骤6：实现扩展**。`src/pkg/ProjectFile.cpp`：根元素读 `version` 属性（出现即 `Version::Parse` 校验）；`<Dependencies>` 节（至多一个）→ 每个 `<Dep>` 校验 name/range、查重、按文件序 push。
- [ ] **步骤7：跑测试与 ncc 回归**。Run: `cmake --build build-dev --config Debug --target test_pkg_projectfile ncc && build-dev/tests/Debug/test_pkg_projectfile.exe && ctest -C Debug -R "proj_" --test-dir build-dev`。预期：单测全绿；全部 proj_* e2e 绿（ncc 换链接零行为变化）。
- [ ] **步骤8：提交** `git commit -m "refactor(pkg): sink utf8 into core and move the .nproj reader into nlang_pkg with dependency declarations"`。

---

### Task 4：LockFile（锁＋商店布局＋工程锁校验）

**文件：**
- Create: `include/nlang/pkg/LockFile.h`
- Create: `src/pkg/LockFile.cpp`
- Create: `tests/test_npkg/test_lockfile.cpp`
- Modify: `src/pkg/CMakeLists.txt`（加 LockFile.cpp）
- Modify: `tests/CMakeLists.txt`（foreach 加 `test_lockfile`）

**接口：**
- Consumes: VersionRange、Manifest（`ComputeDepsHash`、`ManifestDependency`）、`NcuChecksum`、tinyxml2。
- Produces（Task 8/9 依赖）：

```cpp
namespace nlang::pkg {
struct LockEntry {
    std::string name;
    std::string version;   //规范三段式
    std::string checksum;  //整个 .npkg 的 FNV-1a 64，16位小写十六进制
    std::string origin;    //来源注册表目录
};
struct LockData {
    std::string depsHash;  //工程依赖块规范形哈希（16位小写hex）
    std::vector<LockEntry> packages;
};
bool WriteLockFile(const std::string& path, const LockData& data,
                   std::string* error);   //条目按名排序、确定化字节
bool ReadLockFile(const std::string& path, LockData& out, std::string* error);
std::string FormatChecksumHex(uint64_t hash);   //16位小写hex
uint64_t FileChecksumFnv(const std::string& path, std::string* error);
//布局代数（D6）：商店在 .nproj 旁侧。
std::string LockFilePath(const std::string& projectDir);
std::string StorePackageDir(const std::string& projectDir,
                            const std::string& name, const std::string& version);
std::string StorePackageFile(const std::string& projectDir,
                             const std::string& name, const std::string& version);
//ncc 工程模式锁校验（D7）：depsHash 不符＝依赖已变；逐条目商店文件必须
//在位。成功回填 storeDirs（锁条目序）。失败文案一律指向 npkg install。
bool ValidateProjectLock(const std::string& projectDir,
                         const std::vector<ManifestDependency>& deps,
                         LockData& lock, std::vector<std::string>& storeDirs,
                         std::string* error);
//nvm / ncc run 面：无 .nproj，商店根＝锁父目录，只查锁与商店在位。
bool LoadLockForRun(const std::string& lockPath,
                    std::vector<std::string>& storeDirs, std::string* error);
} //namespace nlang::pkg
```

锁字节形（golden，测试钉死）：

```xml
<Lock depsHash="0123456789abcdef">
    <Pkg name="json" version="1.2.0" checksum="fedcba9876543210" origin="C:/reg"/>
</Lock>
```

- [ ] **步骤1：写失败测试** `tests/test_npkg/test_lockfile.cpp`（CHECK 风格同前；ScratchDir 助手沿用 test_projectfile 的实现拷贝）：
  - 往返：写→读→字段全等；再写一次字节全同（确定化）。
  - golden：单条目锁字节等于上方模板串（origin 按实际值）。
  - 排序：乱序输入写出后按名排序。
  - `FormatChecksumHex(0)` == `"0000000000000000"`；`FileChecksumFnv` 对内容为 `"abc"` 的临时文件等于 `NcuChecksum("abc", 3)`。
  - 读拒绝：错误根元素、缺属性、checksum 非 hex、version 非三段。
  - `ValidateProjectLock`：happy path（scratch 商店：用 `StorePackageFile` 布路径写空文件＋写锁；depsHash 用 `ComputeDepsHash`）→ `storeDirs` 回填；改一个 range → 错误文案含 `npkg install`；手删商店文件 → 错误文案含缺失文件路径与 `npkg install`；锁文件不存在 → 错误文案含 `nlang.lock` 与 `npkg install`。
  - `LoadLockForRun`：happy path 回填 `<lockDir>/packages/<name>/<version>` 序列；商店缺文件 → 具名错误。
- [ ] **步骤2：注册并确认失败**（构建目标 `test_pkg_lockfile`）。
- [ ] **步骤3：实现**：
  - `WriteLockFile`：模板拼串（depsHash 属性＋排序条目）、LF；`ReadLockFile`：tinyxml2 严格解析（根 `Lock`＋必须 `depsHash`；子元素只 `Pkg`，四属性必须，逐个校验 name 字符集、version 三段、checksum 16位hex）。
  - `ValidateProjectLock`：读锁（缺→`"<path> not found; run npkg install"`）→ `lock.depsHash != FormatChecksumHex(ComputeDepsHash(deps))` → `"dependencies changed since the last npkg install; run npkg install"` → 逐条目 `StorePackageFile` 在位检查（缺失→指名文件与 `npkg install`）→ `storeDirs` 按 `StorePackageDir` 回填。
  - `LoadLockForRun`：读锁→逐条目 `<lockParent>/packages/<name>/<version>/<name>-<version>.npkg` 在位检查→回填目录序列。
- [ ] **步骤4：跑测试确认通过**。
- [ ] **步骤5：提交** `git commit -m "feat(pkg): add the lock file with store layout and project-lock validation"`。

---

### Task 5：容器格式1.2与内嵌manifest成员

**文件：**
- Modify: `include/nlang/core/NcuPackage.h:42-45`（`NcuMemberKind` 加 `Manifest = 2`；枚举注释补 manifest 成员：键 `package.manifest`、不参与导入名解析、身份权威面）
- Modify: `src/core/NcuPackageFormat.cpp:27`（`NPKG_FORMAT_MINOR` 1→2，注释补 1.2＝成员种类 Manifest；kind 字节未知值既有拒绝自动覆盖）
- Modify: `include/nlang/compiler/BuildEnvironment.h`（BuildParams 加 `std::string m_manifestMember;`，空＝无；与 `m_nativeMembers` 相邻）
- Modify: `src/compiler/ModuleBuilderUnits.cpp`（`PackNativeMembers`（208行）旁加 `PackManifestMember`；`WritePackageArtifact`（246行）在 natives 前调用）
- Modify: `src/tools/ncc/main.cpp`（工程模式块，nativeMembers 循环（314-315行）后：`project.version` 非空 → 组 Manifest → `SerializeManifest` → `params.m_manifestMember`）
- Modify: `tests/test_vm/test_ncu_package.cpp`（1.2 用例族；执行时核对该文件既有的版本拒绝常量并同步为「接受{1.0,1.1,1.2}、拒绝1.3」）

**接口：**
- Consumes: Manifest（Task 2）、ProjectFile（Task 3）、`NcuPackageWriter`。
- Produces: `NcuMemberKind::Manifest`；`BuildParams.m_manifestMember`（字节面，ncc 之外的编译器消费者零感知）；所有新产 .npkg 为 1.2。

ncc main 注入代码（放 `params.m_nativeMembers` 填充之后）：

```cpp
//The project declared a version: embed the identity manifest (D2) as
//a format-1.2 Manifest member. No version declared = no member.
if (!project.version.empty())
{
    nlang::pkg::Manifest manifest;
    manifest.name = project.name;
    if (!nlang::pkg::Version::Parse(project.version, manifest.version))
    {
        std::cerr << "Error: invalid project version '"
                  << project.version << "'\n";
        return 1;
    }
    manifest.dependencies = project.dependencies;
    params.m_manifestMember = nlang::pkg::SerializeManifest(manifest);
}
```

`PackManifestMember`（ModuleBuilderUnits.cpp，静态函数，≤20行）：

```cpp
//The embedded-manifest half of WritePackageArtifact: the bytes ncc
//main prepared ride the archive as a Manifest member keyed
//"package.manifest" - the package's identity authority (D2/D3).
//Empty bytes = the project declared no version = nothing to embed.
bool PackManifestMember(BuildEnvironment& env, NcuPackageWriter& packer)
{
    const std::string& bytes = env.Params().m_manifestMember;
    if (bytes.empty())
        return true;
    NcuMember member;
    member.modulePath = "package.manifest";
    member.bytes = bytes;
    member.kind = NcuMemberKind::Manifest;
    if (!packer.AddMember(std::move(member)))
    {
        env.Log(CLL_Fatal, "Failed to pack the package manifest.");
        return false;
    }
    return true;
}
```

- [ ] **步骤1：写失败测试**。`tests/test_vm/test_ncu_package.cpp` 追加（沿用该文件既有 writer/reader 助手）：
  - manifest 成员往返：writer 加 Unit 成员 `a.b`＋Manifest 成员（键 `package.manifest`，字节 B）→ 写 → `Open` → `ExtractMember("package.manifest")` 字节全等 B；`MemberKinds` 对应位为 `Manifest`。
  - 版本面：写出文件的头两 U16 为 1 与 2（直接读文件字节断言）；既有「拒绝更高 minor」用例的构造版本改为 1.3；既有 1.0/1.1 读取回归用例保持原样全绿。
  - kind 守卫：未知 kind 字节（3）拒绝（沿用既有手工构包路径）。
  - **审阅焦点⑤**：`AddMember(Unit, "package.manifest")` 后再 `AddMember(Manifest, "package.manifest")` → 返回 false（重复键拒绝，两序都测）；有 Manifest 成员时 `HasUnitMember("package.manifest")` 为 false（导入名解析不答 manifest 成员）。
- [ ] **步骤2：跑测试确认失败**（`test_ncu_package` 目标；Manifest kind 编译错误或断言失败）。
- [ ] **步骤3：实现**（枚举、minor、BuildParams 字段、PackManifestMember＋调用、ncc main 注入，见上方代码）。
- [ ] **步骤4：跑测试与全量回归**。Run: `cmake --build build-dev --config Debug --target test_ncu_package test_pkg_projectfile ncc && ctest -C Debug -R "ncu_package|proj_|pkg_" --test-dir build-dev`。预期：全绿（1.0/1.1 包读取不回归、全部既有 e2e 不回归）。
- [ ] **步骤5：ncc 冒烟**。scratch 工程声明 `version="0.1.0"`＋零依赖 → `ncc build -p` 产 .npkg → 用 test_ncu_package 同款手工读取验证成员表含 `package.manifest`；不声明 version 的既有 e2e 产物不含该成员。
- [ ] **步骤6：提交** `git commit -m "feat(pkg): embed package manifests as container format 1.2 members"`。

---

### Task 6：Registry（本地注册表扫描）

**文件：**
- Create: `include/nlang/pkg/Registry.h`
- Create: `src/pkg/Registry.cpp`
- Create: `tests/test_npkg/test_registry.cpp`
- Modify: `src/pkg/CMakeLists.txt`（加 Registry.cpp）
- Modify: `tests/CMakeLists.txt`（foreach 加 `test_registry`）

**接口：**
- Consumes: Manifest、VersionRange、`NcuPackageReader`（`OpenTable`＋`ExtractMember`——已按成员键取，与 kind 无关，`src/core/NcuPackageReader.cpp:150` 核实过）、std::filesystem。
- Produces（Task 7/8 依赖）：

```cpp
namespace nlang::pkg {
struct RegistryHit {
    std::string registryDir;  //首胜注册表
    std::string filePath;    //<registry>/<name>/<version>/<name>-<version>.npkg
};
//D4 的两个操作之一：name 的全部可用版本，跨注册表并集、降序。杂散目录
//（版本名不合法、缺包文件）跳过不阻断；name 缺席＝空表。纯函数不抛。
std::vector<Version> ListRegistryVersions(
    const std::vector<std::string>& registries, const std::string& name);
//操作之二：取 name@version。按输入序首个持有者胜（镜像语义）。
bool LocateRegistryPackage(const std::vector<std::string>& registries,
    const std::string& name, const Version& version,
    RegistryHit& out, std::string* error);
//身份权威（D4）：读 .npkg 的内嵌 manifest 并对照期望身份。缺 manifest
//成员（旧包/未声明version产物）、解析失败、身份不符均 false＋具名
//*error（不符时点名路径侧与内嵌侧双方）。
bool ReadPackageManifest(const std::string& npkgPath,
    const std::string& expectedName, const Version& expectedVersion,
    Manifest& out, std::string* error);
} //namespace nlang::pkg
```

- [ ] **步骤1：写失败测试** `tests/test_npkg/test_registry.cpp`。fixture 助手（本文件局部）：

```cpp
//往 scratch 注册表写一个真 .npkg：NcuPackageWriter＋SerializeManifest。
static void WriteRegistryPkg(const std::string& registryDir,
                             const std::string& name, const char* version,
                             const std::vector<ManifestDependency>& deps)
{
    Manifest m; m.name = name; Version::Parse(version, m.version);
    m.dependencies = deps;
    NcuPackageWriter w;
    NcuMember unit; unit.modulePath = name + ".main";
    unit.bytes = "unit-bytes";  //占位，内容无关
    CHECK(w.AddMember(std::move(unit)));
    NcuMember mf; mf.modulePath = "package.manifest";
    mf.bytes = SerializeManifest(m); mf.kind = NcuMemberKind::Manifest;
    CHECK(w.AddMember(std::move(mf)));
    const Version v = V(version);
    std::string err;
    CHECK(w.Write(PackageFileIn(registryDir, name, v), name, nullptr, &err));
}
```

用例：
  - 列版本：注册表A有 x 的 1.0.0/1.2.0，注册表B有 x 的 1.1.0 → 并集 {1.2.0, 1.1.0, 1.0.0} 降序；杂散目录 `x/notaversion/` 与「版本目录缺 .npkg」跳过；无名目录 → 空。
  - Locate 首胜：两注册表同名同版本 → 取输入序前者；无人持有 → false 且 error 含 `name@version`。
  - **审阅焦点④**：把 x 的 1.0.0 包文件手工放进 `x/2.0.0/` 槽 → `ReadPackageManifest` 报错同时点名路径身份与内嵌身份。
  - `ReadPackageManifest`：匹配 → true 回填 manifest；无 manifest 成员的包（writer 不加 Manifest 成员）→ 具名拒绝。
- [ ] **步骤2：注册并确认失败**。
- [ ] **步骤3：实现**（`ListRegistryVersions` 扫 `<registry>/<name>` 子目录名过 `Version::Parse`、探 `<name>-<version>.npkg` 在位、集合并集去重降序；`LocateRegistryPackage` 按输入序首个在位者；`ReadPackageManifest` 用 `OpenTable`＋`ExtractMember("package.manifest")`＋`ParseManifest`＋身份对照）。
- [ ] **步骤4：跑测试确认通过**。
- [ ] **步骤5：提交** `git commit -m "feat(pkg): add the local registry scan with first-wins fetch and identity check"`。

---

### Task 7：Resolver（解析器）

**文件：**
- Create: `include/nlang/pkg/Resolver.h`
- Create: `src/pkg/Resolver.cpp`
- Create: `tests/test_npkg/test_resolver.cpp`
- Modify: `src/pkg/CMakeLists.txt`（加 Resolver.cpp）
- Modify: `tests/CMakeLists.txt`（foreach 加 `test_resolver`）

**接口：**
- Consumes: Registry（六件）、Manifest、VersionRange。
- Produces（Task 8 依赖）：

```cpp
namespace nlang::pkg {
struct ResolveRequest {
    std::string rootName;  //需求方标签（冲突文案用，工程名或"root"）
    std::vector<ManifestDependency> rootDependencies;
    std::vector<std::string> registries;  //合成次序＝旗标在前环境在后
};
struct ResolvedPackage {
    std::string name;
    Version version;
    std::string registryDir;  //origin：首胜注册表
    std::string filePath;    //取包路径
};
struct ResolveResult {
    std::vector<ResolvedPackage> packages;  //名排序、传递闭包完备
};
bool ResolveDependencies(const ResolveRequest& request,
                          ResolveResult& out, std::string* error);
} //namespace nlang::pkg
```

算法（D5，实现在 50 行函数预算内以事件内联＋展开队列表达）：

```cpp
//每个 name 的状态：约束集（带需求方标签，单调只增）、当前 pin、
//pin 是否已展开。事件 FIFO：展开队列为 std::deque<std::string>。
//AddConstraint 内联处理：并入约束集 → ListRegistryVersions 取降序
//候选 → 挑满足全部约束的最高版；无解 → 具名冲突（点名每个需求方与
//其 range）；pin 不存在 → 置 pin 入队展开；新最高版低于当前 pin →
//收窄 pin、清展开位、重新入队（高于不可能：约束只增可行域只缩）。
//展开出队：若未展开 → LocateRegistryPackage＋ReadPackageManifest →
//其依赖逐个 AddConstraint（需求方记 name@version）→ 标记已展开。
//同一 name@version 只展开一次 → 依赖环安全收敛。结果按名排序输出。
```

- [ ] **步骤1：写失败测试** `tests/test_npkg/test_resolver.cpp`（fixture 助手从 test_registry.cpp 拷贝同款 `WriteRegistryPkg`）。场景（设计§五全列）：
  1. 单依赖：root {a ^1.0.0}，注册表 a 有 1.0.0/1.2.0 → 选 1.2.0，结果恰一条。
  2. 传递链：root {a ^1.0.0}；a 1.0.0 依赖 b ^1.0.0 → 结果含 a 与 b。
  3. 钻石同版：root {a,b}；a、b 都依赖 d ^1.0.0 → d 恰一条。
  4. 收窄重展开：d 有 1.3.0 与 1.9.0；a 依赖 d `^1.2.0`，b 依赖 d `=1.3.0`；root {a,b} → d 收窄为 1.3.0（先 pin 1.9.0 后降），结果恰一条 d 1.3.0。
  5. 冲突具名：a 依赖 x `^1.0.0`，b 依赖 x `^2.0.0`，注册表 x 有 1.x 与 2.x → false，error 文案同时含 `a`、`b` 与两个 range。
  6. 环合法：a 1.0.0 依赖 b ^1.0.0，b 1.0.0 依赖 a ^1.0.0，root {a} → 收敛，结果恰 a、b 各一条。
  7. 缺包具名：root {ghost ^1.0.0}，注册表无 ghost → false，error 含注册表目录清单。
  8. 多注册表：注册表A有 y 1.0.0，注册表B有 y 1.0.0 与 2.0.0，root {y `*`} → 选 2.0.0 且 origin 为 B（候选并集、取包时首胜按持有者）。
  9. 杂散跳过：注册表里塞 `notaversion` 目录 → 不影响解析。
- [ ] **步骤2：注册并确认失败**。
- [ ] **步骤3：实现** `src/pkg/Resolver.cpp`（≤500行/函数≤50行；状态 map 用 `std::map<std::string, NameState>` 保持事件外迭代确定性，队列 `std::deque`）。
- [ ] **步骤4：跑测试确认通过**。
- [ ] **步骤5：提交** `git commit -m "feat(pkg): add the greedy dependency resolver"`。

---

### Task 8：npkg 工具（install/publish/list）

**文件：**
- Create: `src/tools/npkg/CMakeLists.txt`
- Create: `src/tools/npkg/main.cpp`（`--version`＋命令分发＋用法文案；≤120行）
- Create: `src/tools/npkg/Install.{h,cpp}`（`int RunInstall(int argc, char** argv)`）
- Create: `src/tools/npkg/Publish.{h,cpp}`
- Create: `src/tools/npkg/List.{h,cpp}`
- Modify: `CMakeLists.txt:342`（`add_subdirectory(src/tools/nvm)` 后插 `add_subdirectory(src/tools/npkg)`）与 `:593`（install(TARGETS 追加 npkg）

**接口：**
- Consumes: nlang_pkg 全部六件、`nlang_version.h`（生成）、`ExitCodes.h`。
- Produces: `npkg` 可执行文件。命令面（D8）：

```
npkg --version
npkg install -p <project.nproj> [--registry <dir>]...
npkg publish <file.npkg> --registry <dir>
npkg list -p <project.nproj>
```

注册表合成次序＝`--registry` 旗标在前、`NLANG_REGISTRY` 环境在后（`SplitSearchPathEnv`）。失败一律 exit 1。

`src/tools/npkg/CMakeLists.txt`：

```cmake
add_executable(npkg
    main.cpp
    Install.cpp
    Publish.cpp
    List.cpp
)

#UTF-8 active code page (full-Unicode argv and paths; see the manifest).
if(MSVC)
    target_sources(npkg PRIVATE ${PROJECT_SOURCE_DIR}/cmake/nlang-utf8.manifest)
endif()

target_link_libraries(npkg
    PRIVATE
        nlang_pkg
        nlang_core
        tinyxml2
        nlang_version
)

_nlang_sweep_asan_runtime("${CMAKE_CURRENT_SOURCE_DIR}")
```

命令实现要点（每函数≤50行）：
- **install**：解析参数（`-p` 必填）→ `ProjectFile::Load` → 组注册表（旗标＋环境）→ `ResolveDependencies` → 逐结果：`FileChecksumFnv` → 目标 `StorePackageFile`（目录缺失则建）；已存在且校验和同 → 跳拷贝；异 → 覆盖 → `WriteLockFile`（depsHash＝`ComputeDepsHash`，条目含 checksum/origin）→ 打印每包 `name version (origin) direct|transitive`（direct＝在 rootDependencies 中）。零依赖工程也写锁（空条目）。
- **publish**：`--registry` 必填单个 → `NcuPackageReader::OpenTable` → 成员表找 `package.manifest`（无 → 「未声明 version 的产物不可发布」具名拒绝）→ `ParseManifest` → 目标布局文件已存在 → 「同名同版本已发布（版本不可变），先删除再覆盖」exit 1 → 否则建目录拷贝。
- **list**：`-p` → `LockFilePath` → `ReadLockFile`（锁不存在 → 具名报错）→ 打印 `name version checksum origin` 每行一条。

- [ ] **步骤1：构建工具**（按上方文件集实现；main 分发骨架先立，命令逐个落地）。
- [ ] **步骤2：手工冒烟（本任务的验证循环；Task 10 自动化同面）**。scratch 脚本逐命令验证：

```bash
# 1) 造库工程（声明 version）→ ncc build -p 产 .npkg
# 2) npkg publish libfoo.npkg --registry <reg>   → 成功
# 3) npkg publish 同文件再发                        → exit 1 已发布
# 4) 造应用工程（<Dependencies> libfoo ^1.0.0）
# 5) npkg install -p app.nproj --registry <reg>   → 打印解析行、packages/ 落位、nlang.lock 生成
# 6) npkg install 二连                              → 锁字节不变（幂等）
# 7) npkg list -p app.nproj                        → 打印条目
# 8) npkg --version                                 → 0.17.0
```

预期：如上各项；失败路径（publish 重复）exit 1。
- [ ] **步骤3：守卫与打包核对**。`python tools/source_size_guard/check_source_size.py` 绿（npkg main 拆 TU 后无豁免）；根 CMakeLists install(TARGETS) 含 npkg。
- [ ] **步骤4：提交** `git commit -m "feat(pkg): add the npkg install/publish/list tool"`。

---

### Task 9：ncc/nvm 锁消费与 project packages 搜索层

**文件：**
- Modify: `include/nlang/common/LibrarySearchPath.h`（`SearchPathInput` 加 `std::vector<std::string> packageDirs;`；`SearchLayer` 在 `Project` 后插 `ProjectPackages`；`BuildLibrarySearchPathLayered` 在 configuredDirs 与 baseDirs 之间 append；`SearchLayerLabel` 加 `"project packages"`；头注释层序更新为 `-I > project import paths > project packages > local > NLANG_PATH > system`）
- Modify: `tests/test_vm/test_library_search_path.cpp`（**审阅焦点①**：层序断言）
- Modify: `src/tools/ncc/SearchPathArgs.h`（`ResolveCompileImportDirs` 加 `const std::vector<std::string>& packageDirs` 参数，projectDir 非空与空两臂都填 `search.packageDirs`；头注释层序同步）
- Modify: `src/tools/ncc/main.cpp`（ProjectFile::Load 之后、搜索合成之前插锁校验块；调用点 333 行传新参）
- Modify: `src/tools/ncc/RunProgram.{h,cpp}`（`--lock <path>` 旗标；`RunProgramArtifact` 加 lockPath 参数，`AssembleRunSearchDirs` 把 `LoadLockForRun` 的 storeDirs 注入 `search.packageDirs`）
- Modify: `src/tools/nvm/main.cpp`（参数循环 126-177 加 `--lock` 两形态：`--lock <path>` 与缺值报错；用法文案更新；搜索合成 201-217 行把锁目录注入 `search.packageDirs`；裸 `nvm pkg.npkg` 行为不变）
- Modify: `src/tools/nvm/CMakeLists.txt`（链 nlang_pkg；ncc 的 CMakeLists 在 Task 3 已链）

**接口：**
- Consumes: LockFile（Task 4）、ProjectFile（Task 3）。
- Produces: `ncc -p` 工程模式自动消费锁；`nvm <pkg> --lock <nlang.lock>`；`ncc run --lock <nlang.lock>`；`--verbose` 层标签 `project packages`。

ncc main 锁块（插在 269 行 `projectName = project.name;` 之后）：

```cpp
//D7: declared dependencies consume the lock - ncc never resolves.
//depsHash mismatch, a missing lock or a missing store file all fail
//with the pointer to npkg install; a project without <Dependencies>
//ignores any stale lock beside it.
std::vector<std::string> packageDirs;
if (!project.dependencies.empty())
{
    nlang::pkg::LockData lock;
    std::string lockError;
    if (!nlang::pkg::ValidateProjectLock(project.projectDir,
            project.dependencies, lock, packageDirs, &lockError))
    {
        std::cerr << "Error: " << lockError << "\n";
        return EXIT_TOOL_FAILURE;
    }
}
```

层序单测（test_library_search_path.cpp 追加）：

```cpp
//v0.17.0 D7: the project-packages layer sits between the project
//import paths and the local dir, so a store package shadows any
//same-named stdlib package (the system layer) - a feature.
static void TestProjectPackagesLayer() {
    nlang::SearchPathInput in;
    in.explicitDirs = {"E"};
    in.configuredDirs = {"C"};
    in.packageDirs = {"P"};
    in.baseDirs = {"B"};
    in.pathEnv = "ENV";
    in.systemDirs = {"S"};
    auto traced = BuildLibrarySearchPathLayered(in);
    CHECK(traced.size() == 6);
    CHECK(traced[0].layer == SearchLayer::CommandLine);
    CHECK(traced[1].layer == SearchLayer::Project);
    CHECK(traced[2].layer == SearchLayer::ProjectPackages);
    CHECK(traced[3].layer == SearchLayer::Local);
    CHECK(traced[4].layer == SearchLayer::Environment);
    CHECK(traced[5].layer == SearchLayer::System);
    CHECK(SearchLayerLabel(SearchLayer::ProjectPackages)
          == std::string("project packages"));
}
```

- [ ] **步骤1：写失败测试**（层序单测如上）。Run: `cmake --build build-dev --config Debug --target test_library_search_path && build-dev/tests/Debug/test_library_search_path.exe`。预期：新用例失败（ProjectPackages 不存在则编译失败即为红）。
- [ ] **步骤2：实现 LibrarySearchPath 三处改动**，层序单测转绿，既有层序用例不回归。
- [ ] **步骤3：ncc/nvm 布线**（SearchPathArgs 参数、main 锁块、RunProgram `--lock`、nvm `--lock`、nvm CMake 链接）。
- [ ] **步骤4：端到端冒烟**（Task 8 的 scratch 场景延伸）：install 后 `ncc build -p app.nproj` 编译运行出正确值（商店层供传递闭包）；`nvm app.npkg --lock <projDir>/nlang.lock` 进程外运行正确；`--verbose` 打印含 `project packages` 标签；改 .nproj 依赖后直接 `ncc build -p` → exit 1 文案指向 npkg install；手删商店文件 → exit 1 具名。既有 e2e 全量 `ctest -C Debug -R "proj_|run_" --test-dir build-dev` 绿。
- [ ] **步骤5：提交** `git commit -m "feat(pkg): consume locks in ncc and nvm through the project-packages search layer"`。

---

### Task 10：e2e 语料、文档、版本盖章

**文件：**
- Create: `tests/e2e/pkg_manager/run.py`
- Modify: `tests/CMakeLists.txt:3472`（pkg_artifact_imports 注册后并列新增）
- Create: `docs/user_manual/zh/cli-tools/npkg.md`＋`docs/user_manual/en/cli-tools/npkg.md`（成对）
- Modify: `docs/user_manual/{zh,en}/specification/formats/29-npkg.md`（格式1.2节：Manifest 成员种类、键 `package.manifest`、minor 语义与「旧工具大声失败」）
- Modify: `docs/user_manual/{zh,en}/libraries/developing-libraries.md`（依赖声明节：`version` 属性、`<Dependencies>`、range 三形态、npkg install、锁与商店布局）——注：设计 D10 提及的 packages.md 在手册树中不存在（`libraries/` 仅三页），依赖声明节落本页，自主微裁定记录于此
- Modify: `docs/user_manual/{zh,en}/cli-tools/ncc.md`（搜索层 `project packages`、工程模式锁校验与 npkg install 指向）
- Modify: `docs/user_manual/{zh,en}/cli-tools/nvm.md`（`--lock`）
- Modify: `mkdocs.base.yml`（若 nav 显式列 cli-tools 各页则补 npkg；执行时核对导航形态）
- Modify: `CHANGELOG.md`＋`CHANGELOG.zh-CN.md`（`## [0.17.0] - 2026-12-26` 条目）
- Modify: `VERSION` → `0.17.0`
- Modify: `docs/roadmap.md`（0.17.x 的 v0.17.0 行状态「计划中」→「已交付」）

**接口：**
- Consumes: npkg/ncc/nvm 三工具全量行为（Task 5-9）。
- Produces: 交付面闭环。

e2e 注册（tests/CMakeLists.txt，pkg_artifact_imports 块后）：

```cmake
#v0.17.0 package-manager corpus: a Python driver exercises publish ->
#install -> build -> run with the real npkg/ncc/nvm inside one
#isolated scratch tree (docs/dev/package_manager_design.md §五).
if(Python3_FOUND)
    add_test(NAME pkg_manager
        COMMAND ${NLANG_DOCS_PYTHON}
            ${PROJECT_SOURCE_DIR}/tests/e2e/pkg_manager/run.py
            $<TARGET_FILE:ncc>
            $<TARGET_FILE:nvm>
            $<TARGET_FILE:npkg>
            ${CMAKE_BINARY_DIR}/e2e_out)
endif()
```

run.py 场景（每场景一函数返 bool，`main()` 汇总打印并返 0/1；invoke/write 工具沿 pkg_artifact_imports/run.py 模型；全部 scratch 在 e2e_out 之下，环境变量隔离子进程）：

1. **publish_install_run**：发布 libbar 1.0.0 与 libfoo 1.0.0（libfoo 依赖 libbar `^1.0.0` 且 import 其单元）；应用工程只声明 libfoo → install → `ncc build -p` → 产物运行出正确值（传递闭包只声明顶层）。
2. **narrowing**：base 有 1.3.0 与 1.9.0；a 依赖 base `^1.2.0`、b 依赖 base `=1.3.0`；应用声明 a＋b → install → 锁中 base==1.3.0。
3. **conflict**：a 依赖 x `^1.0.0`、b 依赖 x `^2.0.0` → install exit 1，stderr 同时点名 a 与 b。
4. **stale_lock**：install 成功后改 .nproj 的 range → `ncc build -p` exit 1，stderr 含 `npkg install`。
5. **idempotent**：二连 install，锁与商店文件字节不变。
6. **publish_dup**：同文件二次 publish → exit 1。
7. **nvm_lock**：`nvm app.npkg --lock <dir>/nlang.lock` 运行出正确值。
8. **multi_registry**：注册表A、B 各有 y 1.0.0 但单元字节不同（打印值不同）；install `--registry A --registry B` → 锁 origin==A，程序打印 A 侧值。
9. **upgrade**：先 install（z 1.0.0 落锁）→ 注册表添 z 1.5.0 → 再 install → 锁跳 1.5.0。
10. **wrong_slot**：手工把 z 1.0.0 拷进注册表 z 1.6.0 槽 → install（range `^1.6.0` 触到该槽）→ exit 1 且报错点名双方身份。

- [ ] **步骤1：写 run.py 十场景**。
- [ ] **步骤2：注册并跑通**：`ctest -C Debug -R pkg_manager --test-dir build-dev`。预期：PASS。
- [ ] **步骤3：全量门禁**：`ctest -C Debug --test-dir build-dev` 全绿；`python tools/layering_guard.py`＋`--selftest`；`python tools/source_size_guard/check_source_size.py`；既有 e2e 套件全绿。
- [ ] **步骤4：文档**：按上方文件清单写中英成对手册页与修订节（npkg 新页两棵树、formats/developing-libraries/ncc/nvm 修订两棵树；中文遵循手册文风约束；mkdocs 导航补页）。
- [ ] **步骤5：版本与记录**：VERSION→0.17.0；CHANGELOG 双语条目；roadmap v0.17.0 行翻「已交付」；`python tools/manual_sync_check.py --update`（手册同步基线更新到 HEAD）。
- [ ] **步骤6：提交**（两枚）：

```bash
git add tests/e2e/pkg_manager/ tests/CMakeLists.txt
git commit -m "test(pkg): add the package-manager e2e corpus"
git add docs/user_manual/ docs/roadmap.md CHANGELOG.md CHANGELOG.zh-CN.md VERSION docs/mkdocs.base.yml 2>/dev/null || git add docs/user_manual/ docs/roadmap.md CHANGELOG.md CHANGELOG.zh-CN.md VERSION
git commit -m "docs(pkg): document npkg and the dependency workflow; stamp 0.17.0"
```

---

## 自审记录（写计划时逐项过）

1. **规格覆盖**：设计§三 D1→Task 1；D2→Task 2/3/5；D3→Task 5；D4→Task 6；D5→Task 7；D6→Task 4；D7→Task 9；D8→Task 8；D9→Task 1/3 布局与 Utf8 下沉裁定；D10→Task 10。§四落地顺序＝任务序；§五验收面单测矩阵分布于 Task 1-7 各测试文件、e2e 语料＝Task 10 场景 1-10、工程面＝各任务门禁步骤＋Task 10 步骤3。
2. **占位扫描**：无 TBD/「稍后实现」类步骤；两处「执行时核对」（test_ncu_package 版本常量、mkdocs nav 形态）均为既有事实的机械核对，非未决设计。
3. **类型一致性**：`nlang::pkg` 命名空间贯穿；`ManifestDependency` 唯一（ProjectFile 复用，未另立 ProjectDependency）；`ValidateProjectLock`/`LoadLockForRun` 签名在 Task 4 定义、Task 9 消费一致；`ResolveCompileImportDirs` 加参在 Task 9 步骤3 与调用点同步。
4. **审阅焦点**：五条各有归属任务的钉死测试（见审阅焦点节）。

## 执行方式裁定（自主流程记录）

任务间接口咬合紧密：十个任务共享同一套 `nlang::pkg` 签名（VersionRange/Manifest/ProjectFile/LockFile/Registry/Resolver 六件贯穿始终），任何任务换手都要重读全部接口上下文，计划本身即设计载体。裁定：**inline 执行**（superpowers:executing-plans，本会话按任务序逐个 TDD 落地）；不派子代理逐任务（fresh context 的重读成本远超收益）。全部任务落地后走一次 fresh-reviewer 全分支评审（superpowers:requesting-code-review），再做收尾（superpowers:finishing-a-development-branch）。分支沿用 `dev`（仓库既有惯例：批次工作直落 dev）。
