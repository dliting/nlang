# 证明目标生成 Implementation Plan

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox tracking.

**Goal:** 在SMT编码前检查每条路径上的原始责任、状态和来源。

**Architecture:** 显式分析单个已绑定函数，返回自有的有类型表达式图和按路径分组的目标。声明指针只在生成过程中充当查找键，输出只存稳定编号、名字、源码跨度和类型。普通构建不触发生成。

**Tech Stack:** C++17、现有ModuleBuilder、CTest、VS2022。

- [x] 在独立的verification_goals_tests目标加入真实.n源码用例，经AnalyzeSource、TreeRootView取得函数。先写packetSize断言与三出口测试，确认缺接口时失败。
- [x] include/nlang/compiler/Verification.h公开目标、定义、分支、源位置、表达式、诊断、资源限制和生成结果。输出聚合不保留语法树指针，销毁builder后仍能读取。接口按SnFunction引用选择重载，由调用者传入绑定成功的函数，拒绝无体及未支持的函数形态。
- [x] src/compiler/verification实现标量表达式遍历。在源码位置处区分入口版本、当前版本、返回值，保留机器宽度、符号、比较、短路和提升。检查解析器插入的类型转换；无法准确建模时报告具体原因。处理整数除零等已支持操作的安全义务，禁止把契约数学运算折叠成机器值。
- [x] 在语句遍历中处理形参、块、局部声明、赋值、条件、验证断言和返回。声明默认初始化为零或false，显式初值按StatementResolverDecls拆出的赋值处理一次。版本号由声明及定义位置分配，分支快照隔离。块退出移除内层声明但保留外层最新值，已返回路径不再执行。空路径及void自然出口显式处理。
- [x] 每条可到达断言的路径各生成责任，不加入未证结论；入口及断言可达性单列。所有正常返回逐条检查后置条件，result只代入当前出口，形参按入口绑定。资源上限和不支持语法不返回部分目标。
- [x] 逐项断言A11–A15、A17和所有新边界。用结构化节点核对路径极性、源码文件行列、定义依赖和类型；核对包头/包体保护变异在(100,20,90)下的80与110。仅用测试端求值核对，不实现SMT或宣称已证明。同步公共接口说明、版本和双语文档，执行影响映射、独立审核和回归。
A11对照：输入(100,20,90)，原保护在90>80时提前返回−1；变异保护90>100为假，携带remaining=80到达第二条断言，此时header+body=110，违反110≤100。
