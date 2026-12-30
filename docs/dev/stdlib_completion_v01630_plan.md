/*---
    stdlib_completion_v01630_plan.md — v0.16.30 实施计划
    （依据 docs/dev/stdlib_completion_v01630_design.md 评审吸收版；
    证据：F:\temp\sdd_v01630\{census_stdlib,census_blast,census_count,
    design_review}.md）
    执行：自主模式，先 RED 后 GREEN，逐任务收口入台账
    F:\temp\sdd_v01630\progress.md（工作区兼作计划工作区，普查与
    评审文件是输入不是台账）
-----------------------------------------------------------------------------*/

# v0.16.30 标准库补全与命名整备 实施计划

**Goal:** io.print/eprint 改名 printLine/eprintLine 并配编译期具名退役表；容器尺寸动词统一 length()；thread.getFailure 与 tensor 标量臂正名；fs 补路径/属性/操作三族（join 迁 .n、能用 nlang 的以 .n 落实）；web 三助手收敛与顺带文档修复。

**Architecture:** 退役表挂在 LogInvokeFailure 单收敛点（四条调用失败路径全达，实例方法未命中同经此点——err_imported_method_private 钉证）；改名一律「功能面全点锁步＋语料爆破同笔提交」；VM 内建改名走 BindingTable 键串（id 冻结不动）。

**Spec:** docs/dev/stdlib_completion_v01630_design.md（评审吸收版，含 C-1/I-1~I-7 全部修正）

## 全局约束

- 基准 master `587dff5e`，分支 `v0.16.30`，工作树 `E:\cases\nlang\v0.16.30`。**链不推远端**（用户未发信号）。
- Python＝`D:/dev/miniconda3/python.exe`（裸 python 是 Store 占位）；ctest 必须 `-C Debug`。
- 构建面：`build/`（验收面，`cmake -D CMAKE_BUILD_TYPE=Debug -D NLANG_BUILD_TESTS=ON ..`）。Qt IDE 面本版不涉及（无 qtest 改动）。
- 行尾纪律：仓库现树文件 CRLF；`docs/dev/*.md` 用 LF；编辑前逐文件核对字节；不用 sed -i；批量替换用 Python 字节级脚本。
- e2e：`cd tests/e2e && D:/dev/miniconda3/python.exe run_e2e_tests.py`（全量）；定点重测政策——单点失败先跑该单测再归因，全量只留任务收口与验收。
- 手册门：`tools/nlang-docs` 的 pytest（nlang_docs_pytest 三面跑）；无 NLANG_NCC/NLANG_NVM 时该门跳过——手册 en/zh 逐处对齐是独立验收项。
- 版本槽位：收口盖 0.16.30 本身；规格锚点随版递增；SYNC_BASELINE 收口刷新。
- 台账：每任务完成即写 `F:\temp\sdd_v01630\progress.md`（Task N: complete + commits + tests 裁决）；冲突/计划缺陷写 Ruling 行，不静默偏离。
- 活性条款：任何工具轮结束时若工作未完，同轮继续或明确报告状态，绝不静默闲置；后台构建/测试完成通知到达时同轮续链。

## 退役表机制规格（任务 1 建，后续任务挂表项）

新文件 `src/compiler/builder/RetiredNames.h`＋`RetiredNames.cpp`（加入 compiler CMake 源表）：

```cpp
// RetiredNames.h — compile-time named retirement for deleted stdlib
// member names. Precedents: the out-argument marker (ExprResolverValues
// .cpp:184-193, resolver-owned named retirement) and the hard-coded io
// coercing trio (name-keyed compiler behavior). Keyed on the bare callee
// name for package functions (the qualified io.print and the bare print
// share the invoke's callee name at the failure point) and on
// (receiver class, member name) for class members.
namespace nlang {
struct RetiredPackageFunction {
    const char* name;          // callee name at the miss ("print")
    const char* retiredForm;   // display ("io.print")
    const char* replacement;   // display ("io.printLine(...)")
};
struct RetiredClassMember {
    const char* className;     // receiver class ("Dict")
    const char* name;         // member ("count")
    const char* replacement;   // display (".length()")
};
const RetiredPackageFunction* FindRetiredPackageFunction(
    const std::string& calleeName);
const RetiredClassMember* FindRetiredClassMember(
    const std::string& className, const std::string& memberName);
}
```

**唯一挂点**：`ExprResolverInvokeDiag.cpp` LogInvokeFailure 的
FFR_FuncNameNotFound 臂（:280-283），在泛型「does not exist」日志**之前**：

1. `FindRetiredPackageFunction(invoke.CalleeName())` 命中 →
   `m_Env.Log(CLL_Error, invoke.Location(), "%s is retired; write %s.",
   retiredForm, replacement)` 并 return（替代泛型行；名字已删，
   MaybeLogPackageHint 无包可指，双提示不会发生）。
2. 未中且 callee 是 member 表达式 → 派生接收者类名（新小助手
   `ReceiverClassNameOf(invoke)`：callee 为 SnMemberExpr 且 Outer 已
   解析为类类型值时返回类声明名；失败返回空串）。空串跳过。
   `FindRetiredClassMember(cls, invoke.CalleeName())` 命中 →
   `"%s.%s() is retired; write %s instead."`（className, name,
   replacement）并 return。

**不得受进口状态抑制**（与 :287 MaybeLogPackageHint 的进口抑制相反
——旧名已删，退役表是指引唯一来源）。**只在调用形状触发**：链形
`io.print.nope()` 不达此臂（TryResolveModuleCallTarget 要求 Inner 是
InvokeExpr），任务 1 有边界钉。**已解析的用户同名成员零误触**：名字
解析成功不进 FFR_FuncNameNotFound；用户类自带 count/print 时名字命
中其类作用域，同样不进此臂（误触只剩「用户类名为 Dict 且恰无
count」的角落，接受）。

诊断文本（表项的 display 字段，钉子用其子串）：
`io.print is retired; write io.printLine(...)`、
`io.eprint is retired; write io.eprintLine(...)`、
`thread.failure is retired; write thread.getFailure(...)`、
`Dict.count() is retired; write .length() instead.`（Set/JsonObject/
HttpHeaders 同形）。

## 任务序与依赖

任务 1（机制＋io 改名＋全库爆破）是后续任务的机制前提；任务 2/3/4
各自挂表项、互相独立；任务 5/6（fs）独立；任务 7 依赖任务 5（收敛
调 fs.basename）；任务 8 收尾、任务 9 收口。

**计划裁定（对设计 §七 任务序）**：设计的任务 1（机制）与任务 2
（io 改名）合并为本计划任务 1——机制零表项时无法 RED（查表永不触
发），io 改名是它的第一个也是最小的真用户；且改名＋爆破的原子性
（提交间全绿）本来就要求同笔。

---

### 任务 1：退役表机制＋io.print/eprint 改名＋全库爆破（原子）

**Files（功能面）**
- Create: `src/compiler/builder/RetiredNames.h`、`RetiredNames.cpp`；
  `src/compiler/builder/CMakeLists.txt`（或编译源所在清单）加两文件
- Modify: `src/compiler/builder/ExprResolverInvokeDiag.cpp:280-293`
  （挂点＋接收者派生调用）
- Modify: `src/compiler/builder/ExprResolverInvokeDiag.cpp` 或新小文件
  （ReceiverClassNameOf 助手；就近放置）
- Modify: `stdlib/io.n:13`（`native void print(string s);`→printLine）、
  eprint 声明行、:8-13 注释块、:10-11 陈旧转换注释改写
- Modify: `src/native/io/io_native.cpp:216,218`（注册键 print/eprint→
  printLine/eprintLine；C++ 函数名 IoPrint/IoEprint 不动）
- Modify: `src/compiler/builder/ExprResolverPackageAdmission.cpp:34-45`
  （三函数名检查 :43-45 print/eprint→printLine/eprintLine；:34-40 注释块
  同步；**write 不动**）
- Modify: `RetiredNames.cpp` 表项 print/eprint（随功能面同笔）

**爆破面（census_blast 分区表全量，同笔提交）**
tests/e2e 366 .n＋3 .py；tests 其余 32 文件；examples 48；tools 7 处
（gate_multigpu.sh:111、net_bench_10k.n:77,81、nlang-docs 两测、
verification_differential.py:103、verify_counterexample.py:76）；
cmake/nlang-utf8.manifest:9 注释；README＋README.zh-CN；手册 en/zh 各
35 文件；src/ 6 注释＋include 1 注释（NIDE/编译器注释里的 io.print
示例——出货表面零残留的验收面）。**不动**：docs/dev、CHANGELOG 双语
（历史）、docs/roadmap.md 立项行自引、test_nculoader.cpp 的 4 处合成
io.println 夹具、test_editor.cpp 自造 io.n 夹具的声明与注释
（:736/:950）、ndb p/print 命令、regex "print" 字符类、interface_basic
/multi/param.n 的用户 `print` 声明行（`int print(` 行过滤）。

**爆破脚本规格**（`F:\temp\sdd_v01630\blast.py`，工作区工具不入库）
- 阶段一（限定形，全库）：字节级替换 `io.print(`→`io.printLine(`、
  `io.eprint(`→`io.eprintLine(`（含 .cpp/.py 内嵌字符串、.sh heredoc、
  cmake 注释）；单文件行尾保持原样（CRLF/LF 分别读写）。
- 阶段二（裸形，受控）：模式 `(?<![.\w])print\(`，行过滤排除
  `int print(`（用户声明/override 行）与 interface_basic/multi/param.n
  的声明行；命中行人工核对后替换 `print(`→`printLine(`。裸 eprint 同
  形。已知活点：`tests/e2e/proj_bare_import_sub/sub/deepmain.n:9`（一
  处，钉 "bare-after-import" 的 ctest 对随行不敏感）。
- 阶段三（对账）：按 census_blast 分区表输出前后计数（e2e 875、tests
  其余 126、examples 178、手册 112×2、tools 7、src 6、include 1、
  cmake 1、README×2；阶段一＋阶段二之和＝1517 全数迁移）；残留 grep
  `io\.print\(`/`io\.eprint\(` 于出货表面＝0，例外白名单见上。

**Interfaces（后续任务依赖）**
- Produces: `RetiredNames.h` 两查找函数＋表项追加协议（每任务挂自己的
  表项）；诊断文本形 `%s is retired; write %s`；`ReceiverClassNameOf`。
- Consumes: 无（首任务）。

**步骤**
1. RED 探针（先写后跑，今日必红——io.print 仍解析成功，程序跑通退出
   0 ≠ compile_error 期望）：
   - `tests/e2e/io_print_retired_qualified.n`：`import io; int main()
     { io.print("x"); return 0; }`；manifest 行
     `io_print_retired_qualified compile_error is retired; write io.printLine`
   - `tests/e2e/io_print_retired_bare.n`：裸 `print("x")`；行
     `io_print_retired_bare compile_error is retired; write io.printLine`
   - `tests/e2e/io_eprint_retired_hint.n`：行
     `io_eprint_retired_hint compile_error is retired; write io.eprintLine`
   - 边界钉 `tests/e2e/io_func_chain_retired.n`：`io.print.nope();`；
     行 `io_func_chain_retired compile_error is not a member of package;!is retired`
     （退役名＋链形＝泛型成员诊断、退役文本必须缺席）
   - 归属家族：io 系入 `families/43-csprng.txt`；链形钉入
     `families/47-func-references.txt`（io_func_chain_member_error 的
     家族，保持边界钉同族）。跑单测：前 3 个必红且红因正确（io.print
     今日仍解析成功，程序正常运行退出 0 ≠ compile_error 期望）；第 4
     个（链形边界钉）今日即绿——它是机制实现期间的回归钉：退役表若
     误挂链形路径，其 !is retired 半边立刻红。
2. 功能面实现：RetiredNames.h/.cpp（表含 print/eprint 两项）＋
   InvokeDiag 挂点＋io.n/io_native/PackageAdmission 三层锁步＋io.n
   :10-11 注释改写。构建 Debug。
3. 探针转绿：跑 4 个单测全 PASS；顺跑 stdlib_io_print 系与
   print_null_reject（三函数改名的既有钉，期望零改动——M-5 依赖）。
4. 爆破：blast.py 三阶段跑全库；对账输出贴台账；`git diff --stat`
   分区计数对 census_blast。
5. 手册与 README 同笔完成（阶段一已含）；nlang_docs_pytest 跑绿。
6. 全量 e2e（Windows 验收面）＋`tests/e2e/run_e2e_tests.py` 退出码 0。
   WSL 定点重测政策本任务面：跑 io/退役/链形相关家族（43/47/52）。
7. 提交（单笔原子）：功能面＋探针＋爆破＋手册＋README。
   `feat(stdlib): rename io.print/eprint to printLine/eprintLine with a
   compile-time retirement table; blast the whole tree`
8. 台账：Task 1 complete（对账计数＋全量结果）。

### 任务 2：count→length（Dict 绑定行＋三 .n 声明体＋类键表项）

**Files**
- Modify: `stdlib/containers.n:35`（`public native int count();`→
  `length()`）、`:59`（Set 体＋`table.count()`→`table.length()`）
- Modify: `src/compiler/builder/BindingTable.cpp:126`
  （`"Dict.count"`→`"Dict.length"`；**id INTR_Dict_Count 不动**）
- Modify: `src/vm/IntrinsicsContainer.cpp:437`
  （ReadDictHandle 诊断字串 "count"→"length"，纯文案）
- Modify: `stdlib/json.n:431,433`（JsonObject.count 体＋m_entries 调用）
- Modify: `stdlib/http.n:128`（HttpHeaders.count）
- Modify: `RetiredNames.cpp`（类键四项：Dict/Set/JsonObject/HttpHeaders
  的 count→.length()）
- 爆破：census_count.md §2 逐处清单（e2e 37 处、examples 1、
  test_builtin_binding.cpp:134、手册 getting-started/containers.md:16
  en/zh、方法表 8 行 12-collections/26-json/23-http en/zh）。
  **interface_multi.n 整文件排除**（ICountable 用户链）。gen_lambda_
  builtin_generic_regress.n:17 是 Dict 点形调用（换）。
- RED 探针：`dict_count_retired_hint.n`（`d.count()`）行
  `compile_error is retired; write .length() instead`；归属 52-dict-key-gate。

**步骤**：探针 RED（今日 count 解析成功）→ 功能面（绑定行键串＋.n 声明
体＋VM 文案＋表项）→ 探针绿＋set_container_matrix/kl_* 系随爆破绿 →
全量 e2e → 提交 `feat(stdlib): unify container size on length();
  retire Dict/Set/JsonObject/HttpHeaders count()`。

### 任务 3：thread.getFailure＋tensor 标量臂三层锁步

**Files**
- thread：`stdlib/thread.n:26`（failure→getFailure，:19-24 注释块）、
  `src/compiler/builder/BindingTable.cpp:39`（键串）、
  `src/vm/IntrinsicsThread.cpp`（诊断文案；id 不动）、RetiredNames
  包键项 failure、语料 thread_failure_observed.n/thread_failure_probe.n
  ＋注释 exception_caused_by_join.n:16、内嵌 test_threads.cpp:5440/
  test_stdlib_concurrency.cpp 8 处、手册 18-concurrency/10-concurrency/
  known-limitations en/zh 约 12 处（census_count.md §3 清单）
- tensor：`stdlib/tensor/index.n:123-126,170-173`（8 行）、
  `src/native/tensor/tensor_native.cpp:445,:453`（注册键）、
  `src/compiler/builder/StatementResolverTensorAssign.cpp:186,:292,
  :338-339,:365,:393`（**编译器下推硬键**——漏此层则
  op_tensor_fancy_assign.n:27,34,42,48 标量臂 RHS 退化成
  「requires the tensor package」错诊断）。零语料零手册面
  （19-tensor.md 不列此二内建，手册零改）。
- RED 探针：`thread_failure_retired_hint.n`（`thread.failure(t)`）行
  `compile_error is retired; write thread.getFailure`；归属 18-concurrency
  家族所在清单（thread_failure_probe 同族）。

**步骤**：探针 RED → thread 两处键串＋VM 文案＋表项＋语料内嵌手册 →
探针绿 → tensor 三层同笔 → **op_tensor_fancy_assign 与
op_tensor_fancy_capture 单测绿**（编译器层护网）→ 全量 e2e → 提交
`feat(stdlib): thread.getFailure; tensor scalar-arm suffix discipline`。

### 任务 4：fs.n 层——join 迁移＋路径族

**Files**
- Modify: `stdlib/fs.n`（join 声明改 .n 体＋新六函数声明体）、
  `src/native/fs/fs_native.cpp`（删 join 注册 :319 与实现 :141-146）
- Create: `tests/e2e/stdlib_fs_paths.n`（路径族边值矩阵：Go 语义表
  抄录——basename/dirname/extension/normalize/isAbsolute 各含空串、
  根、`..` 越根、重复斜杠、末段斜杠、UNC/盘符词法形）
- Modify: join 反斜杠钉（stdlib_fs_join.n 补两平台同答行：
  `join("a\\b", "c") == "a\\b/c"`——.n 词法版反斜杠＝普通字符）
- manifest：`families/44-stdlib-fs.txt`（或 fs 现属家族）加行。

**步骤**：join 现七钉全绿基线 → 迁移（.n 体＋删注册）＋反斜杠钉同笔
（RED 只允许出现在迁移前旧实现上，按同笔纪律不单独跑）→ 路径族
实现＋边值矩阵跑绿 → 全量 e2e → 提交
`feat(fs): move join to nlang; add the lexical path family`。

### 任务 5：fs 原生新面——属性族＋操作族＋absolute

**Files**
- Modify: `stdlib/fs.n`（属性三＋操作四＋absolute 声明）、
  `src/native/fs/fs_native.cpp`（实现＋注册：触盘五函数 regBlocking、
  absolute 用 reg——取 cwd＋normalize 组合，参照 join 原注册形）
- Create: `tests/e2e/stdlib_fs_attrs.n`（createdTimeMs 平台差异按
  Windows 实测断言＋accessedTimeMs＋isReadOnly 缺失路径 false）、
  `tests/e2e/stdlib_fs_ops.n`（copy 已存在抛、move 同卷/替换语义、
  removeTree 递归＋缺失 no-op＋空路径拒绝、listDirs 与 listFiles 对称）
  ——**逐函数 e2e 钉是实际守卫**（无 DLL 过期守卫，漏注册＝运行期
  抛错）。
- 文档：16-fs.md en/zh 新面（含 createdTimeMs 平台差异、removeTree
  危险面、copy 无静默覆盖）。

**步骤**：声明＋实现＋注册 → 逐函数 e2e 家族跑绿（每个新函数至少
一行成功断言）→ 全量 e2e → 提交
`feat(fs): file attributes, copy/move/removeTree, listDirs, absolute`。

### 任务 6：web 收敛＋FileStream 模式文档修复

**Files**
- Modify: `stdlib/web/static.n`（mimeFor 叶段/点扫描改调
  fs.basename/extension）、`stdlib/web/form.n`（FormFile.tailOf、
  Form.stripPath 同收敛；私有助手删除）
- Modify: `stdlib/io.n:137-138`（FileStream 模式注释改实况：r/w/a
  大小写敏感、a＝追加；先 grep 语料确认无 "read"/"write" 模式用法）
- 手册：16-fs/27-web 相关页 en/zh。

**步骤**：先 grep 语料确认无 read/write 模式用法 → 收敛三处 →
stdlib_web_static_files/stdlib_web_form 系单测绿 → 文档修复 → 提交
`refactor(web): collapse the three private path-tail helpers onto fs`。

### 任务 7：手册收尾——命名记注与 14-io 中央页核对

- `specification/reference/naming-convention.md` en/zh：补三条约定
  记注——关键字回避形参（new_/ref）与 web 的 del、timeoutMs 相对/
  deadlineMs 绝对、（若任务 1 未覆盖的残留示例）。
- 核对 14-io/index.md 三函数例外措辞与 io.n/编译器新名一致；
  known-limitations/primitives/string/function-values 的 io.printLine
  措辞已在任务 1 爆破，此处只核语义句。
- fs 新面文档若任务 4/5 未尽（路径族语义表 en/zh 对齐）此处补齐。
- nlang_docs_pytest 三面绿；en/zh 逐文件计数对账。

### 任务 8：收口

- `VERSION` → 0.16.30；CHANGELOG.md/zh-CN 双语条目（printLine 改名
  ＋退役表、length() 统一、getFailure、tensor 正名、fs 三族、web
  收敛、FileStream 文档修复）。
- roadmap：v0.16.30 行 → 已交付（处置列一句话收口）；math 缓议与
  equals-int 缓议、fs 缓议四项（split/walk/temp/权限）按 npkg 先例进
  递延表登记（math 措辞按 I-4 修正版：机制先例树内已证，缓议纯因
  范围与 churn）。
- 规格锚点随版递增（0.16.26/0.16.28 两次漏改教训）；SYNC_BASELINE
  刷新；补丁后再 refresh。
- 验收清单逐项跑（设计 §七）：双面 e2e、出货表面零残留 grep（例外
  区白名单）、退役诊断实测、nlang_docs_pytest、en/zh 对齐、爆破
  对账、`.count()` 对账（151−101−历史＝nlang 面全迁移）。

## Review Focus（测试未覆盖、评审须逐一核查的输入类）

1. **退役表误触**：用户自定义 print/failure/count 成员解析成功时绝不
   得发退役文本（interface_basic.n 的 p.print() 等现有语料即护网）。
2. **链形边界**：io.printLine.nope()（爆破后新名链形）与退役名链形都
   只能得泛型成员诊断——io_func_chain_retired 钉的 ! 半边。
3. **三函数转换例外随新名存活**：stdlib_io_print_int/float/multi、
   io_print_array、print_null_reject 全绿是 §3.1 第 3 处同笔的活证。
4. **tensor 编译器层**：op_tensor_fancy_assign.n:27,34,42,48 与
   op_tensor_fancy_capture 绿是 StatementResolverTensorAssign 硬键
   同步的活证。
5. **join 跨平台同答**：反斜杠钉在 Windows 与 WSL 两面同值（.n 词法
   化后无平台分叉）。
