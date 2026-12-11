# v0.13.18 标准库多模块包拆分与同包可见性实施计划

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development (recommended) or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**目标：** 按已冻结的spec把七个超500行的stdlib源文件拆成点分多模块包，同时把顶层`protected`放宽到同包兄弟模块，公开面净减少、模块级引用无环、全部守卫与手册同步落地。

**架构：** 阶段一铺工具面（守卫扩臂、布局检查器、打包深度），阶段二落语言面（四个判定点同批改＋诊断文案分叉＋手册四处），阶段三按json→net→web→web/form→regex→http→tensor逐包拆分，每包一个收尾批次；版本收尾统一做文档、roadmap与全量验证。

**技术栈：** C++17编译器（判定面在`src/compiler/`）、CMake打包（`CMakeLists.txt`stdlib段）、Python守卫与检查工具（`tools/`）、Qt测试（`tests/test_compiler/`）。

**Spec：** `docs/dev/stdlib_module_split_design.md`（三轮独立评审收敛，裁定D-1～D-8与逐包目标形态都在其中；本计划与其冲突时以spec为准，计划只在spec未覆盖处补充执行细节）。

## 全局约束

- **不向下兼容**：旧限定拼写不留过渡别名（既定原则）；漏改的调用点由not-found候选提示指路。
- **每包一个收尾批次，不跨包混拆**：诊断前缀改写、语料重钉、手册引用三处同批提交（spec风险表最后一条）。
- **语料限定形改写规则**（spec 2.7节准入表与四·tensor条示例给出的机械规则）：旧限定形一律改写为「包名＋模块路径＋成员名」的新限定形（`json.parse(...)`→`json.parse.parse(...)`、`web.App`→`web.app.App`、`tensor.relu(...)`→`tensor.kernel.relu(...)`）；补精确子模块导入后裸形同样可用，但本波语料与手册统一采用新限定形，不混用。搬出包根的类名经通配导入仍可用裸形，旧限定形照常改写。
- **交付顺位固定**：阶段一（Task 1～3，无语言面风险）→阶段二（Task 4，语言面）→阶段三（Task 5～11逐包，spec「交付阶段与顺位」定序）→收尾（Task 12）。
- **手册同步是每个任务的完成定义的一部分**：涉及手册的任务当场改（中英成对），不攒到版本收尾；改手册页立即跑页级风格单测与snippet审计。
- **roadmap与master分支同步**（用户指示2026-12-09）：本会话dev侧每次修改`docs/roadmap.md`之前，先取master分支的`docs/roadmap.md`现值比对（master线会话在v0.13.19期间也会改它）；master侧若有新改动先并入dev侧文件再叠加本侧改动，版本收尾时再做一次镜像提交。两线roadmap不得分叉出会撞车的冲突块。
- **VERSION与CHANGELOG在收尾任务一次提升**（次版本v0.13.18，中英CHANGELOG成对）；中间任务不提升。
- **提交纪律**：注释英文、提交信息英文Conventional Commits风格、只落本地提交；推送/合并/发布留用户授权。`git add`逐文件点名，不整树暂存。
- **门禁策略**（AGENTS既定）：每任务收尾只跑影响映射选出的Debug层（受影响单测族＋受影响e2e族）；收尾批次（Task 12）跑ASan、IDE树全量ctest、全量e2e、慢测试、手册五腿。编译器或预置包变更后复跑语料前必须重打该树stdlib包（`nlang_stdlib_package`目标）。
- **命名**：新文件头部注释`/*--- ... ---*/`；magic number定义常量；`nlang::`命名空间。
- **行号锚点是2026-12-09快照**：计划与spec引用的行号随v0.13.17合并已发生漂移（第三轮评审报告Info-3逐项核过）；施工时以内容锚点（函数名、句子原文、正则原文）定位，行号只对不上号不等于内容缺失；各包Step 1的当日复跑同时刷新本任务用到的行号。
- **计数一律标注口径**：spec 2.6节是「importer文件数」口径，普查工具`stdlib_split_census.py`是「迁移面（真正点名移出名的文件）」口径，runner按名glob又是一档，三者互不相等是常态；任何执行与验收以当日census清单为准，引用他数必须注明口径。

## 评审关注点

评审人重点核对以下五类「spec暗示了但没有任何任务的测试钉住它」的失败形态；每行末尾标注承载它的任务：

1. **四个判定点改漏一处**→可达性已放宽而候选名单或裸名面说明仍按旧规则走（少改门＝放宽不生效，少改提示咽喉`MaybeLogVisibilityHint`＝包外消费者加了属主导入再裸点`protected`名落进静默not-found或收到无效的「加一条import」建议，少改候选臂＝同包用户看到「没有这个名字」）。②`IsBareVisible`是通道谓词、核查零改动也属本类（N3）。承载：Task 4的四臂单元测试＋分层行为臂逐点钉。
2. **同包放宽意外放行包外访问**：包外消费者对`protected`名在限定、裸名、通配三条拼写上必须全部仍被拒绝，且裸名侧得到按访问者分叉的具名说明而不是「加一条import」。承载：Task 4的否定形测试（含通配裸名否定形，该形今天测试里不存在，spec验收5实测）。
3. **D-8四处位置缺一处**→新鲜度守卫看不见嵌套新文件（假红假绿家族）。承载：Task 3的两处Python镜像自测各加嵌套stub形态，Task 8端到端证明。
4. **诊断前缀、语料钉文、手册引用三者只改其一或其二**→e2e整句不等的当场判红，失败信息难定位。承载：每包任务的「三处同批」步骤＋普查脚本对账归零。
5. **封顶基线与拆后值一次落点**→「只准降」承诺没有被两次测量夹住，回长抓不到现行。承载：Task 1先登记拆分前实测值，每包收尾批再下调（Task 5～11各一步）。
6. **名字搬出包根后，编译器内写死包根字面串的消费点跟着失效**→数组运算符`a + b`的下沉在`ExprResolverArrayOps.cpp:262/:332`两处写死`"tensor"`（2026-12-09计划评审F3实测：全编译器仅此一簇写死消费点），内核出根后`import tensor;`过闸但候选空、`import tensor.kernel;`候选在而闸不过，两种拼写全灭且e2e按「the tensor package exposes no "add"」整面红。承载：Task 11（单元面三导入形态各一臂钉准入与候选＋op_*纯裸运算符与包根留驻名群零改写仍绿作端到端回归钉，N1两群制）。

## 任务依赖

- Task 1、2、3互不依赖，可任意顺序（同属阶段一）。
- Task 4依赖Task 2的普查脚本（迁移清单对账）与布局检查器（真树验证）不成立——只依赖自身；但Task 5～11都依赖Task 1（守卫封顶已在位）、Task 2（每包收尾跑布局检查器真树模式）、Task 4（net起需要同包档位；json不实际使用同包可见名，仍按spec顺位排在Task 4之后保持批次语义一致）。
- Task 8（web/form）依赖Task 3（D-8嵌套深度）与Task 7（web包拆分先落`web/session.n`，`hexEncode`新落点就位）。
- Task 7依赖Task 4（`hexEncode`降同包可见需要档位）。
- Task 6、11依赖Task 4之外还各自改宿主注册ns（D-6）。
- Task 12依赖全部。

---

## Task 1: 500行守卫扩臂到stdlib与封顶基线（spec D-4）

**Files:**
- Modify: `tools/source_size_guard/check_source_size.py`（扫描面函数`scanned_files`，:60-73）
- Modify: `tools/source_size_guard/allowlist.json`
- Test: `tools/source_size_guard/check_source_size_test.py`

**Interfaces:**
- Produces: 守卫把`stdlib/*.n`与`stdlib/*/*.n`纳入文件长度规则（500行，只施文件面，函数面规则不适用于`.n`）；`allowlist.json`条目新增可选字段`"maxLines"`（整数，语义＝该文件只准降不准升的封顶）；七个超标文件各得一条基线条目。

- [ ] **Step 1: 写失败测试（TDD红）**

在`check_source_size_test.py`新增四个测试（沿用该文件既有的临时仓库桩形态）：

```python
def test_stdlib_source_files_are_scanned():
    #stdlib/*.n and stdlib/*/*.n join the file-length rule; a .n file
    #never trips the function-span rule (member functions spanning
    #hundreds of lines are normal there).
def test_max_lines_cap_pins_a_file_even_under_the_default_cap():
    #an allowlist entry with "maxLines": 400 reds a 450-line file that
    #the 500-line rule alone would pass: the cap is only-ever-downward.
def test_max_lines_cap_below_current_length_is_a_finding():
    #a 600-line file whose entry says maxLines=500 is a finding naming
    #both numbers.
def test_stdlib_corpus_files_are_not_scanned():
    #tests/e2e/*.n stays outside the sweep: corpus length is a property
    #of the test's content, not maintainability debt.
```

- [ ] **Step 2: 跑测试确认失败**

Run: `D:/dev/miniconda3/envs/py313/python.exe -m pytest tools/source_size_guard/check_source_size_test.py -k "stdlib or max_lines" -v`
Expected: 新增测试FAIL（扫描面不含stdlib；`maxLines`字段不识别）。

- [ ] **Step 3: 最小实现**

`scanned_files`追加一段（`tools/`段之后）：遍历`stdlib/*.n`与`stdlib/*/*.n`两个glob（与`tools/gate_freshness.py:179`的`STDLIB_SOURCE_PATTERNS`同形），只进`check_file`的文件长度分支。实现方式：`check_file`（:120）已按后缀区分函数面（`the function-span rule for C++ only`），确认`.n`路径落入「只文件面」分支即可，必要时在`function_spans`调用处加后缀守卫。`maxLines`解析：条目可选字段，`check_file`在文件长度判定处先取条目的`maxLines`（无则500），超帽即报，报文含两个数字。

- [ ] **Step 4: 跑测试确认通过**

Run: 同Step 2。
Expected: 全部PASS，且既有测试不破。

- [ ] **Step 5: 登记七个基线条目并全量自测**

先实测当前行数（守卫口径`splitlines()`，2026-12-09实测）：`json.n` 726、`http.n` 2106、`regex.n` 2024、`web.n` 1576、`net.n` 803、`tensor.n` 530、`web/form.n` 1154（spec勘察期的2073/1529/1161已漂移，以本次实测为准；每包任务开工时重测再校）。`allowlist.json`追加七条：

```json
  {"path": "stdlib/http.n", "maxLines": 2106, "reason": "pre-split baseline cap (v0.13.18): only-ever-downward; lowered when the http split lands"},
  {"path": "stdlib/web.n", "maxLines": 1576, "reason": "pre-split baseline cap (v0.13.18), lowered when the web split lands"},
  {"path": "stdlib/web/form.n", "maxLines": 1154, "reason": "pre-split baseline cap (v0.13.18), lowered when the web/form split lands"},
  {"path": "stdlib/regex.n", "maxLines": 2024, "reason": "pre-split baseline cap (v0.13.18), lowered when the regex split lands"},
  {"path": "stdlib/net.n", "maxLines": 803, "reason": "pre-split baseline cap (v0.13.18), lowered when the net split lands"},
  {"path": "stdlib/json.n", "maxLines": 726, "reason": "pre-split baseline cap (v0.13.18), lowered when the json split lands"},
  {"path": "stdlib/tensor.n", "maxLines": 530, "reason": "pre-split baseline cap (v0.13.18), lowered when the tensor split lands"}
```

注意：这些条目本身就超过500行，若无`maxLines`支持，守卫扩臂当场全红——`maxLines`与扫描扩臂必须同一提交落地。

Run: `D:/dev/miniconda3/envs/py313/python.exe -m pytest tools/source_size_guard/check_source_size_test.py -v`（全量）＋对真树跑一次`tools/source_size_guard/check_source_size.py`确认零发现（七个条目正好盖住七个超标文件，其余stdlib文件都在500内）。
Expected: 自测全PASS；真树扫描零发现。

- [ ] **Step 6: 提交**

```bash
git add tools/source_size_guard/check_source_size.py tools/source_size_guard/allowlist.json tools/source_size_guard/check_source_size_test.py
git commit -m "feat(guard): extend the source-size guard to stdlib sources with only-ever-downward caps"
```

---

## Task 2: 布局检查器与拆分普查工具落`tools/`（spec D-5＋普查仪器）

**Files:**
- Create: `tools/stdlib_module_layout.py`（自`temp/t10_layout.py`提升，281行）
- Create: `tools/stdlib_module_layout_test.py`
- Create: `tools/stdlib_split_census.py`（合并`temp/t15_import_census.py`与`temp/t36_corpus_lists.py`的口径：计数＋逐文件枚举＋迁移面清单）
- Create: `tools/stdlib_split_census_test.py`
- Modify: `temp/t10_layouts.json`→复制为`tools/stdlib_split_layouts.json`（布局数据真源，json/net两条OK布局随包拆分逐步替换为真树形态）

**Interfaces:**
- Produces:
  - `tools/stdlib_module_layout.py`三模式：`--regions <files>`（区域清单）、`--layout <json> [names]`（提议划分四条件判定）、`--tree --root stdlib`（**新增**真树模式：遍历stdlib全部`.n`，按import语句导模块引用图，断言无环∧各文件≤500行∧无跨文件同名顶层遮蔽；每包收尾批与收尾批次跑的就是这个模式）。
  - `tools/stdlib_split_census.py`：`--package <pkg>`逐文件列出迁移面（导入形态＋限定形计数＋裸名清单），无参数时打全部七包的计数表；完成判据＝迁移面归零。

- [ ] **Step 1: 写失败测试**

`stdlib_module_layout_test.py`：用`temp/t10_layouts.json`的json与net两条布局对真文件跑`--layout`，断言`VERDICT: OK`输出与行数（json=375/352、net=437/185/182——布局检查器`split("\n")`口径）；用`json_no_breaks`布局断言`NOT SPLITTABLE`且报环。另加真树模式的stub树测试：三文件两模块无环判过、四文件成环判红、600行文件判红、两文件同顶层名判红。
`stdlib_split_census_test.py`：stub树（临时目录里两组`*.n`）断言计数与枚举行（限定形/字符串内限定形/裸名三分列）。

- [ ] **Step 2: 跑测试确认失败**

Run: `D:/dev/miniconda3/envs/py313/python.exe -m pytest tools/stdlib_module_layout_test.py tools/stdlib_split_census_test.py -v`
Expected: FAIL（模块不存在）。

- [ ] **Step 3: 实现**

提升`temp/t10_layout.py`为`tools/stdlib_module_layout.py`：保留`--regions`/`--layout`与按名归组的已修形态；新增`--tree`模式（import行正则复用census的`IMPORT`形态；模块路径＝相对stdlib根的点分路径；环判定复用`stdlib_module_graph.strong_components`；同名遮蔽＝两个不同文件声明同一顶层名）。`--layout`读`tools/stdlib_split_layouts.json`。提升时把`temp/t10_layout.py:41`的`LINE_CAP`与守卫的500对齐注释。`stdlib_split_census.py`按上文口径实现（七包移动名清单从`tools/stdlib_split_layouts.json`的`moves`读，web.form的导入准入含祖先通配`web.*`）。

- [ ] **Step 4: 跑测试确认通过**

Run: 同Step 2，再加`--tree`对当前真树跑一遍（现状五个既有子模块文件都在500内、无环、无同名——`stdlib/web/`三文件＋`stdlib/http/`一文件）。
Expected: 全PASS；真树模式对现树判过。

- [ ] **Step 5: 提交**

```bash
git add tools/stdlib_module_layout.py tools/stdlib_module_layout_test.py tools/stdlib_split_census.py tools/stdlib_split_census_test.py tools/stdlib_split_layouts.json
git commit -m "feat(tools): promote the stdlib layout checker and split census into tools"
```

---

## Task 3: 标准库打包深度递归（spec D-8，四处位置同批）

**Files:**
- Modify: `CMakeLists.txt:330-331`（子模块glob）与`:339-347`（落点与nproj登记）
- Modify: `tools/gate_freshness.py:179`（`STDLIB_SOURCE_PATTERNS`）
- Modify: `tests/e2e/run_e2e_tests.py:407`（同对pattern的内联副本）
- Test: `tools/gate_freshness_package_test.py`与`tests/e2e/test_runner_package_guard.py`（两处Python镜像各加嵌套stub形态——runner侧既有桩全部是一层的`make_repo_with_submodule`（`stdlib/<unit>/<submodule>.n`），扩pattern前后都不红，故第四处必须新写二层桩才有失败先行）

**Interfaces:**
- Produces: `stdlib/<unit>/<sub>/…/<name>.n`任意深度的文件按「相对stdlib根的点分路径」进包：glob收全深度、nproj登记相对路径（`web/form/body.n`）、落点保持相对目录；两处新鲜度镜像的pattern加`"stdlib/*/*/*.n"`。

- [ ] **Step 1: 写失败测试（两处镜像各写，TDD红）**

`gate_freshness_package_test.py`新增（沿用该文件stub树形态）：

```python
def test_two_levels_deep_submodule_matches_the_stdlib_sweep():
    #stdlib/web/form/body.n is a package source today (D-8 recursive
    #packaging): the freshness sweep must see it, and a stale one reds.
def test_deep_submodule_copy_keeps_its_relative_path():
    #the tree copy of stdlib/web/form/body.n lands at <tree>/stdlib/web/form/body.n
```

`tests/e2e/test_runner_package_guard.py`镜像新增两个二层桩测试（给`make_repo_with_submodule`加一层深度参数或另立`make_repo_with_nested_submodule`桩，造`stdlib/web/form/body.n`形态）：

```python
def test_nested_stdlib_source_stale_reds_the_runner_guard():
    #stdlib/web/form/body.n two levels deep: editing it past the npkg
    #timestamp must red the runner's inline freshness guard (D-8's fourth
    #location) — today's one-level stubs never see this depth.
def test_nested_stdlib_source_fresh_passes_the_runner_guard():
    #same tree, package rebuilt: the guard passes and the corpus runs.
```

- [ ] **Step 2: 跑测试确认失败**

Run: `D:/dev/miniconda3/envs/py313/python.exe -m pytest tools/gate_freshness_package_test.py -k deep -v`＋`PYTHONPATH="$PWD/tools:$PWD/tests/e2e" D:/dev/miniconda3/envs/py313/python.exe -I -m pytest tests/e2e/test_runner_package_guard.py -k nested -v`
Expected: FAIL（pattern不收二层；落点规则压回一层；runner守卫对二层桩无判决）。

- [ ] **Step 3: 实现**

四处同批：
1. `CMakeLists.txt:330-331`：`file(GLOB stdlib/<unit>/*.n)`改`file(GLOB_RECURSE stdlib/<unit>/*.n)`（`CONFIGURE_DEPENDS`保留）；
2. `CMakeLists.txt:339-347`：落点由`${NLANG_STDLIB_BUILD_DIR}/${unit}/${name}`改为按相对stdlib根的路径（`file(RELATIVE_PATH rel "${PROJECT_SOURCE_DIR}/stdlib" "${submodule}")`），先`make_directory`其父目录再`copy_if_different`；nproj登记`<File path="${rel}"/>`；
3. `tools/gate_freshness.py:179`：`STDLIB_SOURCE_PATTERNS = ("stdlib/*.n", "stdlib/*/*.n", "stdlib/*/*/*.n")`（三段够本波七包最深形态；注释注明与CMake glob的对应关系）；
4. `tests/e2e/run_e2e_tests.py:407`：同上三段。

`tools/test_families.txt`不需要新条目（`fnmatch`的`*`跨分隔符，spec 2.8节实测）；`tools/gate_freshness_test.py`的docstring若提到pattern形状则同步一句。

- [ ] **Step 4: 跑测试确认通过＋重配置验证**

Run: Step 2的两条命令全绿；随后三棵构型树裸configure（`cmake -S . -B build-dev`等，纯configure零编译——glob改了`CONFIGURE_DEPENDS`会触发重configure）并重建`nlang_stdlib_package`目标，检查`build-dev/stdlib/web.nproj`仍只含既有三个子模块（现树尚无二层文件，nproj内容不变即无回归）。
Expected: 自测全绿；包目标重建成功、nproj无变化。

- [ ] **Step 5: 提交**

```bash
git add CMakeLists.txt tools/gate_freshness.py tests/e2e/run_e2e_tests.py tools/gate_freshness_package_test.py tests/e2e/test_runner_package_guard.py
git commit -m "feat(build): recursive stdlib packaging depth with relative-path registration"
```

---

## Task 4: 顶层`protected`放宽到同包（spec D-2，四判定点＋诊断分叉＋手册四处＋验收债）

**Files:**
- Modify: `src/compiler/builder/ModuleRegistry.h`（新增`SamePackage`；`ForeignNamespaceAccessDenied`声明不变）
- Modify: `src/compiler/builder/ModuleRegistry.cpp:444-461`（判定点①）
- Modify: `src/compiler/builder/ExprResolverMemberFields.cpp:346-364`（判定点②`IsBareVisible`）与`:441-487`（`MaybeLogVisibilityHint`文案分叉）
- Modify: `src/compiler/BuildEnvironment.h`（`SubModulesDeclaringMember`扩参）
- Modify: `src/compiler/BuildEnvironment.cpp:168-356`（判定点③④：`OwnRangePubliclyDeclares`/`ImageDeclaresMember`/`ProbeMemberTableSubtree`/`ProbeLibrarySubtree`/合并入口）
- Modify: `src/compiler/builder/ExprResolverStdLib.cpp:309-343`（调用点传accessorModule）
- Modify(核查): `src/compiler/builder/ExprResolverPackageAdmission.cpp:263`（函数面限定落空的not-found候选发射点——若不读访问档位，须按「同包广告、包外沉默」同一承诺分叉；以Step 1的函数限定形两臂测试判定是否要改）
- Modify: `src/langservice/SymbolIndex.cpp`（声明面补类型头识别——源码臂类型候选欠账；＋函数声明续行拼接——声明写法面缺口，I1/roadmap:241交付物）与`include/nlang/langservice/SymbolIndex.h:59`（`SymbolInfo`加kind）
- Modify: `docs/user_manual/zh|en/specification/04-types/class.md`、`07-functions/index.md`、`03-program-structure/packages.md`、`03-program-structure/index.md`、`03-program-structure/declarations.md`（§3.8通配行补类型例外，与§3.9.3对齐）
- Test: `tests/test_compiler/test_module_import.cpp`（四臂＋候选臂＋裸名臂）、`tests/test_langservice/test_symbol_index.cpp`（类型记录）

**Interfaces:**
- Consumes: `ModuleRegistry::ModulePathOf(uint32_t)`（ModuleRegistry.h:162）、`OwnerOf(const SnField&)`（:265）、`FA_Public/FA_Protected/FA_Private/FA_Default`层级常量。
- Produces:
  - `bool ModuleRegistry::SamePackage(uint32_t moduleA, uint32_t moduleB) const`——两条模块路径按点分段的**首段（所属包根）相同**即同包（spec D-2裁决1的2026-12-09精确化）：`net.tcp`与`net.udp`同包、`web.form`与`web.form.body`同包、`web.session`与`web.form.multipart`同包（Task 8点名的D-2第一个真实用例就落在这条跨枝形态上，「真前缀∨去尾段相等」的两条款形式化覆盖不了它，评审F1）；按完整段比较不按字符串前缀——`net`与`network.x`不同包；单段模块自身即包根（`web`与`web.app`同包）；任一为`NO_OWNER`判否。字符串版本`static bool SamePackagePaths(const std::string&, const std::string&)`供候选臂对字符串候选直接用。
  - `SubModulesDeclaringMember(const std::string &packagePath, const std::string &memberName, uint32_t accessorModule)`——第三个参数是发起查询的消费方模块下标（`NO_OWNER`＝无同包放宽）。

**语义基准（实现与测试共同依据）：**
- 同包判定按spec D-2裁决1（2026-12-09精确化版）：首段（所属包根）相同。`protected`对同包兄弟模块可见＝「两模块路径按点分段的首段相同」；包外（首段不同）一律不可见。`private`不变（本模块独享），`public`不变。
- 可见性只管放行：精确导入闸、同目录裸名池、通配不灌裸名池这三条现有机制一字不动（spec D-2裁决2）。
- 四判定点同批同源（spec 2.8节）：①③④加提示咽喉`MaybeLogVisibilityHint`是本批改动位；②`IsBareVisible`零改动（N3，档位与通道分层），其分层行为由Step 1裸名臂钉住；少一处即为实现缺陷。

- [ ] **Step 1: 写失败测试（单元面，先红）**

`test_module_import.cpp`扩展（承载位置＝spec D-2配套裁决：制品臂用`buildPrivateMemberPackage`（:403-431）的`protected`变体，源码臂用库源码目录形态）：

1. **夹具**：新增`buildProtectedMemberPackage(pkgOut)`——照`buildPrivateMemberPackage`的pv/pv/inner形态，`pv/inner.n`声明`protected class PGuard`、`protected int pmake()`、`protected int secret;`（模块变量，M5）以及public对照名；另加第二个同包子模块`pv/peer.n`（消费方角色）、第三个跨枝孙模块`pv/peer/deep.n`（消费方角色，声明`import pv.inner;`——它按首段与`pv.inner`同包而按「真前缀∨去尾段」不同包，F1的判别臂；**TU目录钉死**在`pv/peer/`，与属主`pv/`不同目录，其裸名路只走精确导入通道而不走同目录裸名池——Info-5：不钉目录则同目录池与精确导入不可分辨）、一枚**零导入对照TU**`pv/peer/deep2.n`（同目录孙模块，不声明任何import，Step 1第3条的N3第四通道对照臂用）与`buildProtectedMemberPackageWithConsumer`变体（消费方TU声明`import pv.inner;`后使用`PGuard`/`pmake`）。包外否定夹具的包根用不同首段（如`qv/`、`network/`），并加一枚**字符串前缀陷阱**：包`network`的消费方对包`net`的`protected`名——按完整段必须判包外（`SamePackagePaths("net.tcp","network.x")`为假、`("web","web.app")`与`("web.form.multipart","web.session")`为真）。源码臂夹具：散装目录`pvsrc/pv.n`＋`pvsrc/pv/inner.n`（protected声明）＋消费TU。
2. **限定名四臂**（改既有`qualifiedPrivateTypeMissWithSubmoduleImportedStaysSilent`，:1944——拆成两臂）：
   - `qualifiedProtectedTypeAdvertisedToSamePackageConsumer`：同包消费方写包限定形`pv.PGuard`未导入inner→构建失败且not-found提示把`pv.inner`列为候选；
   - `qualifiedProtectedTypeSilentToOutsideConsumer`：包外消费方同一拼写→不得列出候选（保持现句沉默或标准诊断，逐现句钉）；
   - 函数限定形两臂同形（`pmake`），源码臂与制品臂各跑一遍（制品形态与散装源码形态两套夹具）；
   - **跨枝判别臂**（F1）：`pv/peer/deep.n`（二层孙模块）对`pv.inner`的`PGuard`/`pmake`限定形候选广告判绿——两条款旧定义下此臂必红，新定义下必绿，即边界修正的回归钉；
   - **限定名臂无整句钉**（N4）：限定名not-found路径（`ReportQualifiedCalleeMiss`→`MaybeLogSubmoduleHint`）只发候选清单、从不发两槽具名句——两槽整句的钉统一由第3条裸名臂的`bareProtectedNameOutsidePackageGetsNamedExplanation`承载（该句唯一发射点是裸名路径的`MaybeLogVisibilityHint`）；
3. **裸名臂**：
   - `bareProtectedNameVisibleToSamePackageSiblingAfterImport`：同包兄弟`import pv.inner;`后裸用`pmake()`判绿（精确导入＋同包档位）；同目录变体（同目录裸名池臂，spec D-2裁决2）判绿；**跨枝判别变体**（F1，N3修正）消费TU`pv/peer/deep.n`（孙模块、与属主不同目录，裸名只经精确导入通道）声明`import pv.inner;`（导入属主本身）后裸用`pmake()`判绿——旧档位定义下（`pv.peer.deep`对`pv.inner`既非真前缀亦非去尾段相等）此臂必红、首段规则下必绿，是F1边界修正的裸名面回归钉；**零通道对照变体**（N3）同位消费方只声明`import pv.peer.deep;`（未导入属主）再裸用`pmake()`仍须判红——钉「同包而无通道不放行」，防第四条准入通道回归（第2轮评审前的旧写法预期此形判绿，等于把无通道放行钉成规格，作废）；
   - `bareProtectedNameOutsidePackageGetsNamedExplanation`：包外消费方裸点`protected`名→得到具名说明，**断言整句**（见Step 3第5条的两槽模板）且不得出现`Add an explicit import`；**属主精确导入变体**（N3）：包外消费方`import`属主模块（通道已开）后裸点`protected`名仍判拒且得到同一两槽句、不带导入建议——通道放行而①拒正是提示必须具名的场景；整句断言同时钉**两槽取值**（M4/N4）：模块槽为完整模块路径、包槽为**首段**（`pv.inner`案例读包`pv`，`net.tcp`案例读包`net`，不得把模块名当包名念）；同臂加一枚**字符串前缀陷阱**（F1边界否定形）：包`network`的消费方对包`net`的`protected`名仍判包外拒；
   - `wildcardImportDoesNotAdmitProtectedFreeFunctionBareName`：包外消费方`import pv.*;`后裸用`pmake()`仍判红（钉住D-2不翻绿通配裸名——今天无测试覆盖此形，spec验收5实测）；
   - `moduleVarProtectedBareReadBySamePackageSibling`（M5）：`pv/inner.n`的`protected int secret;`，同包兄弟精确导入后裸读判绿、包外裸读判拒（无导入与属主精确导入两形都拒——N3：模块变量面走通道＋`AccessAdmitted`，通道开不抬档位，与函数面同源）——`FindCrossUnitModuleVarField`经判定点①自动受益须有钉，不能只靠「自动一致」断言。
4. **D5.7两笔债**：`tests/e2e/xacc_fn_private/`拆成`xacc_fn_private_qualified/`与`xacc_fn_private_unqualified/`两枚语料目录（各自只含一条诊断形态），新增`xacc_protected_same_package_qualified/`与`xacc_protected_same_package_unqualified/`两枚（同包两形）；端到端测试运行器按目录自动发现用例（既有xacc用例不在runner内按名引用），新目录建好即入扫描，复跑确认四枚都在结果清单。
5. **符号索引类型记录与声明写法面**：`test_symbol_index.cpp`新增类型头识别测试（`protected class PGuard`记录为type＋Protected档位；函数记录不变）；并补**声明写法面三形**测试（I1，roadmap:241登记交付物）：紧凑一行体`int f(int a) { return a; }`、`{`另起一行、参数表折行三种非标准写法的声明都要进候选（含`protected`档位记录），包外消费方对这三形仍沉默——对应Step 3第4条的续行拼接实现。

- [ ] **Step 2: 跑测试确认失败**

Run: `ctest --test-dir build-dev -C Debug -R "module_import|symbol_index" --output-on-failure`（新增测试编译失败或断言失败即红，符合预期）
Expected: 分臂记账——**新增的行为变更臂**（同包限定广告、同包裸名、跨枝判别、具名说明、属主精确导入后的具名说明、通配否定、模块变量裸读、声明写法面三形）全FAIL（语义未实现）；**现状钉住臂**（包外限定沉默、包外裸名现句、零通道对照形判红、private不变、字符串前缀陷阱判包外）在改前即绿、改后仍须绿。既有`qualifiedPrivateTypeMissWithSubmoduleImportedStaysSilent`已在Step 1拆成两臂，该名不再存在——包外臂今天即绿（现行扁平规则本就拒绝protected并沉默），不是红先行。

- [ ] **Step 3: 实现（①③④加提示咽喉同批，②零改动核查，一提交内完成）**

1. **判定点①**`ForeignNamespaceAccessDenied`（ModuleRegistry.cpp:444-461）：现`return member.AccessType() != FA_Public;`改为——

```cpp
const FieldAccessType access = member.AccessType();
if (access == FA_Public)
    return false;
if (access == FA_Protected
    && SamePackage(OwnerOf(member), accessorModule))
    return false;   //D-2: top-level protected admits same-package siblings
return true;
```

（`NO_OWNER`消费方在`SamePackage`内判否；类成员的父链逃逸分支**代码**保持在原位——放宽只对命名空间级成员成立，类成员保持几何规则；该分支旁`:453-459`描述扁平规则的注释随新语义改写，见第6条。）

2. **判定点②**`IsBareVisible`（ExprResolverMemberFields.cpp:346-364）：**零改动**（N3，spec 2.8节2026-12-09第2轮勘误）。它是通道谓词（四条放行分支：无主／同模块／精确导入／同目录池，没有一条看档位），而解析入口天然先进门再走通道（`ExprResolverInvokeMatch.cpp:71-73`先判`AccessAdmitted`后询通道；`FindCrossUnitModuleVarField` :387-391同样通道之后还要过`AccessAdmitted`），所以①放宽后，D-2裁决2承诺的两种裸名可用形态——「经属主精确导入后」与「经同目录裸名池」——不改②一字自动判绿。第1轮计划的「四条分支后追加同包protected放行」思路作废：追加臂等于造出第四条无导入、无目录的通道，会（a）档位倒挂（无通道时`protected`裸可达而`public`反而不可达）、（b）函数与模块变量两面分裂（模块变量臂没有该分支）、（c）让Task 7的`hexEncode`降档与Task 8的`multipart.n`补`import web.session;`要求失去守卫（stdlib整单元编译，`stdlib/web/`与`stdlib/web/form/`不同目录，漏写导入仍被同包规则放行则语料照样全绿，证不了那条导入承诺）。分层行为由Step 1裸名臂钉：同包＋导入属主＝绿、同包＋无导入异目录＝现句（import建议有效）、包外（无论是否导入属主）＝红＋两槽句。
   裸名面真正要改的是`MaybeLogVisibilityHint`的候选过滤（同文件:455-460）：过滤lambda从`return IsBareVisible(func, curModule);`改为——

```cpp
if (!IsBareVisible(func, curModule))
    return false;   //no channel: stays hidden, today's arm
//D-2: a protected provider outside the accessor's package is
//access-rejected even when the bare-pool channel admits it; it must
//reach the hint set so the diagnosis names it (the wording fork,
//item 5).
auto &reg = m_Env.Registry();
return !(func.AccessType() == FA_Protected
    && !reg.SamePackage(reg.OwnerOf(func), curModule));
```

   （返回值true＝可见、无需说明；新臂把「通道已开而①拒」的候选加进说明集合——否则包外消费者加了属主的精确导入再裸点`protected`名，落进无说明的静默not-found：现过滤下该候选`IsBareVisible`＝true被排除在说明之外。`FindCrossUnitModuleVarField`走通道＋`AccessAdmitted`复用①、自动受益——自动受益仍须有钉，由Step 1的`moduleVarProtectedBareReadBySamePackageSibling`三臂（含包外属主导入形）钉住，M5/N3。）

3. **判定点③④**候选臂：`SubModulesDeclaringMember`扩参`accessorModule`；`OwnRangePubliclyDeclares`的访问谓词改为「`FA_Public`恒过；`FA_Protected`当`SamePackagePaths(accessorPath, candidatePath)`过」——accessor路径在合并入口解析一次（`accessorModule != NO_OWNER`时`ModulePathOf`）传入两臂；制品臂`ProbeMemberTableSubtree`与源码臂`ProbeLibrarySubtree`签名加`accessorModule`（或已解析的路径串）。`MaybeLogSubmoduleHint`（ExprResolverStdLib.cpp:316-317已算`curModule`）传参。函数面限定调用的not-found发射点`ExprResolverPackageAdmission.cpp:263`同批核查：它若不读档位，包外消费者对`protected`函数的限定拼写不得得到候选广告（与类型面`LogModuleTypeNotFound`路径同一承诺），由Step 1的函数限定形两臂测试判定要不要改。
4. **源码臂类型候选欠账**：`SymbolIndex`扫描器（SymbolIndex.cpp:182-225`ConsumeIndexLine`）在函数正则之外补类型头正则`^\s*(native\s+)?((public |protected |private )*)(class|struct|enum|interface)\s+([A-Za-z_]\w*)`（花括号开头的类型头；`;`结尾的forward形态不存在于.n语法，不识别）；**声明写法面同批补齐**（I1，spec D-2配套裁决#3，roadmap:241登记交付物）：`ConsumeIndexLine`在正则匹配之前先做续行拼接——签名行未以`;`或`{`收尾、且下一行仍是声明的延续（参数表折行、`{`另起一行、紧凑一行体）时拼接成完整声明再匹配，三种非标准写法由此进候选；整行匹配的现状守卫测试与三形新测试（Step 1第5条）同时成立才算收口；`SymbolInfo`加`kind`（`Function`/`Type`，函数默认，类型记录头词与档位——档位经`StripDeclarationMarkers`复用）。IDE侧枚举`CompletePackage`的消费点（hover/补全）按`kind == Function`过滤，保持补全面不变（延后采纳属IDE自己的后续工作）。`ProbeLibrarySubtree`对`kind == Type`的符号用同一档位谓词。
5. **诊断文案分叉**（MaybeLogVisibilityHint，ExprResolverMemberFields.cpp:476-485）：按隐藏候选的档位与访问者分叉——分叉只在**候选属主为`FA_Protected`且与访问者不同包**时发射（即第2条过滤lambda的新臂），与访问者是否已精确导入属主无关（N3：通道放行而①拒正是必须具名的场景）；实现上按该条件把`hidden`分为两组（逐候选以`OwnerOf`＋`SamePackage`复核），唯一候选落在档位拒组时改发具名说明，整句定为**两槽模板**（M4：模块与包各一个变量，不许一槽两用的句面自相矛盾）：

   `(note: Function 'f' lives in module '<M>' but is not public there; only modules of package '<P>' may use it unqualified.)`

   （`<M>`为完整模块路径，`<P>`为该模块的**首段**即所属包根——`net.tcp`案例必须读包`net`而非模块名`net.tcp`，也不得用「去尾段」（`web.form.multipart`去尾段是`web.form`而包根是`web`）；单函数单模块形态即够——protected隐藏名按包根归组，多模块多名的 plural 形态沿用现有modules清单句式但同样不带import建议。）同包消费方与`FA_Private`的现有句子不变（private对同包也拒绝，但现句的import建议同样无效——`private`名的现句保持现状不动，spec只裁protected分叉；实现时若private同包亦落入此路径，维持现句并加注释说明范围）。分叉整句的两槽取值由Step 1第3条裸名臂`bareProtectedNameOutsidePackageGetsNamedExplanation`的整句断言钉（N4：该句唯一发射点是裸名路径的`MaybeLogVisibilityHint`；限定名not-found路径只发候选清单、从不发此句）。多候选时清单句一律不带导入建议（档位拒的候选永远加导入也救不回——spec裁决随注）。

6. **编译器注释面**：`BuildEnvironment.cpp:160-167`与`:185-198`两段「只有`FA_Public`可达」「没有同包protected规则」的注释按新语义改写（过期注释当场改，`never advises a spelling the consumer could not use`承诺句保留——它现在对protected＋同包成立）；`ModuleRegistry.cpp:453-459`的扁平规则注释同样逐句失效（「still the deferred half」已成实现、「nothing does」已有实现、「a foreign accessor like any other」同包兄弟不再foreign、「only when it is public」多了同包protected一档、「offers FA_Public members and nothing else」谓词已扩），随本步改写而非留在原位（M3）。

- [ ] **Step 4: 跑测试确认通过**

Run: Step 2的全部命令（新增测试全绿＋既有不破）＋受影响面Debug层：`test_module_import`、`test_symbol_index`、`test_library_index`、`test_type_access_prefix`四族ctest。
Expected: 全PASS。

- [ ] **Step 5: 手册四处改写（中英成对，同批）**

1. `04-types/class.md`（§4.8.2，zh:37-49）访问修饰符表与说明：`protected`行改分层语义（类成员保持子类可见；**顶层声明**对同包兄弟模块可见、对包外不可见；同包＝模块路径按点分段的首段（所属包根）相同，给`net.tcp`/`net.udp`、`web.form`/`web.form.body`与跨枝的`web.session`/`web.form.multipart`三例，并明确`net`与`network.x`不同包）；
2. `07-functions/index.md`（§7.1，zh:11）声明形式：删「把`protected`放宽到同包的其余模块是未来的工作」句，改为现状描述；
3. `03-program-structure/packages.md`（§3.9.3，zh:100）：可见性段落同步（「`protected`顶层声明则不离开自身单元」改为分层表述，引用§4.8.2）；
4. `03-program-structure/index.md`（zh:90与:97两处交叉引用句同步）；
5. `03-program-structure/declarations.md`（§3.8）：通配行与「通配导入不贡献任何非限定名——仅放行限定调用」句补类型例外，与§3.9.3对齐（spec 2.7节实测的不一致，本批对齐）；
6. en侧五文件逐一成对改写。

Run: `tools/manual_sync_check.py`（改前先跑确认基线以来的漂移判定，本批手册提交后`--update`）＋页级风格单测＋snippet审计（`tools/nlang-docs`套件，PYTHONPATH带tools）。
Expected: 手册测试全绿、漂移清零。

- [ ] **Step 6: 提交（实现＋测试＋手册可分两笔，语义一批）**

```bash
git add src/compiler/builder/ModuleRegistry.h src/compiler/builder/ModuleRegistry.cpp src/compiler/builder/ExprResolverMemberFields.cpp src/compiler/BuildEnvironment.h src/compiler/BuildEnvironment.cpp src/compiler/builder/ExprResolverStdLib.cpp src/compiler/builder/ExprResolverPackageAdmission.cpp src/langservice/SymbolIndex.cpp include/nlang/langservice/SymbolIndex.h tests/test_compiler/test_module_import.cpp tests/test_langservice/test_symbol_index.cpp
git commit -m "feat(compiler): admit top-level protected members to same-package sibling modules"
git add tests/e2e/xacc_fn_private tests/e2e/xacc_fn_private_qualified tests/e2e/xacc_fn_private_unqualified tests/e2e/xacc_protected_same_package_qualified tests/e2e/xacc_protected_same_package_unqualified
git commit -m "test(e2e): split the xacc_fn_private corpus and pin the protected same-package arms"
git add docs/user_manual/zh docs/user_manual/en docs/user_manual/SYNC_BASELINE
git commit -m "docs(manual): layered protected semantics for top-level declarations"
```

---

## Task 5: json包拆分（spec四·json条）

**Files:**
- Modify: `stdlib/json.n`（726行→根374±）
- Create: `stdlib/json/parse.n`（352±：`JsonParser`、`parse`）
- Modify: 8枚tests语料（`stdlib_json_depth.n` 3处、`stdlib_json_edit.n` 6处、`stdlib_json_numbers.n` 16处、`stdlib_json_parse_basic.n` 2处、`stdlib_json_parse_reject.n` 2处、`stdlib_json_roundtrip.n` 4处、`stdlib_json_serialize.n` 9处、`stdlib_json_unicode.n` 14处，共56处）——每枚补一行`import json.parse;`，56处旧限定形`json.parse(...)`改写为新限定形`json.parse.parse(...)`（`parse`出根后`json.parse`只剩模块路径一种含义，调用模块不成函数调用；2.7节精确子模块行的函数限定形＝「模块路径.成员名」，与p11探针`http.client.defaultClient`同形态）；另有2枚语料只裸点名移出名（census json面10枚＝8枚限定＋2枚仅裸名，2026-12-09实测点名：`tests/e2e/stdlib_json_token_construction.n`与`tests/e2e/stdlib_web_middleware_styles.n`），该2枚补导入行即可
- Modify: `docs/user_manual/zh/specification/library/26-json.md`与en对应版（zh/en各3行`json.parse(text)`示例：改新限定形并补导入行，中英成对）

**Interfaces:**
- Consumes: Task 1封顶（json.n条目）、Task 2布局检查器、Task 4候选提示。
- Produces: json包两模块形态（根`json`＋`json.parse`）；断边`JsonNumber→JsonParser`（数值合法性校验`stdlib/json.n:230`不再点名`JsonParser`——校验逻辑随`validNumberToken`落`json/parse.n`，根内`JsonNumber`改持局部校验或由parse侧校验，按布局检查器`breaks`声明的断法落地）。

- [ ] **Step 1: 测量与清单重跑**（每包任务第一步固定动作）

Run: `D:/dev/miniconda3/envs/py313/python.exe -I -X utf8 tools/stdlib_module_layout.py --layout tools/stdlib_split_layouts.json json`＋`tools/stdlib_split_census.py json`。
Expected: 布局OK；census清单与上文8枚56处＋2枚裸形一致（漂移则更新台账清单）。计数口径注（I4）：json的e2e族11枚是**导入方口径**（spec 2.6节12个importer＝stdlib侧1＋tests侧11），**迁移面是10枚**（8枚限定＋2枚仅裸名）——验收对表以当日census清单为准；stdlib侧`web.n`不点名移出名零改写，tests侧1枚只引用根名不改动。清单记入本任务台账。

- [ ] **Step 2: 源码拆分**

`stdlib/json.n`切出`JsonParser`类与`parse`函数到`stdlib/json/parse.n`（文件头注释、`import json;`——子模块点名包根类型`JsonValue`族）；根内`JsonNumber`的数值校验改写为不点名`JsonParser`（断边，spec四·json条）；重打本树stdlib包。

- [ ] **Step 3: 语料与手册迁移**

8枚语料各补一行`import json.parse;`、56处`json.parse(...)`改写为`json.parse.parse(...)`（全局约束的限定形改写规则），2枚裸名语料补导入行；手册`library/26-json.md`3行示例同款改写（中英成对）；json面无诊断前缀改写、无整句钉文（spec 2.9节的26处前缀与11枚钉文语料不含json，census实测json字符串内限定形0处；json.n的10条`"json: "`前缀串不含模块路径、随`JsonParser`迁入`json/parse.n`后保持原样，不属改写面——2026-12-09实测）；布局检查器真树模式＋守卫复核；**json.n的封顶条目下调**：新根行数实测<500→删除`allowlist.json`的json.n条目（「只准降」的第二次测量）。

- [ ] **Step 4: 受影响面跑绿**

Run: json迁移面10枚语料（当日census清单逐枚跑；**不要**只按`tests/e2e/stdlib_json_*.n`的glob——它命中9枚，漏掉迁移面里的`tests/e2e/stdlib_web_middleware_styles.n`，I4）＋`test_module_import`单测族；`tools/stdlib_module_layout.py --tree`判过；守卫真树零发现。
Expected: 全绿。

- [ ] **Step 5: 提交**

```bash
git add stdlib/json.n stdlib/json/parse.n tests/e2e/stdlib_json_depth.n tests/e2e/stdlib_json_edit.n tests/e2e/stdlib_json_numbers.n tests/e2e/stdlib_json_parse_basic.n tests/e2e/stdlib_json_parse_reject.n tests/e2e/stdlib_json_roundtrip.n tests/e2e/stdlib_json_serialize.n tests/e2e/stdlib_json_unicode.n tests/e2e/stdlib_json_token_construction.n tests/e2e/stdlib_web_middleware_styles.n tools/source_size_guard/allowlist.json docs/user_manual/zh/specification/library/26-json.md docs/user_manual/en/specification/library/26-json.md
git commit -m "feat(stdlib): split json into a two-module package (json.parse)"
```

---

## Task 6: net包拆分与宿主注册ns（spec四·net条＋D-6）

**Files:**
- Modify: `stdlib/net.n`（803行→根181±）
- Create: `stdlib/net/tcp.n`（437±：`TcpListener`、`TcpStream`＋16枚`_tcp*`）、`stdlib/net/udp.n`（185±：`UdpSocket`＋20枚`_udp*`）——**桥接导入（第4轮评审范围外观察2的落点裁决，计数与锚点经第5轮复验修正）**：两枚子模块TU顶部各补一条`import net;`——桥接名（`_throwNet`、`_nowMs`、`_toBytes`/`_fromBytes`、`connect`臂的`_tcpResolve*`、`resolveList`、`throw`构造的根`const class SocketException`）都是net根模块的顶层声明、未写访问从句默认升public（唯一默认裁决点`SnField::OnAddedToParent`，`SyntaxNode.cpp:289-304`：Namespace父节点的`FA_Default`升`FA_Public`，与spec:149同源），走属主精确导入通道即可裸用，无需D-2档位放宽；搬家类体内对这批留根顶层声明的引用实测75处真实（三类体net.n:195-803：`_throwNet` 49、`_nowMs` 11、`SocketException`构造5、`resolveList` 4、`_tcpResolve*` 4、`_toBytes`/`_fromBytes`各2；`_lastErrorText`/`_lastErrorCode`只在根侧留驻的`_throwNet`体内使用、搬家类体内0处，不入枚举）；类体里的`List`是编译器已知类型（`containers.n`为其面类），既有子模块不导入即用（先例`stdlib/http/client.n:215`、`stdlib/web/static.n:144`），无需补导入；桥接名声明与注册全部留根（:393/:415已裁），环核查＝根侧留驻代码对搬家类零引用（实测`TcpListener`/`TcpStream`/`UdpSocket`在net.n类体之外无任何构造与限定引用），叶子→根单向无环、与json.parse点名根声明同向合法；漏写该导入则75处当场解析全灭、net语料红
- Modify: `src/native/net/net_native.cpp:309-333`（tcp组注册ns改`"net.tcp"`——tcp块在:312-331，**但其中`_tcpResolveStart/Wait/Endpoint/Release`四枚（:317-320）声明留根`stdlib/net.n:74-77`，ns必须留`"net"`不动**；root侧`_nowMs`/`_lastErrorText`/`_lastErrorCode`（:309-311）与`_toBytes`/`_fromBytes`（:332-333，注意用的是`reg`非`regBlocking`）留`"net"`；:337-338只是对`NetRegisterUdpNatives`/`NetRegisterIcmpNatives`的转发调用不动）
- Modify: `src/native/net/net_udp.cpp:447起`（`NetRegisterUdpNatives`内约20枚`regBlocking(registry, "net", "_udp*", …)`的ns改`"net.udp"`——udp注册在此文件而非net_native.cpp，F2）
- （`src/native/net/net_icmp.cpp`的icmp族ns不动仍`"net"`，本任务**零改动**——不进git add；解析族`_tcpResolve*`实际在net_native.cpp tcp段内（:317-320），注册块与tcp组同处但ns单独留根`"net"`不动，见上一条与Step 3）
- Modify: 50枚导入行语料补`import net.tcp;`/`import net.udp;`（census 50枚中48枚裸用类名只补导入）；旧限定形7处全部集中在2枚直用原生名语料（`net._tcpBind`等5枚原生名——spec勘察「6个文件7处」含注释与留根名的口径差，census口径为迁移面）：该2枚改走类API并补`import net.tcp;`/`import net.udp;`
- Modify: `stdlib/http.n`补一条`import net.tcp;`（stdlib侧对两枚移出类的唯一消费者，实测9处非注释引用：`:915`字段类型`public TcpStream stream;`、`:958`构造形参、`:1047` `TcpStream.WINDOW_CAP`、`:1664`/`:1718`/`:1730`/`:1768` `TcpListener`、`:1821`/`:2008` `TcpStream`；`import net;`按2.7精确包根够不到子模块，拆后该类名的限定形与非限定形两形皆断；其`SocketException`等异常引用系留根族、现有`import net;`继续放行——第5轮评审范围外观察的落点，即spec 2.6「stdlib去重后6枚」中的net 1枚）
- Modify: `docs/user_manual/zh|en/specification/library/21-network/`各页导入行说明（`index.md`/`tcp.md`/`udp.md`，en 4处+2说明句／zh同）
- Modify: `tests/test_compiler/test_library_index.cpp`与`tests/test_langservice/test_symbol_index.cpp`的`Packages()`位置钉（web格式见Task 7说明，net格先改）

**Interfaces:**
- Consumes: Task 4（36枚原生声明降同包`protected`——包外语料的原生直拼从此被拒）。
- Produces: net三模块形态；宿主注册键与声明模块同源（`(net.tcp, _tcpBind)`等）。

- [ ] **Step 1: 测量重跑**

Run: `tools/stdlib_module_layout.py --layout tools/stdlib_split_layouts.json net`＋`tools/stdlib_split_census.py net`。
Expected: 布局OK（tcp=437/udp=185/根182，检查器口径）；census清单与上文一致——**统一按census迁移面口径对表**：50枚导入语料、**2文件7处**限定形、2枚直用原生语料（spec勘察的「6文件7处」含注释提及与留根名，不是迁移面，勿拿census去「修」成spec口径，I4）。清单记入本任务台账。

- [ ] **Step 2: 源码拆分与档位收口**

三段切分按布局JSON的39名清单；36枚`_tcp*`/`_udp*`声明写`protected`（同包可见）；重打stdlib包。

- [ ] **Step 3: 宿主注册ns同步（D-6）**

`net_native.cpp`的tcp组（`_tcpBind`…`_tcpWrite`，:312-331，`_tcpResolve*`四枚除外）改`"net.tcp"`；**udp组在`src/native/net/net_udp.cpp:447起**（`NetRegisterUdpNatives`内约20枚`regBlocking(registry, "net", "_udp*", …)`）改`"net.udp"`（F2）；解析族`_tcpResolve*`与`_ping`/icmp族（net_icmp.cpp）留根ns`"net"`（声明在根）。消息前缀面核查记录（N2）：net native仅`net_native.cpp:177`一枚`"net._fromBytes:"`前缀，`_fromBytes`随包根留驻不动→零改动；http native实测零`"http.`消息前缀，Task 10无此面动作。重建工具（宿主改动触发陈旧工具守卫：删`build-dev/src/tools/{ncc,nvm,ndb,ndisasm}`四exe重建＋重打stdlib包，按既有配方）。

- [ ] **Step 4: 语料迁移**

census清单逐文件：48枚导入行语料按点名的类补`import net.tcp;`或`import net.udp;`（裸类名经「模块一经装载类型即可非限定」续存）；2枚直用原生语料把7处`net._tcpBind`等原生限定拼写改走类API（36枚原生声明降同包`protected`后，包外的原生拼写即被拒——D-2档位在此收口）并补对应子模块导入；手册`library/21-network/`各页导入行说明改写（中英成对）。stdlib侧消费者同批：`stdlib/http.n`补`import net.tcp;`（9处只点名`TcpListener`/`TcpStream`，不涉udp；漏改则重打的stdlib包当场编译炸），本步改完重打stdlib包——stdlib侧源改动不刷新包则新鲜度守卫不放行，Step 5语料吃的就是新包。

- [ ] **Step 5: 钉与验证**

`Packages()`位置钉重算（net格按新模块格局）；net迁移面50枚语料（当日census清单逐枚跑；「55枚」是spec 2.6导入方口径、`stdlib_net_*`glob只有43枚，两者都不是验收清单，I4）＋其中2枚直用原生改写＋`test_module_import`跑绿；布局检查器真树判过；守卫net.n条目删除（新根<500）；符号计数钉（若net面符号总数变化则按实重算）。

- [ ] **Step 6: 提交**

```bash
git add stdlib/net.n stdlib/net/tcp.n stdlib/net/udp.n stdlib/http.n src/native/net/net_native.cpp src/native/net/net_udp.cpp tests/e2e/...(census清单点名) tools/source_size_guard/allowlist.json docs/user_manual/zh/specification/library/21-network docs/user_manual/en/specification/library/21-network tests/test_compiler/test_library_index.cpp tests/test_langservice/test_symbol_index.cpp
git commit -m "feat(stdlib): split net into tcp/udp sub-modules with native keys following the move"
```

---

## Task 7: web包拆分（spec四·web条）

**Files:**
- Modify: `stdlib/web.n`（1576行→根415±：`RequestContext`、`Route`、`Middleware`/`FuncMiddleware`/`DispatchLink`三件套）
- Create: `stdlib/web/router.n`（≈460＋新增量，只装`Router`）、`stdlib/web/pattern.n`（≈116，同包可见——段级匹配工具从`Router`成员级外提，**新顶层名的逐枚清单在本步以布局检查器`--regions`输出点定并记台账**）、`stdlib/web/session.n`（332±：`Session`、`SessionStore`、`MemorySessionStore`、`ValueBag`、`hexEncode`——最后一枚降`protected`）、`stdlib/web/app.n`（215±：`App`）
- Modify: 断边二：①删死成员`m_app`（`stdlib/web.n:72`声明、:94赋值）→公共构造器`RequestContext(App, List<Middleware>)`失去首形参→改`tests/e2e/stdlib_web_group.n:183`与`stdlib_web_group_conflict.n:94`两处构造；②`Route.table`公开字段（:386）收私有，读点`refuseLateUse`（:404）与写点`Router`侧（:783）改走传播布尔
- Modify: 语料迁移（census清单：tests内约17-18枚导入方，旧限定形`web.App`/`web.Router`等约331处按当日census为准；25文件的口径以重跑为准）＋`hexEncode`三枚宿主测试预期值改写（`test_symbol_index.cpp:77`、`:137`、`test_library_index.cpp:92`——web的公开自由函数格清空，按http先例）
- Modify: 诊断前缀改写面9处（`Router`族5＋`App`族4；当前树web.n共12条模块路径前缀串，留根的`RequestContext`族2＋`Route`族1不动——2026-12-09实测与spec勘察9处一致）＋4枚语料20处整句钉文同批（复跑核数）＋手册`library/27-web.md`页（en 39行/zh 35行按判定式当日重测）

**Interfaces:**
- Consumes: Task 4（`hexEncode`降档＋候选臂）。
- Produces: web五模块形态；`web/form.n`对`hexEncode`的裸用按去向分两侧：留在包根的`FormFile.saveTo`处（:123）按D-2裁决2经同包闸门继续裸用、零改动（spec四·web条）；`MultipartBody`体内两处（当前树:1042/:1117，spec勘察:1049/:1124已随v0.13.17合并漂移）随类迁入`web/form/multipart.n`，补`import web.session;`由Task 8承载——该对模块（`web.form.multipart`×`web.session`）正是Task 4修正后同包定义（首段相同）服务的第一个真实用例（F1）。

- [ ] **Step 1: 测量重跑＋`--regions`点定pattern叶新名清单**（记台账，不沿用spec的量级）

- [ ] **Step 2: 源码拆分（先断边后搬迁）**

删`m_app`→改两处语料构造→`Route.table`私有化与`Router`传播改写→四文件搬迁＋pattern叶外提→`hexEncode`写`protected`→重打stdlib包。

- [ ] **Step 3: 语料与诊断面同批**

census清单逐文件改写（通配8枚保类名裸形、旧限定形按全局约束改新拼写；精确包根10枚补子模块导入）；改写面9处诊断前缀（出根的`Router`族与`App`族，落`web.router`/`web.app`新前缀；留根串不动）；4枚语料20处整句钉文重钉；手册`library/27-web.md`页按判定式重写（中英成对）。

- [ ] **Step 4: 钉与验证**

三枚符号钉改写；web的e2e族17枚＋`test_module_import`＋`test_symbol_index`＋`test_library_index`跑绿；布局检查器真树判过（web五文件全≤500）；守卫web.n条目删除。

- [ ] **Step 5: 提交**（形态同前，信息`feat(stdlib): split web into router/session/app/pattern modules`）

---

## Task 8: web/form包拆分——D-8端到端证明落此（spec四·web/form条）

**Files:**
- Modify: `stdlib/web/form.n`（1154行→根413±：`FormOptions`、`FormData`、`FormFile`）
- Create: `stdlib/web/form/body.n`（≈273：`Form`，成员级外提两叶F-A＋F-B叠加后263±）、`stdlib/web/form/multipart.n`（≈160：`MultipartBody`，带走的`hexEncode`两处裸用（当前树form.n:1042、:1117）补`import web.session;`——**D-2同包protected裸名的第一个真实用例**）
- Create: `stdlib/web/media_type.n`（≈147，同包可见；`mediaTypeOf`死码已随v0.13.17合并删除，本任务无此项动作）、`stdlib/web/multipart_scan.n`（≈192，同包可见；点名`http.HttpHeaders`只需`import http;`）
- Modify: 6枚语料（45处`web.form.*`限定形按census；5枚写`web.form.Form`改`web.form.body.Form`）＋17处诊断前缀（2026-12-09当前树实测；spec勘察16处已随master合并漂移，当日复跑核数）＋**23处**整句钉文（2026-12-09当前树实测：urlencoded 3、multipart_limits 4、multipart_parse 2、multipart_reject 11、multipart_roundtrip 3，5枚语料合计23——spec勘察22处已漂移，当日复跑核数）＋手册`library/27-web.md`的form族

**Interfaces:**
- Produces: 三段模块`web.form.body`、`web.form.multipart`；**验收2的核心证明**：三段模块从打好包按限定名解析＋符号索引可见＋`import web.*;`后非限定类名可用（6枚语料正是此写法）。

- [ ] **Step 1: 测量重跑**（census＋布局；form布局JSON的`moves`本批更新为真树形态）

- [ ] **Step 2: 源码拆分**（成员级外提先于模块搬迁；`multipart.n`补`import web.session;`；重打stdlib包）

- [ ] **Step 3: 语料、诊断、手册同批**

census清单逐枚改写：5枚语料的`web.form.Form`限定形改`web.form.body.Form`（6枚语料45处`web.form.*`限定形按全局约束规则改新拼写；通配准入下类名裸形续存，6枚现有裸形写法零改动）；`stdlib/web/form.n`自身17处诊断前缀（`Form`族13＋`MultipartBody`族4，两枚均出根故全数改写为`web.form.body`/`web.form.multipart`新前缀；2026-12-09实测，spec记16处）与5枚语料**23处**整句钉文同批改写（2026-12-09实测按语料点名：`stdlib_web_form_urlencoded.n` 3、`stdlib_web_multipart_limits.n` 4、`stdlib_web_multipart_parse.n` 2、`stdlib_web_multipart_reject.n` 11、`stdlib_web_multipart_roundtrip.n` 3；后四枚文件名无`form_`段——第2轮评审N5修正了此前列名多写`form_`段的笔误，计数23不变；spec记22处已随v0.13.17合并漂移，spec四·web/form条）；手册`library/27-web.md`的form族改写（中英成对）。

- [ ] **Step 4: D-8端到端证明＋验证**

Run: 6枚form语料＋web族17枚e2e；`--tree`布局检查（含二层深度文件）；`test_symbol_index`加断言：三段模块在符号索引可见（嵌套模块可见性断言）；守卫form.n条目删除。
Expected: 全绿——`web.form.body`可解析、通配非限定可用、索引可见三证明齐。

- [ ] **Step 5: 提交**（`feat(stdlib): split web/form into a nested three-module package`）

---

## Task 9: regex包拆分（spec四·regex条）

**Files:**
- Modify: `stdlib/regex.n`（2024行→根317±：`Regex`＋`Match`互引同处）
- Create: `stdlib/regex/parser.n`（≈490：`REParser`语法核）、`stdlib/regex/charset.n`（≈330，同包可见，段级辅助）、`stdlib/regex/nodes.n`（≈355：`REBuilder`/`RENode`/`REProg`/`decodeUtf8`/常量块，同包可见）、`stdlib/regex/compile.n`（≈163：`RECompile`）、`stdlib/regex/vm.n`（≈353：`RESim`）、`stdlib/regex/error.n`（34：`RegexException`、`quoteMeta`——公开）
- Modify: 6枚引擎类型降同包`protected`（不波及语料——限定形语料0枚，spec实测）＋17枚导入方中点名`RegexException`/`quoteMeta`者补`import regex.error;`＋1文件8处`regex.quoteMeta`改拼`regex.error.quoteMeta`（`stdlib_regex_quote.n`）
- Modify: 手册25-regex页（en 1行/zh 1行）＋符号钉（regex格按`regex.error`格位，http先例）

**步骤：**

- [ ] **Step 1: 测量重跑**

Run: `tools/stdlib_module_layout.py --layout tools/stdlib_split_layouts.json regex`＋`tools/stdlib_split_census.py regex`＋`--regions`点定`regex/nodes.n`与`regex/charset.n`两枚同包可见叶的新增顶层名（逐枚记台账，附录B）。regex布局JSON的叶名本批更新为真树六模块形态（勘察期命名的`regex.ir`/`regex.parse`叶即`regex/nodes.n`/`regex/parser.n`，spec四·regex条裁决）。
Expected: 布局OK（parser≈490/charset≈330/nodes≈355/compile≈163/vm≈353/error 34）；census清单与上文一致（10文件8处）。

- [ ] **Step 2: 源码拆分**

六文件按布局JSON搬迁；`REBuilder`/`RECompile`/`RENode`/`REParser`/`REProg`/`RESim`六枚引擎类型写`protected`（spec四·regex条：包外引擎限定形语料0枚，降档不波及语料）；`RegexException`与`quoteMeta`公开、整块（`stdlib/regex.n:14-48`，含类体与`quoteMeta`函数）落`regex/error.n`；`decodeUtf8`与`RECompile.kMaxRepeatCount`两块计入nodes.n（spec四·regex条第2轮L-1重复计账裁定，故compile≈163、vm≈353）；重打stdlib包。

- [ ] **Step 3: 语料与手册同批**

9枚裸名`RegexException`抛点语料补`import regex.error;`（精确子模块导入放行类型裸名，2.7节）；`stdlib_regex_quote.n`8处补导入后改拼`regex.error.quoteMeta`（全局约束规则）；手册`library/25-regex.md`1行改写（中英成对）；regex面无诊断前缀改写、无整句钉文（spec 2.9节11枚钉文语料不含regex，census实测字符串内限定形0处；`"regex: "`裸前缀3处不含模块路径、不属改写面——2026-12-09实测）。

- [ ] **Step 4: 钉与验证**

符号钉重算（regex格按`regex.error`格位，http先例）；regex的e2e族17枚＋`test_module_import`跑绿；`--tree`布局判定过（六文件全≤500）；守卫regex.n条目删除。

- [ ] **Step 5: 提交**

```bash
git add stdlib/regex.n stdlib/regex/parser.n stdlib/regex/charset.n stdlib/regex/nodes.n stdlib/regex/compile.n stdlib/regex/vm.n stdlib/regex/error.n tests/e2e/...(census清单点名) docs/user_manual/zh/specification/library/25-regex.md docs/user_manual/en/specification/library/25-regex.md tools/source_size_guard/allowlist.json
git commit -m "feat(stdlib): split regex into parser/charset/nodes/compile/vm/error modules"
```

---

## Task 10: http包拆分（spec四·http条，断边最多）

**Files:**
- Modify: `stdlib/http.n`（2106行→根265±：`HttpHeaders`、`HttpRequest`、`HttpResponse`、`HttpDate`、`HttpException`）
- Create: `stdlib/http/wire.n`（454±：`HttpParser`整类搬走）、`stdlib/http/conn.n`（≈445-471：`HttpConn`＋172行服务端会话簇——七包里唯一给留根内容重新划界的包）、`stdlib/http/conn_buffer.n`（≈205-232：成帧与环形缓冲叶，同包可见；`HttpParser.WRITE_SLICE`（65536）私有化复制一份并注释锚定来源——spec风险表第1条，若耦合判不可接受退回HC-1非变体形态并在守卫按值钉死）、`stdlib/http/body.n`（≈190：`HttpBodyReader`）、`stdlib/http/server.n`（313±）、`stdlib/http/pool.n`（167±）
- Modify: 既有`stdlib/http/client.n`并入`readResponse`；五条断边（spec四·http条清单：body reader改窄接口/回调取字节×2、服务端会话簇不牵server类型、根类型只交数据×2）
- Modify: 38枚导入方（19枚已带`import http.client;`）＋tests 3文件3处旧限定形＋stdlib 1文件3处＋1枚语料1处`"http.HttpServer.start: …"`钉文（`stdlib_http_drain_close.n`，前缀串接形态`"http.HttpServer." + face + ": already started"`认得串接改写）＋手册23-http页（en 2行/zh 1行）

**步骤：**

- [ ] **Step 1: 测量重跑**

Run: 布局＋census对http；`--regions`点定`http/conn_buffer.n`同包可见叶的逐枚名并记台账（附录B）。
Expected: 布局OK（wire 454/conn 445-471/conn_buffer 205-232/body≈190/server 313/pool 167/client并入后375）；census清单与上文一致。

- [ ] **Step 2: 先断边后搬迁**

按spec四·http条实测清单顺序落五条反向点名：①②`HttpBodyReader`改由窄接口/回调取字节、不再持`HttpConn`/`HttpPool`；③172行服务端会话簇留`http/conn.n`、不把server类型牵进conn；④⑤`HttpRequest`/`HttpResponse`只交数据、body类型下沉。`HttpParser.WRITE_SLICE`（65536）拆后零消费者，公开常量随本波退役，切片上限只存`http/conn_buffer.n`私有份（评审M5裁决单源；取代spec风险表第1条的「复制一份并注释锚定」预案——若日后回潮需两处取值，按该表退回HC-1非变体形态并由守卫按值钉死）。`readResponse`并入既有`stdlib/http/client.n`。重打stdlib包。

- [ ] **Step 3: 语料、诊断、手册同批**

38枚导入方（19枚已带`import http.client;`）按census补对应子模块导入；tests 3文件3处＋stdlib 1文件3处旧限定形按全局约束改新拼写；`stdlib_http_drain_close.n`1枚1处钉文随`HttpServer`出根改写，且改写须认得`stdlib/http.n:1833`的`"http.HttpServer." + face + ": already started"`串接形态（spec 2.9节）；手册`library/23-http.md`页en 2行/zh 1行（中英成对）。

- [ ] **Step 4: 钉与验证**

http e2e族34枚＋`test_module_import`跑绿；`--tree`布局判定过；守卫http.n条目删除；重建`nlang_stdlib_package`后核对`build-dev/http.nproj`登记了wire/conn/conn_buffer/body/server/pool与既有client（D-8相对路径登记的实证点）。

- [ ] **Step 5: 提交**

```bash
git add stdlib/http.n stdlib/http/wire.n stdlib/http/conn.n stdlib/http/conn_buffer.n stdlib/http/body.n stdlib/http/server.n stdlib/http/pool.n stdlib/http/client.n tests/e2e/...(census清单点名) docs/user_manual/zh/specification/library/23-http.md docs/user_manual/en/specification/library/23-http.md tools/source_size_guard/allowlist.json
git commit -m "feat(stdlib): split http into wire/conn/conn_buffer/body/server/pool modules"
```

---

## Task 11: tensor包拆分（spec四·tensor条＋D-6，压轴）

**Files:**
- Modify: `stdlib/tensor.n`（530行→根312±：`full`、`arange`、`uniform`、`relu`、`sigmoid`、`softmax`、`crossEntropyLoss`族）
- Create: `stdlib/tensor/kernel.n`（218±：50枚名字的全部重载，公开）
- Modify: `src/native/tensor/tensor_native.cpp`（50份注册ns改`"tensor.kernel"`）
- Modify: `src/native/tensor/`含移出名消息前缀的6个文件（2026-12-09仪器`temp/t18_r3_instrument.py`**按出现处计数**——直书`"tensor.<名>:"`前缀42处：`tensor_activation.cpp` 4、`tensor_binary.cpp` 3、`tensor_gather.cpp` 13、`tensor_matrix.cpp` 8、`tensor_reduce.cpp` 4（含`:71`一行双前缀）、`tensor_views.cpp` 10；不带冒号的who组件前缀11处：`tensor_gather.cpp` 3（`:188`gather、`:230`argmax/argmin）、`tensor_reduce.cpp` 2（`:277`max/min）、`tensor_views.cpp` 6（`:148`/`:195`/`:225`/`:226`/`:227`/`:269`）——who组件是`Raise`/`ReadIndexArray`/`ReadIntList`/`CollectIntCells`的前缀实参、运行期拼进消息头部（拼接点`TensorKernels.h:232`等），改写面合计53处，随N2裁定同批改`"tensor.kernel.<名>"`；包根留驻名前缀9处不动——`tensor_native.cpp` 5（`arange`/`full`直书4枚加`full`who 1枚）、`tensor_random.cpp` 4（`uniform`直书3枚加who 1枚）；头文件`TensorKernels.h`仅含家族级前缀1处、按留驻裁决零改动——实测头文件不含`"tensor.<名>`直书/who字面量，62处清单不受头文件影响）
- Modify: `src/compiler/builder/ExprResolverArrayOps.cpp`（数组运算符下沉的编译器侧消费点，F3——:262导入闸`ImportGateAllows(curModule, "tensor")`放宽为**认tensor包内任意导入**：精确`tensor`、`tensor.`前缀条目或`tensor`通配任一开闸；:332候选查询`ModuleFunctions("tensor", fnName)`改查`"tensor.kernel"`；诊断句「the tensor package exposes no …」措辞不变——spec D-6补裁（2026-12-09）「注册键之外的编译器侧同源消费点」条）
- Test: 新增3枚探针语料`tests/e2e/op_tensor_lower_root_import.n`（`import tensor;`＋裸`a + b`）、`op_tensor_lower_kernel_import.n`（`import tensor.kernel;`＋裸运算符）、`op_tensor_lower_wildcard.n`（`import tensor.*;`＋裸运算符）（F3三种驱动形态各一枚；runner按目录自动发现，`op_*`前缀已在e2e命名模式内）
- Modify: 语料面41枚（当日census 41文件174处限定形，**全在tests侧**；stdlib侧实测0枚——spec勘察「stdlib内另有1处」今日grep实测0，stdlib除tensor.n外无任何tensor提及，属勘察漂移（I4）；spec口径88文件173处含文件头注释提及，纯注释提及文件约47枚注释文字同批同步）；**op_*系语料两群制（N1，spec D-6补裁2026-12-09两群口径）**：纯裸运算符与包根留驻名群＝census未点名的10枚`op_*`语料（`op_array_arithmetic.n`等），不在迁移面、**零改写**仍绿，作F3的红先行与回归钉；点名移出名的9枚语料22处限定形（`op_tensor_reduce2.n` 10、`op_tensor_gather.n` 4、其余7枚共8处——逐枚清单见Step 1仪器）**在**41枚清单内，随Step 4改写限定形并补`import tensor.kernel;`——包级驱动规则只豁免裸运算符调用面，不豁免点名形＋手册`library/19-tensor.md`页（en 23行/zh 19行，含「每个函数都以全限定名调用」句与全限定示例）＋手册`05-expressions/operators.md`（en 3行/zh 1行：`tensor.add(a, b)`/`tensor.rsubScalar`/`tensor.neg`讲解行改新限定形，并补一句驱动导入规则——数组运算符下沉由tensor包内任一导入驱动，I6）＋符号计数钉（`kStdlibSymbolPin=340`按新布局重算）
- 前置检查：（`E:/cases/nlang/tensor-simd`为另一会话的工作树：本会话对它是**只读**（git log/状态查询），任何rebase/合并/改写动作由该会话自己完成——AGENTS「绝不进入其他会话工作树」对称适用；本会话先做泄漏扫描与差分对照（spec风险表；记忆规则「worktree分支合并泄漏扫描」），发现张力先报告用户再动）

**Interfaces:**
- Consumes: Task 1封顶（tensor.n条目）、Task 2布局检查器、Task 4（同包判定的编译面已就位，本任务不依赖档位）、spec D-6补裁（2026-12-09，F3驱动导入与候选归属裁定）。
- Produces: tensor两模块形态（根`tensor`＋`tensor.kernel`）；数组运算符下沉语义＝**包级驱动**（tensor包内任意导入开闸、候选取自`tensor.kernel`、诊断句不变）；native消息前缀随移出名走（`tensor.kernel.<名>`，出现处口径53处＝直书42＋拼接who组件11）——Task 12验收6（宿主注册键与`.n`声明同源、native族绿）吃这条。

**步骤：**

- [ ] **Step 1: 测量重跑、前置检查与红先行探针**

Run: census对tensor（Expected：41文件174处限定形、**全在tests侧、stdlib侧0枚**——spec勘察的「stdlib侧1枚」今日实测为零，台账记漂移不追（I4））；布局Expected 312/218无环。`E:/cases/nlang/tensor-simd`工作树若仍活跃，先做泄漏扫描与差分对照（spec风险表；记忆规则「worktree分支合并泄漏扫描」）。

另跑N1/N2分组仪器（`temp/`脚本，按当日moves锚定，两清单记台账）：op_*语料19枚中Expected**9枚点名移出名者在census 41枚清单内、共22处限定形**（逐枚：`op_tensor_reduce2.n` argmax 3/argmin 1/eq 2/sum 2/oneHot 2，`op_tensor_gather.n` gather 4，`op_array_positions.n` max 2，`op_array_callarg_initlist.n` sub 1，`op_array_rsub_rdiv.n` fullI 1，`op_tensor_reduce_empty.n` max 1，`op_tensor_gather_empty.n`/`_throw.n`/`_zero_axis.n` 各gather 1），其余10枚纯群语料零移出名引用（第2轮评审报10枚25处含误：`op_array_foreach_lowered.n` 3处`tensor.div`系误读——该文件实际用`tensor.full`×2而`full`属包根留驻名，修正记台账）；native前缀面仪器`temp/t18_r3_instrument.py`**按正则出现处计数、不按行**（`tensor_reduce.cpp:71`一行携双前缀，确为两处），Expected`"tensor.<名>"`串共62处：直书冒号前缀48行49处（移出名42、留驻7）、不带冒号的who组件前缀11行13处（移出名11、留驻2）；改写面＝移出名53处（直书42＋拼接11，按Files六枚文件分列），留驻9处不动（`tensor_native.cpp` 5、`tensor_random.cpp` 4）——前版「另有11处非前缀形态不属改写面」被第3轮评审R3-2推翻：其中11处喂的是移出名、系同名函数的运行期消息前缀组件，不改则同名函数同时抛新旧两种前缀（who串均为`Raise`/`ReadIndexArray`/`ReadIntList`/`CollectIntCells`实参，用法与行号亲验）；再数家族级第三形态`"tensor:"`（仪器正则须加无点号臂、glob须含`*.h`——r3版仪器正则带`"tensor\.`且只扫`*.cpp`，结构上看不见该形态，系第4轮评审R4-1修正），Expected 25处：`tensor_activation.cpp` 1、`tensor_binary.cpp` 12、`tensor_reduce.cpp` 11、`TensorKernels.h:169`（`BroadcastShapes`广播失败前缀，经`add`/`eq`等移出名实现路径抛出），三形态合计87处；家族级25处不入改写面＝留驻裁决（前缀只含存续包根、不含成员名，2.9判定式否定类，N2的「文本嵌出根名字」触发器在其上不发生；标签指称包整体——包根存续、导入行仍`import tensor;`，改`tensor.kernel:`会把标签指向用户从未书写的模块段；json/regex/http/net四包家族级同批留驻，跨包适用范围见spec 2.9）。

新写3枚探针语料（Files已点名）：各以两元素`int`数组写`a + b`、`a - b`、`a * b`、`a / b`与`-a`各一次并断言结果，三枚分别用`import tensor;`/`import tensor.kernel;`/`import tensor.*;`。跑`tests/e2e/run_e2e_tests.py`三枚探针。
Expected: `op_tensor_lower_root_import.n`与`op_tensor_lower_wildcard.n`预期**PASS**（root形＝今天的既有行为直钉；wildcard形＝闸的字符串前缀语义预期命中，若实测RED按systematic-debugging取证闸的登记形态，不为现状改spec裁定）；`op_tensor_lower_kernel_import.n`**FAIL**（今日红因由＝`tensor.kernel`模块尚不存在；Step 2拆分后红因由变为导入闸只认`"tensor"`、子模块导入不开闸——F3的先行红在两个阶段都以FAIL呈现，红因由按报错文本分阶段入账）。

- [ ] **Step 2: 源码拆分＋宿主ns（D-6）**

50枚名字全部重载迁`stdlib/tensor/kernel.n`（公开）；`src/native/tensor/tensor_native.cpp`的50份注册ns字符串改`"tensor.kernel"`；按陈旧工具守卫配方重建（删`build-dev/src/tools/`下ncc/nvm/ndb/ndisasm四exe→重建目标→重打stdlib包）。

复跑3枚探针＋任一枚op_*语料（如`op_array_arithmetic.n`）。
Expected: 探针三枚**全FAIL**＋op_*全族**FAIL**（纯群与点名群同因红：闸开而候选查`"tensor"`无函数；此时9枚点名语料的限定形拼写已查不到出根的模块，属同批第二红因、不另记账）——内核出根后`import tensor;`/`import tensor.*;`开闸但候选空，`import tensor.kernel;`仍不开闸；这一步的红就是F3消费点存在的现场证明，红不到即说明候选查询没断、须先取证再继续。

- [ ] **Step 3: 编译器侧F3修复**

`src/compiler/builder/ExprResolverArrayOps.cpp`两处：①:262导入闸改为包级判定——`ImportGateAllows(curModule, "tensor")`替换为「闸认tensor包内任意导入」的实现（导入表读法：精确条目`"tensor"`、以`"tensor."`起手的条目、或通配条目`"tensor`（含`tensor.*`）任一命中即开闸；实现放`ModuleRegistry`侧与`ImportGateAllows`同族的辅助，勿在解析器里重复字符串扫描）；②:332候选查询`ModuleFunctions("tensor", fnName)`改`ModuleFunctions("tensor.kernel", fnName)`。闸拒绝时的诊断句`Package 'tensor' is not imported. Add 'import tensor;'`在新规则下建议仍然有效、保持不变（spec D-6补裁）；候选空时的`the tensor package exposes no …`同样不变。闸注释同步：:250-262附近「tensor package must be imported」语义从「包根导入」改写为「包内任意导入驱动」（过期注释当场改）。

Run: 3枚探针＋op_*全族。
Expected: 3枚探针**全PASS**——三种导入拼写都驱动下沉；op_*纯群10枚**零改写**转绿（spec D-6补裁的用户零破坏承诺，N1）；op_*点名群9枚此时仍FAIL——其限定形`tensor.<移出名>`随模块出根查不到，Step 4改写后转绿，红因由记台账不视为本步失败。

- [ ] **Step 4: 语料与手册同批**

census清单41枚逐处（**含9枚点名移出名的op_*语料——N1两群制**）：补`import tensor.kernel;`并把`tensor.name(...)`改`tensor.kernel.name(...)`（全局约束规则；op_*纯群10枚不在此清单、不得顺手改写）。**同批改写native消息前缀**：移出名前缀共53处按Step 1仪器逐枚清单改`"tensor.kernel.<名>"`——直书冒号形态42处（冒号在串内保留）加拼接who组件11处（`Raise`/`ReadIndexArray`/`ReadIntList`/`CollectIntCells`的前缀实参：`tensor_gather.cpp:188/:230`、`tensor_reduce.cpp:277`、`tensor_views.cpp:148/:195/:225/:226/:227/:269`；e2e实测无任何语料钉住这些拼接句——全库唯一含`"tensor.`字符串字面量的钉文即reshape那句——无需重钉语料；拼接形态若不改写，改写后同名函数将同时抛新旧两种前缀，恰是2.9要防的用户可见不一致，R3-2堵住此口）。包根留驻9处前缀不动——N2裁定采「同批改写」项：native抬升的消息前缀（含who组件拼接形态）是搬出名的用户可见文本面，2.9节「搬出一个公开名的用户可见面包括它抛出的文本」覆盖native，稳定身份豁免无独立理由不采。唯一钉文语料`stdlib_tensor_reshape_negdim.n`重钉同批：限定调用改`tensor.kernel.reshape(...)`、整句断言改`e.message != "tensor.kernel.reshape: shape dim is negative"`——census 174处「其中1处在字符串字面量内」正是此句，native与语料两侧同批改写才闭合（这正是采「同批改写」而非「跳过豁免」的理由：豁免会让钉文与函数新限定拼写脱节，恰是2.9裁决要防的用户可见不一致）。家族级`"tensor: …"`25处不动（留驻裁决），两枚家族级活钉登记为现状钉住：`stdlib_tensor_nd2.n:34`整句断言`e.message != "tensor: shape mismatch (2x2 vs 3x1)"`与`stdlib_tensor_length_mismatch_throws.run.stderr:1`（该语料在census 41枚内，其`tensor.add`调用面照改`tensor.kernel.add(...)`、断言文本与旁证文件一字不动——旁证文件按子串语义断言运行期stderr，`run_e2e_tests.py:67-69`/:951-972），改前即绿、改后即绿，不得顺手改写其文本。手册`library/19-tensor.md`示例与「每个函数都以全限定名调用」句改写（中英成对）；`05-expressions/operators.md`的`tensor.add(a, b)`等3行（en）/1行（zh）讲解改新限定形并补驱动导入句（中英成对，I6）。

- [ ] **Step 5: 钉与验证**

符号计数钉`kStdlibSymbolPin=340`重算；tensor迁移面41枚（含9枚改写后的op_*点名语料，其中`stdlib_tensor_reshape_negdim.n`的钉文句随tensor族跑绿）＋3枚探针＋op_*纯群10枚（零改写回归，按Step 1仪器清单点名）＋`test_module_import`跑绿；`--tree`布局判定过；守卫tensor.n条目删除。

- [ ] **Step 6: 提交**

```bash
git add stdlib/tensor.n stdlib/tensor/kernel.n src/native/tensor/tensor_native.cpp src/native/tensor/tensor_activation.cpp src/native/tensor/tensor_binary.cpp src/native/tensor/tensor_gather.cpp src/native/tensor/tensor_matrix.cpp src/native/tensor/tensor_reduce.cpp src/native/tensor/tensor_views.cpp src/compiler/builder/ExprResolverArrayOps.cpp tests/e2e/op_tensor_lower_root_import.n tests/e2e/op_tensor_lower_kernel_import.n tests/e2e/op_tensor_lower_wildcard.n tests/e2e/...(census清单点名41枚) tools/source_size_guard/allowlist.json docs/user_manual/zh/specification/library/19-tensor.md docs/user_manual/en/specification/library/19-tensor.md docs/user_manual/zh/specification/05-expressions/operators.md docs/user_manual/en/specification/05-expressions/operators.md
git commit -m "feat(stdlib): split tensor with kernels in tensor.kernel and rewire array-op lowering"
```

---

## Task 12: 版本收尾（验收1～9闭环）

**Files:**
- Modify: `VERSION`（0.13.17→0.13.18）、`CHANGELOG.md`与`CHANGELOG.zh-CN.md`（次版本条目，中英成对）
- Modify: `docs/dev/stdlib_public_surface.md`（按七包新布局全量重算：每模块逐条档位；43枚既有内部名＋六枚新叶共用名不再包外可达，逐枚核对；反向臂在同包兄弟模块经精确导入可解析可调用）
- Modify: `docs/roadmap.md`（三处登记：第五笔代价原生注册键结案、D5.2「顶层`protected`放宽到同包」条目结案、tensor拆分包排序结论）——**改前先与master线同步**（全局约束第5条：取master现值、并入、再叠加；收尾时镜像master）
- Modify: `docs/user_manual/SYNC_BASELINE`（随手册提交刷新，`tools/manual_sync_check.py --update`，漂移清零）
- Modify: `README.md`（若预置包布局有提及）

**Steps:**

- [ ] **Step 1: 文档面**——VERSION提升、双语CHANGELOG、surface文档重算、roadmap三处登记（含master同步流程）、SYNC_BASELINE刷新。
- [ ] **Step 2: 收尾批次验证**——ASan层、IDE树全量ctest（含Qt族；编译器＋导入＋预置包变更在此执行）、全量e2e、慢测试、手册五腿（`pytest`＋build/check×en/zh）；Release构建与Release e2e同点执行；多树重建并行。任一项红→修复后整批重扫（超时/文档类经取证只单独重跑失败条目）。
- [ ] **Step 3: 收尾批次自检**——对照spec第六节验收1～9逐条勾验；布局检查器真树模式最终跑一遍（七包全部≤500、无环、无遮蔽）；守卫七条目全部清空（七个超标文件全部拆完）。
- [ ] **Step 4: roadmap镜像master提交**（与v0.13.17先例同形态：master侧显式pathspec单独提交）。
- [ ] **Step 5: 提交**（`chore(release): v0.13.18`形态数笔；本地提交，推送/标签/制品留用户授权）。

---

## 附录A：迁移清单基线（2026-12-09普查，仪器＝`tools/stdlib_split_census.py`，每包任务开工重跑为准）

| 包 | 点名移出名的文件数 | 旧限定形处数（含字符串字面量） | 备注 |
|---|---|---|---|
| json | 10 | 56（8枚tests语料全部限定形，另2枚仅裸名） | stdlib侧导入方web.n不点名移出名，零改写 |
| net | 50 | 7 | 7处全在2枚直用原生名语料内（`net._tcpBind`等5枚原生名；spec勘察口径「6个文件7处」含注释提及与留根名）；其余48枚只补导入行；`net._icmpSendTo`/`net._lastErrorText`留根不属迁移面 |
| web | 18 | 331（20在字符串字面量内） | 通配8枚保类名裸形；`hexEncode`三处包内裸用零改动 |
| web.form | 6 | 68（23在字符串字面量内） | 全部经`import web.*;`到达，无精确导入方 |
| regex | 10 | 8（全在`stdlib_regex_quote.n`） | 其余9枚为裸名`RegexException`抛点，补导入即可 |
| http | 23 | 7（1在字符串字面量内） | stdlib侧3枚（client.n、web/form.n、web.n） |
| tensor | 41 | 174（1在字符串字面量内） | 每处改拼＋补导入；spec勘察口径88文件含页头提及，以census仪器为准 |

## 附录B：新叶同包可见名点定规则

43枚既有内部名（net 36、regex 6、web 1）清单见`temp/t10_layout.txt`各布局的「package-protected on move」行；六枚新叶（`web/pattern.n`、`web/media_type.n`、`web/multipart_scan.n`、`http/conn_buffer.n`、`regex/nodes.n`（引擎类型已计入43枚）、`regex/charset.n`）的新增顶层名**逐枚**在各包任务的Step 1以布局检查器`--regions`输出点定并记入该任务台账——spec D-2收益段明文要求不沿用量级。
