# master并入dev（v0.13.24）实施计划

> 依据spec：`docs/dev/dev_line_merge_v01324_design.md`（`7bdb3fc7`冻结版）。计划只裁到详细设计层：逐文件裁决、编码形状、命令形态与验收判据；不写代码全文。

## 计划期裁定（执行时原样沿用，变更须回spec补裁）

1. **合并对象＝执行日fetch到的`origin/master`现tip**（用户指令「github上master分支的推送的所有修改」＝全部推送内容；spec锚`93e9bf4c`只是立档时点读数）。tip前进时不缩小范围：重跑预演、对新增提交按spec§二原则逐条补裁决、更新本计划Task 4的hunk表后再动手。
2. **计时表**：三个ctest构型块（Debug/IDE/ASan）用本批首轮junit整块重录（`record --from-junit`，配方同v0.13.17计划）；e2e×3与ctest-Release沿用现表default行语义（新语料由default行覆盖，不增行），仅当批内红且取证指向合并代码变慢才对该构型批外兜底扫荡重录。
3. **提交形态**：合并提交承载全部冲突解＋NCU 2.36盖章＋版本/台账面；**手册批与基线刷新在合并提交之后执行**（`report()`列条走`git log <baseline>..HEAD`，master侧提交只有经合并提交第二父进入祖系后才可见、`--update`写的HEAD也只有落提交后才有对象——先例v0.13.17同构「基线由之后的基线刷新提交承载」）：批序＝合并提交（承载手册页编辑但不刷基线）→复核report()→`--update`→**独立基线刷新提交**（仅含`SYNC_BASELINE`，工具的纯基线豁免使它不产生永久自指漂移）。全部**本地提交，不推送不打tag**（spec§七）。审核腿发现项的修复为后续提交，随受影响族重扫。
4. **本会话工作树既有untracked面不处置不入库**：`.playwright-mcp/`、`grep.exe.stackdump`、`public/`、`t36chk/`——merge不被untracked阻挡，收尾核对仍在。
5. **门禁层**：合并批＝T1停靠层（编译器/VM/文法/序列化全动，异常展开、defer链、GC、序列化皆内存风险族；T1含Debug全量单测＋Debug全量e2e＋IDE树全量ctest＋ASan单测＋ASan e2e子集，映射必然全命中，T0腿单不另跑）。版本收口批（T2＋慢测试＋手册五腿＋Release/Release e2e）待用户授权tag后另起，不在本计划。

## Global Constraints

- **执行序总表**（物理任务序＝Task 1→13，两处例外后置）：Task 1重钉→Task 2泄漏扫描→Task 3合并发起/拓扑定形→Task 4逐类解冲突（含C2/C3语义迁移）→Task 5 NCU盖章→Task 6版本台账→Task 7文法重测→Task 8静默丢失扫描→Task 10`gate_python`统一→Task 11合并提交→**Task 9手册批（后置至此：判定、补缺、两步提交）**→Task 12构建＋T1门禁→Task 13全面审核腿。Task 9的编号次序即计划稿形成序，执行序以本表为准（`report()`机制见计划期裁定3）；Task 13审核腿若有修复提交触及用户可见面，手册补编辑与基线重刷按Task 9两步走循环一次（终态漂移仍须为零）。
- 合并裁决以spec§三A–G与§二三方归属法为准；语义冲突以两版spec（`generic_method_type_params_design.md`、`generic_struct_design.md`）＋dev异常面spec为准绳，master已交付用户可见面一条不丢。
- 注释统一英文、Conventional Commits英文、提交尾行`Co-Authored-By: Claude Code <noreply@anthropic.com>`（`-F`文件带绝对路径）。
- 不向下兼容；KISS；C2废弃文件不得残留树上（链接碰撞是已证危险机制）。
- 手册判定：`manual_sync_check.py`对本批全量列条逐条判定后体现在手册编辑；基线刷新随手册页提交走两步（手册页提交→`--update`→独立基线提交，裁定3），**不**随合并提交刷基线；终态基线漂移必须为零。
- 构建统一VS2022；三树重configure再重建（CTestTestfile、拷贝清单、TIMEOUT帽是configure期快照）；门禁判决只认判决行与退出码。

## Review Focus（每条都由指名任务的步骤钉住）

1. **旧格式制品在合并装载器下的拒绝诊断**——v2.33及更早`.ncu`在2.36装载器下须按既有「recompile」诊断拒绝、不静默错读（Task 12 Debug全量单测的`test_nculoader.cpp`版本下限臂全绿——hunk解在Task 4、门禁承载在Task 12）。
2. **闭合实例化catch×过滤器/备选的交叠序**——身份匹配先于过滤器、每异常×每子句恰一次语义不破（Task 4-C3步＋Task 12受影响e2e）。
3. **defer链与异常展开在逐臂身份匹配下的交互**——多边界drain打断、同帧catch再入等v0.13.23钉死的行为不回退（Task 12 e2e 36族＋ASan腿）。
4. **`--no-debug-info`产物在合并行号表代码下的一致性**——空行号表不破链接器stride走查与回溯（Task 12 e2e `dbg_pos_nodebug`＋Debug单测`test_debugger_linetable`）。
5. **`gate_python`统一后门禁工具自检不破**——`NLANG_GATE_PY`残留引用清零、selftest stub门在新解析器下逐门绿（Task 10扫描＋Task 12 `gate_selftest`腿）。

---

### Task 1: 执行日重钉

**Files:**
- Create: `temp/v24/repin_log.txt`、`temp/v24/mergetree-exec.txt`

**Interfaces:**
- Consumes: spec§二的36文件/67 hunk/1组悬空读数（钉锚`93e9bf4c`×`1bcd26bc`）。
- Produces: Task 3的冲突处置核对基准；master前进时的补裁决清单。

- [ ] **Step 1: fetch与现tip核对**

```bash
git fetch origin
git rev-parse --short=8 origin/dev
git rev-parse --short=8 origin/master
git log --oneline dev..origin/dev | head        # 期望: 空（dev无远端新进）
git status --porcelain | grep -v '^??'          # 期望: 空（无tracked脏面）
```
Expected: origin/master＝`93e9bf4c`或前进；dev侧干净。多出tracked脏面先取证归属再动，不带病合并。（逐revision调用`rev-parse`：本仓git 2.27.0的`--short`不接受多revision。）

- [ ] **Step 2: 重演merge-tree与数字对表**

```bash
git merge-tree 8ba8a9e6 origin/master dev > temp/v24/mergetree-exec.txt
grep -c "^+<<<<<<<" temp/v24/mergetree-exec.txt
```
Expected: tip未动则67 hunk、36文件、1组悬空，与spec逐项同数。tip前进则记下新hunk数与新增文件，对新增提交逐条补裁决（按spec§二原则）写进`temp/v24/repin_log.txt`并回写本计划Task 4表后继续。任何不合停下重推spec数字，不带差执行。

- [ ] **Step 3: 两侧新增ctest条目清点**（Task 12 Step 2条目数核对的前置数据；注册形态三种都要数：顶格`add_test`、缩进块内`add_test`〔Python/heredoc块〕、`nlang_add_qtest`包装器）：

```bash
git diff 8ba8a9e6 origin/master -- tests/CMakeLists.txt | grep -cE "^\+ *(add_test|nlang_add_qtest)"
git diff 8ba8a9e6 dev -- tests/CMakeLists.txt | grep -cE "^\+ *(add_test|nlang_add_qtest)"
```
Expected（2026-12-19实测）：master侧1条（`struct_row_layout_tests`经`nlang_add_qtest`，无顶格`add_test`）；dev侧12条（顶格6＋缩进6，其中`exitcodes_${exit_case}`是foreach模板、configure期按语料展开多枚——计数记**注册行数**12，条目展开数由Task 12重configure后各树`ctest -N`实读）。清点值写`temp/v24/repin_log.txt`，Task 12 Step 2以「合并前条目数＋新注册行（模板行按展开后实读）」对账。

- [ ] **Step 4: 取证归档**——各Expected实测连命令写`temp/v24/repin_log.txt`。

### Task 2: 泄漏扫描与合并前置

**Files:** Create: `temp/v24/leak_scan.txt`

- [ ] **Step 1: 泄漏扫描**（既定惯例，先于任何提交面成型）

```bash
git diff --name-only --diff-filter=A 8ba8a9e6 origin/master > temp/v24/leak_scan.txt
grep -iE "superpowers|CLAUDE|claude-|\.claude|playwright-mcp" temp/v24/leak_scan.txt
```
Expected: 命中为空。有命中则该文件不随合并入树（`git rm --cached`于解冲突阶段），通报用户。

### Task 3: 发起合并与文件拓扑定形

**Files:** Modify: 全部66个双侧共改文件（解冲突见Task 4）。

**Interfaces:**
- Consumes: Task 1基准。
- Produces: merge进行中状态的工作树（36文件带标记、其余已自动并入），rename配对已验证、C2危险双新增已按裁决消解。

- [ ] **Step 1: 发起合并**

```bash
git merge origin/master
```
Expected: 因冲突停在merge进行中状态；`git status --porcelain`的冲突标记集＝Task 1预演36文件的35个直接冲突（`StatementResolverSwitch.cpp`的UU出自rename配对，顶替`SwitchTry.cpp`的modify/delete位）——即标记集与36文件按C2拓扑对账等值，不是逐名same-set。`SwitchTry.cpp`呈deleted-by-them；若rename检测未触发（相似度阈值边缘），该文件改动按C2裁决手工并入Switch.cpp。

- [ ] **Step 2: rename配对与C2危险消解（先于逐文件解冲突）**

```bash
git status --porcelain | grep -E "SwitchTry|ResolverSwitch|ResolverTry"
```
Expected: `StatementResolverSwitch.cpp`为UU（dev对旧文件的try半区删除已随rename并入）；`StatementResolverException.cpp`与`StatementResolverTry.cpp`各为已暂存新增（双侧新增git不报冲突）。**立即执行C2裁决的机械半**：

```bash
git rm --cached src/compiler/builder/StatementResolverTry.cpp
rm -f src/compiler/builder/StatementResolverTry.cpp
```
（先不落盘语义迁移——master文件的`ArgTreeHasOpenLeaf`与实例化解禁逻辑在Task 4-C2读`git show origin/master:...`迁入`StatementResolverException.cpp`；本步只保证废弃文件不进树。）

- [ ] **Step 3: 单侧干净删除核对**

```bash
git status --porcelain | grep -iE "xacc_fn_private/|err_catch_generic|DisassemblerCalls.h|DisassemblerPrim.h|DisassemblerWalk"
```
Expected: dev的`xacc_fn_private_qualified/unqualified`与`_bare_type_param`、master的`err_catch_bare_type_param.n`均在树；旧三头件与`err_catch_generic_type.n`不在树。`src/compiler/CMakeLists.txt`须同步不再列`StatementResolverTry.cpp`（并入TU清单核对，Task 4-G）。

### Task 4: 逐类解冲突（36文件67 hunk，按spec§三类裁决）

**Interfaces:**
- Consumes: spec§三A–G；Task 3的拓扑定形。
- Produces: 无标记冲突的merge进行中树；C2/C3语义迁移完成。

**解法总表**（hunk数按Task 1重演实数；裁决列引用spec类；冲突文件恰36个、hunk合计67，与预演逐项对账）：

| 文件 | hunk | 裁决 |
|---|---|---|
| `tests/test_vm/test_nculoader.cpp` | 8 | A/B/C3：两侧新增wire臂全保留（method-own表、行号表、defer/filter、struct行尾、约束列表、实例化描述符），期望minor统一改2.36、版本下限臂按相对常量保留 |
| `docs/user_manual/en/specification/formats/28-ncu.md` | 6 | A/F：按2.36全字段事实融合两侧增量段（Task 5 Step 3统一重写，中英成对） |
| `docs/user_manual/zh/specification/formats/28-ncu.md` | 5 | 同上 |
| `src/core/Disassembler.cpp` | 3 | C：dev新架构为底座，master增量按语义迁入 |
| `src/core/DisassemblerCalls.cpp` | 3 | C：三处`own=0x`打印迁入新表打印器；旧头维持删除 |
| `include/nlang/core/CompiledModuleRecords.h` | 3 | A＋C3：master的`DefaultValueDesc`独立头提取保留（`#include "DefaultValueDesc.h"`）、dev的`#include "LineTable.h"`保留、`TryBlock`行改C3编码（下述） |
| `CHANGELOG.md` | 3 | E：成序按交付日期倒序（同日后stamp者居上）——终序`[0.13.24]`、`[0.13.21]`、`[0.13.22]`、`[0.13.20]`、`[0.13.23]`、`[0.13.18]`、`[0.13.19]`；`[0.13.19]`节取master回填版；`[0.13.24]`节新写（语言面六束九项＋NCU 2.36＋ABI不变） |
| `CHANGELOG.zh-CN.md` | 3 | 同上，逐段成对 |
| `tests/test_vm/test_vm.cpp` | 2 | C3/B：实例化catch与defer臂用例并收 |
| `tests/test_vm/test_nculinker.cpp` | 2 | A：链接重映射新记录臂并收、版本期望2.36 |
| `src/core/ModuleSaverRecordsFuncs.cpp` | 2 | A：函数记录字段序＝dev现序（deferredBlocks、行号表）＋master增量（method-own表、struct行尾、约束列表）合流，逐字段注记重写 |
| `src/compiler/codegen/EmitStmtTry.cpp` | 2 | C3：per-arm身份发射——`DescriptorIndexFor`按master逻辑迁入、臂级写`armDescRowIdxs`、普通类`kNoInstDescriptor`、`tryBlocks.push_back`按C3字段序 |
| `docs/roadmap.md` | 2 | E：v0.13.20/21条目取master现值按交付事实收口、新增v0.13.24条目（Task 6 Step 3定稿） |
| `src/vm/CallFrame.h` | 1 | C3：帧侧按臂pending状态保留dev，捕获路径核对实例化身份读取面 |
| `src/vm/VmExecutorFrames.cpp` | 1 | C3：master的`excDescRowIdx`比对逻辑（`origin/master:src/vm/VmExecutorFrames.cpp:203-233`形态）迁入dev的`typeIndices`循环内 |
| `src/vm/VmExecutorOps.cpp` | 1 | C3：展开路径按臂先身份后过滤器 |
| `src/core/OpCodeTable.cpp` | 1 | B：名字表并集去`DebugInfo`增11，`static_assert`对`OP_Count`仍闭合（期望135条） |
| `src/core/NcuLinkerRecords.cpp` | 1 | A：链接器对2.36新增记录面逐类携带 |
| `src/core/NcuLinkerRemap.cpp` | 1 | A：重映射表吸收新记录行 |
| `src/core/NcuLinkerRemap.h` | 1 | A：同上接口面 |
| `src/core/ModuleLoaderRecords.cpp` | 1 | A：装载2.36七项增量＋C3平行臂向量校验（等长、哨兵域） |
| `src/compiler/grammar/nlang.y` | 1 | D：产生式段融合（master约束合取/struct声明段×dev defer/when/备选段不重叠，按两侧并收）；bison重测在Task 7 |
| `src/compiler/CMakeLists.txt` | 1 | G：TU清单并集——master新TU（`StatementResolverTry.cpp`除外已废弃）＋dev新TU全收；生成器段两侧并收 |
| `include/nlang/core/CompiledModule.h` | 1 | A：`NCU_FORMAT_MINOR`与格式史注记合流（Task 5 Step 1） |
| `include/nlang/core/BytecodeStrides.h` | 1 | B：strides并集按master实测组移——`kStrideKindWord`加`OP_Default_T`；two-words组移出`OP_CallMethod`/`OP_CallMethodDirect`（各携ownDesc第三操作数）；three-words组移出`OP_AllocStruct`（入four-words，得OP_New同形第四词descIdx）；`OP_BitNot_T`/`OP_CheckLiteralDomain`新增入各自组；`WidestStride()`迭代组表自动吸收，逐组核对无重复成员 |
| `include/nlang/core/BytecodeOps.h` | 1 | B：枚举并集——master组6枚在表尾、dev组5枚随后、`OP_DebugInfo`删除随dev；调用族三处ownDescIdx操作数注释逐句合流；v2.34/2.35字面入Task 5清扫 |
| `docs/user_manual/{en,zh}/specification/index.md` | 各1 | F：面并集融合（master泛型面×dev异常面页行），中英成对 |
| `docs/user_manual/{en,zh}/specification/08-exceptions/index.md` | 各1 | F：同上；catch实例化句与dev的defer/when节共容 |
| `docs/user_manual/SYNC_BASELINE` | 1 | F：取dev值`e8d6fb40`（Task 9 Step 3随合并提交重刷） |
| `tests/e2e/families/36-exceptions.txt` | 1 | G：行并集去重 |
| `tests/gate_time_reference.txt` | 1 | G：行并集；新ctest条目计时行由Task 12首轮junit补录 |
| `tools/gate_tier.sh` | 1 | G：采master的`gate_python.sh`解析器，override名统一`NLANG_GATE_PYTHON` |
| `tools/gate_selftest.sh` | 1 | G：stub门走解析器；`NLANG_GATE_PY`引用清零 |
| `VERSION` | 1 | E：`0.13.24` |

（表外双侧共改文件恰30个、为干净自动并入，全部归Task 8点名清单逐个核语义无遮蔽——实测清单：`docs/user_manual/{en,zh}/specification/02-grammar.md`、`03-program-structure/declarations.md`、`reference/known-limitations.md`（中英各三）、`include/nlang/compiler/SyntaxNodeConsts.h`、`src/compiler/builder/ExprResolver.cpp`、`ExprResolver.h`、`ExprResolverMemberFields.cpp`、`StatementResolver.h`、`StatementResolverTypes.cpp`、`src/compiler/codegen/EmitStaticInit.cpp`、`EmitStmtForeach.cpp`、`VmBackend.h`、`src/core/CMakeLists.txt`、`src/core/DisassemblerPrim.cpp`（**C类`case RTK_TypeParam`打印增量的宿主，Task 4-C步指名核对落位**）、`ModuleLoaderRecords.h`、`ModuleSaverRecords.h`、`src/vm/CMakeLists.txt`、`src/vm/VmExecutor.cpp`、`VmExecutor.h`、`VmExecutorDebug.cpp`、`VmExecutorOpsBox.cpp`、`VmExecutorOpsObjects.cpp`、`tests/CMakeLists.txt`、`tests/e2e/families/66-generic-interfaces.txt`、`69-web.txt`、`tools/gate_tier_sandbox.py`、`tools/source_size_guard/allowlist.json`。30项与66−36逐一对账（`comm`实测派生）。）

**C3编码形状（定死，实施不再议）**：`TryBlock`＝`{startPc, endPc, handlerPc, typeIndices[](u16臂向量), armDescRowIdxs[](u16平行臂向量、等长、非泛型臂`kNoInstDescriptor`=0xFFFF), catchLocalOff, filterPc}`；序列化序＝typeIndices行后紧跟armDescRowIdxs行（各：u16 count＋行）；装载校验等长＋哨兵域；分派按臂序：类行匹配→（`armDescRowIdxs[i]`≠哨兵时）实例化描述符身份比对→`filterPc`过滤器（dev每异常×每子句至多一次语义不变）→LCA绑定沿dev。

**C2语义迁移（在Task 4内完成，读master原文件迁入）**：`git show origin/master:src/compiler/builder/StatementResolverTry.cpp`的`ArgTreeHasOpenLeaf`与`RejectGenericCatchType`（闭合实例化放行、bare type parameter与open leaf拒绝、两臂诊断句）迁入`StatementResolverException.cpp`的`GateCatchTypeArms`路径，诊断按dev按臂报告结构改写；master源文件内的中文注释一律以英文转写迁入（注释统一英文纪律）。验收＝master语料`err_catch_bare_type_param.n`、`err_catch_openleaf_still_rejected.n`逐字绿＋dev语料36族全绿。

- [ ] **Step 1–N: 按上表逐文件解冲突**。类间最小验证在**全类解完、标记清零后**一次进行（merge进行中树上带未解标记跑构建必假败）：A/B/C/C3类全解后过`nlang_core`/`nlang_compiler`/`nlang_vm`目标构建；文档面类（E/F/G与手册、台账）按行数/序核对；文法类解完即进Task 7的bison重测。
- [ ] **Step 末: 标记清零核对**

```bash
git diff --name-only --diff-filter=U
```
Expected: 空。

### Task 5: NCU 2.36盖章与注释清扫

**Files:** `include/nlang/core/CompiledModule.h`（`NCU_FORMAT_MINOR`=36＋格式史注记合流）、`BytecodeOps.h`等注释字面、装载/链接/保存面注记、`docs/user_manual/{en,zh}/specification/formats/28-ncu.md`。

- [ ] **Step 1: 常量与格式史**——`NCU_FORMAT_MINOR`→36；`CompiledModule.h`格式史注记重写为单线史：v2.34（dev：defer/filter记录）→v2.35（dev：行号表）→v2.36（合并：ownDesc通道与method-own表、try块行实例化描述符行〔折入dev逐臂向量〕、struct布局通道、模板struct行、约束合取列表）；注记不写「master/dev两线」过程叙事（git史为记录），只写合并后格式的字段事实。
- [ ] **Step 2: 注释字面清扫**——全树grep`v2.34\|v2.35`的bump叙事注释改指2.36或按语义删（`grep -rn "v2\.3[45]" src/ include/ | grep -v "format history\|CompiledModule.h"`期望清零或逐条注记为新序）。
- [ ] **Step 3: 28-ncu手册章**——中英成对按2.36全字段事实重写（七项增量逐段，行号表与defer/filter节保留dev版文风）。

### Task 6: 版本与台账定稿

- [ ] **Step 1: `VERSION`**＝`0.13.24`（Task 4已解hunk，本步核对）。
- [ ] **Step 2: CHANGELOG双文**——按E类终序落位；`[0.13.24]`节日期2026-12-19、首段一句话定位（master线v0.13.20/21并入dev的合并版）、Added语言面承载项按spec§三E枚举（泛型方法、泛型struct、约束面打磨批〔合取、字面量、诊断锚定、enum入ordered〕、catch闭合实例化、`default(T)`、用户泛型lambda注解——六束九项）＋Wire（NCU 2.36）＋显式记ABI不变；中英逐段成对。
- [ ] **Step 3: roadmap**——v0.13.20条目收口为「已交付2026-12-17」、v0.13.21条目按12-19交付事实定稿（打磨批四项落版、a/b插版阀未启用、lambda注解移交出口按20实录闭环）；新增v0.13.24条目（合并版：并入范围、NCU 2.36、ABI 13、判据引用spec）；0.13.x节其余条目与0.14.x节不动。
- [ ] **Step 4: `docs/dev/README.md`**——核对master带来的两份设计文档（`generic_method_type_params_design.md`、`generic_struct_design.md`）是否已有索引行，缺则补（状态列「现行」，一行摘要）。

### Task 7: 文法重测

**Files:** `src/compiler/grammar/nlang.y`（台账头注记）

- [ ] **Step 1: bison全量重测**

```bash
bison -v -o /tmp/nlang.tab.cpp src/compiler/grammar/nlang.y 2>&1 | grep -E "conflicts"
```
Expected: 得融合文法实数s/r与r/r；对表：合并基74/38、dev侧74/38（defer/when三产生式零新增）、master侧74/51（约束位13笔r/r）——融合计数须能在两侧既有冲突族上逐态归因（`-v`报告：dev的lambda覆盖态族、master的约束位拒绝臂族全部在册）。**任何新增冲突态须逐态归因写进台账新条目**，无归因不得落。
- [ ] **Step 2: 台账条目**——头注记补「2026-12-19 v0.13.24融合重测：N s/r＋M r/r（归因：…）」。

### Task 8: 第二类静默丢失扫描（双向）

**Files:** Create: `temp/v24/silent_loss_scan.txt`

- [ ] **Step 1: 点名全表逐项核**（spec§二清单）——两侧各新增TU的同符号定义冲突（C2已消解，`nm`或grep复核`Access(SnTryStmt)`全树唯一宿主）；干净双侧共改文件全量核语义无遮蔽（Task 4表尾括号所列30文件——重头语义面`VmExecutor.h`、`VmBackend.h`、`ExprResolver.h`、`ExprResolverMemberFields.cpp`、`StatementResolver.h`、`StatementResolverTypes.cpp`、`DisassemblerPrim.cpp`逐处diff3重建归属，其余按行级并收核对）；枚举三面（`BytecodeOps`/`Strides`/`OpCodeTable`）对11新枚举一致（135条闭合；strides组移实测清单：`OP_CallMethod`/`OP_CallMethodDirect`出two-words入own三词组、`OP_AllocStruct`出three-words入four-words、`OP_Default_T`/`OP_BitNot_T`/`OP_CheckLiteralDomain`新增入组——逐组核对）；families三文件（36冲突外，66/69干净并入核对行并集）；`gate_time_reference.txt`行并集；`allowlist.json`并集；CMake四个TU清单与stdlib拷贝清单（对照实际目录；configure期快照陷阱在Task 12重configure兜底）；`gate_python`站点全集（`grep -rn "NLANG_GATE_PY\b"`期望仅解析器内部、且override名已统一）；手册index交叉引用；roadmap整文件节序（对照合并前版逐节在位：项目背景、版本史与排期〔双线年表/0.12.x/0.13.x/未定版挂账〕、0.14.x节〔现状挂账/已交付〕、远期特性、实施优先级、文档索引）。双向各跑一遍：master新增内容在合并树可见（`git diff 8ba8a9e6 origin/master --stat`的每一改面在`git diff 8ba8a9e6 HEAD`有对应落点）＋dev新增内容同理。
- [ ] **Step 2: 记档**——逐项判定写`temp/v24/silent_loss_scan.txt`，任一项丢失即回Task 4补。

### Task 9: 手册批（执行序在Task 11之后、Task 12之前——见计划期裁定3的机制说明；页编辑内容在Task 4/5解冲突时已成形，本任务做判定、补缺与提交承载）

- [ ] **Step 1: 全量列条判定**——`D:/dev/miniconda3/envs/py313/python.exe tools/manual_sync_check.py --repo .`：期望列条合计**70条**＝dev侧11条（基线`e8d6fb40..HEAD`实测10条已含spec提交`7bdb3fc7`，执行时点再计入计划文档提交1条）＋master侧实列58条（62条中4条纯基线提交`93e9bf4c`/`6bed81f2`/`5ed28bb0`/`e27669bf`被工具豁免）＋合并提交1条（`report()`的`git log <baseline>..HEAD`无`--no-merges`，合并提交与普通提交同列）。逐条判定（master侧语言面已由master自己的手册批承载于并入页、合并树核对在位；dev侧docs-only条目判not user-visible；语言面/标准库面/诊断文案/退出码/ABI五类逐条对号）。条数有出入按逐条对号处置（豁免边界±1），不按总数停摆。
- [ ] **Step 2: 缺口编辑＋样式校验**——判定「未体现」条目逐个体现在手册编辑（预计集中在`08-exceptions`的catch实例化句）；每改一页跑该页样式与snippet校验（docs腿构成件按页预跑即可；手册五腿的批级跑法归T2收口批，本计划门禁面不含docs腿——Task 12的T1不带`--docs`）。
- [ ] **Step 3: 手册页提交与基线刷新**——两步走（`--update`写的是执行时HEAD，先提交手册页再刷基线，工具实态：`update()`取`resolve("HEAD")`写入12位短哈希）：
  1. 暂存全部改动手册页（**不含`SYNC_BASELINE`**），`git commit -F temp/v24/manual-sync-commit.txt`（正文一句「reflect the merged v0.13.24 surface in the manual」＋尾行署名）。
  2. `--update`（写手册页提交的HEAD）→暂存`SYNC_BASELINE`→`git commit -F temp/v24/baseline-commit.txt`（「docs(manual): refresh the sync baseline to the v0.13.24 manual batch」＋尾行署名；该提交纯基线、被工具豁免不自指）。
  复核：`report()`期望「no drift」——手册页提交虽不在纯基线豁免内，但它就是新基线所记HEAD，`git log <baseline>..HEAD`不再列它。

### Task 10: `gate_python`站点统一

- [ ] **Step 1: 解析器落位**——`tools/gate_python.sh`入树（master带来），override名改`NLANG_GATE_PYTHON`（`if [ -n "${NLANG_GATE_PYTHON:-}" ]`）；三个候选路径保留。
- [ ] **Step 2: 全站点核对**——`grep -rn "NLANG_GATE_PY\b" tools/ tests/`期望清零（CMake的`NLANG_GATE_PYTHON`站点本就同名、零改动）；`gate_selftest.sh`stub门经解析器解析；`gate_tier.sh`/`gate_tier_sandbox.py`/`gate_time_selftest.sh`逐个走查。
- [ ] **Step 3: 自检**——`bash tools/gate_selftest.sh`全绿（a10/a20门）。

### Task 11: 合并提交（本地）

- [ ] **Step 0: 计划文档先行落盘**——本计划文件先落独立docs提交入树（spec冻结提交`7bdb3fc7`之后、合并发起之前）；执行起点核对`git log --oneline -1 -- docs/dev/dev_line_merge_v01324_plan.md`有提交，无则先落（先例「两文档先提交再合并」纪律：合并提交的双亲必须是干净的树尖）。

- [ ] **Step 1: 暂存面核对（逐文件点名，不用排除式`-A`）**

```bash
git add $(git diff --name-only --diff-filter=U)    # 已解标记文件
git add src/ include/ tests/ tools/ docs/ VERSION CHANGELOG.md CHANGELOG.zh-CN.md CMakeLists.txt
git status --porcelain | grep -v '^??'
```
Expected: 暂存面＝合并全量（按`git diff --cached --stat`总量对Task 1预演的改动总量）；工作树无UU残留；untracked四件（`.playwright-mcp/`等）与本计划文档已在HEAD、不入暂存面；`StatementResolverTry.cpp`、旧三头件、`xacc_fn_private/`旧名、`err_catch_generic_type.n`均不在暂存面。`docs/`点名加暂存时确认不含`temp/`（temp在`docs/`之外，无泄漏面）。

- [ ] **Step 2: 提交**——`git commit -F temp/v24/merge-commit.txt`（正文：merge定位、语言面承载项（按束点数：泛型方法、泛型struct＋约束面打磨批〔合取、字面量、诊断锚定、enum入ordered〕、catch闭合实例化、`default(T)`、用户泛型lambda注解——与spec§三E同枚举）、NCU 2.36、C2/C3裁决一句、本地不推送；尾行署名）。Expected: 合并提交落成；`git log --oneline -1`双亲可见（dev与origin/master）。

### Task 12: 构建＋T1门禁批

**Files:** Create: `temp/v24/batch1/`

- [ ] **Step 1: ASan腿VS2022复核先行**——`F:/nlang-builds/dev/build-asan`以VS2022重configure＋全量重建；单测冒烟一枚插桩二进制（实测目标名形态如`tests/Debug/test_scratch.exe`——用asan树对应`test_scratch`或任一既有单测exe）能启动则ASan腿正跑；否则沿v0.13.22欠账顶替（build-dev顶替跑通＋尺带红线照实记录）并在`repin_log.txt`记「VS2022复核不治」的实测证据。
- [ ] **Step 2: 三树重configure＋全量重建**——`build-dev`、`build-ide`、`build-asan`全Debug配置（ASan树按其插桩配置）；裸configure再`cmake --build --config Debug --parallel`。Expected: 三树构建零错；每树ctest条目数＝合并前该构型条目数＋Task 1 Step 3清点的新注册行数（模板行按configure后`ctest -N`展开实读）；`stdlib/*.npkg`均新于stdlib源。
- [ ] **Step 3: T1批**

```bash
mkdir -p temp/v24/batch1
bash tools/gate_tier.sh T1 \
  --master-tree E:/cases/nlang/dev/build-dev \
  --asan-tree F:/nlang-builds/dev/build-asan \
  --ide-tree F:/nlang-builds/dev/build-ide \
  > temp/v24/batch1/batch1.log 2>&1; echo "BATCH1_RC=$?" | tee temp/v24/batch1/batch1_rc.txt
```
Expected（计划内红仅限）：`T-guards-complete`因新ctest条目MISSING计时行报红——记下行数，其余腿全绿（Debug全量单测、Debug全量e2e全清单、IDE树全量ctest、ASan单测、ASan e2e子集）。任何超清单红按真回归处置：修复→后续提交→本批作废重扫。
- [ ] **Step 4: 新条目计时行补录＋reconfigure＋复批**——首轮junit（`ls -t temp/tier/gates | head -1`取批次目录）`record --config ctest-{Debug,IDE,ASan} --from-junit`各增补缺失行；三树裸configure；重跑Step 3同一套腿单。Expected: 全绿；`check-complete`/`check-orphans`/`check-timeouts`三树全过；`BATCH1_RC`=0。

### Task 13: 全面审核腿（spec§五，用户指令）

- [ ] **Step 1: 双维第三方审核**——独立评审代理（dev会话限1并发），对象＝合并基`8ba8a9e6`以来dev线全部引入面（v0.13.18/22/23交付面）＋本次合并融合点，架构＋代码质量两维；重点：C3逐臂融合的身份/过滤器序、C2迁移后的catch诊断面、NCU 2.36七项增量编码完备、枚举135闭合、门禁工具统一无残留、文档中英成对、roadmap收口无孤条。
- [ ] **Step 2: 处置循环**——Medium及以上修复（TDD：先红后绿）＋受影响族重扫到零新发现；仅Low/Info修正后收口。修复为合并提交之上的后续提交，仍不推送。
- [ ] **Step 3: 收口报告**——评审轮次、发现与处置、门禁实录、ASan腿裁定、待用户授权面（推送、tag v0.13.24、T2收口批）逐项列明。

---

## Self-Review记录（写作时自检，非第三方审查替代）

- **Spec覆盖**：§一完成判据→Task 3/4/8/12/13；§二前置（重演、三方归属、静默丢失、泄漏）→Task 1/2/8；§三A→Task 4/5、B→Task 4、C→Task 4、C2→Task 3/4、C3→Task 4、D→Task 4/7、E→Task 6、F→Task 9、G→Task 4/10；§四→Task 12（T1批、VS2022复核、本地提交）与计划期裁定3/5；§五→Task 13；§六执行序列→按Global Constraints执行序总表承载（Task 9后置与Task 10浮动系对spec字面序的两处显式偏离，机制依据＝计划期裁定3；其余步骤序与spec§六.3一致）；§七→Task 13 Step 3转呈。
- **占位扫描**：无TBD/TODO；裁决均落文字或指名步骤；命令均可执行形态。
- **一致性**：数字锚（8ba8a9e6/93e9bf4c/1bcd26bc、36/67/1组、125/135、74/38与74/51、e8d6fb40、干净30、列条58＋11＋1＝70、ctest注册行1＋12、strides实测组移清单）全文一致；C3编码形状在Task 4表与正文单一定义（`armDescRowIdxs`两处同名）；Try.cpp废弃在Task 3（机械半）与Task 4（语义半）两处表述衔接；计时表「首轮junit补录→reconfigure→复批」与v0.13.17先例同构；Task 9两步走（手册页提交→`--update`→独立基线提交）与Global Constraints、计划期裁定3三处同文。
