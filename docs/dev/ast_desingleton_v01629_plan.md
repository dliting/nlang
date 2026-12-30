/*---
    ast_desingleton_v01629_plan.md — v0.16.29 实施计划
    （依据 docs/dev/ast_desingleton_v01629_design.md，评审吸收版 9ed816c3）
    执行方式：superpowers:executing-plans 内联执行（自主模式）
    账本：F:\temp\sdd_v01629\progress.md
-----------------------------------------------------------------------------*/

# v0.16.29 AST 去单例与原生包过期守卫 实施计划

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:executing-plans
> to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax
> for tracking.

**Goal:** 把语法树所有权还给构建器（进程级只留一条非持有的「当前树」
槽＋RAII 守卫），删除 TheAST 单例与每类镜像守卫，并把 e2e 运行器的
陈旧守卫扩到原生包模块工件（逐模块镜像 VM 加载器序定位、修法按界分形）。

**Architecture:** 方案乙（设计 §1.2）：`ModuleBuilder` 持
`std::unique_ptr<SyntaxTree> m_upTree`，成员末位是
`CurrentTreeGuard m_currentTree`（构造装槽、析构还原），四个入口
（BuildArtifacts/AnalyzeSource/AnalyzeFiles/BuildUnitImages）各再装一层
作用域守卫，两个运行时反查（InstanceOf/EvalByRTTI）改读
`SyntaxTree::Current()`；测试迁移分栈形/成员形。项二照
gate_freshness 的 per-module 界（运行器经 importlib 复用，单一
事实源），定位镜像 VM 加载器自己的搜索序，失败形状按精化/回退界
分形，回退界修法带强制清链尾巴。

**Tech Stack:** C++17/MSVC+Ninja+GCC13、CMake、pytest、NLang e2e
运行器与分片器、GitHub Actions（ubuntu-latest）。

**Spec:** docs/dev/ast_desingleton_v01629_design.md（本计划从其论证；
执行者两份都读，冲突以设计为准并在账本登记）。

## Global Constraints

- 全部落 `E:\cases\nlang\v0.16.29`（分支 v0.16.29）；不推送；不触
  `E:\cases\nlang\master` 与 `E:\cases\nlang\dev`；不跑交互式 git。
- 本阶段不编辑 `docs/roadmap.md`、`CHANGELOG*`、`VERSION`：本分支
  roadmap 未收录 2026-12-28 原生包守卫登记行（登记在 v0.16.28 执行
  线），跨分支归账与版本收尾随集成合并做，本计划不预写、不代笔。
- `/we4002` `/we4003` 已是 MSVC 硬错：新代码里任何 CHECK/宏调用的
  实参个数必须精确，否则 Windows 构建直接红。
- 行尾与缩进纪律：仓库 C++/CMake/Python 文件是 CRLF——先 Read 锚定、
  用 Edit 或带 assert 的 python 脚本改，禁 `sed -i`；Read 分不清 Tab
  与 4 空格，改前核对字节。本计划与其他 `docs/dev/*.md` 同为 LF。
- 定点重测政策：超时/文档错误只重跑该单条；全量只留验收与影响半径
  不可界定的改动（项一是构建系统级半径＝编译器全树，全量面的界定
  理由已入设计 §三与账本，属政策允许的全量）。
- Windows ctest 必须 `-C Debug`；Windows 构建树用
  `E:\cases\nlang\v0.16.29\build`（`.gitignore:2` 的 `build/` 已忽略；
  `build-master` 不在忽略清单里，勿用该名）。
- Python 调用纪律：`python` 是 WindowsApps 存根（exit 49）；Windows
  统一 `C:/Users/dliting/.conda/envs/py313/python.exe -I` 前台直跑加
  `PYTHONIOENCODING=utf-8`；WSL 侧 `python3 -I`（门禁腿的解释器用
  wsl_linux_check.sh 的缺省 `/opt/miniconda3/envs/nlang/bin/python`）。
- e2e 工具路径纪律：传给运行器/分片器的 ncc/nvm/ndb 一律绝对路径，
  且 Debug 面必须显式传第三工具 ndb。运行器把编译的 cwd 钉在工件
  目录（run_e2e_tests.py:1662-1664 的 `subprocess.run(...,
  cwd=out_dir)`），相对路径能过咽喉的 isfile 检查、却在每个用例的
  编译上以 WinError 2 全灭；而 ndb 的缺省推导是
  `…/src/tools/ndb/Release/ndb.exe`（run_e2e_tests.py:1086-1088），
  Debug 扫描不传 ndb 会静默换上错误配置的调试器。规范形见
  wsl_linux_check.sh:83-89（三工具全显式、全绝对路径）。
- WSL 面：Ubuntu-24.04。WSL git 打不开 `/mnt/e` 工作树（gitdir 是
  Windows 路径），故 WSL 腿在 `/opt/nlang/v0.16.29` 本地克隆上跑：
  `git clone --branch v0.16.29 /mnt/e/cases/nlang/v0.16.29 /opt/nlang/v0.16.29`
  （克隆源＝v0.16.29 工作树本体：git clone 接受 linked-worktree 目录，
  origin 即指该工作树、fetch 即见其新提交；/opt/nlang 下主线的
  master 克隆互不相扰），每条 WSL 腿前 `git -C /opt/nlang/v0.16.29
  fetch origin && git -C /opt/nlang/v0.16.29 reset --hard
  origin/v0.16.29` 对齐分支尖。
  克隆只跑构建与测试，不在其中提交；其 build-dbg/build-asan 是
  未忽略目录，克隆的 git status 噪声不做门。Windows 路径传入 wsl
  命令加 `MSYS_NO_PATHCONV=1`；多行命令走 `wsl python3 -I` 桥或
  `bash -lc` 单行；wsl.exe 的退出码一律落文件（头部约定：
  `... ; echo RC=$? > /opt/nlang/v0.16.29/wsl_check.rc`，读文件、
  不读 `$?`）。
- 标准术语：GitHub Actions；不加 macOS 腿。
- source_size_guard：文件 500 行／函数 50 行上限，零新增违规
  （ctest 目标 `source_size_guard`）。
- 超过 10 分钟的跑批（全量 ctest、e2e、WSL 构建）一律后台执行，等
  完成通知，不轮询。
- 账本先行：`F:\temp\sdd_v01629\progress.md` 每任务完成即记（含提交
  SHA、跑批证据），压缩后凭账本与 git log 续作。
- 提交纪律：每任务一提交，`git add` 只加该任务 Files 清单里的文件；
  构建树、账本、wsl_check.rc 不入库。

## Review Focus

（写计划时逐线核过；每线在属主任务的步骤里有钉死它的测试。）

1. **乱序守卫析构**（年长守卫先亡）：Debug 的守卫析构断言是探测器；
   Release 的还原形状必须与设计 §五 残余 2 逐点一致——年长者之死
   先把槽从年轻树拽到空兜底，年轻者再死时把槽还原成年长树。钉在
   Task 2 步骤 5 的 NDEBUG 分支（两段断言）＋ Debug 合法序静默通过。
   Debug 侧的 abort 本身无 death-test 设施不可单测，报文与触发点
   由代码评审确认。
2. **Release 空槽路径**：`Current()` 空槽在 Release 返回进程级空树
   兜底——`FindNode` 未命中答空指针、`Root()` 为空、两次调用同一
   对象（空槽点行为零变化，设计 §1.3）。钉在 Task 2 步骤 5 的
   NDEBUG 分支；Debug 侧空槽走 NLANG_ASSERT 净消息。
3. **跨树镜像解析**（年长构建器在年轻构建器在场时做入口工作）：四
   入口作用域守卫是结构性防线；RegNode 的每树断言看不见跨树解析
   （设计 §五 残余 3，无探测器）。钉在 Task 4 步骤 12 的新槽
   `olderBuilderWorkLandsInItsOwnTree`：无守卫时 EvalByRTTI 的
   Debug 断言在 AnalyzeSource 途中即 abort。
4. **WSL 回退界的不可清红**：Windows 专属源（net_platform_windows.cpp）
   在增量 WSL 树上让普通 rebuild 修法无事可做，报文必须带
   `ninja -t clean nlang_<module>` 尾巴。钉在 Task 6 用例 2 的无
   vcxproj 分支（报文形状逐字断言）＋ Task 7 步骤 5 的 WSL 实跑。
5. **守卫嵌套的存/还原序**：同树双守卫、异树嵌套守卫、入口守卫叠在
   构造守卫上（BuildArtifacts 经 BuildUnitImages 同树双层），析构
   逆序还原不得错位。钉在 Task 2 步骤 5 的嵌套用例＋ Task 4 步骤
   13 的全量构建实核（每次 BuildArtifacts 都跑同树双层守卫）。

---

### Task 0: 工作树构建树起立（Windows）

**Files:**
- Create: `E:\cases\nlang\v0.16.29\build`（构建树，不入库）

**Interfaces:**
- Produces: 后续一切任务共用的 Windows 构建树
  （`E:/cases/nlang/v0.16.29/build`，多配置 VS 生成器）。ctest 面
  227 项绿基线；工具路径形状
  `E:/cases/nlang/v0.16.29/build/src/tools/<tool>/Debug/<tool>.exe`。

- [ ] **步骤 1：configure。**

```
cmake -S E:/cases/nlang/v0.16.29 -B E:/cases/nlang/v0.16.29/build -DPython3_EXECUTABLE=C:/Users/dliting/.conda/envs/py313/python.exe
```

Expected: 生成器完成、零错。（与 master 树同款裸配置加解释器钉子；
ctest 面与 master 基线 227 对齐由步骤 3 验证。）

- [ ] **步骤 2：全量构建（后台，约 30 分钟）。**

```
cmake --build E:/cases/nlang/v0.16.29/build --config Debug
```

Expected: 零错退出。等完成通知，不轮询。

- [ ] **步骤 3：全量 ctest 基线（后台，约 20 分钟）。**

```
ctest --test-dir E:/cases/nlang/v0.16.29/build -C Debug --output-on-failure
```

Expected: `100% tests passed, 0 tests failed out of 227`。任何红都是
**改前基线红**：登记账本并停手回报，不进入 Task 1。

- [ ] **步骤 4：核对树面清洁。**

```
git status --short
```

Expected: 空（`build/` 已被忽略）。若出现未忽略的新路径，登记账本，
不改 .gitignore（跨分支归账纪律）。

- [ ] **步骤 5：账本。** 记基线（227 绿、构建树路径、configure 参数）。
  本任务无提交。

### Task 1: 交叠缺陷的活体见证（锚点红证）

**Files:**
- Modify: `tests/test_vm/test_descriptor_spelling.cpp:304-311`（twoKeyContractOnRealDescriptorRows 内）
- Test: 同文件（ctest 目标 `descriptor_spelling_tests`）

**Interfaces:**
- Consumes: 现状全局树行为（本任务不改任何产品代码）。
- Produces: 锚点断言 `pPipeA != pPipeB`——在单例树上红（缺陷活体
  证据），Task 4 落地后转绿（修复生效证据）。Task 4 的转绿步骤与
  设计 §三 验收项 4 都引用它。

- [ ] **步骤 1：加断言（先写失败测试）。**

在 `:304-307` 的两组 findPipe 取值与 QVERIFY 之后、LinkKeyOf 断言
（:308）之前插入：

```cpp
        const SnField* pPipeA = findPipe(*builderA);
        const SnField* pPipeB = findPipe(*builderB);
        QVERIFY2(pPipeA && pPipeB,
            "each package tree must declare its Pipe template");
        //v0.16.29 anchor witness (design §三 item 4): each package must
        //own a DISTINCT Pipe node. On the process-level singleton both
        //walks read the last-rebuilt tree (B's), so the two pointers
        //are the same address and this line is RED — the overlap
        //defect is live; per-builder trees make the two nodes
        //distinct and it goes green.
        QVERIFY2(pPipeA != pPipeB,
            "per-builder trees must give each package its own Pipe node");
```

- [ ] **步骤 2：构建并跑，核红。**

```
cmake --build E:/cases/nlang/v0.16.29/build --target test_descriptor_spelling --config Debug
ctest --test-dir E:/cases/nlang/v0.16.29/build -C Debug -R descriptor_spelling_tests --output-on-failure
```

Expected: **FAIL**，输出含 `per-builder trees must give each package
its own Pipe node`。这是缺陷活体的实证，不是回归。

- [ ] **步骤 3：提交（已知红入树）。**

```
git add tests/test_vm/test_descriptor_spelling.cpp
git commit -m "test(vm): pin the overlap defect's live witness (pPipeA != pPipeB)"
```

Expected: 提交成功。此后到 Task 4 为止，树面恰好带一个已知红目标
（descriptor_spelling_tests）；中间任务的跑测一律 `-R` 自己的目标，
不碰它，全量面留到 Task 8（届时已绿）。

### Task 2: 「当前树」槽与 CurrentTreeGuard 接口

**Files:**
- Modify: `include/nlang/compiler/SyntaxTree.h:66-82`
- Modify: `src/compiler/SyntaxTree.cpp`（:17 附近加槽定义与 Current 实现）
- Create: `tests/test_compiler/test_current_tree.cpp`
- Modify: `tests/CMakeLists.txt:1933`（parser_corpus 块后、`if(PYTHON3_EXECUTABLE)` 前插入）
- Test: ctest 目标 `current_tree_tests`

**Interfaces:**
- Consumes: 无（首个接口任务）。
- Produces（后续任务依赖的精确签名）:
  - `static SyntaxTree& SyntaxTree::Current();`（Debug 空槽 NLANG_ASSERT
    净消息；Release 空槽返回进程级只读空树兜底）；
  - `class nlang::CurrentTreeGuard : CopyDisabled`，构造
    `explicit CurrentTreeGuard(SyntaxTree& tree);`，析构 Debug 断言
    「槽仍持有本守卫的树」再还原；
  - `SyntaxTree::s_pCurrent`（private static，守卫为 friend）。
  本任务**保留** `TheAST()`/`s_Instance`（Task 4 才删），故全程绿。

- [ ] **步骤 1：先写失败测试（新文件＋注册）。**

`tests/test_compiler/test_current_tree.cpp`（LF？否——源文件按仓库
纪律 CRLF，Write 后核对）：

```cpp
//Mechanics tests for the v0.16.29 current-tree slot and its RAII guard
//(design docs/dev/ast_desingleton_v01629_design.md §1.3). No builder,
//no stdlib: these pin the slot contract itself.
//  - both faces: guard nesting saves and restores; a same-tree double
//    guard is legal; reverse-order destruction never trips the Debug
//    destructor assert.
//  - NDEBUG only: the empty-slot fallback is one stable empty tree
//    (FindNode miss -> null, Root() -> null); out-of-order guard
//    destruction leaves the documented corrupt slot shapes (design
//    §五 residual 2). The Debug face of THAT input aborts inside the
//    guard's assert — no death-test facility exists in this tree, so
//    Debug pins silence on legal orders only.
#include "nlang/compiler/SyntaxTree.h"
#include "nlang/runtime/Runtime.h"
#include "nlang/runtime/RnTypes.h"
#include <cstdio>

static int g_failures = 0;

#define CHECK(cond, msg)                                                       \
    do                                                                         \
    {                                                                          \
        if (!(cond))                                                           \
        {                                                                      \
            std::fprintf(stderr, "FAIL %s:%d: %s\n",                            \
                __FILE__, __LINE__, msg);                                     \
            ++g_failures;                                                      \
        }                                                                      \
    } while (0)

static void nestedGuardsSaveAndRestore()
{
    nlang::SyntaxTree treeA;
    nlang::SyntaxTree treeB;
    nlang::CurrentTreeGuard outer(treeA);
    CHECK(&nlang::SyntaxTree::Current() == &treeA,
        "the outer guard must install its tree");
    {
        nlang::CurrentTreeGuard inner(treeB);
        CHECK(&nlang::SyntaxTree::Current() == &treeB,
            "the inner guard must replace the outer tree");
    }
    CHECK(&nlang::SyntaxTree::Current() == &treeA,
        "the inner guard's death must restore the outer tree");
    {
        nlang::CurrentTreeGuard same(treeA);
        CHECK(&nlang::SyntaxTree::Current() == &treeA,
            "a same-tree double guard must hold the slot");
    }
    CHECK(&nlang::SyntaxTree::Current() == &treeA,
        "a same-tree guard's death must not disturb the outer guard");
}

#ifdef NDEBUG
static void releaseEmptySlotFallsBackToOneEmptyTree()
{
    nlang::SyntaxTree& first = nlang::SyntaxTree::Current();
    nlang::SyntaxTree& second = nlang::SyntaxTree::Current();
    CHECK(&first == &second,
        "the empty-slot fallback must be one stable process-level object");
    CHECK(first.Root() == nullptr, "the fallback tree has no root");
    CHECK(first.FindNode(*nlang::RnInt32::Instance()) == nullptr,
        "a FindNode miss on the fallback must answer null");
}

static void releaseOutOfOrderRestorationIsPinned()
{
    //Design §五 residual 2's Release face: an out-of-order guard death
    //restores OVER the younger guard — the slot stops holding the
    //younger tree while it is still alive, and the younger guard's
    //death then restores the OLDER tree. Both trees outlive the
    //guards here, so observing the slot is defined; the production
    //shape (dangling) is what the Debug assert exists for.
    nlang::SyntaxTree treeA;
    nlang::SyntaxTree treeB;
    nlang::CurrentTreeGuard* pOuter = new nlang::CurrentTreeGuard(treeA);
    {
        nlang::CurrentTreeGuard inner(treeB);
        CHECK(&nlang::SyntaxTree::Current() == &treeB,
            "the younger guard holds the slot before any corruption");
        delete pOuter;
        CHECK(nlang::SyntaxTree::Current().Root() == nullptr,
            "the older guard's out-of-order death must drop the slot "
            "off the younger tree (the empty fallback answers)");
    }
    CHECK(&nlang::SyntaxTree::Current() == &treeA,
        "the younger guard's death must restore the older tree — the "
        "documented dangling shape, observable here because treeA "
        "still lives");
}
#endif

int main()
{
    nlang::Runtime::StaticInit();
    nestedGuardsSaveAndRestore();
#ifdef NDEBUG
    releaseEmptySlotFallsBackToOneEmptyTree();
    releaseOutOfOrderRestorationIsPinned();
#endif
    if (g_failures == 0)
        std::printf("current_tree: all passed\n");
    else
        std::printf("current_tree: %d failure(s)\n", g_failures);
    return g_failures == 0 ? 0 : 1;
}
```

`tests/CMakeLists.txt` 在 parser_corpus 块（:1932-1933）之后插入：

```cmake
# v0.16.29 de-singleton: the current-tree slot and guard mechanics in
# isolation (design docs/dev/ast_desingleton_v01629_design.md §1.3) —
# nesting/save-restore on both faces, the Release empty-slot fallback,
# and the Release out-of-order restoration shape (the Debug face of
# the detector is the guard destructor's assert; the Debug cases here
# stay on legal orders so the assert stays silent).
add_executable(test_current_tree
    test_compiler/test_current_tree.cpp
)
target_link_libraries(test_current_tree
    PRIVATE
        nlang_compiler
        nlang_runtime
)
add_test(NAME current_tree_tests COMMAND test_current_tree)
```

- [ ] **步骤 2：构建，核红（编译失败即 TDD 的红）。**

```
cmake --build E:/cases/nlang/v0.16.29/build --target test_current_tree --config Debug
```

Expected: 编译失败——`SyntaxTree::Current` 与 `CurrentTreeGuard` 未
定义。

- [ ] **步骤 3：实现接口。**

`include/nlang/compiler/SyntaxTree.h`——把 `:66` 的
`static SyntaxTree s_Instance;` 一行替换为（s_Instance 本任务保留
到类外？否——保留原行，在它前面插入新接口；TheAST() :78-82 保留）：

```cpp
	//v0.16.29 de-singleton (design docs/dev/ast_desingleton_v01629_design.md
	//§1.3): the process-level non-owning "current tree" slot the runtime
	//reverse lookups resolve through. Debug: an empty slot is a misuse
	//and the assert names the contract (a mirror reverse lookup needs a
	//live builder or a primed guard scope). Release: an empty slot
	//returns a process-level read-only empty tree — FindNode misses
	//answer null and Root() is null, the same answers the pre-v0.16.29
	//cleared singleton gave, so empty-slot call sites behave
	//identically (design: 空槽点行为零变化).
	static SyntaxTree& Current();

	static SyntaxTree s_Instance;
private:
	friend class CurrentTreeGuard;
	static SyntaxTree *s_pCurrent;
```

（原 `:67` 起的 private: 段保持；s_pCurrent 声明并入 private 段首。）
在类定义之后、`TheAST()`（:78-82）之前插入：

```cpp
//v0.16.29: RAII owner of the current-tree slot. Construction installs
//tree (saving the previous slot value); destruction (Debug) asserts
//the slot still holds this guard's tree — the detector for the two
//slot preconditions (destruction stack order, mirror-resolution work
//ownership; design §1.3) — then restores the saved value. House naming
//follows the SynthTreeGuard family.
class NLANG_COMPILER_API CurrentTreeGuard : CopyDisabled
{
public:
	explicit CurrentTreeGuard(SyntaxTree &tree)
		: m_pTree(&tree), m_pSaved(SyntaxTree::s_pCurrent)
	{
		SyntaxTree::s_pCurrent = &tree;
	}

	~CurrentTreeGuard()
	{
		NLANG_ASSERT(SyntaxTree::s_pCurrent == m_pTree
			&& "current-tree slot no longer holds this guard's tree: "
			"guards must be destroyed in reverse construction order "
			"(destruction stack order; design §1.3 preconditions)");
		SyntaxTree::s_pCurrent = m_pSaved;
	}
private:
	SyntaxTree *m_pTree;
	SyntaxTree *m_pSaved;
};
```

`src/compiler/SyntaxTree.cpp`——在 `:17` 的 s_Instance 定义后加：

```cpp
SyntaxTree *SyntaxTree::s_pCurrent = nullptr;

SyntaxTree &SyntaxTree::Current()
{
	NLANG_ASSERT(s_pCurrent && "no current syntax tree: a mirror "
		"reverse lookup needs a live builder or a primed guard scope "
		"(design §1.3)");
	//Release fallback: one process-level read-only empty tree. It is
	//never cleared and never primed; FindNode misses return null and
	//Root() is null — an empty-slot call site gets the same answers
	//the pre-v0.16.29 cleared singleton gave.
	static SyntaxTree s_Empty;
	return s_pCurrent ? *s_pCurrent : s_Empty;
}
```

- [ ] **步骤 4：构建并跑测试。**

```
cmake --build E:/cases/nlang/v0.16.29/build --target test_current_tree --config Debug
ctest --test-dir E:/cases/nlang/v0.16.29/build -C Debug -R current_tree_tests --output-on-failure
```

Expected: PASS（`current_tree: all passed`）。

- [ ] **步骤 5：两面各跑一遍（Debug 面上面已跑；本步是编译期确认
  NDEBUG 分支可编）。**

```
cmake --build E:/cases/nlang/v0.16.29/build --target test_current_tree --config Release
ctest --test-dir E:/cases/nlang/v0.16.29/build -C Release -R current_tree_tests --output-on-failure
```

Expected: PASS。Release 分支的两个残余形状用例（空槽兜底、乱序还原）
在此面才编入。（Release 面构建仅此一个目标，非全量。）

- [ ] **步骤 6：回归一支已知面（接口未接任何消费方）。**

```
ctest --test-dir E:/cases/nlang/v0.16.29/build -C Debug -R lambda_parse_tests --output-on-failure
```

Expected: PASS（TheAST 路径未动）。

- [ ] **步骤 7：提交。**

```
git add include/nlang/compiler/SyntaxTree.h src/compiler/SyntaxTree.cpp tests/test_compiler/test_current_tree.cpp tests/CMakeLists.txt
git commit -m "feat(compiler): add the current-tree slot and its RAII guard"
```

### Task 3: 先行可迁移的消费面补丁（切面前唯二安全项）

**Files:**
- Modify: `tests/test_compiler/test_ref_binding.cpp:805-811`（refNoOpClassification）
- Test: ctest 目标 `ref_binding_tests`
- Modify: `tests/test_compiler/test_prelude_faces.cpp:183-184`
- Test: ctest 目标 `prelude_faces_tests`

**Interfaces:**
- Consumes: Task 2 的 `SyntaxTree`（局部树）＋`CurrentTreeGuard`。
- Produces: ref_binding 的两条 InstanceOf 断言从「空树空跑」变「带
  作用域树」——Task 4 之前它们仍走 TheAST 路径、维持绿（空跑不变），
  Task 4 后 InstanceOf 读 Current()、断言变真；prelude_faces 的直连
  站点改经 `builder.TreeRootView()`（切面前等值、切面后自动正确）。
  设计 §1.3 其余测试迁移（栈形/成员形、module_import 六组、
  array_token 三取用器）**必须**随 Task 4 落：它们的镜像解析路径
  在切面前仍读 TheAST，提前改局部树会当场断言红（设计 §1.3 的
  障碍注释 :4910-4916 自证）。

- [ ] **步骤 1：ref_binding 补丁位（先写测试改动）。**

`:805-811` 改为：

```cpp
    void refNoOpClassification()
    {
        //v0.16.29 (design §1.3 patch site): prime a local tree so the
        //two probes below ask a real mirror set. Before this the
        //shared tree was always empty here (no builder in scope; the
        //first build starts at buildVisitRoot below) and
        //IsRefNoOpType(nullptr) is false — the assertions ran
        //vacuously true.
        BuildParams primingParams;
        MemLogger primingLogger;
        BuildEnvironment primingEnv(primingParams, primingLogger);
        SyntaxTree primingTree;
        CurrentTreeGuard primingGuard(primingTree);
        primingTree.BuildFromRuntime(primingEnv);
        QVERIFY(IsRefNoOpType(
            SnBuiltinDataType::InstanceOf(NK_Int32)) == false);
        QVERIFY(IsRefNoOpType(
            SnBuiltinDataType::InstanceOf(NK_String)) == false);
        QVERIFY(IsRefNoOpType(nullptr) == false);
```

（:812 起的 buildVisitRoot 不动。）

- [ ] **步骤 2：prelude_faces 直连站点改经构建器视图。**

`:183-184` 改为：

```cpp
        QCOMPARE(builder.TreeRootView().FindField("String"),
            static_cast<SnField*>(pString));
```

- [ ] **步骤 3：构建并跑两个目标。**

```
cmake --build E:/cases/nlang/v0.16.29/build --target test_ref_binding test_prelude_faces --config Debug
ctest --test-dir E:/cases/nlang/v0.16.29/build -C Debug -R "ref_binding_tests|prelude_faces_tests" --output-on-failure
```

Expected: 双 PASS。ref_binding 的两条断言此刻仍空跑（InstanceOf 未
改道），绿即正确；prelude_faces 等值替换，绿即正确。

- [ ] **步骤 4：提交。**

```
git add tests/test_compiler/test_ref_binding.cpp tests/test_compiler/test_prelude_faces.cpp
git commit -m "test(compiler): prime ref_binding's no-op probes and route prelude_faces through the builder's root view"
```

### Task 4: 去单例切面（原子切换，一个提交）

**Files:**
- Modify: `include/nlang/compiler/ModuleBuilder.h:91-102`（两访问器体）、`:391-392`（成员尾）
- Modify: `src/compiler/ModuleBuilder.cpp:35-49`（构造/析构）、`:56-66`（入口）、`:134-142`（InitSyntaxTree）、`:175-177`（BuildArtifacts）、`src/compiler/ModuleBuilderUnits.cpp:128-131`（BuildUnitImages）
- Modify: `src/compiler/builder/ModuleRegistry.h`（前置声明＋AttachTree/TreeRoot＋柄成员）、`src/compiler/builder/ModuleRegistry.cpp:343、:423`
- Modify: `include/nlang/compiler/SnTypes.h:35-65`（每类守卫删除）
- Modify: `src/compiler/SnTypes.cpp:15-26`（注释）、`:33-39`（InstanceOf）、`:56-59`（EvalDataType）
- Modify: `src/compiler/SnExpressions.cpp:43-56`（OwnerType 删除）、`:161-167`（EvalByRTTI）、`:180`（SnType::Instance() 调用方）
- Modify: `include/nlang/compiler/SnExpressions.h:135`（OwnerType 声明删除）
- Modify: `src/compiler/SnMisc.cpp:172-175`、`src/compiler/builder/ExprResolverStdLib.cpp:46`、`src/compiler/builder/ExprResolverBuiltinClasses.cpp:72`
- Modify: `src/compiler/ModuleBuilderExternalImports.cpp:372`
- Modify: `include/nlang/compiler/SyntaxTree.h:66、:78-82`、`src/compiler/SyntaxTree.cpp:17、:24-32`（TheAST/s_Instance 删除、析构注释改写）
- Delete: `src/compiler/builder/DataGenerator.hpp`（整文件）
- Modify（测试迁移）: `tests/test_compiler/test_module_import.cpp`（六组）、`tests/test_compiler/test_lambda_parse.cpp:478-494`、`tests/test_compiler/test_exception_grammar.cpp:287-308`、`tests/test_compiler/test_parser_corpus.cpp:82-83`、`tests/test_vm/test_generic_descriptor.cpp`（成员形）、`tests/test_compiler/test_array_token.cpp:118-121`
- Modify: `tests/test_vm/test_descriptor_spelling.cpp:280-303`（findPipe 参数化＋新槽见证）
- Test: 受影响面见步骤 13；锚点转绿在本任务验证。

**Interfaces:**
- Consumes: Task 2 的 `SyntaxTree::Current()` 与 `CurrentTreeGuard`。
- Produces（最终形态，后续一切依赖于此）:
  - `ModuleBuilder` 私有成员 `std::unique_ptr<SyntaxTree> m_upTree`
    （NSDMI `= std::make_unique<SyntaxTree>()`，声明于
    m_upDetachedImportHolders 之后）与最后成员
    `CurrentTreeGuard m_currentTree{ *m_upTree };`；
  - `void ModuleRegistry::AttachTree(SyntaxTree&)`（不 const）＋
    `SnNamespace* ModuleRegistry::TreeRoot() const`＋私有柄
    `SyntaxTree* m_pTree = nullptr;`（Reset 不清柄）；
  - `SyntaxTree::Current()` 为两个运行时反查唯一的环境通道；
    `TheAST()`/`SyntaxTree::s_Instance`/每类 `s_pInstance`/
    `FIELD_T::Instance()`/`SnExpression::OwnerType()`/孤儿头
    DataGenerator.hpp 全部消失。
  这是设计 §1.3 迁移表 15 行的原子落地：删除 TheAST 使测试编译
  断裂，故产品切换与全部测试迁移**同一提交**。

- [ ] **步骤 1：ModuleBuilder.h——访问器体与成员。**

`:91-102` 两个访问器体改为：

```cpp
	//Read-only view of the builder's OWN merged tree (tests and
	//tooling; internal passes use TreeRoot()). v0.16.29: reads the
	//builder-owned tree, not a process singleton.
	const SnNamespace& TreeRootView() const
	{
		NLANG_ASSERT(m_upTree->Root());
		return *m_upTree->Root();
	}
private:
	//Get the root of the builder's own syntax tree.
	SnNamespace &TreeRoot()
	{
		NLANG_ASSERT(m_upTree->Root());
		return *m_upTree->Root();
	}
```

`:391` 的 `m_upDetachedImportHolders` 之后（`};` 前）加：

```cpp
	//v0.16.29 de-singleton (design
	//docs/dev/ast_desingleton_v01629_design.md §1.3): the builder OWNS
	//its syntax tree — every builder carries its own, overlap can no
	//longer destroy a neighbor's build. The guard (declared LAST)
	//installs the tree as the process-level current tree for the
	//builder's whole lifetime: member init runs in declaration order
	//(tree first), destruction in reverse (guard first — restores the
	//slot; then the tree dies; then the env — the v0.16.27 row-G
	//order contract preserved).
	std::unique_ptr<SyntaxTree> m_upTree = std::make_unique<SyntaxTree>();
	CurrentTreeGuard m_currentTree{ *m_upTree };
```

- [ ] **步骤 2：ModuleBuilder.cpp——构造/析构/InitSyntaxTree。**

构造体（:35-40）加一行；析构（:42-49）删 `TheAST().Clear();` 并改
注释；InitSyntaxTree（:138-142）改体：

```cpp
ModuleBuilder::ModuleBuilder(const BuildParams &params,
	CompileLogger &logger):
	m_upEnv(std::make_unique<BuildEnvironment>(params, logger)),
	m_upTransUnits(std::make_unique<std::list<std::unique_ptr<TranslationUnit>>>())
{
	//v0.16.29 (design §1.3): the registry reads roots through its own
	//tree handle; the builder owns the tree, so it hands the handle
	//over at construction. The guard member (declared last) already
	//installed the tree as the current tree.
	m_upEnv->Registry().AttachTree(*m_upTree);
}

ModuleBuilder::~ModuleBuilder()
{
	// v0.16.27: the TU elements are unique_ptr too — the list's own
	// destructor releases them; the hand-delete loop is gone.
	// v0.16.29: the builder's tree dies with m_upTree (RAII); the
	// guard member (declared last) already restored the current-tree
	// slot, and the static-destruction-order note that motivated the
	// old TheAST().Clear() is gone with the singleton.
}

//Phase 9c cross-module: built-in types must be available BEFORE the
//parser runs (it resolves "int" / "float" / "string" to the
//SnBuiltinDataType mirrors BuildFromRuntime constructs). Clear first
//to drop stale state from a prior build on THIS builder's tree (a
//second build on the same builder reuses the same tree).
void ModuleBuilder::InitSyntaxTree()
{
	m_upTree->Clear();
	m_upTree->BuildFromRuntime(*m_upEnv);
}
```

- [ ] **步骤 3：四入口自装作用域守卫。**

AnalyzeSource（:56）、AnalyzeFiles（:63）首行加
`CurrentTreeGuard currentTree{ *m_upTree };`（附注释）；AnalyzeSource
改后全文：

```cpp
bool ModuleBuilder::AnalyzeSource(const std::string &source)
{
	//v0.16.29 (design §1.3 four-entry guard): the WORKING builder is
	//the current tree for the duration of the entry point — an older
	//builder working while a younger one is alive resolves mirrors in
	//its own tree, not the younger's.
	CurrentTreeGuard currentTree{ *m_upTree };
	return m_upEnv->Params().m_SourceFiles.size() == 1 &&
		source.find('\0') == std::string::npos &&
		PrepareUnits(source.c_str()) && ResolveAll();
}
```

`src/compiler/ModuleBuilderUnits.cpp` 的 BuildUnitImages（:128）与
`src/compiler/ModuleBuilder.cpp` 的 BuildArtifacts（:175）同样首行加
同款守卫（BuildArtifacts 经 BuildUnitImages 会形成同树双层嵌套守卫，
合法——设计 §1.3 的嵌套存/还原即 Review Focus 5）。

- [ ] **步骤 4：ModuleRegistry——树柄。**

`ModuleRegistry.h` 前置声明区（:25-29）加 `class SnNamespace;` 与
`class SyntaxTree;`；公共段加；私有段尾（m_upSyntheticBuiltins 后）加：

```cpp
	//v0.16.29 de-singleton (design §1.3): the tree this registry's root
	//scans read. Attached once by the owning ModuleBuilder's
	//constructor; NOT cleared by Reset (the handle names the tree
	//object — the entries' owner tags point INTO the tree and are
	//Reset's business); a standalone registry (no AttachTree) keeps
	//the null handle and the null-root short circuits answer as
	//before (test_generic_decl's standalone registry shape).
	void AttachTree(SyntaxTree &tree) { m_pTree = &tree; }
	//The attached tree's root; null with no tree attached.
	SnNamespace *TreeRoot() const;
```

```cpp
	//v0.16.29: the attached tree whose root the scans read (AttachTree).
	SyntaxTree *m_pTree = nullptr;
```

`ModuleRegistry.cpp` 在 Reset 后实现 `TreeRoot`；:343 与 :423 的
`SnNamespace *pRoot = TheAST().Root();` 都改为
`SnNamespace *pRoot = TreeRoot();`（两处的空根短路原样保留）：

```cpp
SnNamespace *ModuleRegistry::TreeRoot() const
{
	return m_pTree ? m_pTree->Root() : nullptr;
}
```

- [ ] **步骤 5：运行时反查改道。**

`SnTypes.cpp:33-39` InstanceOf 体：`TheAST().FindNode(*pRTTI)` 改
`SyntaxTree::Current().FindNode(*pRTTI)`；`SnExpressions.cpp:161-167`
EvalByRTTI 体：`TheAST().FindNode(rtti)` 改
`SyntaxTree::Current().FindNode(rtti)`。

- [ ] **步骤 6：每类镜像守卫删除（生产）。**

`SnTypes.h:35-65` 的 SnBuiltinDataTypeT 删 `~SnBuiltinDataTypeT`
（:45-48）、`Instance()`（:50-53）、构造内的断言与赋值（:57-58）、
`s_pInstance`（:61）与模板静态定义（:64-65），保留构造基类调用：

```cpp
template<class RTTI_T, class FIELD_T>
class SnBuiltinDataTypeT : public SnBuiltinDataType
{
	typedef SnBuiltinDataType Super_;
	friend class TreeBuildVisitorImpl;
public:
	typedef				RTTI_T				ImportInfo;
	typedef typename	ImportInfo::CppType		CppType;
	static const		NodeKind			s_Kind = ImportInfo::s_Kind;
protected:
	//v0.16.29: the per-class s_pInstance/Instance() guard is deleted
	//(design §1.3) — mirror uniqueness is the tree registry's own
	//find==end assert (SyntaxTree::RegNode), one mirror per tree per
	//RTTI; callers fetch mirrors through the current tree's reverse
	//lookup (SyntaxTree::Current().FindNodeT<FIELD_T>).
	SnBuiltinDataTypeT() : Super_(*ImportInfo::Instance())
	{
	}
};
```

`SnTypes.cpp:15-26` 的构造注释按新事实改写（RegNode 承担唯一性、
树持镜像仍随 Clear 删）。

- [ ] **步骤 7：FIELD_T::Instance() 的四个生产调用方改同款反查。**

- `SnTypes.cpp:56-59`（EvalDataType）：
  `return SyntaxTree::Current().FindNodeT<SnType>(*RnType::Instance());`
- `SnMisc.cpp:172-175`（SnNamespace::EvalDataType）：
  同款一行；
- `SnExpressions.cpp:174-182`（SnIdentifierExpr 内建臂）`:180`：
  `EvalDataType(SyntaxTree::Current().FindNodeT<SnType>(*RnType::Instance()));`
- `ExprResolverStdLib.cpp:41-52`（FinishConsumedMember 内）`:46`：
  `auto *pSentinel = SyntaxTree::Current().FindNodeT<SnType>(*RnType::Instance());`

- [ ] **步骤 8：死取用器与孤儿头删除。**

`SnExpressions.cpp:43-56` 整函数删除；`SnExpressions.h:135` 的声明行
删除（grep 实证无调用方：其余命中是 core 的 NcuLinkerSlots
FindOwnerType、vm 的 ResolveViewOwnerType、builder 的成员名
pOwnerType——皆非本取用器）。`DataGenerator.hpp` 整文件删除
（LLVM 门内孤儿、选项 OFF、无 include 者；设计 B1 裁定）：

```
git rm src/compiler/builder/DataGenerator.hpp
```

- [ ] **步骤 9：编译期根查询与树引用传递改道。**

`ExprResolverBuiltinClasses.cpp:72`：
`SnNamespace *pRoot = reg.TreeRoot();`（该函数已收
`const ModuleRegistry &reg`）。
`ModuleBuilderExternalImports.cpp:372`：
`CompiledModuleNodeBuilder builder(*m_upTree, pending.name,
&m_upEnv->Registry());`。

- [ ] **步骤 10：删除单例本体。**

`SyntaxTree.h`：删 `static SyntaxTree s_Instance;`（:66）与
`TheAST()` 内联取用器（:78-82）；`SyntaxTree.cpp:17` 删
`SyntaxTree SyntaxTree::s_Instance;`；析构注释（:24-32）改写：

```cpp
SyntaxTree::~SyntaxTree()
{
	// v0.16.29: trees are owned (the builder's unique_ptr; a test's
	// local or member tree) and die by RAII; Clear() remains the
	// between-builds reset a reused builder runs. The map goes first
	// while the root still lives, mirroring Clear()'s teardown order.
	if (m_pRoot)
		m_upNodeMap->clear();
	m_pRoot.reset();
}
```

- [ ] **步骤 11：测试迁移（同提交）。**

**栈形**（预激与使用同域；`TheAST()` 全部消失）：

test_lambda_parse（:478-480 与 :492-494 的收尾 Clear）与
test_exception_grammar（:287-288 与 :306-308）同形——main 内改：

```cpp
    nlang::ListCompileLogger primingLogger;
    nlang::BuildParams primingParams;
    nlang::BuildEnvironment primingEnv(primingParams, primingLogger);
    //v0.16.29 stack form (design §1.3): a local tree under a
    //CurrentTreeGuard replaces the process singleton — literal
    //construction resolves against the guarded tree, and the guard
    //dies before the tree and env unwind (row G's order is now
    //structural).
    nlang::SyntaxTree primingTree;
    nlang::CurrentTreeGuard primingGuard(primingTree);
    primingTree.BuildFromRuntime(primingEnv);
```

（文件尾的 `nlang::TheAST().Clear();` 行删除；guard/tree/env 按栈序
自然析构。）

test_parser_corpus（:82-83）同款：

```cpp
    nlang::SyntaxTree tree;
    nlang::CurrentTreeGuard treeGuard(tree);
    tree.BuildFromRuntime(env);
```

test_module_import 六组（:4920-4926、:4981-4987、:5015、:5045-5051、
:5148-5154、:5241-5247、:5344-5350——六组同形，逐组改）：每组把

```cpp
        TheAST().Clear();
        TheAST().BuildFromRuntime(env);
        CompiledModuleNodeBuilder stubBuilder(TheAST(), "lib");
```

改为（组内 `findMember(TheAST().Root()...)` 同步改 `tree.Root()...`；
:4910-4916 的旧障碍注释按 Task 4 新事实改写——「标量预绑定经
SynthTypeExprFromDesc 走 CURRENT 树反查，作用域守卫下的局部树即得
绑定标量；旧注释的单例理由随单例消亡」）：

```cpp
        //v0.16.29 stack form (design §1.3): the consumer stubs live in
        //a LOCAL tree under a CurrentTreeGuard; the scalar
        //pre-binding inside SynthTypeExprFromDesc resolves through
        //the current tree, so a guarded local tree gives bound scalar
        //field types.
        SyntaxTree tree;
        CurrentTreeGuard treeGuard(tree);
        tree.BuildFromRuntime(env);
        CompiledModuleNodeBuilder stubBuilder(tree, "lib");
```

**成员形**（test_generic_descriptor）：`private:` 段（:687）m_upEnv
之后加两成员，initTestCase（:107-114）改，:497 的
`TheAST().Root()->Members().find(...)` 改
`m_tree.Root()->Members().find(...)`：

```cpp
private:
	std::unique_ptr<BuildEnvironment> m_upEnv;
	//v0.16.29 member form (design §1.3): slots run long after
	//initTestCase, so the primed tree must live as long as the
	//object. Declaration order = init order (tree before guard);
	//teardown is reverse (guard restores the slot, then the tree
	//dies, then the env — the v0.16.27 row-G order).
	SyntaxTree m_tree;
	CurrentTreeGuard m_treeGuard{ m_tree };
```

```cpp
	void initTestCase() {
		Runtime::StaticInit();
		BuildParams params;
		QuietLogger logger;
		m_upEnv = std::make_unique<BuildEnvironment>(params, logger);
		//v0.16.29: the object's own tree, primed here and read by the
		//slots through the guard (the runtime reverse lookups resolve
		//through the current tree).
		m_tree.BuildFromRuntime(*m_upEnv);
	}
```

**每类取用器**（test_array_token:118-121）：

```cpp
//The primitive type fields as the resolver presents them to CastInfo.
//v0.16.29: the per-class Instance() accessors are gone with the
//singleton guard; the mirror is fetched by the same reverse lookup
//the compiler uses — primitiveHost's builder is alive for the whole
//run, so its constructor-installed guard holds the current-tree slot
//and every lookup below finds the host tree's mirror.
static SnField* IntField()
{
    return SyntaxTree::Current().FindNodeT<SnInt32>(*RnInt32::Instance());
}
static SnField* FloatField()
{
    return SyntaxTree::Current().FindNodeT<SnFloat>(*RnFloat::Instance());
}
static SnField* StrField()
{
    return SyntaxTree::Current().FindNodeT<SnString>(*RnString::Instance());
}
```

（文件 include 块按需补 `#include "nlang/compiler/SyntaxTree.h"` 与
`#include "nlang/runtime/RnTypes.h"`。test_primitivetypes 的
SnBuiltinDataType::InstanceOf 站点自动改道，无编辑。）

- [ ] **步骤 12：交叠见证扩容（findPipe 参数化＋跨树入口见证）。**

test_descriptor_spelling 的 findPipe lambda（:280-303）参数化 name，
两处调用（:304-305）改 `findPipe(*builderA, "Pipe")` 形态：

```cpp
        auto findPipe = [](const ModuleBuilder& builder,
            const char* szName) -> const SnField*
        {
            const SnField* pFound = nullptr;
            std::function<void(const Node&)> walk =
                [&](const Node& node)
            {
                if (pFound)
                    return;
                if (node.Kind() == NK_ClassDecl)
                {
                    const auto& field = static_cast<const SnField&>(node);
                    if (field.Name() == szName)
                    {
                        pFound = &field;
                        return;
                    }
                }
                const auto& children = node.Children();
                for (auto it = children.cbegin(); it != children.cend(); ++it)
                    walk(*it);
            };
            walk(builder.TreeRootView());
            return pFound;
        };
        const SnField* pPipeA = findPipe(*builderA, "Pipe");
        const SnField* pPipeB = findPipe(*builderB, "Pipe");
```

（Task 1 的锚点断言不动。）新增私有槽（Qt 自动发现，无需注册）：

```cpp
    //v0.16.29 (design §1.3 four-entry guards): an OLDER builder doing
    //entry-point work while a YOUNGER builder is alive must resolve
    //its mirrors into its OWN tree. Without the entry-point guard the
    //older build's literal resolution reads the younger's tree and
    //EvalByRTTI's Debug assert fires mid-analysis (cross-tree
    //resolution, design §五 residual 3's failure shape).
    void olderBuilderWorkLandsInItsOwnTree()
    {
        namespace fs = std::filesystem;
        const fs::path dir =
            nlang::test::ScratchDir("nlang_descriptor_spelling");
        const fs::path src = dir / "older.n";
        QVERIFY2(writeFile(src,
            "class Alpha { public int x; }\n"
            "int main() { return 0; }\n"),
            "source could not be written");

        BuildParams paramsA;
        paramsA.m_SourceFiles.push_back(src.string());
        paramsA.m_sStdLibDir = STDLIB_DIR;
        MemLogger loggerA;
        ModuleBuilder builderA(paramsA, loggerA);

        BuildParams paramsB;
        paramsB.m_SourceFiles.push_back(src.string());
        paramsB.m_sStdLibDir = STDLIB_DIR;
        MemLogger loggerB;
        ModuleBuilder builderB(paramsB, loggerB);
        //builderB is younger and alive: its constructor-installed
        //guard holds the current-tree slot from here on.

        std::ifstream in(src);
        const std::string body((std::istreambuf_iterator<char>(in)),
            std::istreambuf_iterator<char>());
        QVERIFY2(builderA.AnalyzeSource(body),
            "the older builder must analyze cleanly while a younger "
            "idle builder is alive");

        const SnField* pAlpha = findPipe(*builderA, "Alpha");
        QVERIFY2(pAlpha != nullptr,
            "the older builder's own tree must hold its declarations "
            "after its entry-point work (mirrors resolved into A's "
            "tree, not the slot holder's)");
    }
```

（`#include <fstream>` 若文件未有则补。）

- [ ] **步骤 13：构建＋受影响面定点重跑。**

```
cmake --build E:/cases/nlang/v0.16.29/build --config Debug
ctest --test-dir E:/cases/nlang/v0.16.29/build -C Debug -R "current_tree|descriptor_spelling|module_import|lambda_parse|parser_corpus|exception_grammar|generic_descriptor|array_token|prelude_faces|ref_binding|primitivetypes|generic_decl|method_contracts|import_parse|script_wrap|embed" --output-on-failure
```

Expected: 全绿。**锚点在此转绿**：descriptor_spelling_tests 的
`pPipeA != pPipeB` 通过（两树两节点）——设计 §三 验收项 4 的红→绿
证据，账本记前后两跑输出。ref_binding 的两条断言此刻变真（读
Current() 的守卫树）。embed 与 script_wrap 是函数作用域构建器的
生产形态回归面（设计 §1.3 五构造点中的两形态的进程内消费者）。

- [ ] **步骤 14：提交（产品＋测试同一提交）。**

```
git add include/nlang/compiler/ModuleBuilder.h include/nlang/compiler/SyntaxTree.h include/nlang/compiler/SnTypes.h include/nlang/compiler/SnExpressions.h src/compiler/ModuleBuilder.cpp src/compiler/ModuleBuilderUnits.cpp src/compiler/SyntaxTree.cpp src/compiler/SnTypes.cpp src/compiler/SnExpressions.cpp src/compiler/SnMisc.cpp src/compiler/ModuleBuilderExternalImports.cpp src/compiler/builder/ModuleRegistry.h src/compiler/builder/ModuleRegistry.cpp src/compiler/builder/ExprResolverStdLib.cpp src/compiler/builder/ExprResolverBuiltinClasses.cpp tests/test_compiler/test_module_import.cpp tests/test_compiler/test_lambda_parse.cpp tests/test_compiler/test_exception_grammar.cpp tests/test_compiler/test_parser_corpus.cpp tests/test_compiler/test_ref_binding.cpp tests/test_compiler/test_prelude_faces.cpp tests/test_compiler/test_array_token.cpp tests/test_vm/test_generic_descriptor.cpp tests/test_vm/test_descriptor_spelling.cpp
git commit -m "refactor(compiler): own the syntax tree per builder; delete TheAST, the per-class mirror guards, and the LLVM-orphan header"
```

Expected: 提交后 `grep -rn "TheAST()" src include tests` 零命中（唯一
例外：文档与注释里的历史引用不改；若测试还有直连残留即迁移漏项，
当场补）。账本记锚点红→绿的两次输出。

### Task 5: 原生工件定位器与 POSIX 名剥离（项二先行件）

**Files:**
- Modify: `tools/gate_freshness.py:208-213`（module_of_native_dll）
- Modify: `tests/e2e/run_e2e_tests.py:83-97`（import 块）、`:292`（_display_path 后插入定位器组）
- Test: `tests/e2e/test_runner_stale_tool_inputs.py`（追用例）

**Interfaces:**
- Consumes: 无（纯新增函数；本任务不改守卫行为）。
- Produces（Task 6 依赖）:
  - `run_e2e_tests._gate_freshness_module() -> module`（按路径载入
    tools/gate_freshness.py，缓存于 `_GATE_FRESHNESS`，路径取
    SCRIPT_DIR 相对、不随 monkeypatched REPO_ROOT 漂移）；
  - `_native_search_dirs(nvm) -> list[str]`（加载器搜索序的全部存在
    目录，按序）；
  - `_native_module_files(nvm) -> dict[module, artifact]`（每模块
    搜索序第一命中）；
  - `_native_build_root(nvm) -> str|None`（`native` 目录之父＝构建
    树根；MSVC `<build>/native/Debug` 与 WSL `<build>/native` 都归
    `<build>`）；
  - `gate_freshness.module_of_native_dll` 增 `libnlang_` 前缀臂。

- [ ] **步骤 1：先写失败用例。**

`test_runner_stale_tool_inputs.py` 追加（文件既有 pin/make_tools 复用）：

```python
#--- v0.16.29 native-module locator (design §2.2) ---


def make_native_layout(root, sub):
    """The loader's two real layouts under root: sub='Release' plants
    the two-level MSVC shape (root/native/Release), sub=None the
    single-level WSL shape (root/native). Returns the artifact dir."""
    native_dir = root / 'native' / sub if sub else root / 'native'
    native_dir.mkdir(parents=True)
    return native_dir


def test_locator_finds_both_native_layouts(tmp_path):
    tools = make_tools(tmp_path)
    for sub in ('Release', None):
        native_dir = make_native_layout(tmp_path, sub)
        artifact = native_dir / 'nlang_net.dll'
        artifact.write_text('stub', encoding='utf-8')
        pin(artifact, TOOL_STAMP)
        found = runner._native_module_files(tools['nvm'])
        assert found.get('net') == str(artifact)
        shutil.rmtree(native_dir)


def test_locator_first_hit_wins_per_module(tmp_path):
    #The judged file is the FIRST hit in the loader's own order, not
    #the newest anywhere: the leaf-probe dir outranks the plain
    #native dir at the same walk-up level.
    tools = make_tools(tmp_path)
    two = make_native_layout(tmp_path, 'Release')
    one = make_native_layout(tmp_path, None)
    stale = two / 'nlang_net.dll'
    stale.write_text('stub', encoding='utf-8')
    pin(stale, OLD_SOURCE_STAMP)
    fresh = one / 'nlang_net.dll'
    fresh.write_text('stub', encoding='utf-8')
    pin(fresh, NEW_SOURCE_STAMP)
    found = runner._native_module_files(tools['nvm'])
    assert found.get('net') == str(stale)


def test_locator_no_native_dirs_answers_empty(tmp_path):
    tools = make_tools(tmp_path)
    assert runner._native_module_files(tools['nvm']) == {}


def test_module_of_native_dll_strips_both_prefixes():
    gate = runner._gate_freshness_module()
    assert gate.module_of_native_dll('nlang_net.dll') == 'net'
    assert gate.module_of_native_dll('/x/build/native/libnlang_net.so') == 'net'
    assert gate.module_of_native_dll('weird.dll') is None


def test_native_build_root_is_the_native_dirs_parent(tmp_path):
    tools = make_tools(tmp_path)
    two = make_native_layout(tmp_path, 'Release')
    assert runner._native_build_root(tools['nvm']) == str(tmp_path)
    shutil.rmtree(two)
    one = make_native_layout(tmp_path, None)
    assert runner._native_build_root(tools['nvm']) == str(tmp_path)
```

- [ ] **步骤 2：跑，核红。**

```
PYTHONIOENCODING=utf-8 C:/Users/dliting/.conda/envs/py313/python.exe -I -m pytest tests/e2e/test_runner_stale_tool_inputs.py -k "locator or native" -q
```

Expected: FAIL——`_native_module_files` 等未定义。

- [ ] **步骤 3：实现。**

`tools/gate_freshness.py:208-213` 换为：

```python
def module_of_native_dll(dll):
    """The module named by an nlang_<module>.dll / libnlang_<module>.so
    artifact name, or None when the name spells no module (the class
    bound then judges it, so an unknown artifact is never left
    unjudged). The libnlang_ arm is the v0.16.29 runner-guard face: the
    batch tool only ever saw .dll, but the e2e runner judges POSIX
    trees too (design docs/dev/ast_desingleton_v01629_design.md §2.2)."""
    stem = Path(dll).stem
    for prefix in ("libnlang_", "nlang_"):
        if stem.startswith(prefix):
            return stem[len(prefix):]
    return None
```

`run_e2e_tests.py`：import 块（:83-96）补 `import importlib.util`；
在 `_display_path`（:283-291）之后插入：

```python
#--- v0.16.29 native-module stale guard (design §2) ---
#The loader's own search order, mirrored: the executable directory,
#then up to 8 ancestor levels, each probing <dir>/native/<exe-dir-leaf>
#and <dir>/native (NativeLibraryLoader.cpp:132-153; the explicit
#directory list starts with the executable directory —
#VmExecutorNativeLoader.cpp:46-53). The nvm-only runtime additions
#(library dirs and the package native cache, nvm/main.cpp:282-289) are
#deliberately NOT mirrored: the runner cannot know package cache paths
#and package-bundled natives are outside the judgment set (design
#§2.2). The gate module is loaded from THIS runner's own repository
#(SCRIPT_DIR-relative), so a monkeypatched REPO_ROOT changes the data
#it judges, never the code it loads.
NATIVE_WALK_UP_LEVELS = 8
_GATE_FRESHNESS = None
_GATE_FRESHNESS_PATH = os.path.normpath(os.path.join(
    SCRIPT_DIR, '..', '..', 'tools', 'gate_freshness.py'))
#The artifact spelling per platform, matching NativeLibraryLoader's
#file-name table (nlang_<ns>.dll / libnlang_<ns>.so).
NATIVE_ARTIFACT_PATTERN = 'nlang_*.dll' if os.name == 'nt' \
    else 'libnlang_*.so'


def _gate_freshness_module():
    """tools/gate_freshness.py loaded by path — the per-module bound
    stays the single source of truth, not restated here (the
    e2e_frontdoor importlib house pattern; the module-level sys.path
    side effect is the design's residual 8)."""
    global _GATE_FRESHNESS
    if _GATE_FRESHNESS is None:
        spec = importlib.util.spec_from_file_location(
            'gate_freshness', _GATE_FRESHNESS_PATH)
        module = importlib.util.module_from_spec(spec)
        spec.loader.exec_module(module)
        _GATE_FRESHNESS = module
    return _GATE_FRESHNESS


def _native_search_dirs(nvm):
    """Every directory in the loader's search order that exists, in
    order (first hit wins per module)."""
    dirs = []
    exe_dir = os.path.dirname(os.path.abspath(nvm))
    leaf = os.path.basename(exe_dir)
    current = exe_dir
    for _ in range(NATIVE_WALK_UP_LEVELS + 1):
        for rel in (('native', leaf), ('native',)):
            candidate = os.path.join(current, *rel)
            if os.path.isdir(candidate) and candidate not in dirs:
                dirs.append(candidate)
        parent = os.path.dirname(current)
        if parent == current:
            break
        current = parent
    return dirs


def _native_module_files(nvm):
    """{module: artifact} — each module's judged file: the FIRST hit
    in the loader's own search order (the file the VM would actually
    load), not merely the newest anywhere (design §2.2)."""
    gate = _gate_freshness_module()
    found = {}
    for search_dir in _native_search_dirs(nvm):
        for path in sorted(glob.glob(os.path.join(
                search_dir, NATIVE_ARTIFACT_PATTERN))):
            module = gate.module_of_native_dll(path)
            if module and module not in found:
                found[module] = path
    return found


def _native_build_root(nvm):
    """The build tree root for the package check and the vcxproj
    refinement (design §2.3): the parent of the build root's own
    `native` directory. The first located dir is either
    <build>/native/<cfg> (MSVC) or <build>/native (WSL ninja) — strip
    the config leaf, then take the parent."""
    dirs = _native_search_dirs(nvm)
    if not dirs:
        return None
    native_dir = Path(dirs[0])
    if native_dir.name.lower() != 'native':
        native_dir = native_dir.parent
    return str(native_dir.parent)
```

- [ ] **步骤 4：跑，核绿；批预检面回归。**

```
PYTHONIOENCODING=utf-8 C:/Users/dliting/.conda/envs/py313/python.exe -I -m pytest tests/e2e/test_runner_stale_tool_inputs.py -q
PYTHONIOENCODING=utf-8 C:/Users/dliting/.conda/envs/py313/python.exe -I tools/gate_freshness_native_test.py
```

Expected: 前者全绿（既有工具/包用例不回归）；后者全绿（批预检只见
.dll，前缀臂对它向后兼容）。

- [ ] **步骤 5：提交。**

```
git add tools/gate_freshness.py tests/e2e/run_e2e_tests.py tests/e2e/test_runner_stale_tool_inputs.py
git commit -m "feat(e2e): locate native module artifacts in the loader's own search order"
```

### Task 6: 原生陈旧判定入喉＋修法分形＋WSL 包根修复

**Files:**
- Modify: `tests/e2e/run_e2e_tests.py:367-457`（_fail_on_stale_tools：docstring、包 build_root、尾部接原生判定）
- Test: `tests/e2e/test_runner_stale_tool_inputs.py`（追用例 1/2/3/包根）

**Interfaces:**
- Consumes: Task 5 的全部函数＋gate_freshness 的
  `native_inputs/native_module_inputs/native_shared_inputs/include_closure`
  与 `gate_freshness_project.project_compiled_sources`。
- Produces: 运行器咽喉行为（:1089 调用不变）：定位到的每个原生工件
  对其 per-module 界判新；红时 exit 2＋按界分形的修法；无命中静默
  跳过；包检查 build_root 经定位器推导（WSL 面由静默跳过变在场，
  设计 §2.3）。

- [ ] **步骤 1：先写失败用例。**

`test_runner_stale_tool_inputs.py` 追加：

```python
def make_native_repo_tree(tmp_path, with_project):
    """A scratch repo that the native judgment can bind: the build
    tree layout (tools + native/Release artifacts) and src/native
    sources in one root; with_project plants a readable vcxproj so
    the refined bound applies (listing the module's own sources
    only)."""
    tools = make_tools(tmp_path)
    artifact = make_native_layout(tmp_path, 'Release') / 'nlang_net.dll'
    artifact.write_text('stub', encoding='utf-8')
    pin(artifact, TOOL_STAMP)
    own = write_source(
        tmp_path, 'src/native/net/net_core.cpp', OLD_SOURCE_STAMP)
    if with_project:
        project = tmp_path / 'src' / 'native' / 'nlang_net.vcxproj'
        project.write_text(
            '<?xml version="1.0" encoding="utf-8"?>\n'
            '<Project xmlns="http://schemas.microsoft.com/developer/'
            'msbuild/2003">\n'
            '  <ItemGroup>\n'
            '    <ClCompile Include="net/net_core.cpp" />\n'
            '  </ItemGroup>\n'
            '</Project>\n', encoding='utf-8')
        pin(project, OLD_SOURCE_STAMP)
    return tools, own, artifact


def test_native_module_source_staleness_refuses_with_rebuild_remedy(
        tmp_path, monkeypatch):
    monkeypatch.setattr(runner, 'REPO_ROOT', str(tmp_path))
    tools, own, artifact = make_native_repo_tree(tmp_path, False)
    pin(own, NEW_SOURCE_STAMP)
    with pytest.raises(SystemExit) as exit_info:
        runner._fail_on_stale_native_modules(tools['nvm'])
    assert exit_info.value.code == 2


def test_native_remedy_shape_depends_on_the_bound(
        tmp_path, monkeypatch, capsys):
    #Fallback bound (no readable project): the message carries the
    #forced-clean tail — the WSL face's unperformable-plain-rebuild
    #shape (design §2.2 / Review Focus 4).
    monkeypatch.setattr(runner, 'REPO_ROOT', str(tmp_path))
    tools, own, artifact = make_native_repo_tree(tmp_path, False)
    posix = write_source(
        tmp_path, 'src/native/net/net_platform_posix.cpp',
        NEW_SOURCE_STAMP)
    with pytest.raises(SystemExit) as exit_info:
        runner._fail_on_stale_native_modules(tools['nvm'])
    assert exit_info.value.code == 2
    out = capsys.readouterr().out
    assert 'nlang_net.dll' in out
    assert 'rebuild the nlang_net target' in out
    assert 'force a clean of the target first' in out
    assert 'ninja -t clean nlang_net' in out
    #Refined bound (project readable): the sibling platform unit is
    #out of the bound and the refusal must NOT fire — nor may the
    #plain remedy appear for the refined shape.
    tools, own, artifact = make_native_repo_tree(tmp_path, True)
    pin(posix, NEW_SOURCE_STAMP)
    assert runner._fail_on_stale_native_modules(tools['nvm']) is None


def test_native_header_in_closure_stales_the_artifact(
        tmp_path, monkeypatch):
    #The header, not the edit's own mtime, must be load-bearing: the
    #appended include is re-pinned OLD, so only the include-closure
    #walk can bring the NEW-stamped header into the bound.
    monkeypatch.setattr(runner, 'REPO_ROOT', str(tmp_path))
    tools, own, artifact = make_native_repo_tree(tmp_path, False)
    header = tmp_path / 'include' / 'nlang_native_probe.h'
    header.parent.mkdir()
    header.write_text('// stub header', encoding='utf-8')
    pin(header, NEW_SOURCE_STAMP)
    with open(own, 'a', encoding='utf-8') as f:
        f.write('#include "nlang_native_probe.h"\n')
    pin(own, OLD_SOURCE_STAMP)
    with pytest.raises(SystemExit) as exit_info:
        runner._fail_on_stale_native_modules(tools['nvm'])
    assert exit_info.value.code == 2


def test_package_build_root_now_derives_from_the_locator(
        tmp_path, monkeypatch):
    #Design §2.3: a WSL-shape tool layout (ninja: no config leaf) made
    #the old dirname^5 derivation land one level ABOVE the build root
    #and silently skip the package check; the locator-derived root must
    #judge the stdlib pieces planted under the real build root. (A
    #five-level MSVC shape would hand the old derivation the same
    #root, so the red must come from the four-level shape.)
    monkeypatch.setattr(runner, 'REPO_ROOT', str(tmp_path))
    make_repo(tmp_path)
    for tool in ('ncc', 'nvm', 'ndb'):
        path = tmp_path / 'src' / 'tools' / tool / tool
        path.parent.mkdir(parents=True, exist_ok=True)
        path.write_text('stub', encoding='utf-8')
        pin(path, TOOL_STAMP)
    (tmp_path / 'native').mkdir()
    (tmp_path / 'stdlib').mkdir()
    for rel, stamp in (('stdlib/stdlib_x.nproj', TOOL_STAMP),
                       ('stdlib/stdlib_x.npkg', OLD_SOURCE_STAMP),
                       ('stdlib/stdlib_x.n', NEW_SOURCE_STAMP)):
        path = tmp_path / rel
        path.write_text('stub', encoding='utf-8')
        pin(path, stamp)
    with pytest.raises(SystemExit) as exit_info:
        runner._fail_on_stale_tools(
            str(tmp_path / 'src' / 'tools' / 'ncc' / 'ncc'),
            str(tmp_path / 'src' / 'tools' / 'nvm' / 'nvm'),
            str(tmp_path / 'src' / 'tools' / 'ndb' / 'ndb'))
    assert exit_info.value.code == 2
```

- [ ] **步骤 2：跑，核红。**

```
PYTHONIOENCODING=utf-8 C:/Users/dliting/.conda/envs/py313/python.exe -I -m pytest tests/e2e/test_runner_stale_tool_inputs.py -k "native or package_build_root" -q
```

Expected: 新用例 FAIL（`_fail_on_stale_native_modules` 未定义；包根
仍在用 dirname^5）。

- [ ] **步骤 3：实现判定函数（插在 _native_build_root 之后）。**

```python
def _fail_on_stale_native_modules(nvm):
    """v0.16.29 design §2.2: every located native module artifact must
    be at least as new as the sources its module compiles. The bound
    is gate_freshness's per-module rule (the generated project's
    compiled closure when readable, the module-directory glob
    otherwise) with the shared sources merged into every module bound;
    the remedy text is split by bound — a refined bound's rebuild is
    always performable, a fallback bound can contain platform
    siblings this configuration never compiles (a Windows-only edit on
    an incremental WSL tree), so its message carries the forced-clean
    tail. No located artifacts at all (an installed tool tree) is the
    skip shape, same as the package check's."""
    module_files = _native_module_files(nvm)
    if not module_files:
        return
    gate = _gate_freshness_module()
    repo = REPO_ROOT
    shared = gate.native_shared_inputs(repo)
    for module, artifact in sorted(module_files.items()):
        if not os.path.isfile(artifact):
            continue
        compiled = gate.gate_freshness_project\
            .project_compiled_sources(
                _native_build_root(nvm), module)
        refined = bool(compiled)
        files = (gate.include_closure(repo, compiled)[0] if refined
                 else gate.native_module_inputs(repo, module))
        if files:
            bound, bound_name = _newest_file(files + shared)
        else:
            #No module graph at all (an orphan artifact): the class
            #bound, never a guessed-narrower one (gate_freshness's
            #orphan rule; the shared sources are part of that bound).
            bound, bound_name = _newest_file(
                gate.native_inputs(repo))
        if os.path.getmtime(artifact) < bound:
            message = (f"ERROR: {_display_path(artifact)} is older "
                       f"than {bound_name} - rebuild the "
                       f"nlang_{module} target before running the "
                       f"suite (stale native-module results are "
                       f"meaningless)")
            if not refined:
                message += (" If the build system considers it up to "
                            "date, force a clean of the target first "
                            "(ninja -t clean nlang_%s)" % module)
            print(message)
            sys.exit(2)
```

- [ ] **步骤 4：接喉＋包根改道＋docstring 改写。**

`_fail_on_stale_tools` 的 docstring 中排除原生模块的段落（:386-391）
改为「native modules now have their own staleness check below
(per-module, loader-order located); the IDE sources stay excluded」；
包检查的 build_root（:427-430）改为：

```python
    build_root = _native_build_root(nvm)
    projects = sorted(glob.glob(os.path.join(
        build_root, 'stdlib', '*.nproj'))) if build_root else []
```

函数尾部（包检查后）追加：

```python
    #v0.16.29 (design §2): the native module artifacts the VM will
    #actually load — loader-order located, one judged file per
    #module, per-module bounds from gate_freshness.
    _fail_on_stale_native_modules(nvm)
```

- [ ] **步骤 5：跑全文件＋咽喉整体回归。**

```
PYTHONIOENCODING=utf-8 C:/Users/dliting/.conda/envs/py313/python.exe -I -m pytest tests/e2e/test_runner_stale_tool_inputs.py -q
```

Expected: 全绿（本任务新增 4 例；Task 5 的 5 例与既有工具/包用例
不回归）。

- [ ] **步骤 6：项二定点重跑面（设计的六语料＋分片自测＋批预检）。**

```
PYTHONIOENCODING=utf-8 C:/Users/dliting/.conda/envs/py313/python.exe -I -m pytest tests/e2e/test_runner_package_guard.py tests/e2e/test_runner_timing_gate.py tests/e2e/test_runner_failure_detail.py tests/e2e/test_runner_env_gate.py tests/e2e/test_runner_stale_tool_inputs.py tests/e2e/test_runner_scratch_isolation.py -q
ctest --test-dir E:/cases/nlang/v0.16.29/build -C Debug -R e2e_shard_selftest --output-on-failure
PYTHONIOENCODING=utf-8 C:/Users/dliting/.conda/envs/py313/python.exe -I tools/gate_freshness_native_test.py
```

Expected: 三条全绿（分片自测经 importlib 载入运行器——本任务的
importlib 变更在其面上）。

- [ ] **步骤 7：提交。**

```
git add tests/e2e/run_e2e_tests.py tests/e2e/test_runner_stale_tool_inputs.py
git commit -m "feat(e2e): judge native module staleness in the runner throat; split the remedy by bound; fix the WSL package root"
```

### Task 7: WSL dbg 腿起立＋项二两面真陈旧演练

**Files:**
- Create: `/opt/nlang/v0.16.29`（WSL 克隆；构建树 build-dbg 于其内）
- Modify: 无入库文件（演练编辑全部当场还原）

**Interfaces:**
- Consumes: Task 4-6 的全部提交。
- Produces: WSL dbg 面（wsl_linux_check.sh 整跑）＋原生守卫两面实跑
  证据＋WSL 包检查从静默跳过变在场的首跑记录（设计 §三 项二 2/3）。

- [ ] **步骤 1：克隆与构建（后台，首次约 30-60 分钟）。**

```
MSYS_NO_PATHCONV=1 wsl.exe -d Ubuntu-24.04 -- bash -lc 'git clone --branch v0.16.29 /mnt/e/cases/nlang/v0.16.29 /opt/nlang/v0.16.29 && bash /opt/nlang/v0.16.29/tools/wsl_linux_check.sh; echo RC=$? > /opt/nlang/v0.16.29/wsl_check.rc'
```

（若 `/opt/nlang/v0.16.29` 已存在：跳过 clone，先 `fetch origin &&
reset --hard origin/v0.16.29` 对齐再跑脚本。）Expected: `GATE
wsl-configure/build/ctest/e2e: PASS` 四行（克隆时无既有树，configure
应为 PASS 而非 SKIP；ctest 227 项零失败）＋ `GATE e2e_shard_run:
PASS`（cuda 腿无工具包时 SKIP，正常）；`wsl_check.rc` 读出 RC=0。
任何 FAIL 都是改前红：停手，登记账本并回报。

- [ ] **步骤 2：单行清单准备（供演练的运行器调用）。**

```
MSYS_NO_PATHCONV=1 wsl.exe -d Ubuntu-24.04 -- bash -lc 'first=$(ls /opt/nlang/v0.16.29/tests/e2e/families/*.txt | head -1) && grep -m1 -v "^[[:space:]]*#" "$first" > /tmp/one_row_v01629.txt && cat /tmp/one_row_v01629.txt; echo RC=$? > /opt/nlang/v0.16.29/wsl_check.rc'
```

（家文件首行是注释行，head -1 会取到注释；跳过注释取首条真实行，
清单放 /tmp——不污染克隆的 git status。）Expected: 打印一行真实
语料行——`return_literal 42`（01-core-language 的首条非注释行）；
RC=0。

- [ ] **步骤 3：WSL 演练甲——POSIX 真输入。**

克隆内编辑 `src/native/net/net_platform_posix.cpp`（文件尾加一行
注释），随后：

```
MSYS_NO_PATHCONV=1 wsl.exe -d Ubuntu-24.04 -- bash -lc 'NLANG_E2E_MANIFEST=/tmp/one_row_v01629.txt NLANG_E2E_TENSOR_BACKEND=cpu /opt/miniconda3/envs/nlang/bin/python -I /opt/nlang/v0.16.29/tests/e2e/run_e2e_tests.py /opt/nlang/v0.16.29/build-dbg/src/tools/ncc/ncc /opt/nlang/v0.16.29/build-dbg/src/tools/nvm/nvm /opt/nlang/v0.16.29/build-dbg/src/tools/ndb/ndb --config=Debug --timeout=120; echo RC=$? > /opt/nlang/v0.16.29/wsl_check.rc'
```

Expected: **exit 2**，报文含 `libnlang_net.so is older than
...net_platform_posix.cpp`、`rebuild the nlang_net target` 与
`force a clean of the target first (ninja -t clean nlang_net)`（WSL
ninja 面走回退界）。重建清红：

```
MSYS_NO_PATHCONV=1 wsl.exe -d Ubuntu-24.04 -- bash -lc 'cmake --build /opt/nlang/v0.16.29/build-dbg --target nlang_net -j8 && NLANG_E2E_MANIFEST=/tmp/one_row_v01629.txt NLANG_E2E_TENSOR_BACKEND=cpu /opt/miniconda3/envs/nlang/bin/python -I /opt/nlang/v0.16.29/tests/e2e/run_e2e_tests.py /opt/nlang/v0.16.29/build-dbg/src/tools/ncc/ncc /opt/nlang/v0.16.29/build-dbg/src/tools/nvm/nvm /opt/nlang/v0.16.29/build-dbg/src/tools/ndb/ndb --config=Debug --timeout=120; echo RC=$? > /opt/nlang/v0.16.29/wsl_check.rc'
```

Expected: RC=0（守卫放行、单行语料跑过）。还原编辑：
`git -C /opt/nlang/v0.16.29 checkout -- src/native/net/net_platform_posix.cpp`。

- [ ] **步骤 4：WSL 演练乙——Windows 专属源形态（Review Focus 4 的
  实跑）。**

克隆内 touch 编辑 `src/native/net/net_platform_windows.cpp`（加一行
注释）；先普通重建一次确认「无事可做」：

```
MSYS_NO_PATHCONV=1 wsl.exe -d Ubuntu-24.04 -- bash -lc 'cmake --build /opt/nlang/v0.16.29/build-dbg --target nlang_net -j8; NLANG_E2E_MANIFEST=/tmp/one_row_v01629.txt NLANG_E2E_TENSOR_BACKEND=cpu /opt/miniconda3/envs/nlang/bin/python -I /opt/nlang/v0.16.29/tests/e2e/run_e2e_tests.py /opt/nlang/v0.16.29/build-dbg/src/tools/ncc/ncc /opt/nlang/v0.16.29/build-dbg/src/tools/nvm/nvm /opt/nlang/v0.16.29/build-dbg/src/tools/ndb/ndb --config=Debug --timeout=120; echo RC=$? > /opt/nlang/v0.16.29/wsl_check.rc'
```

Expected: ninja 判 up to date（该源不在它的编译面），运行器 **exit
2** 且修法含 `ninja -t clean nlang_net`（回退界红、普通 rebuild
修法不可执行的实证——残余 5 的方向）。随后强制清链重建清红：

```
MSYS_NO_PATHCONV=1 wsl.exe -d Ubuntu-24.04 -- bash -lc 'ninja -C /opt/nlang/v0.16.29/build-dbg -t clean nlang_net && cmake --build /opt/nlang/v0.16.29/build-dbg --target nlang_net -j8 && NLANG_E2E_MANIFEST=/tmp/one_row_v01629.txt NLANG_E2E_TENSOR_BACKEND=cpu /opt/miniconda3/envs/nlang/bin/python -I /opt/nlang/v0.16.29/tests/e2e/run_e2e_tests.py /opt/nlang/v0.16.29/build-dbg/src/tools/ncc/ncc /opt/nlang/v0.16.29/build-dbg/src/tools/nvm/nvm /opt/nlang/v0.16.29/build-dbg/src/tools/ndb/ndb --config=Debug --timeout=120; echo RC=$? > /opt/nlang/v0.16.29/wsl_check.rc'
```

Expected: RC=0。还原编辑（同步骤 3 形态），并同步记录 WSL 包检查
首跑结果（步骤 1 的 e2e 腿与步骤 3/4 的每次运行器调用里包检查
已在场；若报真陈旧依修法重建，不放宽检查——结果如实入账本）。

- [ ] **步骤 5：Windows 演练——精化界真输入。**

工作树内编辑 `src/native/net/net_tcp.cpp`（加一行注释）：

```
NLANG_E2E_MANIFEST=F:/temp/v01629_one_row.txt PYTHONIOENCODING=utf-8 C:/Users/dliting/.conda/envs/py313/python.exe -I E:/cases/nlang/v0.16.29/tests/e2e/run_e2e_tests.py E:/cases/nlang/v0.16.29/build/src/tools/ncc/Debug/ncc.exe E:/cases/nlang/v0.16.29/build/src/tools/nvm/Debug/nvm.exe E:/cases/nlang/v0.16.29/build/src/tools/ndb/Debug/ndb.exe --config=Debug --timeout=120
```

（`F:/temp/v01629_one_row.txt` 内容＝步骤 2 的同一行语料
`return_literal 42`。）Expected:
**exit 2**，报文含 `nlang_net.dll is older than ...net_tcp.cpp` 与
`rebuild the nlang_net target`、**不含**强制清链尾巴（vcxproj 精化
界、修法总是可执行）。重建清红：

```
cmake --build E:/cases/nlang/v0.16.29/build --target nlang_net --config Debug
```

再跑同命令 Expected: 放行。还原 `git checkout --
src/native/net/net_tcp.cpp` 并重建一次回基线。演练三段全部入账本
（命令＋报文＋rc）。

- [ ] **步骤 6：账本。** 本任务无提交（演练编辑全部还原；克隆不入库）。
  记四面证据：wsl dbg 四门、WSL 甲/乙、Windows 精化界、包检查
  首跑。

### Task 8: 全量验收（项一三面＋项二注册面）

**Files:**
- Create: `/opt/nlang/v0.16.29/build-asan`（WSL asan 构建树）

**Interfaces:**
- Consumes: Task 4-7 全部提交与证据。
- Produces: 版本验收面（设计 §三）：Windows 全量 ctest 227、e2e
  全语料、source_size_guard、WSL asan 零失败面。

- [ ] **步骤 1：Windows 全量 ctest（后台）。**

```
ctest --test-dir E:/cases/nlang/v0.16.29/build -C Debug --output-on-failure
```

Expected: `100% tests passed, 0 tests failed out of 227`（含
current_tree_tests＝228？否——227 基线＋current_tree 新目标＝**228**
项；若 CTestTestfile 计数不同，账本记实际数并解释差异，零失败是硬条件）。

- [ ] **步骤 2：source_size_guard。**

```
ctest --test-dir E:/cases/nlang/v0.16.29/build -C Debug -R "source_size_guard" --output-on-failure
```

Expected: PASS（零新增违规；本计划新增代码量最大者为
run_e2e_tests.py，任务内自查行数）。

- [ ] **步骤 3：e2e 全语料（后台，分片转正跑法）。**

```
PYTHONIOENCODING=utf-8 C:/Users/dliting/.conda/envs/py313/python.exe -I E:/cases/nlang/v0.16.29/tools/e2e_shard.py run --ncc E:/cases/nlang/v0.16.29/build/src/tools/ncc/Debug/ncc.exe --nvm E:/cases/nlang/v0.16.29/build/src/tools/nvm/Debug/nvm.exe --ndb E:/cases/nlang/v0.16.29/build/src/tools/ndb/Debug/ndb.exe --shards 8 --config=Debug --timeout=120 --work-dir F:/temp/e2e_v01629_win
```

Expected: `GATE e2e_shard_run: PASS`。硬条件＝零挂；裁决集合与基线
判等（串行口径参照 2885 过 / 0 挂 / 1 豁免；分片面的条目数可因
环境门豁免与串行口径不同，以逐条裁决集合相等判）。任何挂都先判
「改前基线挂」还是「本交付引入」——用清单行跑单条复现（定点
重测政策），不重跑全量。

- [ ] **步骤 4：WSL asan 面（后台，起立＋全量）。**

```
MSYS_NO_PATHCONV=1 wsl.exe -d Ubuntu-24.04 -- bash -lc 'git -C /opt/nlang/v0.16.29 fetch origin && git -C /opt/nlang/v0.16.29 reset --hard origin/v0.16.29 && cmake -S /opt/nlang/v0.16.29 -B /opt/nlang/v0.16.29/build-asan -G Ninja -DCMAKE_BUILD_TYPE=Debug -DNLANG_BUILD_TESTS=ON -DNLANG_BUILD_DOCS=OFF -DNLANG_BUILD_IDE=OFF -DCMAKE_CXX_FLAGS="-fsanitize=address -g" -DPython3_EXECUTABLE=/opt/miniconda3/envs/nlang/bin/python && cmake --build /opt/nlang/v0.16.29/build-asan -j8 && cd /opt/nlang/v0.16.29/build-asan && ASAN_OPTIONS=detect_leaks=1 ctest --output-on-failure; echo RC=$? > /opt/nlang/v0.16.29/wsl_check.rc'
```

（asan 树配置形自 gate_tiering 设计 :71 的纪律：IDE=OFF、
`-fsanitize=address`；与 build-dbg 的差异仅编译标志。）Expected:
零失败、跳过仅 z3 类；树生命期改动正是 LSan 的观测面（~ModuleBuilder
的 Clear 删除后「谁释放树」由 RAII 回答，设计 §三 项一 3）——日志
零泄漏块、无新增泄漏族；v0.16.27 全绿基线不得回退。

- [ ] **步骤 5：账本收口。** 四面证据（Windows ctest、e2e 分片、
  source_size_guard、WSL dbg＋asan）＋演练三段＋提交链写入
  `F:\temp\sdd_v01629\progress.md`；未推送；全部提交在 v0.16.29。
  roadmap/CHANGELOG/VERSION 不动（集成期归账，见 Global
  Constraints）。若有任一面红：定位改前/改后（git 提交边界），
  修、定点重测、重跑该面，全程入账本。

## Self-Review 记录

（写毕自查。）
- **Spec 覆盖**：设计 §1.1/§1.2/§1.3→T2/T3/T4（15 行迁移表逐行：
  生命周期 3 行＝T4 步骤 2；运行时反查 2 行＝步骤 5；编译期查询
  8 行＝步骤 1/4/7/9＋OwnerType 死取用器＝步骤 8；树引用传递＝
  步骤 9；孤儿头＝步骤 8）；每类守卫随行迁移＝步骤 6/7；测试迁移
  两形态＋补丁位＝T3＋T4 步骤 11；槽两前提与四入口＝T4 步骤 3
  （声明性前提入代码注释与 T2 守卫断言，残余 2/3 无独立任务——
  设计 §五 即其归属）；§2.1-2.4→T5/T6（定位、判定集、失败形状、
  包根、自测钉 1-6：钉 1→用例 source_staleness、钉 2→remedy_shape、
  钉 3→header_in_closure、钉 4→locator 两用例、钉 5→strips_both_
  prefixes、钉 6→no_native_dirs_answers_empty；包根用例为 §2.3
  的额外钉）；§三 项一 1-6→T4 步骤 13＋T8（全量/锚点/指针身份
  证注记入 Task 1 注释与账本/bison 零触碰＝T4 无文法面文件/
  source_size_guard＝T8 步骤 2）；项一 2→T7 步骤 1；项一 3→T8
  步骤 4；项二全部→T7 步骤 3-5＋T6 步骤 6；§四不做清单＝Global
  Constraints 与各任务边界（LLVM/并行/nide/embed_deploy/IDE 不在
  任何任务 Files 里）；§五 残余均为声明性，无任务缺位。
- **占位符扫描**：无 TBD/TODO/「稍后补」；每个代码步骤含完整代码
  或完整命令；唯一一处写作时自查标记（T6 步骤 1 末用例的删行提示）
  已在文中显式说明「落笔时删」——它是给执行者的操作注记，非占位。
- **类型/签名一致**：`SyntaxTree::Current()`/`CurrentTreeGuard(SyntaxTree&)`
  跨 T2/T3/T4 一致；`ModuleRegistry::AttachTree(SyntaxTree&)` 与
  `TreeRoot() const` 跨 T4 步骤 2/4 一致（BuildEnvironment::Registry()
  非 const 重载在，:140）；`_gate_freshness_module/_native_search_
  dirs/_native_module_files/_native_build_root` 跨 T5/T6 一致；
  `findPipe(*builderA, "Pipe")` 参数化形状在 T4 步骤 12 内自洽
  （两处旧调用同改）；RnInt32/RnFloat/RnString/RnType 的
  `::Instance()` 是 RTTI 侧单例（RnTypes.h），与被删的 FIELD_T::
  Instance()（镜像侧）不同物，T4 步骤 7/11 的引用正确。运行器
  CLI 契约（三位置工具 ncc/nvm/ndb、`--config`/`--timeout` 旗、
  NLANG_E2E_MANIFEST 通道）与 e2e_shard.py 的旗集、
  wsl_linux_check.sh:83-89 的规范调用逐一对过——全部演练/验收
  命令绝对路径＋显式 ndb；`CurrentTreeGuard : CopyDisabled` 的
  基类与 `NLANG_COMPILER_API`（SyntaxTree.h:20 / Config.h:4）
  实存。
- **Review Focus 归属**：线 1/2/5→T2 步骤 1/5；线 3→T4 步骤 12；
  线 4→T6 步骤 1（remedy_shape 用例）＋T7 步骤 4（实跑）。
- **已知裁量**（执行者照办，不自行发挥）：①T0 的 configure 若把
  pytest 面漏掉（CTestTestfile 计数异常），加
  `-DNLANG_BUILD_TESTS=ON` 重跑 configure——每树面核对
  tests/CTestTestfile.cmake 条目数与基线一致（gate_tiering 纪律）。
  ②WSL asan 树的编译标志组合（-fsanitize=address -g）是
  gate_tiering 设计 :71 的纪律推导，非逐字房令——首跑若报编译错，
  登账本并按 build-dbg 同形减到单标志定位。③T8 步骤 1 的计数
  以实际 CTestTestfile 为准（新目标 current_tree_tests 入册即
  228；账本记实际数与差异解释，零失败为硬条件）。④e2e 判等口径：
  分片转正跑法（设计裁定）为主，串行 2885/0/1 为历史参照——若
  分片器在前门收口后又变，以 tools/e2e_shard.py 文件头 Usage 为
  准并在账本记当时形状。

## 验证记录

实施于v0.16.29线（2026-12-29/30），四面全绿：Windows全量Debug ctest 228/228（227基线＋current_tree_tests，source_size_guard面内PASS）；Windows e2e全语料8分片＋examples腿通过，裁决集合与串行基线逐条判等（2885过/0挂/1豁免，硬条件零挂成立）；WSL Debug 228/228＋examples＋4分片通过；WSL asan面（-fsanitize=address、detect_leaks=1）228/228、全日志零LeakSanitizer块——树生命期改造（~ModuleBuilder持树、守卫作用域当前槽）经LSan实证。守卫演练三段实跑见证：Windows细界（vcxproj界、纯rebuild修法、零forced-clean）、WSL演练甲（posix真输入、回退界＋ninja -t clean尾）、WSL演练乙（net_platform_windows.cpp形——普通rebuild"no work to do"而守卫仍拒绝，forced-clean修法可执行）。终审（全分支fresh评审，7遍全diff）：0 Critical/0 Important/6 Minor缓办入账——Review Focus 1/2（Debug abort报文与触发点、Release空槽/乱序形状）按本计划委托由评审确认无误。落地合并master（吸收v0.16.28与v0.16.21收口块，24个master侧提交）：唯一冲突tests/e2e/test_runner_stale_tool_inputs.py（双方EOF追加）keep-both解决——master侧11行退出码裁决钉留原位、本侧260行辖界/定位器测试随其後，其余（含run_e2e_tests.py的守卫工作与确定性机制）自动合并；合并树27/27 runner faces＋shard自测＋全量ctest绿后盖章（specification锚点随戳转正0.16.29）。
