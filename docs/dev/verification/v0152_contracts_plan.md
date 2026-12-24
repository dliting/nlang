# 函数契约与局部断言 Implementation Plan

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [x]`) syntax for tracking.

**Goal:** 普通构建检查契约与断言，NIDE按形参声明编辑，旧项目不引入求解器。

**Architecture:** Bison复用Expression，SnFunction持有声明子句，SnAssertStmt区分验证与执行。受限检查器保留表达式树、引用位置和声明身份。编辑操作基于当前文件内的参数引用，变更前检查绑定。

**Tech Stack:** C++17、Flex/Bison、VS2022、Qt5、py313。

- [x] 先在tests/verification增加真实编译正反例，将06转为成功样例并保留历史诊断。用未改的Debug ncc确认正例失败。
- [x] 在SnData.h、SnStatements.h和nlang.y接入有序声明子句、独立块内断言。复用已有@字符与KT_Assert。限制声明目标为函数，拒绝错位、未知名与缺分号；比较Bison冲突数。
- [x] 在StatementResolverDecls.cpp解析形参后绑定声明，StatementResolver.cpp原位绑定断言。新检查器按类别递归检查，仅接受标量形参与可见局部。验证result、禁用操作、作用域、重命名和错误定位。
- [x] VmBackend发射与帧分析跳过验证断言。比较有无断言的无调试字节码，验证普通assert仍执行。跑A10及离线45项。
- [x] 对当前文件增加参数引用测试，覆盖多行契约、同名函数参数、遮蔽、注释、字符串、成员及捕获。NIDE通过编译器的内存源码分析取得声明与引用区间，CodeEditor接入跳转、查找和一次可撤销的改名。Qt测试与浏览器交互验证。
- [x] 先运行manual_sync_check.py再同步双语手册、已知限制、README及CHANGELOG、VERSION。保留旧工作区变更。检查影响映射，按仓库门禁重建、测试、独立复审并循环修正；提交另待确认。
- [x] 对同一源文件用空行替换块末断言，比较含调试信息的反汇编、行记录及帧大小，不能出现断言检查点。
