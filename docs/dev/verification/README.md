# 程序验证的设计文档

这个目录存放程序验证功能的设计文档。按需要选读：

- 想知道验证功能怎么用：看[ncc手册](../../user_manual/zh/cli-tools/ncc.md)里关于验证的部分。
- 想知道设计思路和语言的规则：看[总体设计](NLang-Verification.md)。它的第8.1节是首版的验收编号，附录B对应[离线实验](../../../tests/verification/tests/)。
- 想知道某一版做了什么：看下面的表，或者看[路线图](../../roadmap.md)的「程序验证」一节。
- 想知道后面打算怎么做：看[v0.16.20起总体设计](v01620_onward_design.md)。

## 各版本的文档

每个版本一行。v0.15.1至v0.16.19已经完成，各版保留了开发时的设计、实施计划和验证记录。计划中版本的完成标准见各自的实施计划。

| 版本 | 这版做了什么 | 文档 |
| --- | --- | --- |
| v0.15.1 | 实测NVM的整数位宽、溢出和短路规则，建立离线回归基准 | [设计](v0151_baseline_design.md) · [基准记录](../../../tests/verification/README.md) |
| v0.15.2 | 加入三种写法：`@requires`、`@ensures`和`@assert` | [设计](v0152_contracts_design.md) · [实施计划](v0152_contracts_plan.md) |
| v0.15.3 | 能验证分支、语句块和提前返回，诊断带源码位置 | [设计](v0153_goals_design.md) · [实施计划](v0153_goals_plan.md) |
| v0.15.4 | 接入求解器Z3，不成立时给出反例 | [设计](v0154_solver_design.md) · [实施计划](v0154_solver_plan.md) |
| v0.15.5 | 调用别的函数时，检查实参满足对方的前置条件，并能使用对方后置条件的保证 | [设计](v0155_calls_design.md) · [实施计划](v0155_calls_plan.md) |
| v0.15.6 | 加入验收样例和契约基线，能发现契约与实现被一起改错 | [设计](v0156_audit_design.md) · [实施计划](v0156_audit_plan.md) |
| v0.15.7 | 加入`ncc --verify`命令、JSON输出和严格模式 | [设计](v0157_cli_design.md) · [实施计划](v0157_cli_plan.md) |
| v0.15.8 | 在NIDE里可以折叠契约、定位反例；完成首版集成验收 | [设计](v0158_ide_design.md) · [实施计划](v0158_ide_plan.md) · [验收清单](v0158_acceptance.md) |
| v0.15.9 | 检查数组的空引用和越界 | [设计](v0159_arrays_design.md) · [实施计划](v0159_arrays_plan.md) |
| v0.15.10 | 验证带`@invariant`和`@decreases`的`while`循环 | [设计](v01510_loops_design.md) · [实施计划](v01510_loops_plan.md) |
| v0.15.11 | 接口上可以写契约，由实现类来证明 | [设计](v01511_interfaces_design.md) · [实施计划](v01511_interfaces_plan.md) |
| v0.15.12 | 类可以写`@invariant`，检查构造函数和各方法是否保持它 | [设计](v01512_classes_design.md) · [实施计划](v01512_classes_plan.md) |
| v0.15.13 | 验证`throw`、`try/catch`的出口和递归函数 | [设计](v01513_exits_design.md) · [实施计划](v01513_exits_plan.md) |
| v0.15.14 | 支持泛型函数、表达式匿名函数，以及多个源文件一起验证 | [设计](v01514_dependencies_design.md) · [实施计划](v01514_dependencies_plan.md) |
| v0.16.1 | 线程让出或休眠之后，其他线程可能改掉的共享数据不再当作没变 | [设计](v0161_runtime_boundaries_design.md) · [实施计划](v0161_runtime_boundaries_plan.md) |
| v0.16.2 | 评估是否需要更复杂的证明工具，结论是暂不需要 | [评估结论](v0162_proof_evaluation.md) |
| v0.16.4 | 带`@invariant`的`while`循环每一圈都可能发生线程切换，所以每一圈重新检查字段 | [设计](v0164_implicit_scheduling_design.md) · [实施与验证计划](v0164_implicit_scheduling_plan.md) |
| v0.16.5 | `io.hasInput()`调用前后的状态变化可以推理 | [设计](v0165_io_host_design.md) · [实施与验证计划](v0165_io_host_plan.md) |
| v0.16.6 | 函数会不会阻塞、会写哪些共享状态，沿调用链向上传递 | [设计与记录](v0166_to_v0169_design.md) |
| v0.16.7 | 被一把互斥锁保护的字段，在让出期间保持不变 | [设计与记录](v0166_to_v0169_design.md) |
| v0.16.8 | 两个参数指向同一个数组时，以及循环里写数组元素时的推理 | [设计与记录](v0166_to_v0169_design.md) |
| v0.16.9 | 命令行、项目记录和NIDE显示的结论与位置一致 | [设计与记录](v0166_to_v0169_design.md) |
| v0.16.10 | 用一组固定样本检查验证器本身：该通过的通过，该拒绝的拒绝 | [计划与记录](v01610_reliability_plan.md) |
| v0.16.11 | 自动生成小程序，把验证器的结论与实际运行结果对比 | [计划与记录](v01611_differential_plan.md) |
| v0.16.12 | 改了一个函数之后，预测哪些函数的结论会变 | [计划与记录](v01612_impact_plan.md) |
| v0.16.13 | 反复验证同一个工程时，复用没有变化的函数的上一轮结果 | [计划与记录](v01613_preview_plan.md) |
| v0.16.14 | 把反例实际运行一遍，区分「只有求解器给出」和「已经复现」 | [计划与记录](v01614_counterexample_plan.md) |
| v0.16.15 | 写数组元素之后，推理其他下标的元素哪些变了、哪些没变 | [计划与记录](v01615_array_plan.md) |
| v0.16.16 | 检查类里所有会写字段的方法是否都遵守同一把锁 | [计划与记录](v01616_writer_plan.md) |
| v0.16.17 | 在NIDE里后台验证已保存的工程；源码一改，旧结论作废 | [计划与记录](v01617_nide_plan.md) |
| v0.16.18 | 在5个仓库示例上试用验证器，记录哪些能验证、哪些不能、各花多少时间 | [计划与记录](v01618_pilot_plan.md) |
| v0.16.19 | 测量复用上一轮结果能省多少时间，结论是暂不默认开启复用 | [计划与记录](v01619_acceptance_plan.md) |
| v0.16.20 | 把验证方面的检查脚本登记为自动化测试 | [计划与记录](v01620_gate_plan.md) |
| v0.16.21 | 修复编译器在语义错误后崩溃的缺陷 | [计划与记录](v01621_guard_plan.md) |
| v0.16.22 | 编辑后继续复用上一轮验证结果；在Release配置下实测耗时 | [计划与记录](v01622_reuse_plan.md) |
| v0.16.23 | 验证目标改用完整签名标识；定下验证结果的格式 | [实施计划](v01623_targets_plan.md) |
| v0.16.24 | 生成证明义务时不中途停止；提供全仓库统计工具 | [计划与记录](v01624_generation_plan.md) |
| 第二批至第四批 | 让验证器能检查普通代码、为AI修改代码建立评审工具、让标准库自带契约 | [总体设计](v01620_onward_design.md) |

## 跨版本的文档

- [NLang程序验证功能完善建议](verifier_feature_plan.md)：按《造程序验证器》的25个选题查找现有实现、待补功能、回归用例和建议开发顺序。
- [v0.16.10至v0.16.19的概要设计](v01610_to_v01619_design.md)：这一阶段的总体安排，涉及验证器可靠性的检查、编辑后复用验证结果、反例重放和NIDE集成。
- [v0.16.2的评估步骤与v0.16.4至v0.16.9的验收目标](v016x_roadmap.md)：立项时写下的目标和验收用例。
- [负下标的读写一致性问题](negative_index_verification.md)：数组负下标在验证器与运行时之间不一致的复现记录、原因分析与回归用例。
