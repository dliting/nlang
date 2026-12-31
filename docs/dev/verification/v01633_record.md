# v0.16.33 验证记录

设计文档见 [v01633_ai_review_design.md](v01633_ai_review_design.md)。本记录按设计第 6 节组织：全量 ctest（第 3 节，戳版后回填）、判据逐条核对（第 1 节）、语料实测（第 2 节）。

## 1. 各节「怎样算完成」逐条核对（验收第 2 项）

**§1 契约差异报告**（落地提交 1ae4d563）：

| 判据 | 结果 | 钉住处 |
|---|---|---|
| 六类比较的 RED 回归样例（放宽承诺/加强前提/样例冲突/样例排除/受保护性质移除/前提矛盾） | 通过 | check_review.py（七场景，每场景断言 kind 集合与退出码） |
| 实现未变时报告为空 | 通过 | check_review.py（自基线场景断言 `review == []`） |
| 调用方列表与 `--verification-index` 同图 | 通过 | check_review.py（main → twice 边在两视图一致） |
| 覆盖缺口（scope MissingProperty）不是规格变更 | 通过 | check_review.py（§5 补样例：review 为空且 gate blocked，throw-only 目标） |

**§2 修复任务与复验**（落地提交 88370283）：

| 判据 | 结果 | 钉住处 |
|---|---|---|
| 每任务含全部字段（函数、性质、反例值、位置、复验命令行原文回显） | 通过 | check_repair.py（values {"x":"0"}、location file:line、reverify 含 --verify） |
| 修复后复验转绿 | 通过 | check_repair.py（契约修复 `@requires(x >= 1)`，rc 0 gate passed，repairTasks 空） |
| 改契约的「修复」复验时报告规格差异而非静默通过 | 通过 | check_repair.py（放宽 ensures 的策略重跑：return_guarantee Failed + gate blocked） |
| 通过的目标不产生任务 | 通过 | check_repair.py（修复树与惯用 throw/assert 树均 repairTasks == []） |

**§3 AI代理指南与信任边界**（落地提交 7417f38f）：

| 判据 | 结果 | 钉住处 |
|---|---|---|
| 每条禁止事项配一个 §1/§2 路径上真实可观察的拒绝用例 | 通过 | check_agent_rules.py 四用例：放宽契约 → review 条目 + rc 1；消失目标 → MissingTarget + gate blocked + rc 2；未能检查完 → rc 2 不为 0（复用 check_exits 语义）；反例常驻 → rc 1 + repairTasks 非空 |
| SKILL.md 只做入口，不另立规则 | 通过 | 文件自述 index，条文全部指向验证指南与 ncc.md 信任边界节 |
| 信任边界节与 ncc.md 既有表述零冲突 | 通过 | nlang_docs_pytest 135/135（文风、双语树奇偶、事实盘点全过） |

**§4 验收样例来源**（落地提交 855e45e2）：

| 判据 | 结果 | 钉住处 |
|---|---|---|
| 采集样例的来源注释全部命中真实测试行 | 通过 | 工具自带溯源先验后写（provenance miss 拒绝写盘）；acceptance_harvest_selftest 5 用例；真树烟测 4 行全命中（第 2 节） |
| pending 目标在 strict 下拒绝（RED→GREEN） | 通过 | RED：unknown policy attribute 拒绝，断言无 MissingProperty 行而失败；GREEN：check_targets.py 第 8 项钉 `MissingProperty`「pending example needs confirmation」+ gate blocked + rc 2，非法取值按 configuration Error 拒绝 |
| 非 pending 既有 policy 行为不变（回归） | 通过 | check_targets、check_review、check_repair、check_agent_rules 定点重跑全绿 |

**§5 工程配置与标准库自检**（落地提交 480af238）：

| 判据 | 结果 | 钉住处 |
|---|---|---|
| `-p` 清单接入 §1 报告面，复用 manifest-is-source-list，无第二代码路径 | 通过 | check_project_files.py（hello_project 自基线 policy + `--review`，组合零新代码，review == []） |
| 标准库自检：`--review` 对带体函数面报告为空 | 通过 | check_stdlib_selfreview.py：101 文件、67 面复核、review_entries 0、覆盖缺口 6（如实计入，非规格变更）、crash 0（Debug 墙钟 293 秒） |
| 该面注册为 ctest | 通过 | verification_stdlib_selfreview_tests（tests/CMakeLists.txt） |

## 2. 语料实测（验收第 3 项）

- **采集统计**：`tools/acceptance_harvest.py` 真树烟测——扫描 3180 个文件（check_*.py 与 e2e `.n`），产出 4 行样例（3 行带目标提示），去重 1 行，全部来源注释命中真实测试行；e2e 腿产出 0 行。原始产物 temp/harvest_v01633.xml。
- **标准库自检**：见 §5 表。review 报告为空，即标准库契约无放宽、无样例冲突、无前提矛盾。
- **耗时复核**（设计 §6 尾注）：本版 §1–§5 未改求解器行为路径（复用既有比较与义务）。Windows Release（480af238 收尾树，Z3 4.13.4，`--timeout-ms 5000`）默认扫描全语料：101 文件，0 crash，墙钟 **18.11 秒 ≤ 97 秒上限**（余量约 5.4 倍），与 0.16.32 实测 17.7 秒同水平。原始数据 temp/timing_v01633_default.json。

## 3. 全量 ctest（验收第 1 项）

| 面 | 命令 | 结果 |
|---|---|---|
| Windows | build-master 全量 `ctest -C Debug`，`NLANG_Z3` 指向真实 z3 4.13.4 | 235/235 全绿（戳版树 d52aa08d 原子重编，全新 configure 读入 VERSION 0.16.33，53 分钟） |
| WSL | `tools/wsl_linux_check.sh` 门禁（Ubuntu-24.04）：配置+构建+全量串行 `ctest -C Debug` + e2e 四分片，`NLANG_Z3` 指向真实 z3 | 配置 PASS，构建 PASS，234/234 全绿，e2e 46/46 四分片同绿（戳版内容 d52aa08d 逐文件 cmp 同步，删树全新 configure 读入 VERSION 0.16.33），cuda 腿照例无工具链跳过 |

两面计数对齐：本版新增 5 条 ctest 注册（verification_review_tests、verification_repair_tests、verification_agent_rules_tests、verification_stdlib_selfreview_tests、acceptance_harvest_selftest），Windows 230→235、WSL 229→234 同步 +5。验证面在两面都实际运行 Z3：常规 ctest 以 `NLANG_Z3` 环境变量挂真实求解器，缺 Z3 不跳过而是失败。

## 4. 如实说明

- 采集器 e2e 腿今天产出 0 行：端到端语料的断言是运行与编译行为，不是输入输出样例表；设计点名的两个来源都在扫描面内，产出如实计数。
- 标准库自检面的 6 个覆盖缺口是空计划目标（无契约子句、无可证义务）按 v0.16.32 §2 语义阻断合并门；§5 起明确它们不是规格变更，不进 review 报告（check_review.py 钉住）。
- 自检面 101 文件中 67 面复核、34 个在索引阶段跳过：无带体函数，或单文件投喂下索引失败（含 stdlib/http、stdlib/regex、stdlib/web 与三个多文件示例的成员文件，0.16.32 记录已核对为语料固有形状）。`errors` 计数只收「出了报告但带 configuration 错误」的文件，今天为 0。
- 修复任务的正确路径是把真实约束写成契约（指南自身的第一条建议）；throw-guard 修复在 try 承载被调方内联时调用方落「未能检查完」，属已知表达力边界（v0.16.32 记录），check_repair.py 注释与用例按此选择。
