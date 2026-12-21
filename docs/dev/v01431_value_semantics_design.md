# v0.14.31 值语义与对象协议批概要设计

## 一、范围

- **#9 struct 默认 `toString`**：struct 值参与字符串强转，默认渲染字段。
- **#10 `is` 类型测试**：`expr is Type` 返回 bool。
- **#14 引用与值比较**：值类型与 `&` 引用统一按值比较。

三项共享类型描述符/记录元数据与 VM 观测面，合并成一批。

## 二、#9 struct 默认 toString

### 语义

- 默认格式：`TypeName{field=value, ...}`，字段按声明序；空 struct 为 `TypeName{}`。
- 字段值：标量走现有渲染；string 带引号；enum 用成员名；嵌套 struct 递归；class/array 走各自 `toString`。
- 深度沿用`TOSTRING_DEPTH_LIMIT`，超限抛宿主级执行期错误（与集合格式化同规）。struct是值类型，纯struct字段无法成环；成环只能经class/Object字段，由深度上限兜底。字段读取不引入额外失败面，故不设`<error>`降级。
- 参与所有 string 目标位置：拼接、string 形参、`io.print`、容器元素、数组元素（替换现有 `<struct>`）。
- `Object.toString()` 的 struct 装箱臂同批接入；struct 若无用户方法，默认即最终。

### 实现

- 复用`OP_Prim_to_str`＋`RTK_Struct`：pResult持struct记录句柄；VM依`m_slotStructIdx`取`CompiledStruct`元数据（字段名、种类、偏移、宽度）经`RenderStructValue`递归渲染。新增孤立指令无收益，故不引入。
- 渲染递归由`TOSTRING_DEPTH_LIMIT`限深；字符串分配可能增长堆，渲染期间不持有堆引用。enum字段经`fieldTypeDescs`的`RTK_Enum`行取成员名；数组元素与List/Dict元素统一走同一渲染。
- 编译器：struct→string 的 cast/隐式强转新增发射臂；resolver 的“struct 不参与字符串”拒绝删除。
- 数组元素渲染与`FormatHeapValue`的struct臂改调同一VM helper；`CoercesToString`（内建三件套形参）与`StructBoundaryDistance`放行struct→string。
- 语料：嵌套/字符串/枚举/数组字段、容器、`io.print`、拼接、string形参、`Object.toString`、插值。空struct当前语法不接受声明，不在语料内。

## 三、#10 `is` 类型测试

### 语义

- 语法 `expr is Type`，优先级与比较运算同级；`!` 可组合。
- `null` 对任何类型返回 false。
- 数组：秩与元素种类匹配；类/接口：描述符/实现关系；闭合泛型实例：实例化身份；开放叶子按名义类（与 catch 一致）。
- 首版只判定，不做 `x is T t` 绑定形式。

### 实现

- 词法/语法：`is` 升为保留字；`Expression KT_Is Type` 复用`SnAsExpr`的目标槽（`IsTypeTest()`标志），不再新增节点族。
- 新指令`OP_IsType`：u16 TypeDesc常量行（与`OP_CheckCastFunc`同池）。值类型的判定在编译期完成（值类型是终态，答案即类型同一），只有引用操作数走到运行期；操作数静态类型是引用，pResult必为句柄，故指令无需再带种类字节。
- 运行期判定复用`AsReferenceMatchesArg`（类链、接口实现、struct行、数组秩与元素、func签名），另补装箱标量/装箱string/装箱struct的标签比较；数组到`Object`按Object公民处理。
- 开放类型参数暂不支持（操作数或目标均报明确错误），留待后续批次；`is`的`Type`目标支持具名、限定、泛型、数组与多维数组拼写。
- 语料：null、类/子类、接口、数组秩与元素种类、闭合泛型、开放叶子、`!` 组合。

## 四、#14 引用与值比较（既定行为，补锁定）

### 语义

- 值类型与 `&` 引用统一按值比较：`int& b = a; b == c` 比较值；两个指向相等值的引用为真。
- 类、接口、数组、func 句柄维持身份比较；null 维持现有哨兵规则。
- struct 作 `Dict` 键沿用值比较；`&` 绑定到 struct 元素后作为键也归一到值。

### 实现

- 实测既有实现已满足：比较读取时解引用，标量/struct按值，class/数组/func句柄按身份，struct作`Dict`键按值。本批只补e2e锁定与规格文字，不改代码路径。
- 规格 §5 比较章、§4.9 引用章同步；语料：同值不同址、同址、嵌套 struct、容器键。

## 五、实施顺序

1. `OP_Struct_to_str` + struct 字符串强转（#9），先 TDD。
2. `OP_IsType` + `is`（#10）。
3. 引用值比较（#14）。
4. 规格/手册中英同步，全量 ctest/e2e。

## 六、风险

- 新 opcode 需要 NCU 指令表/步长同步；`OP_Struct_to_str` 与 `OP_IsType` 均按现有 opcode 追加规则处理。
- struct 渲染的堆增长与 GC 安全；`is` 的描述符比较要与 catch/转型的实例化规则一致。
- 引用比较若改动过宽会误伤类身份比较；门必须只看值类型引用。
