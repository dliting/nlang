# v0.16.33 设计：AI评审工具（第三批第1–4步）

[总体设计](v01620_onward_design.md) · [上一版设计](v01632_exceptions_default_range_design.md) · [上一版记录](v01632_record.md)

第三批回答一个问题：AI改了代码之后，怎样判断它有没有为了让验证通过而放宽要求。本版做总体设计5.4节的第1至4步；第5步（试点评估）归v0.16.35。范围附带两件事：新命令面接入工程清单（`-p`，v0.16.32 §3 语义），评审面在标准库上自检一次。

**状态**：设计已写，未实施。各节动手前按 TDD 推进，判据逐条入 [验证记录](v01633_record.md)。

## 现有基础（不重新实现的部分）

- 六种契约比较已在严格模式：`Compare`（VerifyCommand.cpp）调 `AuditContracts`，产出 `baseline_entry`/`candidate_entry`（前提矛盾=EmptyDomain）、`input_domain`（前提变强）、`return_guarantee`（承诺变弱/允许额外错误结果）、逐样例 `Excluded`/`UnexpectedlyAccepted`/`WrongExpectation`/`ExampleConflict`；`VerifySelected` 另有 `MissingProperty`（受保护性质/断言删除，strict）。
- 样例只来自 policy XML（VerifyPolicy.inc）：`<target name>` + `<example name inputs expected>`。
- 调用图已有：`--verification-index`（VerificationIndex.inc），含每函数的调用关系。
- 手册验证指南（v0.16.32 §4）与 ncc.md 参考页是代理指南的锚点。

## §1 契约差异报告

**做什么**：把「基线 + policy + 当前源」的既有比较整合成一份人读的差异报告，并新增受影响调用方。形态：`ncc --verify --policy x.xml --review`，`--review` 是输出模式而非新命令——验证管线原样跑，报告只是把已算出的证据重新组织。

**报告内容**（每目标函数一节）：

1. 前提变强（`input_domain` 非 Feasible/被新前提排除的旧输入，附反例值）。
2. 后置条件变弱（`return_guarantee` 退化，附反例值）。
3. 验收样例被排除（`Excluded`）/样例期望冲突（`WrongExpectation`/`ExampleConflict`）。
4. 受保护性质或断言被删（`MissingProperty`）。
5. 受影响调用方：从调用图列出调用了该函数的函数（同源码单元）。

报告为空 = 只改了实现与辅助断言。退出码沿用两轴：报告非空按「有缺陷需人评审」计 1；验证本身未查完/工具出错按原语义。

**怎样算完成**：六种既有比较各有一个 RED 回归用例（改动前报告为空、改动后对应条目出现）；只改实现与辅助断言的对照树报告为空；受影响调用方列表与 `--verification-index` 图一致；`-p` 工程清单可与 `--review` 同用（manifest-is-source-list 语义不变）。

## §2 修复任务与复验

**做什么**：验证出现 `Failed` 行时，`--repair-task` 输出成文的修复任务：函数、性质、反例输入（`values`）、期望、位置、「保持契约与验收样例不变」条款、原样复验命令行。复验就是重跑同一条命令；修复期间若动了契约或样例，policy 基线比较走 §1 报告差异，复验不静默通过。

**怎样算完成**：对带反例的样例（除零/越界型）生成任务，任务内含复现所需全部字段；照任务修复后复验 gate 通过；故意改契约的复验产生 §1 差异条目而非通过；未失败的目标不产生任务。

## §3 AI代理指南与信任边界

**做什么**：

1. 仓库内 Agent Skill 文件（`skills/nlang-verification/SKILL.md`，纯文件不绑 harness）：内容只做入口——指向手册验证指南（zh/en）与 ncc.md，附四条禁止事项（删弱/删除既有契约让报告变绿；改验证目标清单绕开受保护性质；把「未能检查完」当通过；反例未消宣称正确）。指南之外的规则一律不写。
2. 信任边界说明并入 ncc.md「信任边界」节：验证结论信任什么（求解器裁决的检查行）、依赖什么假设（标准库与无体声明是可信依赖、NVM 边界假设、native 桩）、已知漏洞（验证器表达力边界与「未能检查完」语义）。表述与 ncc.md 现有事实一致，不新增未实现声明。
3. 每条禁止事项配一个拒绝用例：在 §1/§2 的路径上真实可观察（如删弱契约 → 报告出现对应差异条目），作为 ctest/pytest 用例钉住。

**怎样算完成**：skill 文件无指南之外规则（人查 + 一条断言文件行数/小节结构的用例）；四条禁止事项各有钉住的拒绝用例；信任边界节与 ncc.md 既有表述零冲突。

## §4 验收样例的来源

**做什么**：

1. `tools/acceptance_harvest.py`（census 同构）：扫描 `tests/verification/check_*.py` 与端到端语料中的标量函数断言，采集输入→实际输出对，产出 policy XML `<example>` 行，每行附来源注释（测试文件:行号），样例可追溯到具体测试用例。
2. policy schema 增 `pending="true"` 属性（Target 带过）：AI起草且无独立依据（无采集来源、无既有契约）的契约标「待确认」；待确认样例与契约不得作为严格模式通过的依据——`--strict` 遇 pending 目标按 `MissingProperty`「pending example needs confirmation」拒绝。

**怎样算完成**：采集样例的来源注释全部命中真实测试行；pending 目标在 strict 下拒绝（RED→GREEN）；非 pending 既有 policy 行为不变（回归）。

## §5 工程配置与标准库自检

`-p` 清单接入 §1 报告面（复用 v0.16.32 §3 的 manifest-is-source-list，无第二代码路径）。标准库自检：`--review` 对标准库带体函数（v0.16.32 语料同款 101 文件面）跑一遍，标准库契约是首批真实契约、无放宽，报告应为空；该面注册为 ctest。

## §6 验收

1. 两面全量 ctest（Windows + WSL 门禁，验证面挂真实 Z3）。
2. 第1至5节完成判据逐条核对，写入 `docs/dev/verification/v01633_record.md`。
3. 语料实测写入记录：标准库自检结果（报告为空）与采集样例统计（来源命中数）。

本版无求解器行为变化（复用既有比较与义务），动手前按 v0.16.32 同法对默认扫描实测核一次耗时上限（97 秒钉法），超了先归因再动。
