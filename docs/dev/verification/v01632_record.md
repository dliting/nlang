# v0.16.32 验证记录

设计文档见 [v01632_exceptions_default_range_design.md](v01632_exceptions_default_range_design.md)。本记录按设计第 6 节三项验收组织，随实现逐节填写。

## 1. 耗时上限实测（设计 §2，动手前）

按设计要求在动第一行实现代码之前测量。配置：Windows Release（6569c8b9，§1 已入、§2 未动），Z3 4.13.4，`--timeout-ms 5000`，语料为 git 跟踪的 examples 与 stdlib 全部 `.n` 文件（101 个，与 0.16.31 census 同法）。默认范围尚未放开，故用每文件 policy 把**全部带体函数**列为目标（223 个），作为放开后义务集合的可测代理。工具 `time_corpus.py`（census 同构，另计每文件墙钟），原始数据 temp/timing_v01632_baseline.json。

| 指标 | 值 |
|---|---|
| 文件数 | 101（可验 66，无带体函数跳过 20，crash 1，error 14） |
| 目标函数 | 223 |
| 义务数 | 460（Unsupported 221，Unknown 165，Feasible 71，Verified 1，MayWrap 2） |
| 每义务中位耗时 | 105.3 毫秒（每文件墙钟÷义务数，66 个有义务文件取中位） |
| 每义务平均耗时 | 103.9 毫秒 |
| 实测语料墙钟 | 24.8 秒（15 个文件今天因整文件错误提前终止，放开后按函数隔离会跑完，由两倍余量吸收） |

**折算全量耗时** = 义务数 × 每义务中位 = 460 × 105.3 毫秒 ≈ 48.4 秒。

**钉死上限 = 两倍 ≈ 97 秒**（97000 毫秒）。验收时用放开默认范围后的 Release 配置全量跑同一语料，墙钟须在此上限内。

## 2. 全量 ctest（验收第 1 项）

| 面 | 命令 | 结果 |
|---|---|---|
| Windows | build-master 全量 `ctest -C Debug`，`NLANG_Z3` 指向真实 z3 4.13.4 | 230/230 全绿（戳版树 42536ee5 原子重编，44 分钟） |
| WSL | `tools/wsl_linux_check.sh` 门禁（Ubuntu-24.04）：配置+构建+全量串行 `ctest -C Debug` + e2e 四分片，`NLANG_Z3` 指向真实 z3 | 构建 PASS，229/229 全绿，e2e 46/46 四分片同绿（戳版内容 42536ee5 同步，全新 configure 读入 VERSION 0.16.32） |

验证面在两面都实际运行 Z3：常规 ctest 以 `NLANG_Z3` 环境变量挂真实求解器，缺 Z3 不跳过而是失败，两面本次均挂真实 Z3 执行。

如实说明：WSL 首次运行构建与 ctest 全绿，唯 e2e 被 stale-binary 守卫拦下——复用的暂存构建树里 nvm 未重链而同步给源文件盖了新 mtime。按守卫自带的处方 `ninja -t clean` 六个工具目标后重链，重跑门禁全绿；守卫拦截的正是它要拦的形状，无需改动。

## 3. 各节「怎样算完成」逐条核对（验收第 2 项）

**§1 异常路径**（落地提交 6569c8b9）：

| 判据 | 结果 | 钉住处 |
|---|---|---|
| 被 `catch` 接住的除零按正常路径证明通过；无 `catch` 时照报 | 通过 | check_exceptions.py |
| `catch` 类型不匹配时故障照报 | 通过 | check_exceptions.py |
| 数组越界与空引用在 `try` 内被对应 `catch` 接住的样例通过 | 通过 | check_exceptions.py |
| 原有固定样本结论不变 | 通过 | verification_audit.py（SCHEMA 3，逐样本钉 gate 与退出码两轴） |

**§2 默认范围**（落地提交 afb55f82）：

| 判据 | 结果 | 钉住处 |
|---|---|---|
| 完全没写契约的数组越界或空引用缺陷样例被报出 | 通过 | check_default_range.py |
| 惯用显式 `throw` 与运行时 `assert` 不报缺陷，列入「可能抛出的异常」「可能失败的断言」两清单 | 通过 | check_exits.py、check_exceptions.py |
| 三类整体结果（通过/有缺陷/未能检查完）与工具出错各有对应退出码 | 通过 | check_exits.py（0/1/2/3 与 gate 两轴语义） |
| Release 配置下固定语料全量耗时在上限内 | 通过 | 本记录第 4 节（17.7 秒 ≤ 97 秒） |

**§3 工程文件**（落地提交 afb55f82）：

| 判据 | 结果 | 钉住处 |
|---|---|---|
| 三个多文件示例不需要手工传依赖就能验证 | 通过 | check_project_files.py（hello_project、libdemo、mnist_mlp 走 `-p` 清单，逐示例钉目标签名；`-p` 与手工源/依赖混用按 configuration Error 拒绝） |

**§4 验证指南**（落地：zh/en 双树 getting-started/verification-guide.md，导航两树各入一项）：

| 判据 | 结果 | 钉住处 |
|---|---|---|
| 指南里的示例代码通过手册的示例审计 | 通过 | nlang_docs_pytest 135/135（五个 ```nlang 样例契约、循环不变量、缺陷诊断、两清单、catch 接住，逐个真实编译运行验证） |
| 注解条文与实现一致 | 通过 | 条文对齐 ncc.md（P5 事实零变更）：三种函数级结论、gate/退出码 0/1/2/3、两清单字段名、状态名、限制清单均与二进制实测一致（temp/guide_probe 五样例逐一验证） |

## 4. 放开后的固定语料实测（验收第 3 项）

收尾树 d78d1c11（含两处 WSL 门禁修复），Windows Release，Z3 4.13.4，`--timeout-ms 5000`，同一语料（101 个文件），`--default`（无 policy，全部命名空间级带体函数为目标，全部行计入）。工具 `time_corpus.py --default`，原始数据 temp 侧 `timing_v01632_default_final.json`。

| 指标 | §1 上限测量（代理） | 放开后实测 |
|---|---|---|
| 文件数 | 101（可验 66，crash 1，error 14） | 101（可验 87，crash 0，error 14） |
| 函数数 | 223 | 248 |
| 义务数 | 460 | 471（Unsupported 225，Unknown 169，Feasible 73，Verified 1，MayWrap 3） |
| 每义务中位耗时 | 105.3 毫秒 | 55.7 毫秒 |
| 实测语料墙钟 | 24.8 秒 | **17.7 秒** |

**结论：17.7 秒，在上限 97 秒之内**（余量约 5.5 倍）。

两点如实说明：

- §1 基线里 crash 的 `examples/delegates_tour.n` 在本节测量前已修复（见提交 d78d1c11：`Invoke` 对空 callee 先拒绝再解引用），故本节可验文件多 1、函数多 5、义务多 11——该文件从「提前崩溃」变为「如实报 未能检查完」。修复后补跑的定点样例见 check_targets.py 第 7 项。
- error 14 与 §1 同集合同因：`stdlib/http`、`stdlib/regex`、`stdlib/web` 与三个多文件示例的成员文件单独编译本就失败（缺同清单兄弟文件导入），属语料按单文件投喂的固有形状，非验证缺陷（`ncc build` 单文件同样报错，已抽样核对）。
