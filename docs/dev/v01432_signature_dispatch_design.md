# v0.14.32 分派批概要设计：签名虚槽与`override`

> 本文已吸收独立评审（2026-12-21）的修订：签名载体带参数限定符、导入签名不降级、虚句柄改用静态锚点函数下标、候选收集的四处入口、协议方法定签名查找、抽象义务按签名配对、`PropagateVirtualOverrides`退场。

## 一、问题与目标

当前虚分派按方法名选槽：调用点按静态签名铺参数，运行时`FindMethodByName`从运行时类沿父链取第一个同名实例方法。因此同族不能用同名不同参数的重载，编译器用“名字一旦绑定虚契约即独占槽位”的契约检查把这类程序全部拒绝（族56、`vovld_*`）。

本批把虚槽身份改为**名字＋参数类型**，并引入`override`修饰符：

- 子类可新增与基类虚方法同名的不同签名重载；重载是独立槽位，不进入覆盖关系。
- 与继承的虚/抽象/接口方法同签名的方法必须写`override`（C#/Kotlin/Swift模型），否则编译错误。
- 无覆盖对象的`override`、`virtual override`并用、`override`用于静态/构造器/字段/形参/接口/枚举/struct，均具名报错。
- 接口实现与抽象实现同样要求`override`；一个`override`可同时满足多个同签名接口契约。
- `override`隐含继续可覆盖（等价于再写`virtual`），但不写入NCU，也不要求新运行时标志位。

本批是破坏性语言变更：现有实现接口或覆盖虚方法的代码需要补`override`，仓库内语料与标准库同批迁移。

## 二、槽位身份

槽位键 = **方法名 + 参数类型序列（含`&`/`const`限定符） + 方法自有类型参数个数**。

- 参数按声明序，不含`this`，不含返回类型。
- 参数类型使用`ParamTypeDesc`同一套身份：`TypeDesc`树 + `PTDF_Ref`/`PTDF_Const`限定符。`out`机制已退场，不参与身份。
- 方法自有类型参数个数单独计入（沿用v0.13.20身份）。
- 默认值不参与身份；仅默认值不同的两个同签名方法仍按现有字段冲突规则拒绝。
- 静态方法与实例方法是两个命名空间，静态同名不进入虚槽。
- **返回类型不参与槽位身份，但同参数不同返回仍是编译错误**（“differs only in return type”），因此运行时按参数查找到的记录返回类型唯一。本批不支持返回类型协变。

## 三、调用与运行时解析

### 3.1 调用点

- 重载解析仍由编译器完成：接收者静态类型链上收集所有同名候选（§3.3），按实参匹配选出唯一callee。
- 选中的callee若是虚方法（`NF_Virtual`，含`override`隐含）、抽象方法或接口方法，发射新指令`OP_CallMethodSig`，操作数：
  - `u16 nameIdx`：方法名串常量；
  - `u16 sigDescIdx`：签名`TypeDesc`常量行，`kind=RTK_Func`，`elems`按声明序放参数类型，`elemFlags`同序放限定符（`PTDF_Ref`/`PTDF_Const`），不带返回值；
  - `u16 ownTypeParamCount`：callee自有类型参数个数；
  - `u16 callParamBase`；
  - `u16 ownDescIdx`：现有方法自有实例化描述符行（`kInstDescNone`哨兵）。
- **签名从callee对应的`CompiledFunction`记录构建**（`paramTypeDescs` + `methodOwnTypeParamNames`），不从AST重新推导。这样跨模块、泛型实例化与生产者记录一致。
- 导入函数的stub在`SnFunction`上保留生产者`ParamTypeDesc`向量（新增编译期字段，由`CreateFunctionStub`从`CompiledModule.functions[idx]`/接口签名拷贝），注册时优先使用它，不再经`SynthTypeExprFromDesc`降级；NCU格式不变。
- 非虚方法仍走`OP_CallMethodDirect`，按函数索引直接调用。
- 接口调用`EmitMemberInterfaceCall`同样改发`OP_CallMethodSig`；接口方法签名取接口声明记录。
- 内建/协议方法路径见§4.5。

不修改`OP_CallMethod`的操作数布局；新指令按现有追加规则进入opcode表、步长表、反汇编表。

### 3.2 运行时查找

新增`FindMethodBySignature(classIdx, name, targetSig, ownCount)`：

1. 从运行时类开始沿`superClassIdx`链走。
2. 每一层只考察`methodIndices`中`!isStatic && name`匹配的函数记录。
3. 记录满足`methodOwnTypeParamNames.size() == ownCount`，且`paramTypeDescs`逐项与目标签名**按描述符身份**相等（不是拼写比较）。
4. 身份比较规则：
   - `TypeDesc.kind`相等；
   - 标量/string/void 只看kind；
   - struct/class/interface/enum 比较`typeIdx`行；
   - array 比较`rank`与元素递归；
   - 泛型实例比较模板行与参数树递归；
   - func 比较参数/返回树；
   - `RTK_TypeParam`按`typeParamOrdinal`相等；
   - **`RTK_NonSerialized`任一侧出现即视为该位置通配**（防御性降级，不阻断已编译调用）；
   - 限定符按`PTDF_Ref|PTDF_Const`掩码比较。
5. 第一遍精确匹配；若整条链无精确命中，再跑一遍“占位符通配”匹配（`RTK_TypeParam`对具体叶）以兼容擦除后的泛型行；仍无命中则报宿主级`method not found`，消息带方法名、参数个数与首个参数拼写。
6. 命中`isAbstract`记录按现有规则报抽象方法错误。

签名只含参数，返回类型由编译期唯一性保证。

### 3.3 编译器候选收集

- `SearchSuperclassChain`从“子类命中即停止”改为沿整条链累积同名候选；同时移除`CollectInvokeCandidates`与各调用点的`candidates.empty()`门槛（`ExprResolverInvokeScopes.cpp`三处）。
- 最近优先去重：子类已收集的同签名候选优先，基类同签名条目跳过；不同签名全部保留。
- `FindMethodInNamespace`/`RebindMethodOrReject`（方法值与命名空间重绑）改为收集同名集合：能按期望函数类型唯一选定则绑定；否则对重载名报歧义：
  `The method name "f" is overloaded; call it or bind it to a typed function value.`
- 类型化委托/函数值绑定（`BindMemberFuncRefToExpected`）按期望`func<...>`类型在同名候选中选签名；无法唯一选择时报同一歧义诊断。
- 静态命名空间规则不变；接口接收者候选来自接口自身声明。

### 3.4 委托与函数句柄

- 虚分派方法句柄扩为6格：cell 3存方法名常量、cell 4存签名`TypeDesc`常量行、cell 5存自有参数个数（cell 0/1/2保持空闲/接收者/形式）；静态与绑定句柄仍用cell 0/3。
- 解析时直接读句柄的name/signature/ownCount，再调`FindMethodBySignature`；GC只标记cell 1，相等比较扩到6格。
- `OP_MakeVFunc`操作数为name、sigDesc、ownCount三个u16；同步步长、反汇编；链接器把name按字符串、sig按TypeDesc常量重映射。接口方法没有函数记录，因此不走锚点函数下标。
- `ResolveDelegateTarget`、`ExecuteDelegateCall`、`ResolveFuncRecordTarget`（outbound cast路径）全部改走签名解析。
- 非虚/绑定句柄仍按函数索引，不受影响。

## 四、`override`语义

### 4.1 语法

- `override`升为保留字，作为方法修饰符，与`public/private/protected/static/virtual`并列。
- 复用已有编译期标志`NF_Override`（`SyntaxNodeConsts.h`），补`NodeFlagInfo`名称；不新增运行时位，不写NCU。
- `override`只能出现在类实例方法上；构造器、静态方法、字段、形参、接口方法、枚举方法、struct方法上出现即报错。

### 4.2 规则

对类中每个实例方法`M`：

1. 覆盖目标集合：父类链上所有`NF_Virtual`/`NF_Abstract`且签名相同的实例方法，加上类实现接口中签名相同的实例方法（传递接口按现有实现关系展开）。
2. `M`有目标且未写`override` → 错误：
   `The method "f(int)" overrides "A.f(int)"; add the 'override' modifier.`
   附基声明位置。
3. `M`写了`override`但没有目标 → 错误：
   `The method "f(string)" is marked 'override' but does not override anything. An overload with a different signature does not override.`
4. `M`同时写`virtual`和`override` → 错误：
   `'virtual' and 'override' are redundant; an override is virtual already.`
5. `M`写了`override` → 语义上标记`NF_Virtual`（供后续子类继续覆盖），源码不再写`virtual`。
6. 抽象实现必须写`override`；接口实现必须写`override`；一个方法可同时满足多个同签名接口契约。
7. 同名不同签名是重载：不得写`override`（规则3），也不要求`override`。
8. 父类同名非虚方法不构成覆盖目标：子类同签名方法可声明为`virtual`（现有`vovld_ok_nonvirtual_parent_virtual_child`保持合法），也可普通声明。
9. 接口自身声明的方法不写`override`。
10. 对象协议方法（`Object.toString()`等）属于覆盖目标：用户类写`toString`必须`override`。
11. **重抽象**：无方法体的`override`（`override int f();`）合法，表示重新打开抽象义务；与`virtual override`规则不冲突（它不写`virtual`）。现存`abstract_reabstract.n`改为该拼写。
12. 语义验证前**删除`PropagateVirtualOverrides`**（`StatementResolverTypes.cpp`）：它按名字＋参数个数自动设置`NF_Virtual`，会让子类不同参重载静默变成覆盖并吞掉缺`override`诊断。`NF_Virtual`此后只来自显式`virtual`、`override`、抽象声明（`NF_Abstract|NF_Virtual`）。

### 4.3 与现有契约检查的关系

- 删除`CheckVirtualNameUniformity`。
- 删除`ReportSlotClaimMismatch`路径；不同签名就是不同槽。
- 保留并改写契约完整性检查：**按签名集合**配对，不再按名字。涉及：
  - `ModuleBuilderInterfaceContracts.cpp`的`FindDispatchWinner(name)` → 按签名查找；
  - `SnClassDecls.cpp`的`CollectAbstractObligations` → 按签名消解义务；
  - `ReportUnmatchedContractSignatures`的锚点改为签名。
- 保留`ReportRestatedConstraints`与泛型自有参数身份规则。
- 同参数不同返回类型继续拒绝（返回类型在编译期身份中保留；运行时槽位不含返回）。

### 4.4 诊断

全部定位到方法名，并尽量附`CLL_More`指向被覆盖声明。文案：

- 缺`override`（虚/抽象/接口三种关系共用一句，附目标所有者）。
- `override`无目标（含重载误写）。
- `virtual override`冗余。
- `override`用于静态方法/构造器/字段/形参/接口/枚举/struct。
- 重载方法值歧义。
- 同参数不同返回（复用现有文案）。

### 4.5 协议方法与内建路径

`toString()/equals(Object)/getHashCode()`等协议调用路径当前按名字查找，会被用户同名重载干扰。本批：

- `InvokeVirtualToString`、`CallToStringOverride`、`FormatHeapValue/FormatList`的类渲染、`EmitMemberBuiltinMethodCall`的协议方法分支，改用**固定签名**的`FindMethodBySignature`（`toString()`零参、`equals(Object)`一参）。
- 用户类允许声明`toString(int)`等同名重载；协议调用只命中零参槽。
- 内建类（List/Dict/Stream等）方法不进入用户虚槽，保持现有名字分派。

## 五、不变量与兼容性

- 虚槽身份编译期静态确定；运行时只做签名匹配，不引入新标志位。
- NCU函数记录与类方法表格式不变；新增`OP_CallMethodSig`与`OP_MakeVFunc`操作数语义变化。导入stub在AST层保留生产者参数描述符，NCU不变。
- 旧NCU不要求可被新VM运行；不保留名字分派兼容层。
- 标准库与仓库语料同批迁移：接口实现、抽象实现、`toString`覆盖补`override`；`virtual`覆盖改为`override`；重抽象改无体`override`。

## 六、测试计划

### 6.1 e2e新增

- 基类虚方法＋子类不同参重载：重载不带`override`，两种实参都正确分派。
- 同参覆盖带`override`；三级链覆盖；`override`隐含继续覆盖。
- 缺`override`拒绝（虚/抽象/接口/`toString`各一）。
- `override`无目标拒绝；重载误写`override`拒绝。
- `virtual override`拒绝；静态方法/构造器/字段/形参/接口/枚举/struct误用拒绝。
- 抽象实现、重抽象（无体`override`）、接口实现＋同名重载、一个`override`满足两个接口。
- `Object.toString`覆盖、`toString(int)`同名重载不干扰协议渲染、跨模块覆盖。
- 通过父类静态类型调用重载、接口静态类型调用重载。
- 虚委托按签名解析；重载方法值歧义诊断；类型化委托选对重载。
- `&`/`const`形参签名区分、泛型方法自有参数、默认值、跨模块导入签名、`NonSerialized`降级回归。

### 6.2 既有语料迁移

- 扫描`tests/e2e`、`stdlib`，给实现接口/抽象/虚覆盖的方法补`override`；逐条复核泛型、跨模块、协议方法、重抽象文件。
- 族56与`vovld_*`改写：原“抢占虚槽”拒绝用例改为正向重载；新增缺`override`拒绝用例。
- 迁移`public virtual`覆盖（约80个e2e文件）并保留其分派断言。

### 6.3 门禁

- Debug全量单测187项、全量e2e、`manual_sync_check`；版本0.14.32；CHANGELOG与中英文手册同步（§2.1签名、§4.8.5虚分派、§7.4委托、§4.11.2协议方法）。

## 七、风险与取舍

- **重载候选范围变化**可能改变既有绑定：子类同名方法存在时基类同名方法过去不可见，现在参与重载。需回归确认没有意外选中更差候选。
- **`override`强制**会让大量既有代码报错；仓库内同批迁移，用户按新规格迁移。
- **精确描述符身份**依赖导入stub保留生产者参数描述符；这是本批新增的AST字段，需覆盖跨模块与泛型用例。
- 擦除泛型行的“占位符通配”是第二遍兜底；若测试显示实例化记录已具体化，可删除该遍。
- 不引入`new`隐藏修饰符；父类非虚同名方法由静态类型决定。
- 返回类型协变不在本批。

## 八、评审修订对照（已采纳）

1. 签名载体带限定符（`elemFlags`），不采用只放`TypeDesc`的方案；删除`out`表述。
2. 签名从`CompiledFunction`记录构建；导入stub保留生产者`ParamTypeDesc`，避免降级。
3. 虚句柄扩为6格（name/sig/ownCount），接口方法没有函数记录也能携带签名；列全`OP_MakeVFunc`、链接器、委托、outbound cast、相等比较路径。
4. 重载候选收集覆盖三处`candidates.empty()`门槛、`FindMethodInNamespace`、方法值/类型化委托绑定。
5. 删除`PropagateVirtualOverrides`，它是缺`override`诊断被吞掉的根因。
6. 接口完整性与抽象义务按签名配对（`FindDispatchWinner`、`CollectAbstractObligations`）。
7. 协议方法调用走固定签名查找，允许同名重载。
8. 返回类型保留在编译期身份中，运行时槽位不含返回；同参不同返回继续拒绝。
9. 增加形参、枚举、struct、接口方法上的`override`拒绝；重抽象用无体`override`。
