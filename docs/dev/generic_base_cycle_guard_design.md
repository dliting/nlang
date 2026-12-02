# 继承环的绑定期拒绝（v0.13.15架构修订设计记录）

> v0.13.15实施期设计记录，交付批次c1d73cf..3bc4bca；文中「Task N」为该版15任务实施计划的内部编号。设计裁决已随代码落地（InheritanceCycleGuard.hpp、BindSuperclassIfClass守卫），本文按原文保存。

## 缺陷定性（取证结论，插桩复现）

设计文档命名的两类基类句环，实际都不死在checks阶段——解析/补全阶段先于检查死亡：

| 形态 | 语料 | 症状 | 死点 |
|---|---|---|---|
| 纯互环 `A:B, B:A` | plain_base_cycle_reject.n | 栈溢出0xC00000FD | ClassNeedsStaticInit（StaticInitSynthesis.cpp:53）后序memo沿SuperClass()无界递归 |
| 嵌套参互环 `A<T>:B<A<T>>, B<T>:A<B<T>>` | generic_base_mutual_reject.n | 静默自旋 | PreResolveClassBases内：深度守卫拒绝后，已发布壳的SuperClass构成无限回链（每级新键、永不重复指针），级联被反复重驱，解析尾部某迭代链行走者永不终止 |
| 转发参互环 `A<T>:B<T>, B<T>:A<T>` | generic_base_mutual_forward_reject.n | 同上 | 同上 |

共同根因（系统级）：**环的物化没有咽喉点管控**。SuperClass指针在多个位置被赋值（类pass绑定、模板补全绑定、壳继承、边代换），checks阶段的事后DFS只能验尸——而验尸前消费者已经先死。StaticInitSynthesis.cpp:51的注释「PreResolveClassBases rejects inheritance cycles」引用的保证**并不存在**，这类「环已被拒绝所以行走可终止」的假设散布在约20处链行走消费者里，无法逐一修补。

## 业内对照

Clang/Sema在基类绑定点（Sema::ActOnBaseSpecifier→CheckBaseClass）做cycle可达性检查，环在edge物化前被拒；C#（Roslyn BindBase）与javac同样在声明绑定时报"cyclic base"。共通点：**环拒绝是绑定语义的一部分，不是事后校验**。NLang已有BindSuperclassIfClass作为唯一绑定权威（类pass与CompleteTemplateForInstantiation两调用方共享），恰好是落点。

## 方案：绑定咽喉维护无环不变量

**不变量**：已绑定的SuperClass边＋实例引用边（实例→其模板、参数→其模板）构成的图，任意时刻无环。

1. **咽喉拒绝（主防线）**：BindSuperclassIfClass在`sn.SuperClass(pSuperDecl)`赋值前跑守卫BaseEdgeClosesCycle——从候选基DFS（SuperClass边＋instantiation引用边），若可达sn则拒绝绑定、报`"Circular class inheritance: %s."`、边不物化。DFS带visited集，对任意输入图终止。
2. **壳/边代换通道**（CreateInstanceShell继承、FIW的SubstitutedEdgeTypeArg）不赋环：其来源均为已过守卫的边或新键实例化（两阶段缓存＋深度16守卫封顶）；关键收敛机制=CompleteTemplateForInstantiation的幂等护栏`SuperName() && !SuperClass()`——第一级模板绑定被拒后，级联不再重解析该模板基名，嵌套/转发互环都在首个闭合边处断流。
3. **checks阶段模板图检查（同任务已建）降级为背书**：防御纵深第二层，抓未来绕过咽喉的写入者；正常路径静默。
4. **约20处链行走消费者零修改**：不变量成立则它们全体自动安全（含ClassNeedsStaticInit后序memo——边不物化即链有限，其注释由虚假变真实）。

### 各形态走查（守卫下）

- 纯互环：A绑B（B未绑，无环，通过）；B绑A：A→B已连，dfs(A)命中sn=B→拒绝，报"B -> A -> B"。
- 嵌套参互环：A的基名解析发布B1壳→CTFI(B)→创建A1→CTFI(A)→基名解析缓存命中B1→守卫：B1参数引用A模板==sn→拒A；级联回卷后B的绑定同理被拒；两模板基less，级联因幂等护栏终止。
- 转发参互环：A绑B1（B未绑、B1参数为占位符，无环，通过）→深层CTFI(B)绑A1时：A1→A模板→A.SuperClass=B1→B1→B模板==sn→拒B；B2超类赋null，螺旋断流。
- 合法链（Sub:Object、Sub:Base:Base:Object、Node<T>:Box<T>）：候选不可达sn，通过。
- 自基`C:C`：候选==sn即刻拒。

### 诊断文本

路径折叠后过共享FormatCycleText：实例节点折到其模板，连续同名合并——三种互环统一报`A -> B -> A`形；单环`Wrap -> Wrap`。经LogClassLevelDiag按名节点memo，同边重复拒绝去重为一报。

## 交付物

- src/compiler/builder/InheritanceCycleGuard.hpp（共享图工具：CollectInstantiationRefs、FormatCycleText、BaseEdgeClosesCycle）
- BindSuperclassIfClass接入守卫（ExprResolverBuiltinClasses.cpp）
- ModuleBuilderChecks.cpp改用共享头，模板图检查注释改背书语义
- StaticInitSynthesis.cpp:51注释改为引用真实咽喉
- 3个RED语料＋manifest行（已watch RED：127/124/124）
- 移除全部7处fprintf插桩

## 已知代价

- 绑定O(链长×引用闭包)每边，最坏O(类数×深度16)，编译期可忽略。
- 互环诊断从「checks期模板图」移到「绑定期」，同任务e2e pin（子串匹配）不变。
