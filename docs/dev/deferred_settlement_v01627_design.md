/*---
    deferred_settlement_v01627_design.md — v0.16.27 概要设计：
    递延四项清账（SIMD 尾部越界读、docs 门禁缺席、ASan 整树转绿、
    source_size_guard 债务）
    状态：已交付（2026-12-27；四项全部清账——SIMD尾越界修复、docs门禁四面在场、ASan整树开泄漏检测全量转绿、尺寸债务清偿且守卫回归CI；依据用户裁定
    「1~4这一版本都应该解决，不要推迟到后面，不需要兼容，合理性优先」
    与「对于复杂问题，先设计后实现」）
-----------------------------------------------------------------------------*/

# v0.16.27 递延四项清账 概要设计

基准：master-wt `925645f4`（v0.16.27 成版收尾树，未推送，可在同版本内
扩展）。四项在收尾评审中登记为递延（f3710d8a 及既有 roadmap 行），用户
裁定全部就地清账，不递延、不保兼容、合理性优先。

## 一、背景与问题

### 1.1 四项递延问题的现状证据

**项三（ASan 整树转绿）**是本设计的架构核心。WSL build-asan 树全量
ctest（`ASAN_OPTIONS=detect_leaks=0` 构建，`detect_leaks=1` 加
`--output-on-failure` 跑）95 项失败，验尸分类：

| 类别 | 数量 | 特征 |
| --- | --- | --- |
| 泄漏退出（同根族） | 82 | 测试功能本身通过，退出时 LSan 报泄漏导致非零退出码 |
| 无 LSan 报文失败 | 11 | 主导假说：测试拉起的工具子进程（ncc 等）自身泄漏传染退出码 |
| native_tensor_sse2 | 1 | 堆越界读，即项一（4096%4=0 恰是触发形） |
| source_size_guard | 1 | 债务未清，即项四 |

代表测试：threads_tests、e2e_compile、static_init_tests、
lambda_parse_tests、glr_matrix_tests、default_exprdesc_tests、
parser_corpus_tests、cast_chain_tests。threads_tests 单测重跑：525 个
直接泄漏根、9137 次分配、336965 字节；调用栈 23800 帧过 ModuleBuilder、
零帧过 Interpreter——泄漏全部来自进程内编译，不是解释器运行时。

census3 全局族谱（直接/间接分立口径）：

| 族 | 规模 | 性质 |
| --- | --- | --- |
| yylex 起源分配 | 1696 块 / 770KB | 直接根，无任何泄漏块持有 |
| CreateChildNodes/SnNewExpr | 812 块 | 直接根，视图句柄 |
| TU 树成员 | 380KB | 间接根，被泄漏壳持有 |
| ScriptLocation 克隆 | 289KB | 间接根，被泄漏壳持有的成员持有 |
| SnSuperCallStmt | 15 块 | 直接根，视图句柄 |
| yyparse GLR 残渣 | 12 块 | 直接根 |
| SynthExprDesc | 3 块 | 直接根 |
| 测试主函数裸 `new BuildEnvironment` | 2 块 | 直接根 |

**项一（SIMD 越界读）**：`src/native/tensor/VecReduceSse2.cpp` 两处。
`SumF32Sse2`（:31-40）主循环 `i+4<=count`，除 `:33` 的合法整组加载
`_mm_loadu_ps(cells+i)` 外，`:35` 为取高两车道再加载
`_mm_loadu_ps(cells+i+2)`——越组界读两个 f32。`AddIntoF64FromF32Sse2`
（:193-200）`:197` 同一习语。触发条件 `count%4∈{0,1}`。AVX2 孪生体
干净（`VecReduceAvx2.cpp:48/:236`，`i+8<=count` 下独立的 128 位高半
加载）。`tests/test_native_tensor/TestReduce.cpp` 只喂 4096（4 的倍数，
恰触发越界）与 cols=7，非 4 倍数计数对 Sum/Dot 平铺核零覆盖。

**项二（docs 门禁缺席）**：`nlang_docs_pytest` 只在
`NLANG_BUILD_DOCS=ON` 时登记（tests/CMakeLists.txt:3920），而该选项
又在 configure 期硬性要求 mkdocs 可导入（CMakeLists.txt:532-542）。
四面实测：

| 面 | NLANG_BUILD_DOCS | 门禁 | pytest 可导入 | mkdocs 可导入 |
| --- | --- | --- | --- | --- |
| Windows build-master | ON | 有（226 项） | 有 | 有 |
| WSL build-dbg | OFF | 无（225 项） | 有 | 无 |
| WSL build-asan | OFF | 无（225 项） | 有（user-site） | 无 |
| GitHub Actions linux_ci | OFF（显式） | 无 | 无（无 pip 步骤） | 无 |

后果即 0.16.26 踩过的坑：规格锚点漂移在除 Windows 外的所有面上无人
拦截（roadmap :217 登记在案）。

**项四（source_size_guard 债务）**：四处超限，allowlist 整文件豁免无
自动到期，条目与 roadmap 行须与修复同笔删除。

### 1.2 AST 所有权架构实测（as-found）

修复前先把架构读准。所有权分四层，层间契约如下：

1. **节点图**：父持有子。`Node::AddChild` 要求未挂靠节点，替换/摘除
   即析构（SyntaxNode.cpp:84-101、:123-142）。删父即删子树。
2. **视图**：`MutableChildNodeList`/`ChildFieldList` 是父节点子表的
   非持有型筛选视图（NodeContainers.h:296-409），但视图对象本身独立
   `new`（SyntaxNode.h:362-383 `CreateChildList`）。谁持有视图对象，
   谁负责删。多数持有者用 `m_upMembers`/`m_upStatements` 等
   unique_ptr；两个例外用裸指针（见 3.2）。
3. **编译单元**：`TranslationUnit` 以 unique_ptr 持有自己的根壳
   （TranslationUnit.h:149），解析产物归单元所有。
4. **树**：`SyntaxTree` 持树根（unique_ptr，SyntaxTree.h:74）与一张
   非持有的导入节点索引（:75，`RuntimeNode*` 到 `SyntaxNode*`，服务于
   BuildFromRuntime 镜像与运行时 RTTI 反查）。`Clear()` 即释放根加清
   索引（SyntaxTree.cpp:47-51），仅 `~ModuleBuilder` 调用
   （ModuleBuilder.cpp:48）。

`SnNamespace::MergeFrom` 的排空语义（SnMisc.cpp:51-87）：`MAK_Add`
把成员从输方成员表 erase 并重挂到赢方（所有权随挂靠转移）；`MAK_Merge`
递归排空同名子命名空间，但**输方子壳本身留在输方根的成员表里**；
错误路径（`MAK_InvalidType`/`MAK_Conflicted`）成员**原样留在输方**。
所以合并后的输方根壳里剩：递归排空后的空子壳，加错误路径的实质成员。

## 二、目标与非目标

### 目标

1. 项一：两处 SSE2 越界读修复，回归测试覆盖每核 count 1..9 的全部尾形；
   roadmap :216 触发描述修正，递延行删除。
2. 项二：`nlang_docs_pytest` 在四个面全部在场（Windows 保持；WSL 两树
   经重新 configure 后 225 变 226；CI 装 pytest 后登记），缺席必须可见。
3. 项三：WSL build-asan 全量 ctest 零失败（跳过仅 z3 类），泄漏族逐族
   消灭且各有名有姓的持有者，分阶段 census 复测留证。
4. 项四：source_size_guard 零债务条目退出码 0，四处最小拆分，豁免条目
   与 roadmap 行同笔删除。
5. 收尾：CHANGELOG 双语扩展 0.16.27 段；specification 锚点不动（VERSION
   仍为 0.16.27）；SYNC_BASELINE 按成版收尾配方逐笔补刷新提交。

### 非目标

1. **TheAST 去单例**不在本版：运行时 RTTI 反查（SnTypes.cpp:38、
   SnExpressions.cpp:163）与测试预激都依赖进程级单例，多 ModuleBuilder
   并存时的交叉释放是真实的潜在缺陷（ModuleBuilder.cpp:140-141 在每次
   构建起点重置单例，:48 在析构时清空），但去单例需要重设计运行时到
   编译器的反查接口，是 v0.17 量级的工程。本版修复泄漏并把它登记进
   roadmap 作后续项，评审可推翻此裁定。
2. 不加 macOS CI 腿；不做 master 到 dev 的回并；不推送（仅用户示意时）。
3. e2e 豁免四项的现行格局不动。

## 三、项三：单元树退出泄漏的根因与修复

### 3.1 两个根缺陷

**缺陷 A（主因，确定性）——合并后根壳被故意放生。**
`MergeTransUnits`（ModuleBuilder.cpp:304-329）对每个单元：打标签、
`root.MergeFrom(...)` 排空、`EraseUnitOwners` 清所有权表、然后
`pTransUnit->ClearRoot()`。`ClearRoot` 的实现是 `m_pRoot.release()`
（TranslationUnit.h:96-99），注释说输方壳「随单元根一起死」，但
release() 的语义是**无人持有、永不析构**——注释描述的是 reset()，
实现却写的 release()。按 1.2 的排空语义，这一下放生的不只是空壳：

- 全成功路径：输方根壳加全部递归子壳（`MAK_Merge` 不 erase 子壳）；
- 错误路径：上述壳加留在壳里的**实质成员子树**。

census 的两个间接族（TU 树成员 380KB、ScriptLocation 克隆 289KB）就是
被放生壳持有的成员与它们的定位克隆。每次进程内编译必然触发，规模
随编译次数线性增长——threads_tests 一个测试 9137 次分配。

**缺陷 B——视图句柄裸持。** `SnNewExpr::m_pArgs`
（SnExpressions.h:1111，构造于 SnExpressionsValues.cpp:162）与
`SnSuperCallStmt::m_pArgs`（SnStatements.h:989，构造于
SnStatements.cpp:453）都是 `CreateChildNodes` 裸 new 出的视图对象，
析构函数为空或缺失，节点死视图不死。812+15 个直接根。

### 3.2 修复设计（按族，逐项可验证）

| # | 族 | 修复 | 性质 |
| --- | --- | --- | --- |
| A | 放生壳族（直接小、间接大：TU 成员 380KB+定位克隆 289KB） | `ClearRoot` 改 `m_pRoot.reset()`（删壳及其残树），注释按 reset 语义重写；`EraseUnitOwners` 顺序不变（先清表再删） | 确定性 |
| B | SnNewExpr 视图句柄 812 | `m_pArgs` 转 `std::unique_ptr<SnExpressionList>`（名 m_upArgs），`Args()` 返回引用不变，析构自动删 | 确定性 |
| C | SnSuperCallStmt 视图句柄 15 | 同 B | 确定性 |
| D | yylex 起源 1696 / 770KB | 机制已由双向全量审计定案（v_pStr 消费审计 158 动作：转移 114/删除 17/异常 27；容器消费审计 23 个列表型非终极符全量盘点）。同一根因的四个子缺陷：**D-1** 动作级拼写串拷贝不删 27 站（LocalDeclList 22 臂拷入按值 name、ForeachStmt×2、CatchClause、TopItem const 拒绝臂×2 整臂丢弃）→ 逐臂补 `delete`/整臂 RHS 释放；**D-2** 弃置路径孤儿化——`<*>` 析构只删壳不删元素（错误中止 82292B/1706 探针即此级联）→ 按类型逐元素排空的 `%destructor` 覆盖块（v_pImportList 纯值元素、v_pContracts unique_ptr 元素留在 `<*>`，普通删除已是精确语义）；**D-3** 动作级壳丢弃 8 站（const 拒绝臂参数表×2、ClassDeclCore ImplementsOpt×4、SuperCallStmt、ParenGroup 空组）→ 消费点补壳删除；**D-4** 壳删元素放生 1 站（RejectedFormal 多参臂）→ 元素扫后删壳。配套：`~SnLocalDeclStmt` 扫尾 pCtorArgs 壳；nide `NextToken` 闭引号串门控删除（编辑器高亮每字面量每遍一漏）。所有权契约自此显式化：**列表型语义值在消费前拥有壳与元素；消费动作排空后删壳，丢弃路径由排空式析构器全权回收；已消费的值永不触发析构器**（GLR 获胜分支单消费不变量，与既有 114 个转移动作同基）。bison/flex 重生并核对生成物 | 审计驱动（已定案） |
| E | yyparse GLR 残渣 12 | 机制澄清：GLR 中止弹出循环只析构**第一条幸存栈**（yyreturnlab 的 break），其余栈语义值不释放；无 error 恢复规则、无中规则标记，故析构器仅触发于中止清理/GLR 淘汰/前瞻丢弃三上下文。属上游骨架（bison 3.8.2 glr.c）行为，.y 层不可修。**D 落地后实测：残量为零**——parser_corpus 与 threads_tests 在 detect_leaks=1 下整绿，基线 12 块残渣全部由 D 的持有修复覆盖（原先的“残渣”实为丢弃路径上无排空析构器的同族持有），无 roadmap 项 | 上游边界（已定量：零） |
| F | SynthExprDesc 3（实查 3 直根：:647 畸形流半成品树×2、:707 成功树；另有 :689/:757×3/:774 四处成功树的全部子块，LSan 归入间接簇，随根删除一并释放） | 已落地，双层：生产端 `SynthDefaultExpr` 是抛出工厂——三处「已完成子树悬在裸局部跨抛点」缺口（ED_Binary 左操作数、ED_Call 实参表、尾部字节整棵树）以 `SynthTreeGuard`/`SynthArgListGuard` 转移式 RAII 封闭（列表守卫先排空元素再删壳，与文法析构契约同形），CtorStub 消费方随得同一保证（LoadImports 捕获的半成品默认值不再搁浅）；测试端四处成功树持于 `unique_ptr`（CHECK 失败早退同样释放） | 已落地 |
| G | 测试裸 new BuildEnvironment 2 | 已落地：两个测试 main（test_exception_grammar.cpp、test_lambda_parse.cpp）改为栈构造预激三件套（env 最后声明，持其构造入参的引用）并在 main 收尾先 `TheAST().Clear()` 再随栈回卷析构（镜像树先死、环境后死），asan 下两测零泄漏 | 已落地 |
| H | 11 项无报文失败 | 已定量归零：A–D 与 F/G 修复落地后的全量复测（build-asan 全树，detect_leaks=1）唯一 `***Failed` 为 source_size_guard（项四目标），全日志零泄漏块、无新增族——假说（工具子进程泄漏传染）随持有修复整体消失，无残余需单独定位 | 已定量：零 |

契约面影响评估：`ClearRoot` 是唯一调用点（ModuleBuilder.cpp:326），
release 与 reset 之后 `Root()` 同样返回空，无行为差异。错误路径成员在
合并后除诊断文本外无消费方（「合并后单元边界已消失」，:313-314 注释
自证），删壳不产生悬垂读者。`release()` 其余编译侧调用点全部是
「转入下一持有者」形态，非放生，不属本缺陷。

### 3.3 修复顺序与验证协议

分四段推进，每段后跑一次单测级 census 复测（复测脚本已在
F:\temp\classify.py、families.py、droots.py，日志在 WSL /tmp）：

1. 段一落 A → 预期间接族（380KB+289KB）与壳分配全部消失，泄漏测试数
   显著塌缩；
2. 段二落 B、C → 视图句柄族归零；
3. 段三做 D、E → yylex 族归零或塌到可解释残量；
4. 段四做 F、G、H → 全绿。

协议要点（0.16.27 会话的教训固化）：构建用 `detect_leaks=0`，ctest
用 `detect_leaks=1` 加 `--output-on-failure`（没有它日志无栈、统计为
空洞零）；`-j8` 输出先于结果行导致逐测试归因错位，归因一律单测重跑；
全局族统计不受并行影响。最终验收以 build-asan 全量 ctest 为准：零失败、
跳过仅 z3 类、census 无新增族。

### 3.4 单例生命周期（登记在案，出本版范围）

`TheAST` 是进程级静态单例，`~ModuleBuilder` 才 `Clear()`。两个
ModuleBuilder 生命期重叠时，先析构者会清掉后者的合并树——潜在缺陷
而非泄漏源，缺陷 A-D 修复后不构成绿树障碍。去单例须给运行时反查
（InstanceOf、SnLiteralExpr::EvalByRTTI）一个「当前树」的新接口，
随 v0.17 的包管理器工程另行设计。roadmap 登记一行。

## 四、项一：SIMD 尾部越界读

修复不改访存形状，改取数来源：同一组合法整组加载
`v = _mm_loadu_ps(cells+i)`，高两对用 `_mm_cvtps_pd(_mm_movehl_ps(v, v))`
取宽，不再有第二个加载点。`AddIntoF64FromF32Sse2` 同形。AVX2 侧不动
（其独立 128 位加载本就合法）。

回归测试（TestReduce.cpp）：`CheckSum<float>`、`CheckSum<double>`、
`CheckDot` 由单点 4096 扩为「大数 4096 保持」加「count 1..9 全尾形
扫描」；`AddIntoF64FromF32`（轴和路径）新增对 flat 行 count 1..9 的
直测。越界触发形（%4 为 0、1）被 4、5、8、9 覆盖，此前全部漏网。
native_tensor_sse2 在 build-asan 的失败即 4096 触发形，修复后随全量
门禁验证。

roadmap 收尾：:216 行触发描述按 `count%4∈{0,1}` 修正，递延登记行删除。

## 五、项二：docs 门禁四面在场

### 5.1 根因与解耦设计

pytest 套件（tools/nlang-docs/tests）只读仓库文件加调用已构建的
ncc/nvm，不需要 mkdocs；但它的登记被链在 mkdocs 站点构建选项上，而
后者在 configure 期硬性要求 pinned 环境——于是「不开站点」连带
「不开门禁」，四面里三面失明。

设计：把 pytest 门禁从 `NLANG_BUILD_DOCS` 解耦为独立选项
`NLANG_DOCS_TESTS`（默认 ON，语义「docs python 可导入 pytest 与 pyyaml
即登记 nlang_docs_pytest」——首跑实测四个测试模块（spec 条款/结构/版本、
树对齐）在收集期 `import yaml`，探测面必须覆盖套件真实的收集期进口，
否则 pytest-only 机器会登记出一个收集期即死的门禁）。tests/CMakeLists.txt
的登记块外层条件改为 `if(NLANG_BUILD_DOCS OR NLANG_DOCS_TESTS)`，探测与
add_test 逻辑保持 mkdocs 无关；mkdocs 管线与 `NLANG_BUILD_DOCS` 原样
保留。缺席必须可见：两条件皆不满足或探测失败时，打 STATUS 行报出
缺什么（对齐既有六处 e2e_runner 缺席可见的格式）。

### 5.2 各面落点

| 面 | 动作 | 验证 |
| --- | --- | --- |
| Windows build-master | 无需动作（docs ON 已登记） | 全量 ctest 保持 226 绿 |
| WSL build-dbg | 重新 configure（NLANG_BUILD_DOCS 仍 OFF）；门禁解释器即 wsl_linux_check.sh 默认的 miniconda nlang 环境，pip 装 pyyaml | 225 变 226，docs 门禁绿 |
| WSL build-asan | 同上（同一解释器）；子进程设防见 5.3 | 225 变 226；注意见 5.3 |
| GitHub Actions | linux_ci.yml 增 `python3 -m pip install pytest pyyaml` 步骤；`NLANG_BUILD_DOCS=OFF` 不动（其注释理由是站点构建，不是门禁）；`ctest -E "^source_size_guard$"` 排除随项四清偿一并移除 | 工作流改动随树落，首次实跑在用户示意推送后 |

### 5.3 Linux 首跑风险与对策（首跑已实跑，2026-12-27）

套件首次在 Linux 面实跑，三类发现，全部就地收口：

1. **pyyaml 缺席**（收集期 4 个 import 错误整场中断）：探测扩为
   pytest+pyyaml（5.1 已述），门禁解释器环境装包，CI pip 步骤列两包。
2. **七个站点管线用例**（highlight×3、lang_switch×2、site_version×2，
   均为真实 `mkdocs build` 集成）：其运行面是 pinned docs 环境
   （mkdocs-material、pymdownx），WSL/CI 门禁面刻意不装。落
   `_site_env.py` 依赖探测式 `skipif`（探测 importability 而非
   `sys.platform`——条件是「docs 环境在场」不是「Windows」，装了管线的
   Linux 面自动赢回用例），理由报出缺的依赖，计数可见。
3. **反斜杠逃逸用例**（`..\helper.n` 是 Windows 分隔符攻击拼写；POSIX
   上反斜杠是合法文件名字符，生产守卫按平台语义正确放行）：拆为
   win32 专属用例，跨平台用例保留绝对路径与中段爬升两形。

build-asan 面上 pytest 拉起 asan 工具化的 ncc/nvm 子进程：`snippets.py`
的 `_run` 咽喉点对子进程改写 `ASAN_OPTIONS` 仅覆盖 `detect_leaks=0` 一键
（同级选项保留；非 asan 二进制上无操作），工具自身的退出码即片断审计
的契约，不再被退出期泄漏检查传染（工具泄漏本身已随项三修复，此设防是
门禁独立性的保证）。

实测结果：WSL dbg 127 过 + 8 跳（7 站点管线 + 1 win32）零败；WSL asan
同形绿（7.45s）；Windows 31.3s 全跑绿（pinned 环境下站点管线用例全在
场）；四面各恰 1 登记。

## 六、项四：source_size_guard 债务清零

四笔最小拆分（FILE_MAX_LINES=500、FUNC_MAX_LINES=50，.py 文件只限文件
长度）：

| # | 文件 | 拆分 | 拆后 |
| --- | --- | --- | --- |
| 1 | src/compiler/verification/Encoding.cpp（`Encode` 53 行，:105-157） | 抽 :122-128 为 `TermValue(const ProofPlan&, const Term&, bool)` | 47 行 |
| 2 | src/tools/nide/CodeEditorVerification.cpp（`verificationRows` 96 行，:29-124） | 匿名空间四助手：`projectInputsValid`（S1）、`gateStructureValid`（S2，出参 gate/events）、`appendCheckRows`（S3）、`appendEventRows`（S4），`CodeEditor::tr` 限定；驱动约 30 行 | 驱动 ~30 行 |
| 3 | src/tools/nide/MainWindowEditors.cpp（502 行） | `on_actQuit_triggered`（:109-112，体即 `close()`）移入 MainWindow.cpp（388 变 392） | 498 行 |
| 4 | tools/nlang-docs/tests/test_snippets.py（526 行） | 按 :200/201 切两文件：test_snippets_parsing.py（约 200 行，11 用例）与 test_snippets_audit.py（约 330 行，20 用例） | 两文件均达标 |

第 4 笔须同笔删除 allowlist.json 的 test_snippets 条目与 roadmap :211
行（整文件豁免无自动到期，条目与行只能与修复一起消失）。连带效应：
linux_ci.yml 自 v0.16.26 起以 `-E "^source_size_guard$"` 把守卫排除在
CI 外（其头注释自陈因四笔债务），债务清偿后排除行移除，守卫回到 CI
面内。拆分全部零行为变更，验证靠 source_size_guard 退出码 0 加各面
全量门禁。

## 七、整体验证与收尾

1. **Windows build-master**：ctest `-C Debug` 全量 226 绿（含
   nlang_docs_pytest 与 source_size_guard）。文法动作有改动（项三 D），
   bison/flex 重生后生成物随树提交，e2e 全量复核 2882/0/4 格局不破。
2. **WSL build-dbg**：全量 226 绿（门禁新在场）。
3. **WSL build-asan**：全量零失败、跳过仅 z3 类；分阶段 census 留证，
   终局族谱与基线对照无新增族。
4. **source_size_guard**：零债务、退出码 0。
5. **GitHub Actions**：yaml 落树；本地面以 WSL 腿等价验证（同参数
   configure/build/ctest），首个在线实跑在推送后。
6. **文档收尾**：CHANGELOG.md 与 zh 版扩展 0.16.27 段（四项清账叙述）；
   roadmap 删递延登记行、修 :216 触发描述、增 TheAST 去单例登记行；
   specification 锚点不动；每笔触碰 docs 的提交后按配方补
   SYNC_BASELINE 刷新提交。

提交边界与纪律：全部落 master-wt；编辑遵守 CRLF 与缩进核对（Read 分
不清 Tab 与 4 空格，先核对再改）；不动 v0.16.21-24 验证行；标准术语；
不推送。

## 八、实施计划交接

预计任务序：T1 项一（SIMD+测试+roadmap）；T2 项三段一（缺陷 A+census
复测）；T3 段二（B、C）；T4 段三（D、E，含 bison 重生）；T5 段四
（F、G、H 重归因）；T6 项二（解耦+CI+WSL 重配+Linux 首跑）；T7 项四
（四笔拆分+豁免清理）；T8 全量门禁复测加文档收尾。细节交
superpowers:writing-plans 出实施计划。
