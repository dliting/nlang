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
- 循环引用打印 `<cycle>`；深度沿用 `TOSTRING_DEPTH_LIMIT`；字段读取失败降级 `<error>`，不让格式化抛异常。
- 参与所有 string 目标位置：拼接、string 形参、`io.print`、容器元素、数组元素（替换现有 `<struct>`）。
- `Object.toString()` 的 struct 装箱臂同批接入；struct 若无用户方法，默认即最终。

### 实现

- 新指令 `OP_Struct_to_str`：pResult 持 struct 记录句柄；VM 依 `m_slotStructIdx` 取 `CompiledStruct` 元数据（字段名、种类、偏移、宽度）递归渲染。
- 递归使用显式栈/visited 集，避免 C++ 递归过深；字符串分配可能增长堆，渲染期间不持有堆引用。
- 编译器：struct→string 的 cast/隐式强转新增发射臂；resolver 的“struct 不参与字符串”拒绝删除。
- 数组元素渲染的 struct 臂改调同一 VM helper。
- 语料：空/嵌套/循环/字符串/枚举/数组字段、容器、`io.print`、拼接、`Object.toString`。

## 三、#10 `is` 类型测试

### 语义

- 语法 `expr is Type`，优先级与比较运算同级；`!` 可组合。
- `null` 对任何类型返回 false。
- 数组：秩与元素种类匹配；类/接口：描述符/实现关系；闭合泛型实例：实例化身份；开放叶子按名义类（与 catch 一致）。
- 首版只判定，不做 `x is T t` 绑定形式。

### 实现

- 词法/语法：`is` 升为保留字，`Expression KT_Is Type` 产生 `SnIsExpr`。
- 新指令 `OP_IsType`：操作数为 pResult 的值与一个类型描述符（复用 DescriptorSpelling 的拼写/行号）；VM 比较值实际描述符与目标描述符。
- 编译期可折叠的静态情况（同为已知不兼容类型）直接报 false/true，减少运行期开销。
- 语料：null、类/子类、接口、数组秩与元素种类、闭合泛型、开放叶子、`!` 组合。

## 四、#14 引用与值比较

### 语义

- 值类型与 `&` 引用统一按值比较：`int& b = a; b == c` 比较值；两个指向相等值的引用为真。
- 类、接口、数组、func 句柄维持身份比较；null 维持现有哨兵规则。
- struct 作 `Dict` 键沿用值比较；`&` 绑定到 struct 元素后作为键也归一到值。

### 实现

- resolver：比较操作数中任一是值类型引用时，按所指值类型归一，不按地址比较。
- codegen/VM：沿用值比较路径（struct 已有逐字段相等、标量按值）；引用解引用在读取时完成。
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
