# v0.13.14d 标准库多模块包拆分实施计划

> **For agentic workers:** REQUIRED SUB-SKILL: 用 superpowers:executing-plans（或
> superpowers:subagent-driven-development）逐任务实施本计划。步骤用`- [ ]`勾选跟踪。

**Goal:** 把`stdlib/http.n`按web包已定型的点分多模块形态拆成包级模块`http`与子模块
`http.client`，同时把预置包的拆包收集从web逐包点名改成逐单元通用规则，并给限定名成员
缺失诊断补上子模块反查建议。

**Architecture:** 语言面、VM、打包线格式与ABI零改动（形态由D-28/D-29既有能力承载）。
改动落三层：构建工具（CMake「单元目录」通用arm＋三份新鲜度镜像）、标准库源码（纯搬
家＋语料import迁移）、编译器诊断文案（三处限定miss分支的反查补注）。文档与制品面
（手册中英、包清单表、公开面清单、CHANGELOG、VERSION、SYNC_BASELINE）是完成定义的一部
分。

**Tech Stack:** C++17＋CMake 3.16+＋VS2022；Flex/Bison；Python 3.13（conda环境`py313`）；
Qt5仅IDE树；nlang自身（e2e语料、stdlib源码）。

**Spec:** `docs/dev/http_pkg_split_design.md`（v0.13.14d概要设计，提交`19253745`，
D-1…D-9与验收1–9以它为准；计划与spec冲突时以spec裁决，计划只定落地顺序与配方）。

## 全局约束

- 工作树`E:/cases/nlang/dev`（git worktree，分支`dev`）。**禁用裸`git stash`**（stash栈与
  其他worktree共享）；需要腾手就落WIP提交。
- Python一律`D:/dev/miniconda3/envs/py313/python.exe`，跑仓库外读取的脚本带`-I`。**docs管线
  命令（`-m nlang_docs …`、`tools/nlang-docs/tests`）不带`-I`**：`-I`隐含`-E`而忽略
  `PYTHONPATH`，模块发现靠那条环境变量（`gate_tier.sh`的docs腿就是这个形态）。
- 门禁判决只认`tools/gate.sh`输出的`GATE <名称>: PASS`/`GATE <名称>: FAIL rc=<n>`行或其
  退出码；长命令必须经`tools/gate.sh <名称> <日志前缀> <命令...>`，不得用`| tail`判绿。
  批次用`tools/gate_tier.sh T0|T1|T2|T2-lite --master-tree DIR [--asan-tree DIR]
  [--ide-tree DIR] [--docs]`。
- 三棵门禁树：master=`build-dev`，IDE=`F:/nlang-builds/dev/build-ide`，
  ASan=`F:/nlang-builds/dev/build-asan`。跑批次前先核对三处都在；重配置必须显式给出
  `-DNLANG_BUILD_TESTS`/`-DNLANG_BUILD_IDE`（吃默认值会让ctest面静默漂移）。
- VS是多构型生成器：所有`ctest`必须带`-C Debug|Release|ASan`，裸跑清单为空却返回0；
  `-R`正则打空同样返回0（实测只打「No tests were found!!!」），所以每条ctest腿的`-R`都要用
  实测在册的条目名。
- **别假定一条ctest条目在两棵树都在册**：`nlang_add_qtest`整段位于`tests/CMakeLists.txt:1967`的
  `if(NLANG_BUILD_IDE)`闸内，实测IDE树201条条目、master树167条且为其真子集，IDE树多出34条，其中
  本版要用的两枚正是`import_parse_tests`与`module_import_tests`——它们只在IDE树跑得到（而
  `thirdparty_tests`、`threads_tests`这类同带`_tests`后缀的条目两树都在，后缀本身不说明归属）。
  本版涉及那两枚的ctest腿一律指`F:/nlang-builds/dev/build-ide`，且`--target`吃exe目标名
  （`test_import_parse`/`test_module_import`——条目名的`_tests`后缀不是target）；该树Qt条目stdout
  恒空，逐用例结果读`<tree>/tests/qtest_logs/<条目>.txt`。换树前用
  `ctest --test-dir <tree> -C Debug --show-only >文件`再`grep`条目名核对（管道里数条目会丢行）。
- **改`stdlib/`任何源之后，先重打该构建树的stdlib包再跑语料**：ncc从exe目录上行发现
  stdlib，旧npkg会造出假红或假绿。重配方是构建目标`nlang_stdlib_package`（全量构建自带）。
- native改动（Task 4）后e2e runner的陈旧exe守卫会让语料**整跑不起**，不是逐条假败：
  `tests/e2e/run_e2e_tests.py:266`的`_fail_on_stale_tools`把ncc/nvm/ndb三枚exe与工作树
  `src/**`＋`include/**`的最新mtime比，任一枚偏旧就打一行`ERROR: … is older than … - rebuild the
  tools before running the suite`后`sys.exit(2)`，一条语料都没跑。处置：删该树
  `ncc.exe`/`nvm.exe`/`ndb.exe`/`ndisasm.exe`四枚（守卫只看前三枚，第四枚按既有配方一并删净），
  重建这四个目标，再跑语料——`cmake --build`列出目标不等于真重链，删净是唯一可靠的强制点。
- 不向下兼容、不留过渡别名；注释英文；中文文档去AI味、去中英之间多余空格；提交信息英文
  Conventional Commits；**只本地提交，推送/tag/发布等用户确认**。
- `git add`逐文件点名。绝不暂存他线untracked：`.playwright-mcp/`、`public/`、
  `docs/dev/memory_resource_design.md`、`docs/dev/README.md`里memory_resource那一段hunk、
  `AGENTS.md`/`CLAUDE.md`、`docs/superpowers/`。
- 版本号`0.13.14d`；CHANGELOG中英两份（`CHANGELOG.md`与`CHANGELOG.zh-CN.md`）同改。
- E盘空间紧：探针与日志写`temp/`，大型构建产物落`F:/nlang-builds/`。清理时机按**最后消费者**定，
  不按任务边界定：任务收尾只删本任务独占且后续步骤没点名的工件（临时探针源、`.log`、`out`/`err`）；
  被后面步骤点名的跨任务工件——`temp/client_name_users.txt`（Task 3 Step 4对拍）、
  `temp/pkg_baseline/`与`temp/pkg_baseline_hashes.txt`（Task 2 Step 7对拍）、
  `temp/http_e2e_manifest.txt`（Task 4 Step 5复用其过滤器）、`temp/http_ref_matrix.py`（spec核验原型，
  复审还要复跑）——留到最后一个消费者跑完再删，否则下一任务的自检会扑空。
- 后台构建必须跑到结束（被中断的MSBuild会留下rc=0假象＋部分目标新鲜的污染态）。

## 评审关注点

spec与任务测试各自覆盖不到的输入类，逐条落到 owning task 的步骤里：

1. **成员序漂移**（D-6通用化）：glob字典序≠既有nproj成员序时，`web.npkg`会重排成员而测试
   仍绿——用拆包前后逐字节对拍钉（Task 2 Step 1取基线哈希与`web.npkg`副本、Step 7重配置后
   逐字节对拍）。
2. **新鲜度镜像漏改**：stdlib源新鲜度判定有三份拷贝（CMake、`tools/gate_freshness.py`、
   `tests/e2e/run_e2e_tests.py`＋其守卫测试），任一漏改就让`stdlib/http/client.n`的过期判定
   静默缺失。两处Python镜像用「非web单元目录」夹具先钉红（Task 2 Step 2/3）；CMake收集臂
   **没有夹具红**，它的兜底是打包器对nproj缺失成员直接报错（少拷即打不出包）＋Task 2 Step 7
   核对建树内单元拷贝确实存在，不假称三处都能红。
3. **陈旧npkg假绿**：语料改import后若该树npkg未刷新，跑的是旧包。Task 3 Step 3/8先重建
   `nlang_stdlib_package`再核对npkg内的模块名集合；Task 4的e2e腿吃runner自身的陈旧工具守卫
   （`run_e2e_tests.py:266-300`的`_fail_on_stale_tools`）与「删四枚exe再重建」的约定（Task 4 Step 5）。
4. **通配语义的陈旧文字**：`import http.*;`从一模块变两模块，用例本身仍绿；头注释、
   `manifest.txt`描述行、手册句子不会报错，只能靠清单核对（Task 3 Step 6改族登记＋头注释＋
   描述行，Task 5 Step 1与Step 5核对手册句子）。
5. **D-9建议泛化误报**：函数miss消息在测试与手册里逐字钉住逾十处，全是零命中场景；
   补注只许出现在「包前缀解析成功且子树命中」分支（Task 4 Step 2的反向用例）。
6. **载体配对**：27-web的四条围栏逐字重现`examples/web_hello.n`/`examples/web_upload.n`，
   围栏与示例必须同批提交（Task 3 Step 5/9）。不同批时没有门禁会红：docs的snippet审计只钉围栏
   自身可编译可运行，Release e2e只钉示例文件，两者各绿各的、文字彼此漂移。（T2那条
   `T2-carrier`腿是`gate_time_check.py check-carrier`的「计时表↔腿命令行」配对守卫，不比对
   围栏与示例，别指望它兜这条。）
7. **成员表核对的包名特例**：`tests/test_vm/test_stdlib_layout.cpp`只有`domain == "web"`时
   才扫子模块目录，拆后`http.npkg`多出的`http.client`会被判成「unexpected member」；单靠拆完
   再修会掩盖「规则仍按包名点名」这一根因——用「非web单元目录」夹具用例先钉红再通用化
   （Task 2 Step 2/3/5）。

## 任务依赖

```
Task 1（tools脚本，独立）
Task 2（构建收集通用化） → Task 3（拆包本体） → Task 4（D-9诊断） → Task 5（文档面）
                                                                        ↘
                                        Task 6（版本收口：门禁批次＋评审循环＋roadmap收口）
```

Task 2必须先于Task 3：通用arm未就位时`stdlib/http/client.n`不会被打包。Task 1可与Task 2并行。

---

## Task 1: 拆点分析脚本`tools/stdlib_module_graph.py`（spec D-7）

**Files:**
- Create: `tools/stdlib_module_graph.py`
- Test: `tools/stdlib_module_graph_test.py`
- 参考原型: `temp/http_ref_matrix.py`（spec 3.3矩阵的产出脚本，写死了行号区间）

**Interfaces:**
- Consumes: 任意单个`.n`源文件路径（CLI参数）。
- Produces: 模块函数`parse_regions(text) -> list[tuple[str, str, int, int]]`（区间自动
  解析，元素为`("class"|"free", 名, 起行, 止行)`）、`build_edges(regions, text) ->
  dict[str, dict[str, list[int]]]`、`strong_components(edges, nodes) -> list[list[str]]`；
  CLI `python -I tools/stdlib_module_graph.py <文件>`打印三段（逐区间引用、互引对、SCC），
  段名与`temp/http_ref_matrix.py`一致，便于与spec 3.3逐行对拍。Task 6用它给regex.n出下一
  拆点证据。

- [ ] **Step 1: 写RED测试**

`tools/stdlib_module_graph_test.py`用pytest，四个用例：
1. `test_regions_cover_all_top_level_decls`：对`stdlib/http.n`断言区间集覆盖11枚类名
   （HttpException…HttpClient）与`"free"`，且各类互不嵌套。
2. `test_http_mutual_pairs`：断言互引对集合恰为`{HttpBodyReader, HttpConn}`与
   `{HttpConn, HttpServer}`两条。
3. `test_http_scc_membership`：断言存在一枚SCC恰含
   `{HttpRequest, HttpResponse, HttpParser, HttpBodyReader, HttpConn, HttpServer, HttpPool}`，
   且`HttpClient`不在任何多元素SCC内。
4. `test_regex_graph_nonempty`：对`stdlib/regex.n`断言产出至少一条互引或一枚多元素SCC
   （通用性自证，不断言具体成员）。

- [ ] **Step 2: 跑测试确认失败**

Run: `D:/dev/miniconda3/envs/py313/python.exe -I -m pytest tools/stdlib_module_graph_test.py -q`
Expected: FAIL，`ModuleNotFoundError: No module named 'stdlib_module_graph'`

- [ ] **Step 3: 实现**

参数化输入、大括号配平切顶层区间（跳过注释与字符串内的花括号）、引用统计先剥`//`注释。
**顶层区间的判据**：第0列的声明才算顶层，修饰词（`const`/`abstract`等）占第0列时其后关键字
仍是判据——`stdlib/http.n:15`的`const class HttpException : IOException`必须归入类区间；首个
关键字是`class`的成一枚类区间，其余第0列含`(`的声明归并成一枚`"free"`区间（名取`(`前最后一
个标识符）；第0列既非`class`也无`(`的文件级变量声明不入任何区间（它们不是可拆单元）。
沿用原型算法（Tarjan递归即可，stdlib规模不致栈溢出），去掉写死的行号表。命名遵项目约定：
文件snake_case、函数camelCase、注释英文、文件头`/*--- ---*/`短块。

- [ ] **Step 4: 跑测试确认通过**

Run: 同上
Expected: `4 passed`

- [ ] **Step 5: 与spec 3.3逐行对拍＋产出regex证据**

Run: `D:/dev/miniconda3/envs/py313/python.exe -I tools/stdlib_module_graph.py stdlib/http.n > temp/graph_http.txt`
Expected: 12行引用段的成员与计数与spec 3.3逐条一致（例`HttpConn -> HttpResponse(12),
HttpRequest(9), HttpParser(8), HttpException(5), HttpBodyReader(1), HttpServer(2), HttpDate(1)`）
Run: `... tools/stdlib_module_graph.py stdlib/regex.n > temp/graph_regex.txt`
Expected: 非空矩阵，留作Task 6的regex候选证据（不进本版）

- [ ] **Step 6: 提交**

```bash
git add tools/stdlib_module_graph.py tools/stdlib_module_graph_test.py
git commit -m "feat(tools): add the stdlib module-graph split analysis script"
```

---

## Task 2: 构建收集与新鲜度判定通用化（spec D-6）

**Files:**
- Modify: `CMakeLists.txt:283-355`（退役web三处特例：glob :289-290、build树拷贝分支
  :320-330、nproj拼接分支 :343-348；决策表:294-308保留）
- Modify: `tools/gate_freshness.py:155`（`STDLIB_SOURCE_PATTERNS`）
- Modify: `tests/e2e/run_e2e_tests.py:331`（`_fail_on_stale_tools`源模式）
- Test: `tests/e2e/test_runner_package_guard.py`（`make_repo_with_submodule`通用化＋新增非web单元用例）
- Test: `tools/gate_freshness_test.py`（新增非web单元目录用例；:219既有web夹具不动）
- Modify: `tests/test_vm/test_stdlib_layout.cpp:65-80`（成员表核对的web专用臂——第三处按包名
  点名的硬编码，拆后`http`包多出`http.client`成员会让该测试红；改逐单元目录扫描并加夹具用例）
- Modify: `tools/test_impact.py:9-10`＋`:79-84`（T0影响映射的`tests/**`臂：docstring与行内注释都
  写着「the stem IS the ctest entry name」，实测不成立；实现与注释一并改成「剥掉`test_`前缀后的
  stem是条目名的核心子串」，见Step 9）
- Test: `tools/test_impact_test.py:53-58`（`test_tests_file_selects_own_test`此刻钉的正是那个
  打不中任何条目的值，随Step 9同批改期望）

**Interfaces:**
- Consumes: 无（前置任务无依赖）。
- Produces: 「单元目录」收集arm——凡`stdlib/<unit>/`存在即收其`*.n`，build树保留相对目录，
  该单元nproj成员序为「`<unit>.n`在前、子模块按名序随后」；两份新鲜度镜像的模式为
  `stdlib/*.n`＋`stdlib/*/*.n`；`test_stdlib_layout`的成员期望值改由「单元名→同名子目录」
  通用推导（无包名特例）；T0影响映射的`tests/**`臂改按ctest条目名核心（剥`test_`前缀）生成选择器
  （Step 9），Task 4与Task 6的T0腿靠它才真能选中受影响单测。Task 3靠它把`http/client.n`打进
  `http.npkg`且该测试仍绿。

- [ ] **Step 1: 捕获拆包前制品基线**

```bash
mkdir -p temp/pkg_baseline && cp build-dev/stdlib/*.npkg build-dev/stdlib/*.nproj temp/pkg_baseline/
D:/dev/miniconda3/envs/py313/python.exe -I -c "import hashlib,glob,os;[print(hashlib.sha256(open(f,'rb').read()).hexdigest()[:16],os.path.basename(f)) for f in sorted(glob.glob('temp/pkg_baseline/*.npkg'))]" > temp/pkg_baseline_hashes.txt
```
Expected: 13枚包（concurrent/io/math/fs/tensor/net/http/url/system/gzip/regex/json/web）各有哈希
（`.nproj`也留副本，供Step 7逐字节比对成员表）

- [ ] **Step 2: 写两份RED镜像用例**

`tests/e2e/test_runner_package_guard.py`：把`make_repo_with_submodule`的单元名参数化
（默认仍web，保持既有用例文字不动），新增用例
`test_non_web_submodule_source_joins_the_stale_set`——夹具造`stdlib/http/client.n`
（比`http.npkg`新），断言runner的陈旧判定把它算进源集合（当前web专用模式不收它）；用例名按
断言内容取（断言的是「进入陈旧集」，不是「跑通」，命名别反着说）。
`tools/gate_freshness_test.py`：新增同形用例，断言`STDLIB_SOURCE_PATTERNS`经
`glob.glob`能命中`stdlib/http/client.n`。

第三枚RED用例在`tests/test_vm/test_stdlib_layout.cpp`：先把成员推导抽成可按根目录与单元表
参数化的自由函数（此步**原样保留**web特例，好让夹具真的红）：

```cpp
#include "test_support/test_scratch.h"

// Derive a domain's member table: each unit, plus one dotted sub-module per
// <root>/<unit>/<name>.n source the build mirrored next to the packages.
std::set<std::string> DeriveMembers(const fs::path &root,
                                    const std::vector<std::string> &units) {
    std::set<std::string> members(units.begin(), units.end());
    for (const std::string &unit : units) {
        if (unit != "web") // the per-package special case being retired
            continue;
        std::error_code ec;
        for (const auto &entry : fs::directory_iterator(root / unit, ec))
            if (entry.path().extension() == ".n")
                members.insert(unit + "." + entry.path().stem().string());
    }
    return members;
}

std::set<std::string> ExpectedMembers(const std::string &domain) {
    return DeriveMembers(fs::path(STDLIB_DIR), kDomainUnits.at(domain));
}
```

`main()`开头加夹具用例（`STDLIB_DIR`吃的是构建树，夹具用`ScratchDir`造一棵非web的单元目录）：

```cpp
// D-6: the sub-module dir follows the unit name, not a per-package branch.
{
    const fs::path fixture = nlang::test::ScratchDir("nlang_test_stdlib_layout");
    fs::create_directories(fixture / "pkg_a");
    fs::write(fixture / "pkg_a.n", "");
    fs::write(fixture / "pkg_a" / "one.n", "");
    const std::set<std::string> got = DeriveMembers(fixture, {"pkg_a"});
    CHECK(got.count("pkg_a.one") == 1,
          "DeriveMembers finds pkg_a.one in a non-web unit dir");
    CHECK(got.count("pkg_a") == 1, "DeriveMembers keeps the unit member itself");
}
```

- [ ] **Step 3: 跑测试确认失败**

Run: `D:/dev/miniconda3/envs/py313/python.exe -I -m pytest tests/e2e/test_runner_package_guard.py tools/gate_freshness_test.py -q`
Expected: 两条新用例FAIL（模式仍`stdlib/web/*.n`），其余PASS
Run: `cmake --build build-dev --config Debug --target test_stdlib_layout && ctest --test-dir build-dev -C Debug -R stdlib_layout --output-on-failure`
Expected: FAIL，输出含`FAIL: DeriveMembers finds pkg_a.one in a non-web unit dir`，且web包成员
核对仍全过（＝web特例在、非web单元漏收的实测形状）

- [ ] **Step 4: 改三处模式（同批）**

`tools/gate_freshness.py:155`与`tests/e2e/run_e2e_tests.py:331`的模式改
`("stdlib/*.n", "stdlib/*/*.n")`／`('stdlib/*.n', 'stdlib/*/*.n')`，两处注释同批改写为
「顶层单元＋任意单元的直属子模块目录（D-28形态）」，并删掉自陈「web专用arm」的字样；
守卫测试注释同步。

- [ ] **Step 5: 去掉成员推导的包名特例**

删`DeriveMembers`里的`if (unit != "web") continue;`两行（连同那条「being retired」注释），
函数头注释改成「每个单元，外加构建树里`<unit>/`目录下每枚`.n`对应的点分子模块（D-28形态）」。

Run: `cmake --build build-dev --config Debug --target test_stdlib_layout && ctest --test-dir build-dev -C Debug -R stdlib_layout --output-on-failure`
Expected: PASS——夹具两条CHECK转绿，web包成员表核对（现由通用规则覆盖）结果不变

- [ ] **Step 6: CMake通用arm**

删`NLANG_STDLIB_WEB_SOURCES`的glob与两处`if(... web ...)`分支，改成按决策表逐单元探测：

```cmake
# A unit's dotted sub-modules live in stdlib/<unit>/<name>.n: the module path is the
# source path relative to the stdlib root, dotted (D-28), so the copy keeps the
# relative path and the unit's nproj lists the unit file first, then its sub-modules
# by name. Directory-driven: no per-package branch, so http (and any third-party
# multi-level layout) needs no CMake edit. Depth is one level (the D-28 package
# shape); going deeper means a recursive glob here plus the same widening in the two
# freshness mirrors (gate_freshness.py, run_e2e_tests.py) — a collection-tool
# extension point, not a language limit.
```

arm体：对每个`domain`的每个`unit`，`file(GLOB sub CONFIGURE_DEPENDS
${PROJECT_SOURCE_DIR}/stdlib/${unit}/*.n)`；非空则往`NLANG_STDLIB_PACKAGE_COMMANDS`追加
`make_directory ${NLANG_STDLIB_BUILD_DIR}/${unit}`与逐枚`copy_if_different`，并往该domain的
nproj串在单元行之后追加`    <File path="${unit}/${name}"/>`。

- [ ] **Step 7: 重配置并构包，对拍制品**

```bash
cmake -S . -B build-dev -G "Visual Studio 17 2022" -DNLANG_BUILD_TESTS=ON -DNLANG_BUILD_IDE=OFF
cmake --build build-dev --config Debug --target nlang_stdlib_package
```
Expected: 配置无新增CMake警告
```bash
for f in temp/pkg_baseline/*.nproj; do cmp "$f" "build-dev/stdlib/$(basename $f)" || echo "DIFF $(basename $f)"; done
```
Expected: 无任何`DIFF`行（13枚nproj逐字节相同＝通用arm生成的成员表与成员序同web专用arm一致）
```bash
D:/dev/miniconda3/envs/py313/python.exe -I -c "import glob,os;src=sorted(glob.glob('stdlib/*/*.n'));miss=[f for f in src if not os.path.isfile('build-dev/'+f)];print('MISSING COPIES',miss) if miss else print('submodule copies present:',len(src))"
```
Expected: `submodule copies present: 3`（`web/form.n`、`web/sse.n`、`web/static.n`——此刻stdlib
里唯一的单元目录是web）。这条核对钉的是「nproj点名的相对路径在建树里真有对应拷贝」：nproj的
`<File path="web/form.n"/>`按nproj所在目录解析，收集arm若只记成员不拷文件或没保住相对目录，
打包器就地报错但指向打包步，这一步把归属定位到拷贝臂本身。（Task 3拆完再跑一次，应变4枚且多出
`http/client.n`。）
```bash
D:/dev/miniconda3/envs/py313/python.exe -I -c "import hashlib,glob,os;[print(hashlib.sha256(open(f,'rb').read()).hexdigest()[:16],os.path.basename(f)) for f in sorted(glob.glob('build-dev/stdlib/*.npkg'))]" > temp/pkg_after_hashes.txt
```
Expected: **13枚全部**与`temp/pkg_baseline_hashes.txt`完全相同（此刻拆包尚未发生、ncc未动，
`http.npkg`的输入一字未变，因此它没有理由被排除在外；13枚全比才是「通用arm逐字节复现web专用arm
产物」的完整钉。只有Task 6 Step 1的收口对拍才把`http.npkg`两侧都剔掉——那里它是本版唯一应变更的包）

- [ ] **Step 8: 门禁收尾（T0映射到构建工具＋验收2的第三方回归）**

Run: `tools/gate.sh gate_freshness_selftest temp/gate_t2_fresh D:/dev/miniconda3/envs/py313/python.exe -I -m pytest tools/gate_freshness_test.py tests/e2e/test_runner_package_guard.py -q`
Expected: `GATE gate_freshness_selftest: PASS`
Run: `tools/gate.sh thirdparty_multilevel temp/gate_t2_tp ctest --test-dir build-dev -C Debug -R "stdlib_layout|thirdparty|proj_name_visibility" --output-on-failure`
Expected: `GATE thirdparty_multilevel: PASS`——实测该正则在master树命中`stdlib_layout`×1、
`thirdparty_tests`/`ncc_thirdparty_run`/`ncc_thirdparty_default_run`/`ncc_thirdparty_env_run`×4、
`proj_name_visibility_compile`/`_run`×2：第三方多级包的源码布局e2e与内建布局核对全绿＝「内建与
第三方同形」的回归面

验收2还点名三级可寻址、父包不开子包、三级通配三钉，它们在`import_parse`一族里。那一族**只在IDE
构型树注册**：`nlang_add_qtest`整段在`if(NLANG_BUILD_IDE)`块内（`tests/CMakeLists.txt:1967`闸、
`:1981`函数体），实测master树`ctest --show-only -C Debug`里没有`import_parse_tests`也没有
`module_import_tests`，而`F:/nlang-builds/dev/build-ide`两条都在册（#76、#87）。故这条腿必须换树，
否则`-R`打空、零条匹配仍返回0，判决行照样`PASS`而这三钉从未执行过：

```bash
cmake --build F:/nlang-builds/dev/build-ide --config Debug --target test_import_parse
```
Expected: 构建成功。注意**ctest条目名带`_tests`后缀而exe目标名是`test_import_parse`**，`--target`
只能吃后者；顶层`CMakeLists.txt`刚改过，CMake的ZERO_CHECK会在构建中自动重配置，勿加`--clean-first`
（多构型树那样清会连坐整个配置的输出）。

Run: `tools/gate.sh import_parse_ide temp/gate_t2_ide_qtest ctest --test-dir F:/nlang-builds/dev/build-ide -C Debug -R "import_parse_tests" --output-on-failure`
Expected: `GATE import_parse_ide: PASS`——三钉在此真跑。该树Qt条目的stdout在本机恒空，逐用例结果看
`F:/nlang-builds/dev/build-ide/tests/qtest_logs/import_parse_tests.txt`（实测该文件在册）
Run: `tools/gate_tier.sh T0 --master-tree build-dev --paths CMakeLists.txt tools/gate_freshness.py tests/e2e/run_e2e_tests.py tests/test_vm/test_stdlib_layout.cpp`
Expected: 全腿`PASS`（改动路径未命中族→按T0规则回退Debug全量单测）。实测这4枚路径的映射输出是
3行`UNMAPPED`＋rc=3，同时还会打一行`unit test_stdlib_layout`——那行在此刻被忽略（`gate_tier.sh:715-717`
见rc=3就把`unit_regex`设成`.`），别把它读成"窄族跑过了"。**T0不构成qtest族的兜底**：
它只跑master树，那里根本不登记`import_parse_tests`/`module_import_tests`，这两个族的覆盖由本步换树
腿与Task 6完整T2的`--ide-tree`腿承担

- [ ] **Step 9: 修T0影响映射的`tests/**`选择器（中级以下当版修）**

本版的T0腿要把`tests/**`路径当改动输入传进去（Step 8这一腿与Task 4 Step 7都这么传），而该臂
现在把**exe目标名**当成**ctest条目名**用。实测三条事实：
- `D:/dev/miniconda3/envs/py313/python.exe -I tools/test_impact.py tools/test_families.txt tests/test_vm/test_stabilize_copy.cpp`
  输出`unit test_stabilize_copy`、rc=0（＝已映射，不走"未命中族→回退全量Debug单测"那条保守路）；
- 同构型`ctest --test-dir build-dev -C Debug --show-only -R "test_stabilize_copy"`→`Total Tests: 0`；
- 把前缀去掉`-R "stabilize_copy"`→`Total Tests: 1`（该条目的实名是`stabilize_copy_tests`）。
零匹配时ctest打印「No tests were found!!!」并返回0（实测），所以只改测试文件的T0轮里单测腿选空、
判决行照样`PASS`——红被静默吞掉。修法取**剥掉`test_`前缀**而非补`_tests`后缀：实测两构型的
`--show-only`清单里没有一枚条目以`test_`开头，而条目命名并不统一（`stabilize_copy_tests`带后缀，
`stdlib_layout`不带——实测`tests/test_vm/test_stdlib_layout.cpp`剥前缀后命中1枚，补后缀会把它打空），
核心子串两形都覆盖，宁可多选也不可选空。

先改期望（RED）：`tools/test_impact_test.py:53-58`的`unit_regex`期望由`test_stabilize_copy`改成
`stabilize_copy`，断言消息文字同步。

Run: `D:/dev/miniconda3/envs/py313/python.exe -I tools/test_impact_test.py`
Expected: `GATE test_impact_selftest: FAIL (1)`、rc=1——该套件的判决行由脚本自己打（文件头注释即
定义了这行文字与退出码），不必再套`gate.sh`（套了会出现两条同族判决行，反而看不出是哪层红）

实现：`tools/test_impact.py:84`改`unit_parts.add(stem[len("test_"):])`，并把`:9-10`的docstring条目
与`:79-80`的行内注释同批改写成「tests/源文件剥掉`test_`前缀后的stem是ctest条目名的核心子串
（条目名或带`_tests`后缀或不带，实测无一条以`test_`开头）」——注释与实现同源失实，别只改代码。

Run: 同上一条
Expected: `GATE test_impact_selftest: PASS`、rc=0（其余六条用例不动仍绿）

- [ ] **Step 10: 提交**

```bash
git add CMakeLists.txt tools/gate_freshness.py tools/gate_freshness_test.py tools/test_impact.py \
        tools/test_impact_test.py tests/e2e/run_e2e_tests.py \
        tests/e2e/test_runner_package_guard.py tests/test_vm/test_stdlib_layout.cpp
git commit -m "build(stdlib): collect sub-module units generically and drop the web-only arms"
```

---

## Task 3: 拆分本体与语料迁移（spec D-2/D-3/D-4）

**Files:**
- Modify: `stdlib/http.n`（删:2075–2436客户端段，文件头注释去掉「pooled client」自述）
- Create: `stdlib/http/client.n`（模块`http.client`：HttpClient＋defaultClient/get/post/
  put/del/request）
- Modify: 23枚引用7名的源（清单`temp/client_name_users.txt`：examples五枚＋e2e 18枚）
- Modify: `tools/test_families.txt`（stdlib_http族补一行`family stdlib_http src stdlib/http/*.n`，
  仿:93的web先例并带同族注释）
- Modify: `tests/e2e/stdlib_web_qualified_names.n:7-10`（头注释「flat library packages」句）
- Modify: `tests/e2e/manifest.txt:2707`（描述行同义改写）
- Modify: `tests/test_langservice/test_symbol_index.cpp:125-155`（`Packages()`位置pin
  `namespaces[2]`期望值）与其:47-78分包账目注释
- Modify: `tests/test_compiler/test_library_index.cpp:82-95`（同族文件的分包账目注释：同一枚
  `kStdlibSymbolPin=340`（:36）与逐段归属说明（:84-86的`http 6 (…)`一句），符号的面归属按
  文件路径段（:94-95自陈），拆后那六枚自由函数归`http.client`——只改注释不改断言）
- Modify: `docs/user_manual/zh/specification/library/27-web.md:36/:106/:498/:521`与
  `docs/user_manual/en/specification/library/27-web.md:71/:141/:856/:879`（载体配对）

**Interfaces:**
- Consumes: Task 2的单元目录arm（打包）、Task 1的矩阵（拆点自证）。
- Produces: 模块`http.client`（类`HttpClient`，自由函数`defaultClient`/`get`/`post`/`put`/
  `del`/`request`）；`http`模块不再含这7名。Task 4的旗舰诊断形与Task 5的手册拼写都建在它上。

- [ ] **Step 1: 拆点自证**

Run: `D:/dev/miniconda3/envs/py313/python.exe -I tools/stdlib_module_graph.py stdlib/http.n`
Expected: `HttpClient -> ...`与`free -> HttpClient(...)`之外无入边指向客户端区（客户端是纯
消费面），核心SCC七类完整——与spec 3.3一致才继续

- [ ] **Step 2: 建`stdlib/http/client.n`**

段界实测：起于:2075的注释块（`// Buffered and streaming client over the pool: ...`），
止于文件末:2436（自由函数段:2393–2436随之整体搬走）。新文件用`web/form.n`同款
`/* -- ... -- */`文件头，自陈「module http.client；spec
`docs/dev/http_pkg_split_design.md` D-2/D-3」；import块以实测段内引用为基线：

```n
import http;
import io;      // io.toBytes（段内 2 处）
import url;     // Url.parse（段内 4 处，另 6 处裸名 Url 形参与返回值）
import gzip;    // gzip.decompress（段内 2 处）
```

`stdlib/http.n`删该段并改文件头第3–4行的自述（去掉「a pooled client」，改为「a threaded
server；the pooled client lives in `http/client.n`」），其余一字不动（段在文件末尾，
:2075之前的行号不漂移——`test_module_import.cpp:1207`所引`stdlib/http.n:722`仍有效）。

- [ ] **Step 3: 打包验证**

```bash
cmake --build build-dev --config Debug --target nlang_stdlib_package
cat build-dev/stdlib/http.nproj
grep -a -o "http\.[a-z]*" build-dev/stdlib/http.npkg | sort -u
```
Expected: nproj两成员且序为`<File path="http.n"/>`再`<File path="http/client.n"/>`；
npkg内模块名集合含`http.client`（npkg存的是点分模块名，与`web.npkg`内`web.form`同形）

- [ ] **Step 4: 语料迁移（23枚）**

每文件两步。第一步改限定拼写：`http.<名>(`改`http.client.<名>(`，7名之外**限定类名`http.HttpClient`
也在其列**——实测唯二文件三处：`tests/e2e/stdlib_web_middleware_styles.n:223`（形参类型）、
`:550`与`tests/e2e/stdlib_web_static_files.n:460`（局部声明兼构造）；其余`http.`限定
（`http.HttpParser`、`http.HttpResponse`、`http.HttpDate`等）留在包级不改。第二步：**23枚文件每一枚**
都在既有`import http;`之后补一条`import http.client;`（点分序`http` < `http.client` < `io`），
**不限裸名形**——限定形`http.client.<名>`同样要这条import，因为父import不授予子模块限定名：
`import web;`配`web.static.StaticFiles(".")`实测`Error: Module 'web.static' is not imported.
Add 'import web.static;' at the top of this file before using type 'StaticFiles'.`（探针
`temp/r5_p2_parent_import_child_qual.n`，本机`build-dev`的Debug ncc，rc=1；反向也成立，
`import web.static;`配`web.hexEncode(raw)`报`Error: Package 'web' is not imported. Add 'import web;'`，
见探针`temp/r5_p3_child_import_parent_qual.n`）。按「只给用裸名的文件补」这条错规则，实测10枚只用限定形的文件
（`examples/web_hello.n`、`examples/web_upload.n`与stdlib_web_的form_urlencoded、middleware_styles、
multipart_roundtrip、routes_matrix、session_basic、sse_frames、static_files、upload_e2e）会拿不到import、
e2e逐枚编译红，下面那条自检计数也只能得13而非23。`import http;`**一枚都不删**：实测23枚今天都恰有一条
`import http;`（无`import http.*;`等其他形），且迁完后23/23仍用到包级名（`HttpServer`、`HttpResponse`、
`HttpParser`之类裸名或限定名），成对保留就是这批的统一终形。改完自检：

```bash
grep -rlE "http\.client\.|HttpClient|defaultClient|http\.(get|post|put|del|request)\b" --include="*.n" examples tests/e2e | sort > temp/client_name_users_recheck.txt
diff temp/client_name_users.txt temp/client_name_users_recheck.txt
grep -rc "^import http.client;" tests/e2e/*.n examples/*.n | grep -v ":0" | wc -l
```
Expected: 第一条diff为空；第二枚计数=23。重扫式**必须带`http\.client\.`这一支**：改写后的
`http.client.get`不再命中要求紧邻`http.`前缀的`http\.(get…)`，实测有11枚文件迁完就不留任何旧式
可命中的字样（`examples/web_hello.n`、`examples/web_upload.n`与stdlib_web_的form_urlencoded、
multipart_limits、multipart_parse、multipart_reject、multipart_roundtrip、routes_matrix、
session_basic、sse_frames、upload_e2e），照旧式对拍会凭空脱落那11行、把正确的迁移读成清单漂移。
加宽式在迁前迁后都命中同一批23枚（实测：迁前`http.client.`字样全仓为0枚，迁后那23枚逐枚仍在册、
无新增），所以`diff`为空才是可核对的期望；若真漂移交完差异再继续。

编译器单测里另有四处写死`import http;`的夹具（`tests/test_compiler/test_module_import.cpp`
:1115/:1138/:1216/:1241）。本任务已逐处核过成员引用：`HttpResponse.reasonPhraseFor(404)`、
`HttpParser.MODE_LENGTH`、`HttpBodyReader.READALL_WINDOW`（两处）——全留在包级`http`，**无需改动**。
记录在此免得下一轮复审重扫；若后续有人往这些夹具里加客户端名，本条即失效，须重新核。

e2e语料里还有一枚**通配import**的用法也要同批核过：`tests/e2e/stdlib_web_qualified_names.n:13`写
`import http.*;`（不是`import http;`），:19与:30只点`http.HttpParser.MODE_LENGTH`与
`http.HttpResponse.reasonPhraseFor(404)`两枚包级名，拆后都仍在`http`里，故**无需改动**，也不必补
`import http.client;`。它同时是`manifest.txt`十七条`stdlib_web_*`里唯一不带`import http;`的那枚
（实测逐枚`grep -c '^import http;'`：其余16枚各恰一条），所以「十七条web语料为何只有16枚进23枚清单」
这条问句到此为止；它也不在上文那句「23枚都恰有一条`import http;`」的范围内（该句只述23枚，通配形是
另一形）。若日后有人往这枚文件加客户端名，须记得`http.*`不授予`http.client`的任何名（同上文父import
不授予子模块限定名那条实测），届时补`import http.client;`而非改通配。

- [ ] **Step 5: 27-web中英围栏同批改（载体配对）**

zh:36与en:71围栏内**在`import http;`之后插入一条**`import http.client;`，**不是替换**：示例
`examples/web_hello.n:68/:70`仍拼包级名`http.HttpResponse`/`http.HttpRequest`/`http.HttpServer`，
把`import http;`换成`import http.client;`之后这些名字编译必红（实测同形：`import web.static;`配
`web.hexEncode(raw)`报`Error: Package 'web' is not imported. Add 'import web;'`，见Step 4的探针
`temp/r5_p3_child_import_parent_qual.n`）；且该围栏自称逐字重现该示例（zh:33注释原文「The manual's
web chapter reproduces this file verbatim as its tour.」），示例迁后是两条import并立，围栏也就必须
两条并立。zh:106与en:141→`return http.client.request(req);`；zh:498与en:856、zh:521与en:879对应
`examples/web_upload.n`同样两改（import那一改同样是插入而非替换）。围栏改动必须与Step 4的两枚示例
在同一提交。

- [ ] **Step 6: 族登记与陈旧文字**

`tools/test_families.txt`的stdlib_http块补：

```
# Subpackage sources under stdlib/http/ (http/client.n) join the same family.
family stdlib_http src stdlib/http/*.n
```

`stdlib_web_qualified_names.n:7-10`与`manifest.txt:2707`的「flat library package」措辞改成
「`import http.*;`并树`http`与`http.client`两模块」义；该用例本身**不改**（拆后仍绿）。

- [ ] **Step 7: 符号pin跑测后再定值**

Run: `tools/gate.sh symbol_pins temp/gate_t3_pins ctest --test-dir build-dev -C Debug -R "library_index|langservice|library_source|stdlib_tests|ncu_package" --output-on-failure`
Expected: 首跑FAIL于`test_symbol_index`的`Packages()`位置pin（`namespaces[2]`实际为
`http.client`）；把该位期望值由`"http"`改`"http.client"`（13位计数与其余12位不动）。
`kStdlibSymbolPin=340`预期不动——若动，先钉明增删了哪枚符号再改值。

同文件`TestLoadsRealStdLib`的分包账目注释（:47-78）必须同步：该文件自陈「A surface change
updates the constant AND the breakdown comment」，账目里的`http 6 (the buffered convenience
calls get/post/put/del/request plus the lazy defaultClient; the Http* class members are not
free functions)`整段改记为`http.client 6 (…)`（其余12包账目不动）。两处理由同源：
`Packages()`列的是**有自由函数的模块面**，`http`拆后只剩类因此退出、`http.client`按名序接住
第2位（`gzip` < `http.client` < `io`），自由函数总数不变。

`tests/test_compiler/test_library_index.cpp`的同一账目（:84-86的`http 6 (…)`一句）必须**同批**
改（上面那条ctest `-R`已经跑着`library_index`，只是它的断言不看注释，所以红了也不会自己跳出来）：
该文件与`test_symbol_index.cpp`共用`kStdlibSymbolPin=340`，且自陈每个符号的面归属取自文件路径段
（:94-95），拆后那六枚自由函数的路径段就是`http.client`。两处注释若只改一处，留下的那一句就成了
关于归属的假话，而没有任何测试能发现。

- [ ] **Step 8: 语料实跑（先确保包是新树）**

```bash
cmake --build build-dev --config Debug   # 全量，刷 ncc 与该树 stdlib 包
grep -a -o "http\.[a-z]*" build-dev/stdlib/http.npkg | sort -u   # 再次核对 http.client
D:/dev/miniconda3/envs/py313/python.exe -I -c "import re;p='tests/e2e/manifest.txt';ls=[t[0] for t in (l.split() for l in open(p,encoding='utf-8')) if t and not t[0].startswith('#')];open('temp/http_e2e_manifest.txt','w',encoding='utf-8',newline='\n').write('\n'.join(n for n in ls if re.match(r'(stdlib_http_|stdlib_web_|http_)',n))+'\n')"
```
Expected: 子清单34条＝`stdlib_http_*`17＋`stdlib_web_*`17（清单里现没有`http_`前缀条目，示例语料在`tests/e2e/examples_manifest.txt`里，该分支留着只是防今后新增命名族漏收）。生成器按`run_e2e_tests.py:889-896`（`main()`的清单读法：逐行`strip()`、空行与`#`行`continue`、
条目行`split(None, 2)`）同款筛行法逐行`split()`后取首列，空行与`#`注释行都跳过——`manifest.txt`有8行空行，直接`l.split()[0]`会`IndexError`；写出显式`newline='\n'`——Windows上Python文本模式**写出**默认把`\n`译成`\r\n`（实测默认写=`b'a\r\nb\r\n'`，
带`newline='\n'`才得`b'a\nb\n'`），子清单因此行尾带`\r`，下一步的锚定`grep`自检查不到东西；源文件换行不参与
这条因果（读入经universal newlines已归一，且实测`tests/e2e/manifest.txt`本身是纯LF、`\r`计数为0）。
Run: `tools/gate.sh http_e2e temp/gate_t3_e2e env NLANG_E2E_MANIFEST=temp/http_e2e_manifest.txt D:/dev/miniconda3/envs/py313/python.exe -I tests/e2e/run_e2e_tests.py E:/cases/nlang/dev/build-dev/src/tools/ncc/Debug/ncc.exe E:/cases/nlang/dev/build-dev/src/tools/nvm/Debug/nvm.exe E:/cases/nlang/dev/build-dev/src/tools/ndb/Debug/ndb.exe`
Expected: `GATE http_e2e: PASS`（全绿才算这步过）

三枚exe参数**必须写成绝对正斜杠路径**：runner把argv原样交给每条语料的编译步（`run_e2e_tests.py:758`
取`args[0]`后不abspath，全文件只有`:98`SCRIPT_DIR与`:360`清单覆盖两处abspath；`:1204-1206`的
`subprocess.run`还把编译步的cwd换成该条目的`out_dir`（`:1206`；运行步另有一层`run_cwd`，`:1329`），
`out_dir`按清单配置取`tests/e2e`或`tests/temp`下的示例临时目录（`:361-363`），两处都不是仓根），Windows的CreateProcess拒绝带正斜杠的相对exe路径，
实测相对形直接`FileNotFoundError: [WinError 2] 系统找不到指定的文件`、绝对形`rc=0`；而陈旧工具守卫
用`os.path.isfile`在进程cwd（仓根）解析相对路径、照样认为exe在位，拦不住这种写法，所以症状不是
一次拒绝而是子清单每条语料编译失败、`GATE`红。`tools/gate_tier.sh:131-154`的`abs_tree`早已把树根
一律转成绝对正斜杠路径（其注释`:131-137`记的同一条教训：相对树交给runner后按`tests/e2e`解析，
腿读成rc=2「are the tools built?」），故`gate_tier`各e2e腿（`gate_tier.sh:452-454`）与计划里所有
`--master-tree build-dev`写法都不受此影响；上面bash循环里的`build-dev/src/tools/*/Release/*.exe`
由bash在仓根直接执行，相对路径可解析，也不必改。

`NLANG_E2E_MANIFEST`只换清单、语料根仍钉在`tests/e2e`（`run_e2e_tests.py:352-364`），因此
`tests/e2e/examples_manifest.txt`的五枚受影响示例（`http_hello 0 ok`、`http_conc_bench 0 done`、
`http_sse 0 stopped`、`web_hello 0 ok`、`web_upload 0 ok`）搭不上这条通道，本步直接按runner
同款命令各编各跑一遍（Release二进制，服务端示例跑得动）：

```bash
mkdir -p temp/examples
for spec in "http_hello ok" "http_conc_bench done" "http_sse stopped" "web_hello ok" "web_upload ok"; do
  set -- $spec; name=$1; token=$2
  build-dev/src/tools/ncc/Release/ncc.exe build examples/$name.n -o temp/examples/$name.ncu \
      >temp/examples/$name.cerr 2>&1
  build-dev/src/tools/nvm/Release/nvm.exe temp/examples/$name.ncu \
      >temp/examples/$name.out 2>temp/examples/$name.err
  rc=$?
  if [ $rc -eq 0 ] && grep -q "$token" temp/examples/$name.out; then
      echo "$name PASS"
  else
      echo "$name FAIL rc=$rc token=$token"; tail -3 temp/examples/$name.cerr temp/examples/$name.err
  fi
done
```
Expected: 五行全`PASS`（退出码与期望串取自`tests/e2e/examples_manifest.txt:42/43/44/55/60`），
任一行红了先按`temp/examples/$e.cerr`/`.err`定位；这批的完整覆盖在Task 6收口批的Release e2e腿
（该腿吃两份清单，含`tests/e2e/examples_manifest.txt`）

- [ ] **Step 9: 提交（语料＋围栏＋工具同批）**

```bash
git add stdlib/http.n stdlib/http/client.n tools/test_families.txt \
        tests/e2e/stdlib_web_qualified_names.n tests/e2e/manifest.txt \
        tests/test_langservice/test_symbol_index.cpp \
        tests/test_compiler/test_library_index.cpp \
        tests/e2e/stdlib_http_*.n tests/e2e/stdlib_web_*.n examples/*.n \
        docs/user_manual/zh/specification/library/27-web.md \
        docs/user_manual/en/specification/library/27-web.md
git commit -m "feat(stdlib): split http into package module http and submodule http.client"
```
提交前`git status --porcelain`核对：暂存区无他线文件、无漏改语料。

- [ ] **Step 10: T0门禁收尾**

Run: `tools/gate_tier.sh T0 --master-tree build-dev --paths stdlib/http.n stdlib/http/client.n`
Expected: 全腿PASS（stdlib_http族命中→Debug单测族＋e2e子集）

---

## Task 4: 限定名成员缺失的反查补注（spec D-9）

**Files:**
- Modify: `src/compiler/builder/ExprResolverStdLib.cpp`（新增补注渲染helper与
  `MaybeLogSubmoduleHint`，紧邻既有`MaybeLogPackageHint`/`MaybeLogModuleHint`）
- Modify: `src/compiler/builder/ExprResolver.h`（helper声明，:639附近）
- Modify: `src/compiler/builder/ExprResolverQualified.cpp:204-210`（
  `LogModuleTypeNotFound`体内挂补注；并让`ExprResolverTypes.cpp:105-118`改调该helper，
  消掉重复字面量）
- Modify: `src/compiler/builder/ExprResolverPackageAdmission.cpp`（函数miss段在
  `ReportQualifiedCalleeMiss`里`LogInvokeFailure(...)`之后挂补注，仅`FFR_FuncNameNotFound`；
  不放`ExprResolverInvokeDiag.cpp`的共享发射器，理由见Step 4）
- Modify: `include/nlang/compiler/BuildEnvironment.h`＋`src/compiler/BuildEnvironment.cpp`
  （反查入口`SubModulesDeclaringMember(packagePath, memberName)`：源码臂与制品臂两条搜索路径，
  只读不改构建状态，返回字典序模块路径表）
- Modify: `src/compiler/ModuleBuilderImports.h`＋`.cpp`（`SubtreeUnitModulePaths`由文件内静态
  提为seam，供反查的源码臂复用同一棵目录walk）
- Modify: `include/nlang/langservice/SymbolIndex.h`＋`src/langservice/SymbolIndex.cpp`（实施期补的
  可达性面：源码臂反查要按声明访问级别筛候选，而`SymbolInfo`原先只记名字与返回类型。新增
  `DeclAccess`三态枚举与`SymbolInfo::access`字段，并在`BuildSymbol`里剥掉类型文本前缀上的访问
  关键字——顺带修掉「访问关键字写在`native`之前时整串留在`returnType`」的既有缺陷（文法顺序是
  access在前、`native`在后，见`nlang.y`的`AccessType NodeFlags Type`），补全详情里`private int`
  会被读成类型名。索引只依赖标准库，故自带一份三态拼写，不引用编译器的`FieldAccessType`阶梯）
- Modify: `src/compiler/builder/ModuleRegistry.cpp`（过期注释修正：`FindModuleType`那段仍写着按名字
  直取，实际早已按属主筛根作用域成员——正是D-10遮蔽缺口的读取侧）
- Test: `tests/test_compiler/test_module_import.cpp`（Step 2的八条计划用例，加实施期按可达性、
  访问级别与遮蔽形态补的九条，共17条）、`tests/test_langservice/test_symbol_index.cpp`
  （`TestDeclaredAccessCaptured`一条，钉访问级别入索引且关键字不落进返回类型）

**Interfaces:**
- Consumes: Task 3的真实形态（`http`＋`http.client`）做旗舰探针；测试用既有夹具
  `withLibraryTree`（`k.n`＋`k/inner.n`，导出`deepTwo`）与`withThirdPartyPackage`＋
  `preparePackageDir`（`buildThirdPartyPackage(pkgOut,"tp.npkg")`，`tp.n`＋`tp/helper.n`，导出类
  `Fn`——类型成员的反查在源码形下读不到，SymbolIndex只索引函数声明，故类型面必须走制品面）。
- Produces: 私有成员函数
  `bool MaybeLogSubmoduleHint(const std::string &packagePath, const std::string &memberName);`
  ——命中即打补注行并返回true。补注文案（测试逐字钉）按import门分两栏、每栏再分唯一命中与
  多命中，共四形（spec D-9四形条目；点分拼写是主干，import行只对未获准的候选出现）：
  - 未获准·唯一命中：`(note: "%s" is provided by module '%s'; write '%s.%s' and add 'import %s;' (or 'import %s.*');)`
    参数依序为成员名、子模块路径、子模块路径、成员名、子模块路径、包路径；
  - 未获准·多命中：`(note: "%s" is provided by modules %s; write '<module>.%s' and add 'import <module>;' (or 'import %s.*');)`
    列举`%s`为`'p.a', 'p.b'`式，拼写与import都以`<module>`占位；
  - 已获准·唯一命中：`(note: "%s" is provided by module '%s'; write '%s.%s';)`；
  - 已获准·多命中：`(note: "%s" is provided by modules %s; write '<module>.%s';)`。

  候选集合按「消费者实际可达」把关（实施期补的裁决，spec D-10第一条）：源码臂读
  `SymbolInfo::access`、制品臂按声明所属作用域的`FA_Public`上界筛，非公开声明不进候选——补注给了
  也用不上。反查在两面各有读不到的声明形态（泛型类在产物表按裸名入表、接口桩无表可读），
  以及一处补注照不到的遮蔽缺陷（包根自带同名叶子成员时子模块类型绑不上），三处的事实现状、
  裁决与代价都在spec D-10，本计划不重复。

- [ ] **Step 1: 实测钉住三处站点在拆后树上的可达信息**

写三枚探针源（`temp/d9_probe/`）：旗舰函数miss（`import http;`＋`http.get("http://x/")`）、
限定类型miss（`import http;`＋`http.HttpClient c = ...`）、限定枚举/词汇miss各一，
用拆后树的ncc编译，`> out 2> err`分离捕获（合并流会丢交错行）。记录：函数miss站点实际收到
的名字形态（`CalleeName()`含不含点号、包前缀在哪一步可得）、类型miss两站点是否走同一路径。
Expected: 三枚都编译红，原文分别为`The function "..." does not exist or is not accessible.`
与`Type '...' is not a member of package '...'.`，都不点名子模块——D-9前提在拆后树仍成立

同一句函数miss文本在仓里有**两处**发射点，别只盯着计划点名的那处：
`ExprResolverInvokeDiag.cpp:239`（限定名的成员**没找到**，本任务要挂补注的就是这里）与
`ExprResolverPackageAdmission.cpp:319`的`RejectInaccessibleCallee`（ callee找到了但准入不允许，
即非公开的外来成员）。后者已经在「成员存在」的另一侧，补注绝不能再挂上去；本次不动它，文本保持
原样。Step 1要顺带确认旗舰探针的红来自前者（读码判定发射路径即可，不必加日志），否则补注挂错
站点、探针照旧绿。另：`StatementResolverInterface.cpp:148`只是注释里提到这句文本，不是发射点。
零命中与准入两形的文本不变，由Step 2的零命中反向用例与Step 7的T0影响映射兜。

- [ ] **Step 2: 写RED用例（计划八条，含反向；实施期在Step 4b补九条可达性/形态用例）**

`tests/test_compiler/test_module_import.cpp`仿`thirdPartySubmoduleCallFoldsToPackage`写法：
补注行的断言一律**逐字整行**对拍（Interfaces块的文案是本版第二处用户可见文案，只断言"含
`module 'k.inner'`"这种子串会让措辞漂移无人察觉，也钉不住分号与引号形状）：
用例按「臂／面／import门状态／命中数」四个维度分配，保证Interfaces块的四形文案各有逐字整行用例，
反向用例钉住补注不泛化：

1. `qualifiedFuncMissInSubmoduleNamesImport`（源码臂·函数面·未获准import·唯一命中）：
   `withLibraryTree`＋`import k;`＋`return k.deepTwo();` → 断言原函数miss行之后紧跟
   `(note: "deepTwo" is provided by module 'k.inner'; write 'k.inner.deepTwo' and add 'import k.inner;' (or 'import k.*');)`
   ——夹具的`k/inner.n`函数头须写成「左花括号留在声明行」，SymbolIndex的kDecl只认参数表闭括号后以`;`或`{`
   收尾的声明行，一行式函数体与Allman换行brace都不入索引（stdlib自身的写法同此，见`stdlib/io.n:51-58`）。
2. `qualifiedTypeMissInSubmoduleNamesImport`（制品臂·类型面·未获准import·唯一命中）：
   `withThirdPartyPackage`＋`buildThirdPartyPackage(pkgOut, "tp.npkg")`＋`import tp;`＋
   `tp.Fn f = tp.Fn.f();`形态 → 断言`Type 'Fn' is not a member of package 'tp'.`**之后**紧跟
   `(note: "Fn" is provided by module 'tp.helper'; write 'tp.helper.Fn' and add 'import tp.helper;' (or 'import tp.*');)`。
3. `qualifiedFuncMissWithNoSubmoduleHitKeepsOriginal`与
   `qualifiedTypeMissWithNoSubmoduleHitKeepsOriginal`（反向·零命中·一面一用例）：
   `import k;`＋`k.nope()`与`k.Nope`两形各自成例 → 断言原消息逐字在且**不含**任何
   `(note: ... provided by ...)`行（防建议泛化）。一面一用例是收口评审的当版修正：
   QTest在首个失败断言处中止该函数，两形合写会让幸存那一面在另一面回归时失去信号。
4. `qualifiedMissInTwoSubmodulesEnumerates`（制品臂·类型面·未获准import·多命中）：夹具是同一搜索目录里的
   **两枚**包文件——`d.npkg`（工程`d`：`d.n`＋`d/one.n`）与`dmore.npkg`（工程`dmore`：唯一源`d/two.n`，
   成员路径仍叫`d.two`，因为成员路径按源文件相对工程目录而非工程名算）；三枚单元打成一包会因兄弟单元
   共享全局作用域而报重复定义，实测rc=1。consumer`import d;`＋`d.Widget` → 断言逐字为
   `(note: "Widget" is provided by modules 'd.one', 'd.two'; write '<module>.Widget' and add 'import <module>;' (or 'import d.*');)`
   ——两枚候选的次序按模块路径字典序生成（Step 4实现据此定），别依赖模块表插入序，否则该用例是flaky。
5. `qualifiedFuncMissInTwoSubmodulesEnumerates`（制品臂·函数面·未获准import·多命中）：同夹具＋`import d;`＋
   `return d.make();` → 断言函数miss行之后紧跟同一形的函数版文案——安装好的树里用户实际撞到的就是这形。
6. `qualifiedMissWithOneSubmoduleImportedNamesTheOther`（import门分栏·混列）：夹具同4＋`import d;`＋
   `import d.one;`＋`return d.make();` → 断言补注只点名未获准的`d.two`，拼写与import两半都在：
   `(note: "make" is provided by module 'd.two'; write 'd.two.make' and add 'import d.two;' (or 'import d.*');)`
   ——已获准的候选不得混进「add 'import …'」句，那条import本就在文件里，混列即自相矛盾。
7. `qualifiedFuncMissWithSubmoduleImportedNamesSpellingOnly`（源码臂·函数面·已获准import·唯一命中）：
   `withLibraryTree`＋`import k;`＋`import k.inner;`＋`return k.deepTwo();` → 断言miss仍在（import子模块
   不救包前缀拼写），补注只给拼写、不带import子句：
   `(note: "deepTwo" is provided by module 'k.inner'; write 'k.inner.deepTwo';)`。
8. `qualifiedMissWithAllSubmodulesImportedNamesSpellingOnly`（制品臂·类型面·已获准import·多命中）：夹具同4＋
   三枚import（`d`、`d.one`、`d.two`）＋`d.Widget w;` → 断言
   `(note: "Widget" is provided by modules 'd.one', 'd.two'; write '<module>.Widget';)`——候选全为已获准时
   旧设计会干脆不出补注，而这条miss此时只剩拼写可给。

实施期补的九条（Step 4b的可达性过滤与两面反查的形态边界逼出来的，见spec D-10；夹具`pv`由
`buildPrivateMemberPackage`打：包根带`private class Hidden`，子模块`pv/inner.n`带`private class Secret`
与`public class Hidden`/`public class Visible`、`private int hidden()`/`public int shown()`——同名的
root/sub对偶是为了让「补注只点名可达候选」和「同名遮蔽时补注仍照出」两形都能在同一枚夹具里跑）：

9. `qualifiedPrivateTypeMissInSubmoduleStaysSilent`（制品臂·类型面·候选为private）：`import pv;`＋
   `pv.Secret m;` → miss原文逐字在且**无**补注行。
10. `qualifiedPublicTypeMissInSubmoduleStillAdvised`（对照臂·同一夹具的public同名形状）：补注逐字照出
    ——9的沉默因此可归因于访问级过滤，而不是候选没被找到。
11. `qualifiedPrivateFuncMissInPackageTableStaysSilent`（制品臂·函数面·候选为private）：`pv.hidden()`
    → miss原文逐字在且无补注行。
12. `qualifiedPublicFuncMissInPackageTableStillAdvised`（对照臂·同夹具的public函数）：`pv.shown()`
    → 补注逐字照出，同一条理由。
13. `qualifiedPrivateTypeMissWithSubmoduleImportedStaysSilent`（已获准栏也要过筛）：`import pv;`＋
    `import pv.inner;`＋`pv.Secret m;` → 此时答复来自「只给拼写」那栏，它同样是指向private的死路，
    故无补注；过滤必须跑在import门分栏**之前**，不能只挂在未获准分支。
14. `qualifiedPrivateFuncMissInLibrarySourceStaysSilent`（源码臂·库目录形态）：`withLibraryTree`＋
    `k.deepHidden()` → 源码臂（读声明索引）与制品臂（读成员表）是两条搜索路径，访问级过滤两边各钉一枚。
15. `qualifiedMissOnPrivateRootNamesakeStillAdvises`（折叠拒绝分支上的可达性）：`pv.Hidden m;`命中的是
    包根那枚**不可绑**的private同名类，补注仍点名子模块的public同名件（该miss唯一可点名的候选，
    照写的点分拼写要等遮蔽缺口根治才绑得上，由用例17钉位）——可达性判断看「还有没有可指路的候选」，
    不看被拒的那一枚。
16. `packageQualifiedSubModuleInterfaceBindsLeakilyToday`（缺陷钉位·接口面）：`import p;`＋`p.Iface`今天
    经包前缀绑上（接口占位行的属主与函数桩不同源），并钉它**不带**补注——接口在产物表里没有可读的
    成员表。缺陷递延到接口线（spec D-10第三条），这条用例是它的现状快照。
17. `qualifiedSubModuleTypeShadowedByRootNamesakeStaysUnreachableToday`（缺陷钉位·遮蔽形态）：
    `import pv;`＋`import pv.inner;`＋`pv.inner.Hidden m;`今天仍绑不上（包根自带同名叶子成员），
    对照臂`pv.inner.Visible`绑得上——证红来自同名遮蔽而非点分拼写或import。根治落地时这条用例改写成
    正向断言，那属于那一次修复，不属于本任务。

15与17（以及9–13各条）走`compileOnPrivateMemberPackage(body, fixtureOk)`——它把「打`pv`包」与
「按主体编消费者」合成一次调用，用例只写自己那几行主体。夹具是否打成本功只能经**引用**出参回传：
`QVERIFY2`展开成`return;`，放进值返回的helper就是C2561「函数必须返回值」，本文件既有夹具的
`preparePackageDir`回调也是同一形态（`fixtureOk = fixtureOk && buildPrivateMemberPackage(pkgOut)`）。

- [ ] **Step 3: 跑测试确认失败**

本任务的测试族是qtest条目`module_import_tests`，**只在IDE构型树注册**（成因与实测见Task 2 Step 8
那段），所以RED/GREEN两步的构建与跑测都指`F:/nlang-builds/dev/build-ide`；`--target`吃exe目标名
`test_module_import`——条目名带`_tests`后缀，不是target。

```bash
cmake --build F:/nlang-builds/dev/build-ide --config Debug --target test_module_import
```
Expected: 构建成功（Step 2新增的八条用例此刻才第一次进二进制）

Run: `tools/gate.sh d9_red temp/gate_t4_red ctest --test-dir F:/nlang-builds/dev/build-ide -C Debug -R "module_import_tests" --output-on-failure`
Expected: `GATE d9_red: FAIL rc=8`——用例1、2、4、5、6、7、8因缺补注行而红，**用例3此刻本就该绿**
（它断言零命中时原文逐字在且无补注行，补注未实现则两半都成立，它的用处在GREEN阶段防泛化），
既有用例全绿。八条里只有这一条RED阶段为绿，其余七条必须见到红，且每条的红消息要逐条对照它缺的
那半句文案（缺整行、或缺`write`半句、或缺在无补注行——三种症状都可能出现），别只看红数就过关。
判决码是ctest的8（有用例失败即8，`gate.sh`原样转发被包命令的真实退出码）；qtest进程自己那个
「失败函数个数」是条目内码，不进判决行。逐用例红名看
`F:/nlang-builds/dev/build-ide/tests/qtest_logs/module_import_tests.txt`（本机Qt条目stdout恒空）。

必须先重建再跑：Step 2的八条用例在旧二进制里不存在，直接跑ctest会拿到`GATE d9_red: PASS rc=0`的
假绿（红根本没被看见）；跑在master树上更糟——那里连条目都没登记，`-R`打空仍返回0，红绿都观察不到。

实测：判决行`GATE d9_red: FAIL rc=8`，红的正是预期的七条，每条的红消息都落在它缺的那半句文案上；
用例3如预期为绿。

- [ ] **Step 4: 实现**

反查入口放`BuildEnvironment`（不是`ExprResolver`）：候选子模块的枚举要同时吃两条搜索路径——源码臂
用`SubtreeUnitModulePaths`walk库目录再解析候选声明文件，制品臂读搜索路径里各包的成员表——两条都在
`BuildEnvironment`已有的seam一侧，且必须是只读探针（诊断不得让本没获准的单元在后续pass里解析成功）。
补注渲染放`ExprResolverStdLib.cpp`：把候选按本TU的import门分两栏（`ImportGateAllows`），未获准栏非空
就打该栏并带import行，否则打已获准栏且不带import行，零命中返回false不改诊断；四形文案见Interfaces块，
多重时候选按模块路径字典序列举（用例4逐字钉的就是该序）。类型miss两处经`LogModuleTypeNotFound`统一挂载；
函数miss只在`FFR_FuncNameNotFound`挂，且挂在`ReportQualifiedCalleeMiss`里`LogInvokeFailure(...)`之后
而不是该共享发射器体内：`LogInvokeFailure`还被裸名路线（`ExprResolverInvoke.cpp`、
`ExprResolverThreadNs.cpp`）调用，那里没有包前缀可言，且`FFR_Incompatible`与`RejectInaccessibleCallee`
两处成员其实存在，补注会自相矛盾。

- [ ] **Step 4b: 候选集按可达性收窄（实施期回路，含它自己的RED/GREEN）**

计划只写了「按import门分两栏」，没写「按声明的可访问性筛候选」。实测两形暴露出漏筛：子模块里
`private class Secret`/`private int hidden()`照样进候选，补注于是把用户指向一个即使补了import也
绑不上的成员（`(or 'import pv.*');`那条补救句在此恒假）。收窄在两面各一次：源码臂用声明索引新加的
`SymbolInfo::access`（Step Files列的那枚改动由此而来），制品臂按候选所在单元的作用域上界`FA_Public`
筛（`OwnRangePubliclyDeclares`）。过滤跑在分栏之前，理由见用例13。

Run: 先按Step 3的两条重建再跑同一条ctest腿
Expected（RED）: 判决行FAIL——四条断言「无补注行」的用例红（9、11、13与源码臂那条），
因为过滤未实现时补注照样出；实测`temp/red4_run.txt`为`Totals: 5 passed, 4 failed`。
Expected（GREEN）: 全绿；实测`temp/g1_run.txt`为`Totals: 9 passed, 0 failed`。
Ruling（写进spec D-10）：补注**不**加「建议能否绑」这条抑制条件——遮蔽形态下该名字一枚可绑的候选都没有，
而miss自己点不出名，子模块那枚是唯一可指路的信息，沉默只会让用户停在原文上；代价是遮蔽形态下点分拼写
在根治前编不过（用例17带对照臂钉位）。

- [ ] **Step 5: 跑测试确认通过＋逐字钉位回归**

Run: 同Step 3的两条（先重建`test_module_import`，再对IDE树跑`-R "module_import_tests"`）
Expected: `GATE d9_red: PASS`——17条用例全绿（含RED阶段本就绿的用例3）
Run: `tools/gate.sh d9_pins temp/gate_t4_pins ctest --test-dir F:/nlang-builds/dev/build-ide -C Debug -R "module_import_tests|threads_tests" --output-on-failure`
Expected: PASS——`test_module_import.cpp`六处与`tests/test_vm/test_threads.cpp:533`的逐字钉位仍在
未命中分支、原文未动。两族都指IDE树跑：`module_import_tests`只在IDE树注册，`threads_tests`两树都在册
（实测同为#51），因此这一腿一发就同时覆盖两者，不必再回master树补跑（`refbind`不是ctest条目，别把它
塞进`-R`：实测`ctest --test-dir build-dev -C Debug -R "zzz_no_such_entry_anywhere"`只打
「No tests were found!!!」并返回0，`-R`打空是rc=0假绿而非报错）

钉在e2e面上的逐字钉位要靠子清单跑，Task 3那份`temp/http_e2e_manifest.txt`的过滤器
（`^(stdlib_http_|stdlib_web_|http_)`）不含它们，故本步另生成一份：

```bash
D:/dev/miniconda3/envs/py313/python.exe -I -c "import re;p='tests/e2e/manifest.txt';keep=re.compile(r'(stdlib_http_|stdlib_web_|http_)|^(err_imported_method_private|err_imported_enum_method_private|xacc_fn_private|refbind_return_method_value|interface_private_member)$');ls=[t[0] for t in (l.split() for l in open(p,encoding='utf-8')) if t and not t[0].startswith('#')];open('temp/d9_e2e_manifest.txt','w',encoding='utf-8',newline='\n').write('\n'.join(n for n in ls if keep.search(n))+'\n')"
wc -l temp/d9_e2e_manifest.txt
```
Expected: 34条http/web语料＋这5枚逐字钉位＝39条；`grep -c "^err_imported_method_private$\|^refbind_return_method_value$" temp/d9_e2e_manifest.txt`为2（写出用`newline='\n'`，锚定式才成立——Windows上Python文本模式写出默认把`\n`译成`\r\n`（实测默认写=`b'a\r\nb\r\n'`），
沿用默认翻译写出的子清单每行带`\r`，`^…$`会恒为0而假红；源`tests/e2e/manifest.txt`本身实测是纯LF（`\r`计数0），
与这条防护无关）。

这五枚就是miss消息的e2e逐字钉位：`tests/e2e/manifest.txt:1866`
（`err_imported_method_private`）、`:2027`（`err_imported_enum_method_private`）、`:2538`
（`xacc_fn_private`）三处的期望stderr列逐字含该消息，`refbind_return_method_value`由
`tests/e2e/err_refbind_return_method_value.txt:2`整行对拍，`interface_private_member`的
`tests/e2e/interface_private_member.n:4`注释自陈它依赖同一条call-site消息形态。

e2e腿吃master树的ncc/nvm/ndb，而本任务改了编译器源，陈旧exe守卫会先把整跑拦掉，故先删净重建
（守卫症状与配方见全局约束那条）：

```bash
rm -f build-dev/src/tools/ncc/Debug/ncc.exe build-dev/src/tools/nvm/Debug/nvm.exe \
      build-dev/src/tools/ndb/Debug/ndb.exe build-dev/src/tools/ndisasm/Debug/ndisasm.exe
cmake --build build-dev --config Debug --target ncc nvm ndb ndisasm
```
Expected: 三枚exe的mtime新于工作树最新源文件（守卫此后不再拦；`cmake --build`打了目标不等于真重链，
删净是唯一可靠的强制点）

Run: `tools/gate.sh d9_e2e temp/gate_t4_e2e env NLANG_E2E_MANIFEST=temp/d9_e2e_manifest.txt D:/dev/miniconda3/envs/py313/python.exe -I tests/e2e/run_e2e_tests.py E:/cases/nlang/dev/build-dev/src/tools/ncc/Debug/ncc.exe E:/cases/nlang/dev/build-dev/src/tools/nvm/Debug/nvm.exe E:/cases/nlang/dev/build-dev/src/tools/ndb/Debug/ndb.exe`
Expected: PASS；若开头就一行`ERROR: … is older than …`且rc=2，说明上面那步没生效（exe还是旧的），
补重建后重跑本腿，别把它读成语料失败。三枚exe参数同Task 3 Step 8写成绝对正斜杠路径（runner不做
abspath，实测与理由见该步）

- [ ] **Step 5b: 突变核验补注的两条发射点与准入分栏（防死代码、防假绿）**

补注在源码里有两个挂载点（类型面`LogModuleTypeNotFound`体内、函数面
`ReportQualifiedCalleeMiss`体内）加一条import门分栏（`ImportGateAllows`）。计划给的用例集是否真
覆盖到这三处，只靠「用例绿」看不出来——挂错站点或站点变死代码，用例照样绿。做法：一次只注释掉
一处，重建`test_module_import`，跑Step 3那条ctest腿，红集合必须恰为下表；然后逐字节还原、重建、
复跑全绿，`grep -c MUTATION`在变换单元里为0。

| 突变 | 预期红集合 | 实测 |
|---|---|---|
| 类型面发射点注释掉 | 用例2、4、8、10、15（全为类型面补注断言） | `temp/m1a_run.txt`：135 passed, 5 failed |
| 函数面发射点注释掉 | 用例1、5、6、7、12（全为函数面补注断言） | `temp/m1b_run.txt`：135 passed, 5 failed |
| 准入分栏去掉（候选全按未获准处理） | 用例6、7、8（「只给拼写」与「混列」三形） | `temp/m2_run.txt`：137 passed, 3 failed |

两形互补即证明两个发射点都不是死代码：M1a的红集合与M1b的红集合交集为空。用例17（遮蔽缺陷钉位）
不在任何一张表里——它断言的是「绑不上且无候选可点名」，覆盖它的突变是删掉跳过导入类型桩的那道守卫
（`CompiledModuleNodeBuilder.hpp`的`nameExistsInRoot`），因为它钉的是缺陷形状而非补注文案。

- [ ] **Step 6: 旗舰形端到端指路核对**

拆后树上再编一次`http.get`探针（Step 1源）
Expected: 红，且输出含`The function "get" does not exist or is not accessible.`与
`(note: "get" is provided by module 'http.client'; write 'http.client.get' and add 'import http.client;' (or 'import http.*');)`
——spec验收3「漏改import的文件编译红且诊断指路」的实证；`write`那半句是本设计补的（只给import行时
消费者照旧编不过，实测见`temp/d9_probe*/`），探针输出必须逐字含它

- [ ] **Step 7: 门禁收尾（T0影响映射层）**

本任务改了五枚编译器变换单元加共享头`ExprResolver.h`，只跑上面手挑的条目会把miss路径的
回归推到Task 6的T2（届时按「任一门禁失败→该批作废重扫」代价更大）。收尾按影响映射选层：

`--paths`必须是本任务实际改动的全部代码与测试单元（14枚：Files块那12枚加两枚测试文件），逐条点名，
并以`git diff --stat`对拍——映射腿的覆盖面只窄于此集则漏，宽于它则无害。计划初稿写的六条清单
本身就与Files块不一致（少了`BuildEnvironment.h`/`.cpp`与`ModuleBuilderImports.h`/`.cpp`这四枚反查
入口与seam，却列了本任务最终没动的`ExprResolverInvokeDiag.cpp`），按现状清单跑会把共享头
`SymbolIndex.h`的影响整个放过。`src/langservice/SymbolIndex.cpp`改了声明扫描的解析面，受影响族是
`langservice_tests`（实测该条目在IDE树跑standalone为全绿，见`temp/ls_final.txt`；T0腿按映射自选）。

Run: `tools/gate_tier.sh T0 --master-tree build-dev --paths include/nlang/compiler/BuildEnvironment.h include/nlang/langservice/SymbolIndex.h src/compiler/BuildEnvironment.cpp src/compiler/ModuleBuilderImports.cpp src/compiler/ModuleBuilderImports.h src/compiler/builder/ExprResolver.h src/compiler/builder/ExprResolverPackageAdmission.cpp src/compiler/builder/ExprResolverQualified.cpp src/compiler/builder/ExprResolverStdLib.cpp src/compiler/builder/ExprResolverTypes.cpp src/compiler/builder/ModuleRegistry.cpp src/langservice/SymbolIndex.cpp tests/test_compiler/test_module_import.cpp tests/test_langservice/test_symbol_index.cpp`
Expected: 判决行`GATE …: PASS`逐条绿（T0按`tools/test_impact.py`的影响映射选出受影响单测族
＋受影响e2e族；映射未命中则保守跑Debug全量单测）。超时或docs类失败按全局约束只重跑该条目，
其余任何失败即整批作废重扫。

- [ ] **Step 8: 提交**

逐文件点名`git add`（共用工作树，绝不带目录pathspec）：Files块那12枚代码单元加两枚测试文件，
再加本spec与计划这两份文档。`docs/dev/README.md`的未提交改动属另一条设计线（`memory_resource_design`
索引），不在本批。

```bash
git add include/nlang/compiler/BuildEnvironment.h include/nlang/langservice/SymbolIndex.h \
        src/compiler/BuildEnvironment.cpp src/compiler/ModuleBuilderImports.cpp \
        src/compiler/ModuleBuilderImports.h src/compiler/builder/ExprResolver.h \
        src/compiler/builder/ExprResolverPackageAdmission.cpp \
        src/compiler/builder/ExprResolverQualified.cpp src/compiler/builder/ExprResolverStdLib.cpp \
        src/compiler/builder/ExprResolverTypes.cpp src/compiler/builder/ModuleRegistry.cpp \
        src/langservice/SymbolIndex.cpp tests/test_compiler/test_module_import.cpp \
        tests/test_langservice/test_symbol_index.cpp \
        docs/dev/http_pkg_split_design.md docs/dev/http_pkg_split_plan.md
git commit -m "feat(compiler): name the missing submodule import on a qualified member miss"
```

---

## Task 5: 文档面与制品面（spec D-8，完成定义）

**Files:**
- Modify: `docs/user_manual/zh/specification/library/23-http.md`（:25/:130/:265围栏import、
  :42/:339-344自由函数拼写、:167/:275-279/:313`HttpClient`用法、新增「模块归属」小节）
- Modify: `docs/user_manual/en/specification/library/23-http.md`（:47/:196/:403围栏import、
  :33/:37-38/:64/:66/:89/:503-508/:513名面拼写、:233/:413/:417/:451`HttpClient`用法、
  对应英文小节）
- Modify: `docs/user_manual/{zh,en}/specification/03-program-structure/packages.md`
  （zh:129与en:292-295库单元计数句「十四→十八」、zh:131-145/en:297-311表：`http.npkg`行补
  `http.client`、`web.npkg`行补`web.form`/`web.static`/`web.sse`——web拆分遗留的清单漂移当版修）
- Modify: `docs/dev/stdlib_public_surface.md`（`## http.n`表去掉HttpClient与6枚自由函数
  （17→11行）；新增`## http/client.n`小节7行；顺带补web三子模块小节，同类漂移当版修）
- Modify: `docs/user_manual/{zh,en}/cli-tools/ncc.md`（zh:42/en:64-73「各自只含同名模块」的
  单模块列举句：web三子模块已让它失实，拆后`http.npkg`又多一处——改成点明「部分包还含点分
  子模块（`web.form`…、`http.client`）」）
- Modify: `docs/user_manual/{zh,en}/getting-started/install-layout.md`（zh:13/en:15「十四个
  运行期库单元各有一份`.n`源码；十三个已编译领域包…」布局句：「十三个已编译领域包」保留（档案数
  没变；该短语的数字与「包」之间隔着「已编译领域」限定语，落在清单守卫射程之外，靠Step 3的
  档案行数自检与人工核对兜底），「十四个运行期库单元」已在web拆分时失实（实测现17枚、拆后18枚）且不在守卫射程，
  本批改写成不数数的说法并补子目录源码句，见Step 4）
- Modify: `docs/user_manual/{zh,en}/specification/library/11-conventions.md`（zh:7/en:5的包
  列举句补一句「`http`与`web`另有各自的点分子模块」，保留被清单守卫钉住的计数短语原样）
- Modify: `README.md`、`README.zh-CN.md`（en:225-227/zh:207-208把源码形态写成`stdlib/*.n`：
  web三子模块早已在该glob之外（实测`stdlib/web/{form,sse,static}.n`），拆后`http/client.n`
  又多一处——改成「`stdlib/`下的`.n`源码，含各包点分子模块的同名子目录」义；被守卫钉住的
  「the standard fourteen packages」/「标准库的十四个包」保持原数字；「thirteen domain packages」/
  「十三个领域包」也保持原数字，但理由不同：数字与「packages/包」之间隔着「domain/领域」限定语，
  守卫正则够不到它（实测对守卫点名的八枚清单文件跑两条正则，命中只有「十四个包」紧邻形状那4处），
  标准包数与档案数都没变，正确性由Step 3的档案行数自检与人工核对兜底）
- Check: `docs/user_manual/{zh,en}/specification/03-program-structure/index.md`（zh:49/en:110
  库机制核：通配与子模块说法是否已覆盖`http`形态，结论记进提交信息）
- Modify: `CHANGELOG.md`、`CHANGELOG.zh-CN.md`、`VERSION`（→`0.13.14d`）
- Modify: `docs/user_manual/SYNC_BASELINE`（`--update`刷新）

**Interfaces:**
- Consumes: Task 3的真实拼写（`import http.client;`／`http.client.get(...)`）、Task 4的
  补注文案原文（手册若引用该处理由句须一致）。
- Produces: 与代码一致的用户手册与制品面；Task 6的门禁五腿与`manual_sync_check`判据。

- [ ] **Step 1: 23-http中英改写＋「模块归属」小节**

中英各一节，说明`http`与`http.client`的模块归属与两种import形态（措辞仿27-web
en:18-21已有的四模块同包说法）；自由函数表(:339-344/en:503-508)的拼写列改`http.client.*`；
§23.6/§23.7示例import行按Step 4的围栏改。新增小节里点明：旧拼写`http.get(...)`现在会红，
编译器补注点名`import http.client;`（原文与Task 4补注逐字一致）。

- [ ] **Step 2: 页级snippet与缩略语自检**

docs管线的命令一律**不带`-I`**（`-I`隐含`-E`会吃掉`PYTHONPATH`），二进制取master树的
Release配置。**先重建Release的ncc/nvm**：Task 4改了编译器源（补注文案），Task 5之前的全部构建
都是Debug配置，树上的`Release/ncc.exe`还是拆包前的旧货；snippet审计会真编译真运行每条围栏，
并把```text围栏引用的诊断逐字比对到`ncc`的实际stderr（`snippets.py`的错误示例臂），旧二进制既
发不出新补注、也编不过改过import的围栏，本步会红而无从归因。（npkg目录与配置无关
（`NLANG_STDLIB_BUILD_DIR=${CMAKE_BINARY_DIR}/stdlib`），Task 3已刷新，Release ncc读的就是那份，
无需按配置再打包。）

```bash
cmake --build build-dev --config Release --target ncc nvm   # 先刷docs腿要吃的Release二进制
export PYTHONPATH="$(pwd)/tools/nlang-docs/src"
NCC=build-dev/src/tools/ncc/Release/ncc.exe
NVM=build-dev/src/tools/nvm/Release/nvm.exe
NLANG_NCC=$NCC NLANG_NVM=$NVM D:/dev/miniconda3/envs/py313/python.exe \
    -m pytest tools/nlang-docs/tests -q
for lang in zh en; do
  D:/dev/miniconda3/envs/py313/python.exe -m nlang_docs snippets \
      --doc docs/user_manual/$lang/specification/library/23-http.md \
      --ncc $NCC --nvm $NVM --workdir temp/snippets_$lang
done
```
Expected: pytest全绿（含`test_manual_inventories`的包计数与章节范围清单守卫）；两页snippets
审计无红（每条```nlang围栏都真编译真运行）。缩略语自查：本页新写的文字不得出现未在同页
给过全称的自创缩写，且全称绝不折行（跑`test_manual_style`族即可覆盖）。

- [ ] **Step 3: 包清单表与公开面清单**

按Files列改packages.md中英（计数句与两张表）与`stdlib_public_surface.md`三处小节。
**三种计数别混**：`tools/nlang-docs/tests/test_manual_inventories.py`的`_stdlib_standard_count()`
把`stdlib/*.n`的**顶层**文件名去掉预置两枚（`PRELUDE={"lang","containers"}`；实测顶层16枚`.n`，
拆包不新增顶层文件）＝14枚标准包，ZH/EN两条正则只钉「N个(标准)包」/「N (standard) packages」这一
**紧邻**形状——实测对守卫点名的八枚清单文件（`CLAIM_FILES`）逐文件跑两条正则，恰命中4处、全是「十四个包」形状（`README.md:225`、`README.zh-CN.md:207`、`docs/user_manual/zh/specification/library/11-conventions.md:7`与其en侧`:5`）。因此两待遇：11-conventions与README的「十四个包」/「fourteen packages」在射程内，数字日后漂了docs守卫腿（`test_manual_inventories`）会红；README、packages.md、install-layout的「十三个（领域/库）包」/「thirteen … packages」类说法因数字与「包/packages」之间隔着限定语而**守卫够不到**，数字漂了不会红。两类本版**都保持原数字**（标准包数与档案数都没变），后者另由本步Expected自检里那条档案行数核对与人工核对兜底；
要改的是packages.md zh:129/en:294-295那句**按表内成员条目**计数的「合计包含十四个库单元」/
「contain fourteen library units」→「十八个库单元」/「eighteen library units」（现值14＝13枚档案行里
`concurrent.npkg`占两枚、其余各一枚，再加`web.form`、`web.static`、`web.sse`与`http.client`四枚）。
该短语不含「个包」，守卫不管它，正确性由表内条目总数自检兜底。
Expected自检：两语言packages.md表内模块成员条目总数＝18（`grep -c '^| `'`逐表数，档案行13枚不变、
成员条目18枚），与那句计数一致；`stdlib_public_surface.md`的http两张表行数＝10＋7（实测现表17行
＝11枚类含`HttpClient`＋6枚自由函数，下沉7枚＝`HttpClient`＋6枚自由函数，故`## http.n`余10枚全为类；
两表合计仍是17）。

同文件的段落判定句也要跟着改：`docs/dev/stdlib_public_surface.md:92`的
「Verdict: all 17 top-level declarations public; nothing to hide.」是`## http.n`段的收尾句，
拆表后它既不对着10行的表也不对着新增的7行段。按段各自判定：`## http.n`段改「all 10 …」，
新增的`## http/client.n`段写「all 7 …」。行数自检不含这句，别只改表漏掉判定。

- [ ] **Step 4: 三处包列举句改写（web拆分已失实，本批一并修）**

- `cli-tools/ncc.md`：zh「标准库的十三个包是：包含`thread`与`concurrent`的`concurrent.npkg`，
  以及**各自只含同名模块**的…`http.npkg`…`web.npkg`」与en"The standard library's thirteen
  packages are `concurrent.npkg` (…), followed by the **single-module packages** `io.npkg`,
  …"——「只含同名模块」对`web.npkg`早已失实、拆后`http.npkg`又多一处；数数「十三个」不动
  （档案数没变），把限定语改成「其余各包以同名模块为主体，`web.npkg`另含`web.form`、
  `web.static`、`web.sse`，`http.npkg`另含`http.client`」义。
- `getting-started/install-layout.md`：zh「十四个运行期库单元各有一份`.n`源码；十三个已编译
  领域包（…）提供这些运行期单元」与en"one `.n` source for each of the fourteen runtime
  library units; thirteen compiled domain packages (…) provide those runtime units"。这一句里
  **两个数的待遇不同**：「十三个已编译领域包」其实**不在**清单守卫射程内——守卫的
  `_stdlib_standard_count()`算的是**标准包数**（顶层`.n`去预置＝14），不是档案数13，且该短语的数字
  与「包」之间隔着「已编译领域」限定语，两种正则都够不到；保留它的理由只有档案数没变，由Step 3的
  档案行数自检与人工核对兜底。「十四个运行期库单元」**已经在web拆分时就失实**（实测`stdlib/web/`
  已有`form.n`、`sse.n`、`static.n`三枚，现值17枚，拆后18枚），而守卫的两种正则只钉「N个(标准)包」
  形状、管不到它，所以这类无人钉的裸计数正是守卫文档string里说的"prose counts rot"——本批按
  「中级以下当版修复」把它改成不数数的说法：zh「每个运行期库单元各有一份`.n`源码，含各包的
  点分子模块（源码放在`stdlib\`下的同名子目录里，如`web\form.n`、`http\client.n`）」、en"one
  `.n` source for every runtime library unit, dotted submodules included (their sources sit in
  a subdirectory of the same name under `stdlib\`, e.g. `web\form.n`, `http\client.n`)"。
- `specification/library/11-conventions.md`：zh:7与en:5的「十四个包…`http`…`web`」句保留
  数字与列举（清单守卫按顶层单元数钉它，见Step 3），在其后补一句「`http`与`web`两包各另带
  自己的点分子模块（`http.client`；`web.form`、`web.static`、`web.sse`），须按模块名导入」。
中英每处逐句对应，改完复跑Step 2的pytest确认清单守卫仍绿。

- [ ] **Step 5: 库机制页交叉核对（spec D-8清单里的「library-mechanism核」）**

读`docs/user_manual/zh/specification/03-program-structure/index.md:49`与
`docs/user_manual/en/specification/03-program-structure/index.md:110`：那里陈述的是通配导入、
点分子模块与保留字段的**通用机制**（web拆分时已写全），`http`只是首个内建实例，故预期
**无需改动**；核对结论（改了哪句或为何不用改）写进本任务提交信息，避免下轮重复核。

- [ ] **Step 6: VERSION与CHANGELOG**

`VERSION`改`0.13.14d`；CHANGELOG中英各加本条（标准库面：http客户端下沉为`http.client`，
预置包收集通用化，限定名miss诊断新增补注）。中英两份逐条对应。

- [ ] **Step 7: 提交（文档主体）**

```bash
git add docs/user_manual/zh/specification/library/23-http.md \
        docs/user_manual/en/specification/library/23-http.md \
        docs/user_manual/zh/specification/03-program-structure/packages.md \
        docs/user_manual/en/specification/03-program-structure/packages.md \
        docs/user_manual/zh/cli-tools/ncc.md docs/user_manual/en/cli-tools/ncc.md \
        docs/user_manual/zh/getting-started/install-layout.md \
        docs/user_manual/en/getting-started/install-layout.md \
        docs/user_manual/zh/specification/library/11-conventions.md \
        docs/user_manual/en/specification/library/11-conventions.md \
        docs/dev/stdlib_public_surface.md CHANGELOG.md CHANGELOG.zh-CN.md VERSION
git commit -m "docs: document the http.client submodule and the multi-module package list"
```

- [ ] **Step 8: 手册同步判定与基线**

Run: `D:/dev/miniconda3/envs/py313/python.exe -I tools/manual_sync_check.py`
Expected: 列出基线`794ac35689eb`以来的提交，逐个判定（语言面/标准库面/诊断文案/退出码/ABI
五类＋纯文档类），判定结论写进提交信息
```bash
D:/dev/miniconda3/envs/py313/python.exe -I tools/manual_sync_check.py --update
git add docs/user_manual/SYNC_BASELINE
git commit -m "docs(manual): move the manual sync baseline past the http package split"
D:/dev/miniconda3/envs/py313/python.exe -I tools/manual_sync_check.py   # 复跑
```
Expected: 复跑rc=0（漂移清零）

**手册五腿不在本任务跑**：按AGENTS，`T-docs-pytest`/build/check五条腿与ASan、IDE树、全量e2e
同级，属收口级门禁，本版在Task 6的T2里一次跑齐（那腿吃master树Release配置，故Task 6前先
构建Release）。本任务的自检面＝Step 2的docs pytest＋两页snippet审计＋Step 4后的清单守卫复跑。

---

## Task 6: 版本收口（验收1–9闭环）

**Files:**
- Modify: `docs/roadmap.md`（v0.13.14d条目标记交付完成、远期条目登记regex/web候选与D-5候选的
  现状）
- Modify: `docs/dev/README.md`（http_pkg_split两行状态改「已实施」——只暂存自己那两个hunk，
  用`temp/split_readme_hunks.py`的分hunk配方）

- [ ] **Step 1: 全新构建树验收1**

全新建树不吃任何既有缓存，配置项要显式给全（`FLEX_EXE`/`BISON_EXE`漏了会让flex/bison发现
失败而配置红；打包目标自己会链ncc，所以两者必需）：

```bash
cmake -S . -B F:/nlang-builds/dev/pkg-probe -G "Visual Studio 17 2022" \
  -DNLANG_BUILD_TESTS=OFF -DNLANG_BUILD_IDE=OFF -DNLANG_BUILD_DOCS=OFF \
  -DFLEX_EXE=D:/dev/win_flex_bison/flex.exe -DBISON_EXE=D:/dev/win_flex_bison/win_bison.exe
cmake --build F:/nlang-builds/dev/pkg-probe --config Release --target nlang_stdlib_package
```
Expected: `pkg-probe/stdlib/http.nproj`两成员、`http.npkg`内含模块名`http.client`，其余12枚
npkg与同一棵树同配置的产物逐成员相同（拆包只动http；判据形态见下文实测更正）

对拍的参照物**在本步现取**，不复用Task 2的`temp/pkg_baseline_hashes.txt`：那份基线是Task 2时刻
Debug配置打出的，而本步比的是Release产物，中间还隔着Task 4的原生改动——跨配置、跨任务比哈希，
一旦不同就得先归因是配置差异还是内容差异，白费一道取证。改成本步先产参照：

```bash
cmake --build build-dev --config Release --target nlang_stdlib_package   # 参照产物（同源码同配置）
HASH='import hashlib,glob,sys;[print(f.replace("\\","/").rsplit("/",1)[-1],hashlib.sha256(open(f,"rb").read()).hexdigest()[:16]) for f in sorted(glob.glob(sys.argv[1]+"/*.npkg"))]'
D:/dev/miniconda3/envs/py313/python.exe -I -c "$HASH" build-dev/stdlib                        | grep -v "^http\.npkg " > temp/pkg_t6_release.txt
D:/dev/miniconda3/envs/py313/python.exe -I -c "$HASH" F:/nlang-builds/dev/pkg-probe/stdlib    | grep -v "^http\.npkg " > temp/pkg_t6_probe.txt
join temp/pkg_t6_release.txt temp/pkg_t6_probe.txt | awk '$2==$3' | wc -l
```
（每行是「包名 哈希」两列：名在前才能直接`join`第一列比哈希；两侧都按名`sorted`，join的排序前提
就成立。`http.npkg`两侧都剔掉——它是本版唯一该变的包，内容由Step 3/8的模块名核对钉。）

Expected: 计数＝12（两侧各12枚可比产物在册）。逐字节判据按2026-12-01实测改成成员级对拍，命令见下。

实测更正（本步跑出的事实，原判据站不住）：跨建树目录的裸哈希**必然不同**，与内容无关。`.ncu`成员镜像
按「u32长度＋路径字节」逐个记着每个源文件的绝对路径（`math.npkg`里100处、`http.npkg`里283处），
两棵树的根前缀差几个字符，每处就差几个字节（`E:\…\build-dev`比`F:\…\pkg-probe`短1字符，故`math.npkg`
正好差100字节）；成员长度与成员FNV-1a校验和（`src/core/NcuPackageWriter.cpp:22`）又是镜像的函数，
于是连带变化。`NcuPackageFormat`确实不写时间戳，但那一条只排掉了时间源，没排掉目录源。

```bash
D:/dev/miniconda3/envs/py313/python.exe -I temp/t6_npkg_membercmp.py \
  build-dev/stdlib F:/nlang-builds/dev/pkg-probe/stdlib http
```

Expected: rc＝0——13枚包18枚成员，先把每枚存量校验和验回镜像，再把绝对路径归一化到同一根，逐成员
比字节全等；成员键顺带自证分包形态（`http`＝`http`＋`http.client`，`web`＝`web`＋`web.form`＋
`web.sse`＋`web.static`）。这才是「同源码同配置同内容」的跨树表述，比原写法退化的成员名集合强。

逐字节对拍仍要做，只是挪到它成立的地方——**同一棵树的拆前基线**：Task 2 Step 1留在`temp/pkg_baseline/`
的13枚`.npkg`与13枚`.nproj`副本（拆前、通用化前，当时`VERSION`还是0.13.13c）与当前`build-dev/stdlib/`
产物逐枚`cmp`。

```bash
for f in concurrent fs gzip io json math net regex system tensor url web; do
  cmp -s "temp/pkg_baseline/$f.npkg" "build-dev/stdlib/$f.npkg" && echo "$f.npkg IDENTICAL" \
    || echo "$f.npkg DIFF"; done
for f in $(ls temp/pkg_baseline/*.nproj | xargs -n1 basename); do
  cmp -s "temp/pkg_baseline/$f" "build-dev/stdlib/$f" && echo "$f IDENTICAL" || echo "$f DIFF"; done
```

Expected: 12枚npkg与12枚nproj逐字节相同（`http.nproj`两成员、`http.npkg`变大一档除外）——这一条同时
钉住spec验收1的「web包制品与拆分前逐字节对拍不变」与D-6「通用arm行为保持」，还顺带证明`VERSION`
提升与Task 4的原生改动都没进到包字节里。

- [ ] **Step 2: 收口门禁批次（一次完整T2）**

先构建master树的Release配置（docs腿吃`build-dev`的Release ncc/nvm，Release e2e腿同点复用）：
```bash
cmake --build build-dev --config Release
```
Run: `tools/gate_tier.sh T2 --master-tree build-dev --asan-tree F:/nlang-builds/dev/build-asan --ide-tree F:/nlang-builds/dev/build-ide`
Expected: 全腿PASS。（不必也不该再带`--docs`：`t2()`自己就`DOCS=1`，`gate_tier.sh:815`写明
「version close always includes the docs five legs」；`--docs`只对`t1`/`t2`/`t2_lite`三档生效——
`docs_legs()`只被`gate_tier.sh:812`/`:867`/`:905`调用，`t0()`体内一处也没有（实测grep计数0），
T0带上`--docs`既不报错也不加腿，该失配已在`docs/dev/gate_timing_design.md:346`登记。）
选完整T2而非T2-lite的理由：本版同时改了预置包内容、编译器诊断与手册，AGENTS要求的IDE树全量
ctest（含Qt族）、`T2-carrier`计时表守卫、Release e2e（含`tests/e2e/examples_manifest.txt`，即Task 3那五枚
示例的完整覆盖）与perf窗**只有完整T2带**（`gate_tier.sh:879-891`的lite跳过清单）；T2-lite会跳过
IDE ctest、ASan单测、plain-Debug e2e与perf，用它就得再单跑IDE腿，反而更贵。手册五腿两档都跑，
不是选完整T2的理由。
超时处置：仅perf窗或docs/IDE腿因超时红时，按既有裁定先取证（该条目的TIME/TIMEOUT行、独立
直测复现），确认是超时而非真实回归就只重跑该条目并在此登记所欠成本；任一**非超时**失败按
「任一门禁失败修复后该批全部结果作废重扫」处理。

- [ ] **Step 3: 两维循环完善评审（第三方代理）**

架构师视角与代码质量两维各一轮第三方代理评审（不得自我审查代替），发现先核实真实性再处置，
循环到无Medium及以上新发现；Low/Info当版顺手修。

- [ ] **Step 4: roadmap与文档索引收口**

按Files列改roadmap与`docs/dev/README.md`（分hunk暂存），提交：

```bash
git add docs/roadmap.md
git commit -m "docs(roadmap): close out the v0.13.14d multi-module package split"
```
`docs/dev/README.md`用`git apply --cached temp/readme_mine.diff`式分hunk暂存后并入同一提交或
紧随提交，提交前`git diff --cached docs/dev/README.md`核对只含自己的行。

- [ ] **Step 5: 交付报告**

向用户汇报：验收1–9逐条实测结果与门禁批次判决行、拆分后两文件行数（约2080/375）、
语料23枚迁移清单、D-9补注原文、手册与包清单同步点、CHANGELOG/VERSION/SYNC_BASELINE落点；
**推送、tag、Release制品与d:/dev/nlang本地部署等用户确认后再做**（发布时一次做完）。

---

## 计划阶段决策补记（已同步进spec修订记录）

1. **D-9落地形态＝独立补注行**，不拼接主诊断文案：既有同族机制
   `MaybeLogPackageHint`/`MaybeLogModuleHint`就是「原诊断之后另起一行`(note: ...)`」，
   本版沿用。收益：miss原文的既有逐字钉位即使落在命中分支也不会被改写。函数miss文案
   `The function "X" does not exist or is not accessible.`用户可见钉位实测18处、分布在6枚文件
   （`tests/e2e/manifest.txt`三行期望stderr、`test_module_import.cpp`十一处、`test_threads.cpp`、
   `err_refbind_return_method_value.txt`、`interface_private_member.n`各一处，加手册`04-types/class.md`一处）；
   类型miss文案`Type 'X' is not a member of package 'P'.`实测12处、分布在5枚文件
   （`manifest.txt`三处、`test_module_import.cpp`六处、`test_module_var.cpp`一处，加手册
   `03-program-structure/packages.md`与`04-types/class.md`各一处）；两形都在补注行之外、不会被改写，
   D-9的防误伤约束由结构保证而非靠分支纪律；spec「在诊断追加补救句」按此实现。
   上述两处计数的增量来自本版D-9用例：它们逐字钉的是「miss行＋补注行」这一对（`noteFollowsVerbatim`），
   故miss字面在新增用例里再出现一遍（函数面＋5处、类型面＋4处），既有的13处/8处一字未动。
   新增的四条补注文案（未获准与已获准两栏各配唯一命中形与多命中形）本身也是用户可见文案，
   Task 4 Step 2的八条用例**逐字整行**钉它们，不留「含义相同即可」的余地。
2. **`docs/dev/stdlib_public_surface.md`同时补web三子模块小节**：该清单停在0.13.8审计，
   web拆分已留下同类漂移，与packages.md的web行漂移同批当版修，不新开条目。
3. **e2e子集用`NLANG_E2E_MANIFEST`临时清单**而非全量清单：T0的e2e族选择器同源
   （`^(stdlib_http_|stdlib_web_|http_)`），临时清单是派生物，不入库。
4. **qtest族（`module_import_tests`/`import_parse_tests`）的构建与ctest腿一律指IDE树**
   `F:/nlang-builds/dev/build-ide`：实测该树`ctest --show-only -C Debug`在册201条、master树
   （`NLANG_BUILD_IDE=OFF`）167条，差的34条全是IDE专用，含这两族；跑在master树则`-R`打空、
   零匹配仍rc=0，红绿都观察不到（Task 2 Step 8、Task 4 Step 3/5的换树腿由此定）。T0的保守回退
   只跑`--master-tree`，**不构成**这两族的兜底——这是`docs/dev/gate_timing_design.md:345`已登记的
   「Qt族映射盲区」的本版处置面。
5. **Task 2的npkg哈希对拍不排除`http.npkg`**：Task 2时刻拆包未发生、ncc未动，`http.npkg`输入
   一字未变，13枚全比才是「通用arm逐字节复现web专用arm产物」的完整钉；只有Task 6 Step 1的收口
   对拍才两侧都剔掉它（那里它是本版唯一应变更的包）。
6. **`tools/test_impact.py`的`tests/**`臂当版修**（Task 2 Step 9）：它把exe目标名当ctest条目名，
   实测只改测试文件的T0轮单测腿选零条目、ctest零匹配返回0、判决行仍`PASS`，＝本版的T0腿会把
   红静默吞掉。修法取剥`test_`前缀（条目命名不统一：`stabilize_copy_tests`带后缀、`stdlib_layout`
   不带），并把`test_tests_file_selects_own_test`那条钉错值的期望同批改对。代价：核心子串可能
   多选中同族条目，方向保守，可接受。
7. **ctest腿"选空即红"的守卫本版不做**：给每条ctest腿加「`--show-only`计数为0即判红」的守卫
   需要每腿都携带自己的条目全集与所在树（同一族在不同树在册状态不同，见上条），属门禁工具链的
   通用改造而非本版拆包所需；本版以「换树＋点名条目＋实测该条目在该树在册」三件套替代，并把它
   登记为门禁线的既有待办（与`gate_timing_design.md:345`同源处置）。
8. **install-layout与README的裸计数句同批改**：`install-layout.md`的「十四个运行期库单元」与
   `README*`的源码形态句`stdlib/*.n`都在web拆分时就已失实（实测`stdlib/web/`有三枚子模块源码，
   运行期单元现17枚、拆后18枚），且清单守卫的两种正则只钉「N个(标准)包」形状、管不到它们。
   按「中级以下当版修复」并入Task 5：数字与「包/packages」紧邻、因而在守卫射程内的「十四个包」类
   说法受CI钉住；数字与「包」之间隔着限定语、守卫够不到的「十三个（领域）包」类说法也不动，理由
   只是档案数没变、靠本批自检与人工核对；真正要改的是射程外那两句——它们改成不会随下次拆包再
   失实的说法。
