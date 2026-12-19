> 译文仅供参考，以英文规范为准（informative translation; the English specification is normative）。

# 4.5 类型强制转换

强制转换表达式的规范性规则见§5.5；隐式转换规则见§4.4。

在类型之间转换值有两种方式：显式的`as`运算符（标量加宽与收窄、数值↔char、拆箱、struct拆箱、类向下强转、接口目标、函数目标、数组目标），以及向`string`的隐式强制转换。标量家族内部哪些转换隐式合法（加宽、值域包含、整型→浮点）由转换矩阵决定——见§4.4。

### 显式强转（`as`）

```nlang
expr as TypeName
```

`as`是NLang唯一的显式转换形式（没有C风格的`(T)expr`前缀强转）。*资料性：*前缀形式无法可靠地与括号表达式区分——解析器分不清`(foo) + bar`与`(foo + bar)`；关键字运算符没有这种二义性，与C#、TypeScript、Kotlin一致。支持八类转换：

- **标量转换**（收窄与跨符号按位截断，C# unchecked同构）：`d as int`（double→int）、`d as float`（double→float）、`l as int`（long→int）、`s as ubyte`（反向跨符号）。反方向同样合法——`l as double`（long→double）、`i as float`（int→float）、`b as int`（ubyte→int）把矩阵本来就放行的加宽明确写出来，供不愿依赖矩阵的程序使用。枚举操作数或目标一律是它在运行期占用的`int`（§4.6），所以`c as byte`与`c as double`实际就是`int`到`byte`、`int`到`double`的转换。显式即用户明示，**两个方向都不产生有损转换警告**。
- **数值↔char**：`c as int`取码点；`65 as char`显式构造char，运行期校验标量值合法性（代理区或超过U+10FFFF抛运行期错误`value is not a valid Unicode scalar value`）。
- **拆箱**：`o as int` / `o as long` / `o as string`等——解开一个装箱基本类型，全部12个标量都可拆，枚举目标按同一规则读回其装箱值。`o`为`null`或盒内装着别的类型的值时，抛可捕获的`InvalidCastException`，其`message`写作`NLang VM: invalid unbox - expected X, got Y`（X/Y为目标/实际，接收者为`null`时Y即`null`；§8.3）。
- **struct拆箱**：`o as Point`——校验盒内记录的struct身份，通过后把记录作为新副本拷出（§4.11.3）。身份不符或`null`操作数抛可捕获的`InvalidCastException`——struct拆箱没有null形态，`null`没有struct身份可校验。
- **类向下强转**：`o as SubClass`——校验`o`的运行期类是`SubClass`或其子类；目标可以是泛型实例化，`o as Box<int>`按实例化后的类校验，实参比较递归进行：嵌套实例化（`o as Box<Box<int>>`）逐头比较嵌套实参，跨模块的实例化边按线上携带的限定拼写对名（§4.12.8）。不匹配则抛`InvalidCastException`——可被`catch`捕获，`message`形如`NLang VM: invalid cast - expected X, got Y`（X/Y为目标/实际类叶名）；未捕获时进程以非零码退出。`o as Object`是无操作（为对称性允许）；向上转换同样可用`as`明示——`w as Box<Dog>`把`Wrap<Dog>`实例显式提升到它代入后的基类（§4.8.5）。
- **接口目标**：`o as Greeter`——把进入`Object`槽位的接口句柄读回：运行期沿操作数的类链——自身的implements行与每个祖先的——检查它是否实现目标接口；目标可以是泛型实例化——`o as Pred<int>`按接口边的实参区分，`Pred<long>`不覆写同一接口则拒；不符抛可捕获的`InvalidCastException`；`null`按`null`通过（§4.11.4）。
- **函数目标**：`o as func<int, int>`——把操作数的函数记录签名与目标逐位比较：参数个数、每个位置的`&`限定符、每个形参与返回类型——叶拼写逐叶比较，实例化头（`func<Box<int>, Box<int>>`）按实参递归比较，跨模块同样按限定拼写对名；不符——或操作数根本不是函数值——抛可捕获的`InvalidCastException`；`null`按`null`通过（§4.11.4）。
- **数组目标**：`o as int[]`把数组值从`Object`里读回（§4.11）；`a as int[,]`把无括号`Array<T>`值的秩承诺明示出来——两者运行同一个执行期检查，一次同时校验秩与元素类型。元素类型可以是泛型实例化——`o as Box<int>[]`、`o as Box<int>[,]`——按实例化后的元素类型校验；也可以是函数类型——`o as func<int, int>[]`按元素签名比较。不符抛出可捕获的`InvalidCastException`（带预期/实际秩的`array rank mismatch`，或`array element type mismatch`）；`null`按`null`通过。两个方括号拼写之间的不符——`x`为`int[]`时写`x as int[,]`——在编译期拒绝：两边都已承诺各自的秩（§4.10.7）；锯齿形`[][]`在as目标位一律被拒（§4.10.1）。

`as`既覆盖矩阵不放行的转换对，也是矩阵本来就隐式放行的**标量基本类型之间**转换的显式写法——`l as double`、`i as float`、`b as int`（§4.4）。运算符是这一族的无警告形式：其中有损的两条用隐式写法会报`implicit conversion from 'Long' to 'Double' loses precision`（§4.4），写`as`就是程序声明这份损失是有意的。`as`仍然拒绝的是通往非标量类型的隐式边：`n as string`是编译错误（`` `as` cannot perform implicit conversion `Int32` → `String` ``）——那一族转换是渲染文本（§4.4），不转换值本身；经`as`进入`string`的途径仍是拆箱（盒里装着`string`）与§5.5的函数值渲染。

**禁止的`as`**：

- `string → 数值`：`"5" as int`是编译错误（`` Invalid cast: `String as Int32` is not allowed ``）——请用标准库的`s.toInt()` / `s.toFloat()` / `s.toLong()` / `s.toDouble()`家族（见[string方法](../library/17-string-methods.md)）。
- `bool`与任何数值类型之间的互转：bool经强制转换到`string`（下文`"ok=" + true`示例）、经装箱到`Object`（见§4.11），但与任何数值类型都不互转。
- 数组操作数配非数组目标被直接拒绝（`ia as int`、`ia as Object`——"the cast operand is an array"）：数组值经普通赋值进入`Object`（§4.11.1），经`toString()`进入`string`，不能转为任何标量类型（完整的数组值转换规则见[已知限制](../reference/known-limitations.md)）。

unbox/向下强转的Object侧见[Object与装箱](object.md)。

### 基本类型 → string强制转换

当标量基本类型（全部12个）出现在期望string的上下文时，NLang自动把它强转为字符串形式。最常见于字符串拼接，但在直接赋值、字段存储与你自己代码中声明的函数实参处也会触发。**包（库）调用是例外**——库的`string`形参只接受`string`（见[库约定](../library/11-conventions.md)）。

```nlang
string s1 = "x" + 5;       // "x5" — int被强转为"5"
string s2 = 5 + "x";       // "5x" — 对称
string s3 = "x=" + 2.5;    // "x=2.5" — double按最短往返格式化
string s4 = "x" + 'y';     // "xy" — char强转为它的UTF-8编码
string s5 = "ok=" + true;  // "ok=true" — bool强转为true/false
string s6 = "n=" + 5000000000;   // "n=5000000000" — long直显
string s7 = "a" + 1 + "b" + 2.5 + "c";  // "a1b2.5c"
```

**格式化规则**：bool → `true`/`false`；char → 该码点的Unicode转换格式（UTF-8，Unicode Transformation Format）字节（1–4字节）；整型家族按十进制直显（窄整型与long/ulong同样直接）；float与double用**最短往返**格式化——生成最短的可使`parse(format(x)) == x`成立的十进制表示（`0.5`而非`0.500000`；`0.1`打印为`0.1`而非内部的二进制近似）。print、字符串方法与插值共享同一转换点。

### Object.toString()协议

所有class实例从`Object`继承`string toString()`。默认实现返回「类名@堆位置」形式（例如`"Point@7"`、`"Point@ff"`）。用户类通过声明`string toString() { ... }`覆写它——按方法名虚分派，与`equals`/`getHashCode`相同。见[Object与装箱](object.md)。

```nlang
class Point {
    public int x;
    public int y;
    string toString() { return "P(" + this.x + "," + this.y + ")"; }
}
```

转换规则表：

| 接收者                | `.toString()`结果              | 可覆写？ |
|-----------------------|---------------------------------|----------|
| class（用户覆写）      | 用户定义                        | 是       |
| class（无覆写）        | 「类名@堆位置」形式              | 否（Object内建） |
| enum                  | enum成员名（例如`"Red"`）      | 否       |
| 全部标量基本类型        | 与 →string强制转换相同的格式化  | 否       |
| string                | 自身（恒等）                    | 否       |

**隐式强制转换**：`"x" + obj`自动调用`obj.toString()`，与Java/C#相同。适用于class、enum与全部标量接收者。struct接收者被**永久排除**——`"x" + structInstance`是编译错误（struct是NLang的纯数据类型；要对象语义请用class）。见[结构体](struct.md)。

**enum名输出**：`Color.Red.toString()`返回`"Red"`（不是`"0"`）。编译器内嵌每张enum名表；VM用`OP_Enum_to_str`按值查找成员名。超出名字表的值在运行期抛出；被显式编号跳过的值转成空串。见[枚举](enum.md)。

**字符串恒等**：`"hello".toString()`返回`"hello"`——编译器直接按恒等处理，不产生任何转换。

**限制**：
- 隐式强制转换发生时没有警告（静默，与Java相同）
- `struct.toString()` / `"x" + structInstance`——永久拒绝
