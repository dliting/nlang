# v0.14.32 实施计划：签名虚槽与`override`

依据：`docs/dev/v01432_signature_dispatch_design.md`（含评审修订）。

## 阶段0 基线

- 提交概要设计。
- 建立迁移清单：`rg -l "implements |virtual |string toString\(" tests/e2e stdlib`，人工分类接口实现、虚覆盖、协议覆盖、重抽象。
- 先跑一次Debug全量单测与e2e，记录基线。

## 阶段1 `override`词法与语法（不启用强制）

1. 词法：`nlang.l`加`"override" -> KT_Override`。
2. 语法：`nlang.y`的`%token`与`NodeFlag`加`KT_Override -> NF_Override`；`abstract`声明仍由无方法体产生。
3. `NodeFlagInfo`补`Override`名称；确认`NF_Override`是编译期位。
4. 解析期拒绝面：
   - 字段/形参/接口成员/枚举方法/struct方法的修饰符位置对`NF_Override`报错；
   - 类实例方法之外一律报错（语义期统一文案，语法期只保证能解析）。
5. 测试：`override`在字段/形参/静态方法/构造器上报错；类方法可解析（暂不强制）。

## 阶段2 签名身份与运行时分派

新增TDD用例（先红后绿）：

- 编译并运行：基类`virtual f(int)`＋子类`f(string)`，`b.f(1)`与`b.f("x")`分别命中。
- 通过`A a = B(); a.f(1)`虚分派到B的`f(int)`。
- 接口`I`声明`f(int)`，实现类另有`f(string)`，接口调用命中`f(int)`。

实现顺序：

1. `OpCode::OP_CallMethodSig`：枚举、名字表、步长（五字组）、反汇编printer。
2. `VmExecutor::FindMethodBySignature` + 描述符身份比较helper（新TU，沿用size守卫）：精确遍→占位符通配遍；抽象记录检查。
3. `OpCallMethodSig`执行：读name/sig/ownCount/base/ownDesc，解析、intrinsic/native分支与`OpCallMethod`同规。
4. 编译器发射：
   - `BuildMethodSignatureDesc(calleeRecord)`：从`paramTypeDescs`构`TypeDesc`（elems+elemFlags），登记常量池；
   - `EmitMemberMethodDispatch`虚分支改发新指令；
   - `EmitMemberInterfaceCall`改发新指令；
   - `ownTypeParamCount`取记录的自有参数个数。
5. 候选收集改造：
   - `SearchSuperclassChain`全链累积＋最近优先去重；
   - 去掉`CollectInvokeCandidates`三处`candidates.empty()`门槛；
   - `FindMethodInNamespace`/`RebindMethodOrReject`改集合＋期望类型选择；
   - `BindMemberFuncRefToExpected`支持重载选择，无法唯一时报歧义。
6. 单元测试：`FindMethodBySignature`的`&`/`const`、数组秩、泛型占位符、`NonSerialized`通配。

## 阶段3 导入签名保真

- `SnFunction`新增编译期限定字段`ImportedParamTypeDescs`（不可序列化）。
- `CreateFunctionStub`/接口stub从`CompiledFunction.paramTypeDescs`（或`CompiledInterfaceMethod`）拷贝。
- `VmBackendSignatures`注册导入函数时优先用该字段，AST仅作回退。
- e2e跨模块：库导出`virtual f(int&)`/`f(int)`，消费者两类调用都正确。

## 阶段4 虚句柄锚点

- `OP_MakeVFunc`操作数：名字常量→锚点函数下标；同步代码生成、步长、反汇编。
- `NcuLinkerRemap`把该操作数按函数引用重映射。
- 运行期`ResolveDelegateTarget`、`ExecuteDelegateCall`、`ResolveFuncRecordTarget`从锚点记录读name/signature/ownCount，走`FindMethodBySignature`。
- e2e：重载虚方法的委派按签名；绑定/非虚句柄回归。

## 阶段5 契约检查与`override`强制

1. 删除`PropagateVirtualOverrides`（`StatementResolverTypes.cpp`）。
2. 删除`CheckVirtualNameUniformity`与`ReportSlotClaimMismatch`。
3. 新`ModuleBuilderOverrideContracts.cpp`：
   - 按签名收集父类虚/抽象目标与接口目标；
   - 缺`override`、无目标、`virtual override`、重抽象校验；
   - `override`语义补`NF_Virtual`。
4. 签名化完整性：
   - `ModuleBuilderInterfaceContracts.cpp`按签名查找实现；
   - `CollectAbstractObligations`按签名消解；
   - 同参不同返回继续拒绝。
5. 协议路径固定签名查找：`InvokeVirtualToString`、`CallToStringOverride`、格式渲染、`EmitMemberBuiltinMethodCall`协议分支。
6. 诊断e2e：缺`override`四类、无目标、重载误写、`virtual override`、静态/构造器/字段/形参/接口/枚举/struct。

## 阶段6 语料与标准库迁移

- 脚本迁移`tests/e2e`与`stdlib`：
  - 实现接口/抽象/虚覆盖的方法补`override`；
  - 原`virtual`覆盖改为`override`（不再写`virtual`）；
  - 重抽象改`override int f();`；
  - `toString`等协议覆盖补`override`。
- 人工复核：泛型、跨模块、协议、重抽象、`vovld_*`、族56。
- 改写族56/`vovld_*`为正向重载用例，新增拒绝用例。

## 阶段7 收口

- VERSION 0.14.32；CHANGELOG。
- 中英文手册：§2.1签名身份、§4.8.5虚分派、§7.4委托、§4.11.2协议方法、`override`语法与诊断。
- `manual_sync_check.py`判定基线以来提交并同步。
- 门禁：Debug全量构建、ctest 187、全量e2e、ASan相关按T1（可选）、manual漂移清零。
- 提交、tag v0.14.32、推送。

## 风险控制

- 阶段2与阶段5分开提交前检查：签名分派绿但旧契约仍在时，新增重载用例应已通过（契约未删会拒绝，需同批临时放宽`CheckVirtualNameUniformity`；实现时先删拒绝逻辑再加`override`强制，中间态用正向用例驱动）。
- 迁移脚本只做机械补词，诊断文案与语义判断留给人工复核。
- 每个阶段跑受影响的e2e族；阶段5后跑全量。
