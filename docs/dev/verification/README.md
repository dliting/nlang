# NLang 程序验证设计

[总体设计](NLang-Verification.md)说明契约语法、证明目标、求解边界和验收条件。第 8.1 节给出首版验收编号，附录 B 对应[离线实验](../../../tests/verification/tests/)。版本安排以[路线图](../../roadmap.md)为准。

## 各版本详细设计

| 版本 | 详细设计 | 实施与验收 |
|---|---|---|
| v0.15.1 | [运行时语义与离线基准](v0151_baseline_design.md) | [基准记录](../../../tests/verification/README.md) |
| v0.15.2 | [函数契约与局部断言](v0152_contracts_design.md) | [实施计划](v0152_contracts_plan.md) |
| v0.15.3 | [证明目标与源码位置](v0153_goals_design.md) | [实施计划](v0153_goals_plan.md) |
| v0.15.4 | [单函数求解与反例](v0154_solver_design.md) | [实施计划](v0154_solver_plan.md) |
| v0.15.5 | [无环直接调用](v0155_calls_design.md) | [实施计划](v0155_calls_plan.md) |
| v0.15.6 | [独立样例与契约基线](v0156_audit_design.md) | [实施计划](v0156_audit_plan.md) |
| v0.15.7 | [命令行与严格验证](v0157_cli_design.md) | [实施计划](v0157_cli_plan.md) |
| v0.15.8 | [NIDE 验证集成](v0158_ide_design.md) | [实施计划](v0158_ide_plan.md) · [验收清单](v0158_acceptance.md) |
| v0.15.9 | [数组、空引用与下标](v0159_arrays_design.md) | [实施计划](v0159_arrays_plan.md) |
| v0.15.10 | [循环不变量与终止性](v01510_loops_design.md) | [实施计划](v01510_loops_plan.md) |
| v0.15.11 | [接口契约与实现集合](v01511_interfaces_design.md) | [实施计划](v01511_interfaces_plan.md) |
| v0.15.12 | [类状态与写入范围](v01512_classes_design.md) | [实施计划](v01512_classes_plan.md) |
| v0.15.13 | [异常出口与递归](v01513_exits_design.md) | [实施计划](v01513_exits_plan.md) |
| v0.15.14 | [泛型、闭包、回调与跨模块依赖](v01514_dependencies_design.md) | [实施计划](v01514_dependencies_plan.md) |

v0.15.1 的设计根据首次实测记录整理。其余各版保留开发时的设计与计划。用户可用的命令和选项见 [ncc 手册](../../user_manual/zh/cli-tools/ncc.md)。

## v0.16.1

[运行时边界与共享事实失效](v0161_runtime_boundaries_design.md) · [实施计划](v0161_runtime_boundaries_plan.md)

## v0.16.2

[复杂证明需求评估结果](v0162_proof_evaluation.md)

## v0.16.4

[隐式调度与循环验证](v0164_implicit_scheduling_design.md) · [实施与验证计划](v0164_implicit_scheduling_plan.md)

## v0.16.5

[io.hasInput 宿主边界](v0165_io_host_design.md) · [实施与验证计划](v0165_io_host_plan.md)

## v0.16.6–v0.16.9

[验证设计、实施计划及逐版结果](v0166_to_v0169_design.md)

## v0.16.10

[可靠性审计与对照计划](v01610_reliability_plan.md)

## v0.16.11

[有界差分验证与缩减](v01611_differential_plan.md)

## v0.16.12

[函数依赖与失效预测](v01612_impact_plan.md)

## v0.16.13

[交互验证与进程内复用](v01613_preview_plan.md)

## v0.16.14

[反例证据与重放](v01614_counterexample_plan.md)

## v0.16.15

[数组按下标更新](v01615_array_plan.md)

## v0.16.16

[单锁字段与写入者](v01616_writer_plan.md)

## v0.16.17

[NIDE主动验证](v01617_nide_plan.md)

## v0.16.18

[工程验证试点](v01618_pilot_plan.md)

## v0.16.19

[集成验收与默认开关](v01619_acceptance_plan.md)

## 后续版本

[v0.16.10–v0.16.19候选概要设计](v01610_to_v01619_design.md)涵盖验证可靠性、增量复用、反例重放和NIDE交互。

[v0.16.2 评估步骤与 v0.16.4–v0.16.9 验收目标](v016x_roadmap.md)
