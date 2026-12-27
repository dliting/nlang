/*---
    deferred_settlement_v01627_plan.md — v0.16.27 递延四项清账实施计划
    （依据 docs/dev/deferred_settlement_v01627_design.md）
    执行方式：superpowers:executing-plans 内联执行（自主模式）
-----------------------------------------------------------------------------*/

# v0.16.27 递延四项清账 实施计划

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:executing-plans
> to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax.

**Goal:** 在未推送的 v0.16.27 成版树内清掉四项递延：两处 SSE2 越界读、
docs 门禁四面缺席、ASan 整树转绿（单元树退出泄漏根因）、source_size_guard
四笔债务。

**Architecture:** 项三是架构核心（合并根壳由放生改为析构、视图句柄转
unique_ptr、token 字符串持有审计），项一/二/四为独立小项。全部修复以
census 复测（WSL build-asan）与三面全量门禁为验收。

**Tech Stack:** C++17/MSVC+Ninja+GCC13、CMake、bison/flex、x86 SIMD
（SSE2/AVX2）、pytest、GitHub Actions（ubuntu-latest）。

**Spec:** docs/dev/deferred_settlement_v01627_design.md

## Global Constraints

- 版本号保持 0.16.27（VERSION 不动）；全部落 master-wt（`E:\cases\nlang\master-wt`，
  分支 master）；不推送。
- Windows ctest 必须 `-C Debug`（VS 多配置生成器）。
- WSL 面：Ubuntu-24.04，源树 /opt/nlang/master，build-dbg 与 build-asan
  两棵构建树；WSL 侧不跑 git（git 跟随不了 Windows gitdir 指针）。
- census 协议：构建 `ASAN_OPTIONS=detect_leaks=0`，测试 `detect_leaks=1`
  加 `--output-on-failure`；逐测试归因只认单测重跑（`-j8` 输出先于结果行
  会错位）。脚本在 /mnt/f/temp/（classify.py、families.py、droots.py），
  读死 /tmp/asan_ctest3.log——新日志先 `cp` 成该名再跑脚本。
- 编辑纪律：仓库文件 CRLF、缩进 Tab；Read 分不清 Tab 与 4 空格，编辑前
  核对字节；不用 sed -i。
- 标准术语：GitHub Actions（不写 GHA）。不加 macOS 腿；不并 dev；
  手册验证行槽位 v0.16.21–24 不动。
- e2e 底线：2882 过 / 0 挂 / 4 豁免（Windows，`--config=Debug`）。
- source_size_guard 规则：文件 500 行上限、函数 50 行上限（列 0 签名到
  列 0 收口），.py 文件只查文件长度。
- 单例 TheAST 保持（设计 §3.4 出范围裁定）。

## Review Focus

1. **错误路径合并残树**：ClearRoot 改析构后，`MAK_InvalidType`/`MAK_Conflicted`
   留在输方壳里的实质成员随之销毁——历史上泄漏掩盖了任何合并后读者；
   T2 预检须证明合并后无路径再碰单元根（见 T2 步骤 1）。
2. **AVX2 层尾形**：count 1..9 扫描在三个层条目（scalar/sse2/avx2）都跑，
   8/9 覆盖 %8=0,1；avx2 条目不支持时自跳并可见，不得静默。
3. **门禁重复登记**：`NLANG_DOCS_TESTS=ON` 且 `NLANG_BUILD_DOCS=ON` 时
   nlang_docs_pytest 恰好一条（Windows 面 ctest -N 仍 226，不是 227）。
4. **ASan 树上的 pytest 拉起工具**：needs_tools 用例的子进程必须带
   `ASAN_OPTIONS=detect_leaks=0`，否则 build-asan 面上工具自身的退出期
   检查传染门禁。
5. **改动析构路径不引入 UAF**：threads_tests 等多解释器/多构建器测试在
   全量 asan 套件下兼作改动路径的 no-new-UAF 检查。

---

### Task 1: SSE2 尾部越界读修复＋全尾形回归扫描

**Files:**
- Modify: `src/native/tensor/VecReduceSse2.cpp:31-36`（SumF32Sse2）、
  `:191-204`（AddIntoF64FromF32Sse2）
- Test: `tests/test_native_tensor/TestReduce.cpp`（CheckSum/CheckDot 调用点
  :143-146、新增 CheckAddIntoFlatCounts）
- Modify: `docs/roadmap.md`（:216 触发描述修正；删 SIMD 递延登记行）

**Interfaces:**
- Produces: `SumF32Sse2`/`AddIntoF64FromF32Sse2` 语义不变（同组内一次
  越界读消失）；测试新增对 sumF32/sumF64/dotF32/dotF64 count 1..9 与
  addIntoF64FromF32 平铺 count 1..9 的覆盖。

- [ ] **步骤 1：先看红。** build-asan 跑现网 sse2 条目：

```bash
wsl -d Ubuntu-24.04 -- bash -lc 'cd /opt/nlang/master/build-asan && \
  ASAN_OPTIONS=detect_leaks=1 ctest -R "^native_tensor_sse2$" \
  --output-on-failure 2>&1 | tail -25'
```

  Expected: FAIL。报文为 heap-buffer-overflow READ of size 4，栈顶在
  `nlang::tensor::detail::SumF32Sse2`，读址即 `cells+i+2`（census3 已证
  4096%4=0 触发）。把报文头几行记入账本。

- [ ] **步骤 2：写测试（先于修复）。** TestReduce.cpp 末尾（`} // namespace`
  前）新增：

```cpp
//Flat addIntoF64FromF32 tail sweep: count%4=0/1 shapes read past the
//row before the SSE2 fix; every group-boundary shape must stay exact.
void CheckAddIntoFlatCounts() {
    for (int64_t n = 1; n <= 9; ++n) {
        std::mt19937 rng(81u + unsigned(n));
        std::uniform_real_distribution<double> span(-1.0, 1.0);
        std::vector<float> x(n);
        std::vector<double> want(n), got(n, 0.0);
        for (int64_t i = 0; i < n; ++i) {
            x[i] = static_cast<float>(span(rng));
            want[i] = static_cast<double>(x[i]);
        }
        tensor::ActiveKernelOps().addIntoF64FromF32(
            got.data(), x.data(), n);
        double worst = 0.0;
        for (int64_t i = 0; i < n; ++i) {
            worst = std::max(worst, std::fabs(got[i] - want[i]));
        }
        NTT_CHECK(worst <= 1e-12,
                  std::string("flat addInto (n ") + std::to_string(n)
                      + ", worst " + std::to_string(worst) + ")");
    }
    NTT_PASS();
}
```

  `RunReduceTests()`（:142-149）扩为：

```cpp
int RunReduceTests() {
    CheckSum<float>(4096, 31u);
    CheckSum<double>(4096, 32u);
    CheckDot<float>(4096, 33u);
    CheckDot<double>(4096, 34u);
    //Tail-shape sweep: every boundary shape the tiered kernels can see
    //(count%4 = 0,1 historically overread on SSE2; 8,9 cover AVX2's
    //i+8 boundary). Same sweep on all three tier entries.
    for (int64_t n = 1; n <= 9; ++n) {
        CheckSum<float>(n, 41u + unsigned(n));
        CheckSum<double>(n, 51u + unsigned(n));
        CheckDot<float>(n, 61u + unsigned(n));
        CheckDot<double>(n, 71u + unsigned(n));
    }
    CheckAddIntoFlatCounts();
    CheckMaxSemantics<float>();
    CheckMaxSemantics<double>();
    CheckAddIntoAxisSum();
    std::cerr << "reduce suites: " << g_pass << " passed, "
              << g_fail << " failed\n";
    return g_fail;
}
```

- [ ] **步骤 3：重建 asan 树并复跑**（同步骤 1 命令）。
  Expected: 仍 FAIL——4、5、8、9 等触发形与既有 4096 形同报越界（测试
  已写好、修复未落，红要亲眼看到）。

- [ ] **步骤 4：修 SumF32Sse2。** :31-36 循环体替换为（对齐文件既有
  HorizontalSumPs 的 movehl 习语）：

```cpp
    for (; i + 4 <= count; i += 4) {
        //One in-bounds load per group; the high pair widens from the
        //same register (the HorizontalSumPs idiom) -- a second loadu at
        //i+2 would read two f32 lanes past the group.
        const __m128 v = _mm_loadu_ps(cells + i);
        acc0 = _mm_add_pd(acc0, _mm_cvtps_pd(v));
        acc1 = _mm_add_pd(acc1, _mm_cvtps_pd(_mm_movehl_ps(v, v)));
    }
```

- [ ] **步骤 5：修 AddIntoF64FromF32Sse2。** :193-200 循环体替换为：

```cpp
    for (; i + 4 <= count; i += 4) {
        //Same movehl idiom as SumF32Sse2: one in-bounds row load.
        const __m128 v = _mm_loadu_ps(row + i);
        const __m128d lo = _mm_add_pd(_mm_loadu_pd(acc + i),
            _mm_cvtps_pd(v));
        const __m128d hi = _mm_add_pd(_mm_loadu_pd(acc + i + 2),
            _mm_cvtps_pd(_mm_movehl_ps(v, v)));
        _mm_storeu_pd(acc + i, lo);
        _mm_storeu_pd(acc + i + 2, hi);
    }
```

- [ ] **步骤 6：三面重建。**
  Windows：`cmake --build build-master --config Debug`；
  WSL asan：`wsl -d Ubuntu-24.04 -- bash -lc 'cmake --build /opt/nlang/master/build-asan -j8'`；
  WSL dbg：`wsl -d Ubuntu-24.04 -- bash -lc 'cmake --build /opt/nlang/master/build-dbg -j8'`。

- [ ] **步骤 7：转绿验证。**
  build-asan：`ctest -R "^native_tensor_" --output-on-failure`（三条目全
  跑，含 scalar/avx2）；
  build-dbg：同命令；
  Windows：`cd build-master && ctest -C Debug -R "^native_tensor_" --output-on-failure`。
  Expected: 三面全 PASS（avx2 不支持时自跳且计数可见）。

- [ ] **步骤 8：roadmap 收口。** `docs/roadmap.md`：:216 行 SumF32Sse2
  触发描述改为 `count%4∈{0,1}`；找到 f3710d8a 登记的 SIMD 越界读递延行
  （按"越界/SIMD/SumF32Sse2"文本定位），删除该行。

- [ ] **步骤 9：提交。**

```bash
git add src/native/tensor/VecReduceSse2.cpp tests/test_native_tensor/TestReduce.cpp docs/roadmap.md
git commit -m "fix(tensor): close both SSE2 tail overreads; sweep every tail shape per tier"
```

---

### Task 2: 合并根壳由放生改析构（缺陷 A）

**Files:**
- Modify: `include/nlang/compiler/TranslationUnit.h:93-99`（ClearRoot）
- Modify: `src/compiler/ModuleBuilder.cpp:317-326`（注释修正）
- Test: WSL build-asan census（threads_tests 单测重跑为标尺）

**Interfaces:**
- Consumes: `MergeTransUnits`（ModuleBuilder.cpp:304-329）既有的
  TagUnitMembers→MergeFrom→EraseUnitOwners→ClearRoot 顺序。
- Produces: `ClearRoot()` 语义从「放生壳」改为「析构壳及其残树」；
  调用面不变（仍仅 :326 一处），`Root()` 调用后返回空指针的行为不变。

- [ ] **步骤 1：预检——证明合并后无人再碰单元根。**
  `grep -n "pTransUnit->" src/compiler/ModuleBuilder*.cpp` 逐条核对：
  MergeTransUnits 之后（PrepareUnits/ResolveUsingLists 等后续阶段）只许
  经 `TreeRoot()`（ModuleBuilder.h:93-101）访问树根。同时确认
  `ClearRoot` 全仓唯一调用点就是 ModuleBuilder.cpp:326。
  Expected: 清单记入账本；若发现合并后再碰单元根的路径，停——按设计
  §3.2 契约面评估重判。

- [ ] **步骤 2：先量红。** threads 单测 census（基线：525 直接根、
  9137 次分配、336965 字节）：

```bash
wsl -d Ubuntu-24.04 -- bash -lc 'cd /opt/nlang/master/build-asan && \
  ASAN_OPTIONS=detect_leaks=1 ctest -R "^threads_tests$" \
  --output-on-failure > /tmp/asan_t2_threads.log 2>&1; \
  cp /tmp/asan_t2_threads.log /tmp/asan_ctest3.log; \
  python3 /mnt/f/temp/families.py | head -40; \
  grep SUMMARY /tmp/asan_t2_threads.log'
```

  Expected: 仍 FAIL，SUMMARY 行字节量与基线同量级。记数入账本。

- [ ] **步骤 3：改 ClearRoot。** TranslationUnit.h :93-99 替换为：

```cpp
	//Destroy the merged unit root instead of leaking it: after
	//ModuleBuilder::MergeTransUnits drained the root's members into
	//the tree root, what remains is the shell itself, nested shells
	//from member-wise merges and any error-path members -- all junk
	//that dies here (v0.16.27 deferred settlement,
	//docs/dev/deferred_settlement_v01627_design.md 3.1).
	void ClearRoot()
	{
		m_pRoot.reset();
	}
```

- [ ] **步骤 4：改 ModuleBuilder.cpp :317-324 注释**（代码行不动）：
  原文「the losing NS shell stays in the unit root and dies with it」
  所述的析构语义本任务才成立——改写为「the losing NS shell and any
  error-path members stay in the unit root and ClearRoot destroys them
  below」；保留陈旧指针地址会被后续分配继承的既有理由，仅令其与新事实
  一致（删除 "Only shells ... so the sweep is cheap" 里关于壳不死的暗含
  表述）。

- [ ] **步骤 5：三面重建**（同 Task 1 步骤 6）。

- [ ] **步骤 6：复测 census。** 同步骤 2 命令。
  Expected: FAIL 数与 SUMMARY 字节大幅下降；间接族「TU 树成员
  380KB」「ScriptLocation 克隆 289KB」与壳分配族消失（families.py 输出
  中 SnNamespace/SnField 挂靠族数量塌缩）。记数入账本。

- [ ] **步骤 7：代表子集复测。**

```bash
wsl -d Ubuntu-24.04 -- bash -lc 'cd /opt/nlang/master/build-asan && \
  ASAN_OPTIONS=detect_leaks=1 ctest -R \
  "^(threads_tests|parser_corpus_tests|lambda_parse_tests|static_init_tests|glr_matrix_tests|default_exprdesc_tests|cast_chain_tests|e2e_compile)$" \
  --output-on-failure 2>&1 | tail -15'
```

  Expected: 通过数显著上升（82 族塌缩的第一段证据）；仍挂者待 T3-T5。
  Windows 侧烟雾：`cd build-master && ctest -C Debug -R "^(e2e_compile|test_module_import)$"` → PASS。

- [ ] **步骤 8：提交。**

```bash
git add include/nlang/compiler/TranslationUnit.h src/compiler/ModuleBuilder.cpp
git commit -m "fix(compiler): destroy the merged unit roots instead of releasing them"
```

---

### Task 3: 视图句柄转 unique_ptr（缺陷 B：SnNewExpr/SnSuperCallStmt）

**Files:**
- Modify: `include/nlang/compiler/SnExpressions.h:1063-1115`（m_pArgs→
  m_upArgs、Args() 解引用、析构注释）
- Modify: `src/compiler/SnExpressionsValues.cpp:159-170`（构造初始化、
  析构体注释）
- Modify: `include/nlang/compiler/SnStatements.h:965-991`（同形）
- Modify: `src/compiler/SnStatements.cpp:453-459`（构造初始化）

**Interfaces:**
- Produces: 两类的 `Args()` 签名与返回引用完全不变（借阅方零改动）；
  `SnNewExpr::m_upArgs`/`SnSuperCallStmt::m_upArgs` 为
  `std::unique_ptr<SnExpressionList>`，节点析构即删视图对象。

- [ ] **步骤 1：先量红。** parser_corpus_tests 单测 census（同 Task 2
  步骤 2 形态，测试名换掉）确认 CreateChildNodes/SnNewExpr 族与
  SnSuperCallStmt 族在场（全局基线 812/15）。记数。

- [ ] **步骤 2：改 SnNewExpr。**
  SnExpressions.h:1111 `SnExpressionList *m_pArgs;` →
  `std::unique_ptr<SnExpressionList> m_upArgs;`（成员注释写明「视图对象
  由节点持有，节点亡即删」；确认 SnExpressions.h 已含 `<memory>`，没有
  则加）；:1081 `Args()` 内 `*m_pArgs` → `*m_upArgs`；
  SnExpressionsValues.cpp:162 `m_pArgs(CreateChildNodes(upArgs, this))` →
  `m_upArgs(CreateChildNodes(upArgs, this))`；
  :168-170 析构体按 SnMisc.cpp:30-33 房式注释：
  `// m_upArgs is now unique_ptr - auto-deleted`。

- [ ] **步骤 3：改 SnSuperCallStmt 同形。**
  SnStatements.h:989 → `std::unique_ptr<SnExpressionList> m_upArgs;`；
  :977 `Args()` 解引用改 `*m_upArgs`；
  SnStatements.cpp:453 `m_pArgs(new SnExpressionList(this))` →
  `m_upArgs(new SnExpressionList(this))`。全文件无该类析构，不新增。

- [ ] **步骤 4：全仓核查裸引用。**
  `grep -rn "m_pArgs" include/nlang src/compiler tests` 应零命中（若其他
  借阅方拿过裸指针名，逐条改为 Args() 借阅——签名不变，预期零改动）。

- [ ] **步骤 5：三面重建＋复测。** 同 Task 2 步骤 5-7 命令。
  Expected: census 中 CreateChildNodes/SnNewExpr 族与 SnSuperCallStmt 族
  归零；代表子集通过数继续上升；Windows 烟雾 PASS。

- [ ] **步骤 6：提交。**

```bash
git add include/nlang/compiler/SnExpressions.h src/compiler/SnExpressionsValues.cpp include/nlang/compiler/SnStatements.h src/compiler/SnStatements.cpp
git commit -m "refactor(compiler): unique_ptr-own the argument view handles (SnNewExpr, SnSuperCallStmt)"
```

---

### Task 4: token 字符串持有审计（缺陷 D/E：yylex 族＋GLR 残渣）

**Files:**
- Modify: `src/compiler/grammar/nlang.y`（审计出的每处丢弃点补持有）
- Modify: `src/compiler/generated/nlang.tab.cpp`、`nlang.tab.h`
  （bison 重生，随树提交）
- Modify: 视审计结论可能涉及 `src/compiler/grammar/nlang.l`、
  `src/compiler/ScriptScanner.cpp`

**Interfaces:**
- Consumes: `%destructor { delete $$; } <*>`（nlang.y:983）只覆盖解析器
  丢弃路径的既有事实；`SET_TEXT`（nlang.l:54-60）、:655 片段、:773
  `EndStringCtx` 三条 v_pStr 生产路径。
- Produces: 每条携带 `v_pStr` 的规约要么把 `$n` 转入持有者（节点构造、
  容器），要么显式 `delete $n;`。yylex 起源直接根族在 census 中归零或
  塌缩到账本论证过的残量。

- [ ] **步骤 1：先量红＋定位。** parser_corpus_tests 单测 census：

```bash
wsl -d Ubuntu-24.04 -- bash -lc 'cd /opt/nlang/master/build-asan && \
  ASAN_OPTIONS=detect_leaks=1 ctest -R "^parser_corpus_tests$" \
  --output-on-failure > /tmp/asan_t4_corpus.log 2>&1; \
  cp /tmp/asan_t4_corpus.log /tmp/asan_ctest3.log; \
  python3 /mnt/f/temp/families.py | head -40; \
  grep -c "yylex" /tmp/asan_t4_corpus.log'
```

  Expected: yylex 起源直接根块计数在案（全局基线 1696）。逐块看栈：分配
  点在 nlang.l 动作（`new std::string`）还是脚本扫描器片段管理（:655
  pPiece、:773 EndStringCtx）。把栈样本记入账本。

- [ ] **步骤 2：列清单。** `grep -n "v_pStr\|<v_pStr>" src/compiler/grammar/nlang.y`
  列出全部携带 token（:1082-1086 四种）与全部消费规约；对每条规约读动作
  代码判定「转入持有者」或「丢弃」。清单落账本（每条：规则、动作行、
  判定）。测试不走的罕见路径（错误恢复丢弃）由 %destructor 兜底，不在
  本清单修复范围。

- [ ] **步骤 3：逐点修复。** 每处丢弃点补 `delete $n;`（或在确有近邻
  持有者时转入）。每改一处即记一行：规则名、动作、改法。

- [ ] **步骤 4：重生＋重建。** Windows build-master 重建即触发 bison/flex
  自定义命令（src/compiler/CMakeLists.txt:19；FLEX/BISON 路径见根
  CMakeLists.txt:85-101）。确认 `git status` 中 generated/nlang.tab.cpp
  有预期差异且 diff 只含本任务动作改动。三面重建。

- [ ] **步骤 5：复测。** 同步骤 1 命令＋threads_tests census。
  Expected: yylex 族归零或塌到账本论证过的残量；GLR 残渣（基线 12）随
  持有修复塌缩。若 families.py 仍见 yylex 族：回到步骤 2 继续清单，不许
  带残量过关。

- [ ] **步骤 6：文法改动的功能面回归。**
  Windows：`cd build-master && ctest -C Debug -R "^(test_parser_corpus|test_lambda_parse|test_exception_grammar|glr_matrix)$"` → PASS；
  e2e 全量：`python -I tests/e2e/run_e2e_tests.py <ncc绝对路径> <nvm绝对路径> <ndb绝对路径> --config=Debug --timeout=120`
  → 2882 过 / 0 挂 / 4 豁免。WSL dbg 侧编译器测试子集 PASS。

- [ ] **步骤 7：提交。**

```bash
git add src/compiler/grammar/nlang.y src/compiler/generated/nlang.tab.cpp src/compiler/generated/nlang.tab.h
git commit -m "fix(parser): own every consumed token spelling the reductions used to drop"
```

---

### Task 5: 小族清账＋asan 整树转绿（缺陷 F/G/H，项三验收）

**Files:**
- Modify: `tests/test_compiler/test_exception_grammar.cpp:283`、
  `tests/test_compiler/test_lambda_parse.cpp:475`（裸 new BuildEnvironment）
- Modify: SynthExprDesc 分配点（census 定位后落）
- Modify: 视 H 重归因结论可能涉及的工具侧持有

**Interfaces:**
- Produces: build-asan 全量 ctest 零失败（跳过仅 z3 类）——项三验收。

- [ ] **步骤 1：两个裸 new 转持有。** 两处 `auto *pPrimingEnv = new
  nlang::BuildEnvironment(...)` 改 `std::make_unique`/栈对象。先读上下文
  确认析构顺序契约：预激环境必须活过它镜像出来的节点树——先
  `TheAST().Clear()` 再析构环境。两文件既有清理路径里 Clear 在最后则只
  换持有；否则把析构点放到 Clear 之后。

- [ ] **步骤 2：SynthExprDesc 3 块归因。** droots.py 换 WANT 列表跑
  census（default_exprdesc_tests 优先嫌疑），拿到分配点后读码补持有者。

- [ ] **步骤 3：H 重归因。** census3 里 11 项无 LSan 报文失败逐条单测
  重跑：

```bash
wsl -d Ubuntu-24.04 -- bash -lc 'cd /opt/nlang/master/build-asan && \
  ASAN_OPTIONS=detect_leaks=1 ctest -R "^(<逐条测试名>)$" --output-on-failure'
```

  Expected: 工具子进程假说成立者（测试拉起的 ncc 泄漏传染退出码）随
  T2-T4 已转绿；仍挂者读其日志定位（账本记因）。修到转绿。

- [ ] **步骤 4：全量验收。**

```bash
wsl -d Ubuntu-24.04 -- bash -lc 'cd /opt/nlang/master/build-asan && \
  ASAN_OPTIONS=detect_leaks=1 ctest --output-on-failure 2>&1 | tail -20'
```

  Expected: 0 失败，跳过仅 z3 类（22 项左右）。这是项三的完成定义；
  不绿不收官，回到步骤 3。

- [ ] **步骤 5：终局 census 存档。** 全量日志存 /tmp/asan_final.log，
  families.py 输出记入账本（终局族谱对 census3：新增族必须为零）。

- [ ] **步骤 6：提交。**

```bash
git add tests/test_compiler/test_exception_grammar.cpp tests/test_compiler/test_lambda_parse.cpp <步骤2-3触点>
git commit -m "fix(tests): own the priming environments and the last unowned allocations (asan tree green)"
```

---

### Task 6: docs 门禁从站点构建解耦＋四面在场（项二）

**Files:**
- Modify: `CMakeLists.txt:500-502` 后新增选项
- Modify: `tests/CMakeLists.txt:3911-3939`（登记块解耦＋缺席可见）
- Modify: `.github/workflows/linux_ci.yml`（pip 步骤＋头注释）
- Modify: `tools/nlang-docs/tests/`（needs_tools 子进程 env；Linux 首跑
  后的 skipif）
- Modify: `docs/roadmap.md`（删 docs 门禁递延行）

**Interfaces:**
- Produces: 选项 `NLANG_DOCS_TESTS`（默认 ON，语义「docs python 可导入
  pytest 即登记 nlang_docs_pytest，与 mkdocs 无关」）；四面各 226 项
  （Windows 保持；WSL 两树 225→226；CI 在线首跑待推送后）。

- [ ] **步骤 1：先看红。**
  `wsl -d Ubuntu-24.04 -- bash -lc 'cd /opt/nlang/master/build-dbg && ctest -N | grep -c nlang_docs_pytest'`
  Expected: 0（门禁缺席）。

- [ ] **步骤 2：根 CMakeLists 增选项。** CMakeLists.txt :502（NLANG_BUILD_DOCS
  option 收口）之后加：

```cmake
#v0.16.27 deferred-settlement item 2: the pytest gate is decoupled from
#the mkdocs site build. The suite needs python+pytest and the built
#ncc/nvm only; chaining it to NLANG_BUILD_DOCS left every non-Windows
#face blind to spec-anchor drift (0.16.26 shipped through that gap).
option(NLANG_DOCS_TESTS
    "Register the nlang_docs_pytest ctest gate (needs pytest importable)"
    ON)
```

- [ ] **步骤 3：tests/CMakeLists.txt 登记块改外层条件。** :3920
  `if(NLANG_BUILD_DOCS)` → `if(NLANG_BUILD_DOCS OR NLANG_DOCS_TESTS)`，
  并在收口 `endif()` 前补 else 分支的可见缺席：

```cmake
elseif(NOT NLANG_DOCS_TESTS)
    #The skip must say so: a silently absent gate is indistinguishable
    #from a green one (same discipline as the pytest probe below).
    message(STATUS "nlang_docs_pytest skipped: NLANG_DOCS_TESTS=OFF")
endif()
```

  块内 probe 与 add_test 原样保留（:3921-3938）。

- [ ] **步骤 4：WSL 两树重配＋看绿。**
  按 `tools/wsl_linux_check.sh` 既有 configure 参数对两棵构建树重跑 cmake
  （保持 `NLANG_BUILD_DOCS=OFF`；python_bin 用该脚本 :28 默认）。之后
  `ctest -N` 数量 225→226 且 `grep nlang_docs_pytest` 命中 1。
  Expected: 两树各 226。

- [ ] **步骤 5：Linux 首跑分诊。**
  `wsl -d Ubuntu-24.04 -- bash -lc 'cd /opt/nlang/master/build-dbg && ctest -R "^nlang_docs_pytest$" --output-on-failure'`
  Expected: 起步可能红。逐因分诊：路径/环境类就地修；真 Windows 专属
  用例加 `pytest.mark.skipif(sys.platform != "win32")` 且计数可见。收口
  时 build-dbg 门禁 PASS。

- [ ] **步骤 6：asan 面拉起工具的设防。** 在 needs_tools 用例实际调用
  NCC/NVM 的子进程处（先 `grep -rn "NLANG_NCC\|subprocess" tools/nlang-docs`
  定位；test_snippets.py:18 与 test_readme_snippets.py:12 两处入口）
  给子进程 env 注入 `ASAN_OPTIONS=detect_leaks=0`（对非 asan 二进制是
  无害空设）。之后 build-asan 跑门禁 → PASS。

- [ ] **步骤 7：linux_ci.yml。** apt 步骤后加：

```yaml
      - name: Install docs-gate python deps
        run: python3 -m pip install pytest
```

  头注释 :16-17「Docs are OFF」两行改写为「站点构建 OFF 的理由不变
  （pinned Windows 环境）；pytest 门禁经 NLANG_DOCS_TESTS 独立在场」。
  本任务不动 ctest 的 `-E` 行（那是 Task 7 的同笔效应）。

- [ ] **步骤 8：Windows 面不回归。** `cd build-master && ctest -C Debug -N | grep -c nlang_docs_pytest`
  → 恰 1；跑 `ctest -C Debug -R "^nlang_docs_pytest$"` → PASS。

- [ ] **步骤 9：roadmap 删 docs 门禁递延行；提交。**

```bash
git add CMakeLists.txt tests/CMakeLists.txt .github/workflows/linux_ci.yml tools/nlang-docs docs/roadmap.md
git commit -m "build(docs): register the pytest gate independent of the mkdocs site build"
```

---

### Task 7: source_size_guard 四笔债务清零（项四）

**Files:**
- Modify: `src/compiler/verification/Encoding.cpp:105-157`
- Modify: `src/tools/nide/CodeEditorVerification.cpp:29-124`
- Modify: `src/tools/nide/MainWindowEditors.cpp:109-112`、
  `src/tools/nide/MainWindow.cpp`
- Create: `tools/nlang-docs/tests/test_snippets_parsing.py`（约 200 行）
- Modify: `tools/nlang-docs/tests/test_snippets.py` → 重命名为
  `test_snippets_audit.py`（约 330 行）
- Modify: `tools/source_size_guard/allowlist.json`（删 test_snippets 条目）
- Modify: `.github/workflows/linux_ci.yml`（删 `-E "^source_size_guard$"`）
- Modify: `docs/roadmap.md`（删 :211 尺寸债务行）

**Interfaces:**
- Consumes: 既有豁免条目无自动到期——allowlist 条目、roadmap 行与修复
  必须同笔消失。
- Produces: guard 全面退出码 0 零债务；CI ctest 不再排除 guard。

- [ ] **步骤 1：先看红。** `cd build-master && ctest -C Debug -R "^source_size_guard$" --output-on-failure`
  → FAIL，四笔超限清单照单。WSL dbg 同形（`ctest -R "^source_size_guard$"`）。

- [ ] **步骤 2：Encoding.cpp。** 从 `Encode`（:105-157，53 行）抽
  :122-128 成文件内静态函数
  `static std::string TermValue(const ProofPlan &plan, const Term &term, bool)；`
  （签名按抽出体的真实入出参定，返回类型以实码为准——抽前读原函数确认；
  目标 `Encode` 47 行）。两处调用点替换。零行为变更。

- [ ] **步骤 3：CodeEditorVerification.cpp。** `verificationRows`
  （:29-124，96 行）拆匿名空间四助手：
  `projectInputsValid`（承载 S1 :35-53）、`gateStructureValid`（S2 :54-71，
  出参 gate/events）、`appendCheckRows`（S3 :72-104）、`appendEventRows`
  （S4 :105-120），内部 `tr(...)` 全部限定 `CodeEditor::tr(...)`；驱动
  `verificationRows` 收缩到约 30 行。零行为变更。

- [ ] **步骤 4：MainWindowEditors.cpp。** `on_actQuit_triggered`
  （:109-112，体即 `close()`）移入 MainWindow.cpp（388→392），文件 502→498。
  零行为变更，头文件/CMake 不动（槽为既有声明）。

- [ ] **步骤 5：test_snippets.py 拆分。** 按 :200/201 切：
  `test_snippets_parsing.py` 保留 `_labeled_block_doc` 与解析类 11 用例；
  其余 20 用例随 `test_snippets_audit.py`（原文件改名），保留 9 个
  `*_DOC` 常量与 NCC/NVM/needs_tools 入口。两文件各带自身 import 头。
  `git mv tools/nlang-docs/tests/test_snippets.py tools/nlang-docs/tests/test_snippets_audit.py`
  后再改内容，保留 blame。

- [ ] **步骤 6：豁免与登记同笔清理。** allowlist.json 删 test_snippets
  条目（:269-271）；roadmap 删 :211 尺寸债务行；linux_ci.yml 删 ctest 行
  的 ` -E "^source_size_guard$"`（改回 `ctest --output-on-failure`）并删
  头注释 :8-10 的债务排除说明（改写为「守卫已随 v0.16.27 清账回 CI」）。

- [ ] **步骤 7：看绿。** Windows 与 WSL dbg 各跑 guard → PASS（退出码 0、
  零债务条目）。Windows 跑 `ctest -C Debug -R "^nlang_docs_pytest$"` →
  31 用例全收（11+20）、PASS。

- [ ] **步骤 8：提交。**

```bash
git add src/compiler/verification/Encoding.cpp src/tools/nide/CodeEditorVerification.cpp src/tools/nide/MainWindowEditors.cpp src/tools/nide/MainWindow.cpp tools/nlang-docs/tests/ tools/source_size_guard/allowlist.json .github/workflows/linux_ci.yml docs/roadmap.md
git commit -m "refactor: pay the four source-size debts; drop the exemptions and the CI guard exclusion"
```

---

### Task 8: 三面全量验收＋文档收尾＋基线刷新

**Files:**
- Modify: `CHANGELOG.md`、`CHANGELOG.zh-CN.md`（扩展 [0.16.27] 条目）
- Modify: `docs/roadmap.md`（TheAST 去单例登记行）
- Modify: `docs/dev/deferred_settlement_v01627_design.md`（状态行改已交付）
- Modify: `docs/user_manual/SYNC_BASELINE`（终笔刷新）

**Interfaces:**
- Consumes: 成版收尾配方（stamp→docs→refresh；本版 stamp 已在，只需
  docs＋终笔 refresh）。

- [ ] **步骤 1：Windows 全量。** `cd build-master && ctest -C Debug --output-on-failure`
  → 226/226 PASS（含 nlang_docs_pytest、source_size_guard）。
- [ ] **步骤 2：WSL dbg 全量。** 同形 → 226/226。
- [ ] **步骤 3：WSL asan 全量。** `ASAN_OPTIONS=detect_leaks=1 ctest --output-on-failure`
  → 0 失败、跳过仅 z3 类（Task 5 已达，本步为收官复核）。
- [ ] **步骤 4：e2e 底线。** Windows `python -I tests/e2e/run_e2e_tests.py ...`
  → 2882/0/4（Task 4 已跑，收官只记录不改判）。
- [ ] **步骤 5：CHANGELOG 双语扩展 [0.16.27] 条目**：越界读修复与尾形
  扫描、docs 门禁四面在场、ASan 整树转绿（壳析构/句柄持有/token 审计
  三段根因叙述）、四笔尺寸债务清偿与 CI 守卫回归。dense 单段房式。
- [ ] **步骤 6：roadmap 增 TheAST 去单例登记行**（设计 §3.4：多构建器
  交叉释放的潜在缺陷与 v0.17 量级的反查接口重设计，非本版验收项）；
  状态行更新设计文档。
- [ ] **步骤 7：docs 提交。**

```bash
git add CHANGELOG.md CHANGELOG.zh-CN.md docs/roadmap.md docs/dev/deferred_settlement_v01627_design.md
git commit -m "docs: close out the v0.16.27 deferred settlement (changelog, roadmap, singleton registration)"
```

- [ ] **步骤 8：终笔基线刷新。**
  `python tools/manual_sync_check.py --update` 后仅 SYNC_BASELINE 一文件
  提交：`docs: set the manual sync baseline past the settlement close-out`。
- [ ] **步骤 9：收官复核。** `python tools/manual_sync_check.py` →
  exit 0（no drift）。`git log --oneline e1273ab7..HEAD` 清单入账本，
  验收面汇总（三面 ctest、e2e、guard、census 终局族谱）随最终报告交付。
  不推送。

---

## Self-Review 记录

- 规格覆盖：设计 §3（T2-T5）、§4（T1）、§5（T6）、§6（T7）、§7（T8）
  逐段有任务对应；§2 非目标（去单例、macOS、推送）在 Global Constraints
  与 T8 步骤 9 固化。
- 类型/命名一致性：`m_upArgs`（T3 两处同形）、`NLANG_DOCS_TESTS`（T6 三
  处一致）、`TermValue`/四助手签名（T7 与设计 §6 表一致）。
- 占位符扫描：无 TBD/TODO；T4/T5 的「审计后落点」步骤均带定位命令、判
  定标准与复测闭环，非占位。
- Review Focus 五条各有落点：1→T2 步骤 1；2→T1 步骤 2/7；3→T6 步骤 8；
  4→T6 步骤 6；5→T5 步骤 4 全量复核。
