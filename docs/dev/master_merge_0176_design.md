# v0.17.6 master并入dev——概要设计

状态：概要设计（spec），2027-01-01，基线`ae094d13`（v0.17.5），并入源`8c3d41b5`（master）。
用户裁定：合理性优先，不向下兼容；这次合并单独占一个0.17.x版本号，其后功能版本顺延。

## 1 范围

- 把master线自共同祖先`e1273ab7`以来的512条提交合入dev：验证主题v0.16.31至v0.16.35、v0.16.27至v0.16.30的包管理器与标准库清账、张量设备线（宿主ABI v14至v17）、net修复、门禁与收尾自动化（`stamp_version.py`、gate脚本）、相应手册。
- dev侧保留0.17.1至0.17.5的异常与结构化并发线（取消、任务域、聚合、异步因果回溯）与负下标统一。
- 合并结果成版**v0.17.6**；错误码及其后各版顺延一位：0.17.7错误码/类别、0.17.8推断抛出摘要、0.17.9`Option`/`Result`、0.17.10`?`/`try`、0.17.11嵌入/FFI C错误ABI、0.17.12收口与逐项裁决。
- 不含：新功能设计。合并只做整合、冲突裁决与门禁；0.17.7起的功能另立版本。

## 2 双向现状

- dev领先55条：`Throwable`根与`Cancelled`、停泊取消（`parkForIo`返回2）、结构化任务域、`ExceptionGroup`/`suppressed`、`asyncBacktrace`，以及负下标统一（从master移植）。
- master领先512条：验证器重写（常驻求解器、契约摘要NCU 2.37、默认全量验证、AI评审工具、表达力三步，v0.16.31至v0.16.35）；包管理器npkg与标准库清账（v0.16.25至v0.16.30）；张量设备线（ABI v14至v17）；net修复；门禁分层与收尾自动化；手册与变更记录。
- 试合并：68个文件冲突，集中在验证器、负下标、版本与手册落款。

## 3 决策

### D1 合并方式：真合并

`git merge master`保留双方历史，在dev上解决冲突并提交一条合并提交。压平重放会丢失512条提交的溯源，且后续每次合并都要重建；两者在冲突规模上没有区别，故取真合并。

### D2 归属规则：按领域取权威一方

冲突不做逐行折中，按子系统归属整取：

| 领域 | 权威方 | 理由 |
| --- | --- | --- |
| 验证器（`src/compiler/verification/`、`include/nlang/compiler/{Solver,Verification}.h`、`src/tools/ncc/Verification*`、`tests/verification/`、`tools/verify_*`、`tools/verification_*`） | master | master在dev共同祖先之后重写了该子系统（常驻求解器、契约摘要、默认全量验证、表达力三步）；dev侧仅有一次局部的负下标验证修正 |
| 负下标VM各入口（`VmExecutorOpsArrayN/Ref/Slice/Strings.cpp`、`IntrinsicsContainer.cpp`、`ExprResolverSubscript.cpp`） | master | master自v0.14.22起就有换行实现，dev的移植是它的近似复刻；取master避免两套换行语义 |
| 张量设备、`net`、门禁与收尾自动化、包管理器 | master | dev未触及 |
| 异常与并发线（`Throwable`家族、取消、任务域、聚合、`asyncBacktrace`、宿主`Exception`/`Cancelled`翻译、`ndb`抛停、调度器域收口） | dev | master未触及；dev侧实现更新且已有验收 |

不整取、按“master为底、逐处重放dev取消钩子”的文件：`include/nlang/vm/NativeHost.h`（dev的`parkForIo`返回2契约）、`include/nlang/embed/NLang.h`与`src/embed/InterpreterImpl.cpp`（dev的`Cancelled`/`ExceptionGroup`/`asyncTrace`宿主面）、`src/vm/VmExecutor.h`、`src/vm/VmExecutorNativeCallbacks.cpp`、`src/vm/VmExecutorBlockingNative.cpp`、`src/vm/VmSchedulerDomain.cpp`。这些文件两边都改过同一区域，整取任一方都会丢掉另一方的行为。
| 手册：负下标、验证、ncc、索引落款 | master为准，dev的`asyncBacktrace`/取消/任务域段落追加进去 | 两边都改过同一段时以规范的权威文本为底，再把dev新增的异常面段落补上 |
| 版本、变更记录、路线图 | 合并后统一改写 | 见D4、D5 |

### D3 接口编号：宿主ABI 18，NCU 2.38

- 宿主ABI从13起分叉：master的张量设备线占14至17（设备钩子、可失败的钩子、窗口随机数、设备号）；dev把14用于`parkForIo`“返回2＝已取消、勿重试”的信号。两者都保留，合并后`NLANG_HOST_ABI_VERSION`＝**18**，版本注释按实际来源写明“14至17为设备线增量，18起`parkForIo`可返回2”。
- NCU两边都停在37但含义不同：dev的37（`31854959`）是`Throwable`根与`Cancelled`的类模型；master的37是每函数尾部的契约摘要块。合并后一次升到**2.38**，注释同时记下这两项增量；`.ncu`必须全部重新编译。
- 两个编号都是单向门：不向下兼容，旧`.ncu`与旧native模块在载入时被拒。

### D4 版本与路线图

- `VERSION`＝0.17.6，中英规范索引落款同步。
- `docs/roadmap.md`：0.17.x表新增“v0.17.6 已交付：master并入”，0.17.7起各行顺延；合并记录表补“第八次”行（时间、成版v0.17.6、内容“master线v0.16.27至v0.16.35、张量设备线与门禁自动化并入dev”）；“合并后的基线”更新为NCU 2.37、宿主ABI 18。
- `docs/dev/exception_improvements_017x_roadmap.md`：版本表顺延，并在0.17.6行注明“并入master，不新增异常功能”。

### D5 变更记录与手册

- `CHANGELOG.md`与`CHANGELOG.zh-CN.md`保留双方条目：master的0.16.27至0.16.35按版本降序落在0.17.1之后；新增0.17.6条目，说明并入内容与ABI/NCU基线。
- 手册取master的验证、负下标、ncc与索引文本；`asyncBacktrace`、`Async cause:`、停泊取消与任务域段落（dev已写）保留，冲突处逐处核对该面语义。
- `docs/user_manual/SYNC_BASELINE`在合并提交后刷新到合并树。
- dev未提交的验证文档重构整批丢弃：`docs/dev/verification/`下的`NLang-Verification.md`、`README.md`、`v01620_gate_plan.md`、`v01621`至`v01624`各plan的修改，删除`v01620_onward_design.md`与`verifier_feature_plan.md`的意图，以及新增的`verification_status.md`、`verification_roadmap.md`、`verifier_topics.md`和未跟踪的`tools/verification-start/`。理由：master已有各版design与record作为权威记录，两套索引会漂移。只保留dev的`negative_index_verification.md`，并在master版README里补一行链接。

### D6 重复用例去重

负下标与验证器的e2e/ctest在两边各有一份。合并后每项只留一份：VM行为取master的用例，验证器取master的`tests/verification`；dev独有且仍成立的用例逐一比对后保留一份。`test_goals.cpp`中针对dev临时方案（`Select`项）的断言删除，负下标的验证表现统一由master `ArrayGoals.h`的`If`换行项与它的用例覆盖。

### D7 验收

合并提交前必须在合并树上跑通：

1. 全量Debug ctest（含新增的验证器与门禁测试）；
2. 全量Debug e2e（两线families合并后）；
3. ASan：并发、异常、验证器三个受影响族；
4. IDE树ctest；
5. 文档片段检查与`manual_sync_check`漂移清零。

T2五腿仍按路线留到0.17.12收口，不因本次合并提前。

## 4 风险与对策

- **冲突量**：68个文件，其中验证器约占一半。对策是D2的整取规则，不做逐行合并；整取后靠全量测试暴露dev侧被覆盖的行为。
- **被覆盖的dev行为**：dev在`NativeHost.h`、`embed/NLang.h`、`InterpreterImpl.cpp`、`VmExecutor.h`、`VmExecutorBlockingNative.cpp`、`VmExecutorNativeCallbacks.cpp`、`VmSchedulerDomain.cpp`等处与master改过同一区域（停泊取消与宿主异常面）。这些文件按D2的“master为底、逐处重放dev”处理，并在每处保留dev注释标出版本。
- **版本号与文档双写**：两边都改过VERSION、索引落款、CHANGELOG、以及NCU/ABI常量。合并冲突一次性改写为0.17.6、NCU 2.38、ABI 18，避免中间态被tag。
- **旧产物**：ABI与NCU双升后，`build-*`下旧产物全部作废，门禁前重建三棵树。

## 5 未决

无。版本号、ABI与归属均由本文件裁定；实现细节见实施计划。
