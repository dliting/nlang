> 译文仅供参考，以英文规范为准（informative translation; the English specification is normative）。

# 常见错误消息

NLang编译器的错误消息按错误族归类。每族给出触发形态、报错原文、一句话原因与处置入口。系统性限制（「能做什么」而非「怎么报错」）见[已知限制](known-limitations.md)；高频问题的速答见[常见问题](../../getting-started/faq.md)。

### 数组值（标量上下文）

```nlang
int main() {
    int[] arr = [1, 2, 3];
    int x = arr;
    return 0;
}
```

```text
Error: Incompatible type "arr".
```

数组值只有两类合法去向——自身数组类型与全部`string`目标（`toString`等），其余标量上下文一律报错拒绝。详见[已知限制](known-limitations.md)「标量上下文中的数组值」条。

### 条件与逻辑运算

```nlang
int main() {
    string s = "x";
    if (s) { }
    return 0;
}
```

```text
Error: if condition must be bool, not "String".
```

`if`/`while`/`do-while`/`for`/`assert`的条件与`&&`/`||`/`!`的运算数都必须是`bool`（比较与谓词已经产生bool）——int、string、float、char、class、struct、array都会被明确拒绝（`if condition must be bool, not
"Int32"`、`operator '&&' requires bool operands, got "Int32"`）。请改写为显式比较：`if (s != "")`、`if (count != 0)`。详见[语句](../06-statements/index.md)「条件类型」与[运算符](../05-expressions/operators.md)「逻辑」。

### import与可见性

```nlang
import nosuch;
```

```text
Error: Module 'nosuch' not found. Check the project Sources list or -I import path.
```

精确`import`开放两种拼写——限定名`lib.f()`与非限定名`f()`；通配`import`仅开放限定调用。未`import`就引用标准库包的成员（以及已知工程模块的成员）会报「未导入」诊断——例如未`import io;`就调用`io.print`，报`Package 'io' is not imported. Add 'import io;' at the top of this file.`。函数存在但不在本文件的非限定名池内时，诊断会说明它所在的模块：`Function 'add' is not visible here. It lives in module 'utils.helper'. Add an explicit import ('import utils.helper;') or qualify the call ('utils.helper.add').`。详见[声明](../03-program-structure/declarations.md)「import声明」。

### 被导入函数的默认表达式

```nlang lib.n
int addCast(float a, int b = a as int) {
    return b;
}
```

```nlang main.n
import lib;

int main() {
    return lib.addCast(1.5f);
}
```

```text
Error: imported function 'lib.addCast' has a default for parameter 1 outside the cross-module subset; supported: int/float/double/long/ulong/string/bool/char/null literals, formal parameter references, unary - and ~, + - * / % << >> & | ^ combinations over those, calls of exported free functions or static members, and by-name references to free functions or static members as function values
```

默认表达式跨`.ncu`边界时限定在可序列化子集内：字面量（含string与null）、更前面形参的引用、一元`-`与`~`、其上的`+` `-` `*` `/` `%` `<<` `>>` `&` `|` `^`组合、对导出的自由函数或静态成员的调用、限定的静态字段读取，以及把自由函数或静态成员按名字引用作为函数值——它们照常在每次调用点求值。转换、实例成员访问、把调用嵌作实参等形态不在子集内，导入该函数时在消费侧报上错误。同一工程内源码一起编译不受此限制——默认表达式直接使用。默认参数语义见[默认参数](../07-functions/parameters.md)。

### 被导入函数与其记录不符

```console
$ nvm main.ncu
Runtime error: nlink failed:
  unit 'main': imported function 'score' (paramCount 1) from module 'lib' does not match its record in the owning unit (stale artifact — recompile the importing module)
```

跨模块调用记录被调函数在生产方单元函数表中的位置。若生产方重新编译后该位置发生移动（增删重载、函数重排），而导入方的`.ncu`仍是旧产物，记录的位置就不再指向同一个函数。链接器不猜测，直接报此错，而不是把调用悄悄连到错误的记录。请对照当前的生产方产物重新编译导入方。详见[包](../03-program-structure/packages.md)。

### 声明与控制流

```nlang
int main() {
    if (1 == 1)
        int a = 2;
    return 0;
}
```

```text
Error: a local declaration cannot be the unbraced body of a control-flow statement; use braces
```

控制流语句的裸体（无花括号）不能是声明——请改用花括号体。详见[语句](../06-statements/index.md)「无大括号的裸语句体」与[参数与实参](../07-functions/parameters.md)。

### 顶层直接初始化的首实参被当作类型解析

```nlang
class Vec { public int x; public Vec(int v){ x = v; } }
Vec base = Vec(5);
Vec p(base.x);
return 0;
```

```text
Error: syntax error
```

顶层直接初始化声明的首实参以标识符开头且该标识符后跟`.`或`<`时，会被当作类型（限定名或泛型）来解析而报语法错误。调用表达式、下标以及首实参之后的每个实参都可正常解析；函数体内不受影响。变通：改用赋值初始化——`Vec p = Vec(base.x);`。详见[已知限制](known-limitations.md)。

### 赋值目标

```nlang
class Counter {
    public int n;
    public int step() { n = n + 1; return n; }
}

int main() {
    Counter c = Counter();
    c.step() += 1;
    return c.n;
}
```

```text
Error: cannot assign to the result of a method call.
```

方法调用结果是值，不是存储位置——`c.step() = v`与`c.step() += v`都报此错。要写字段，左值写`c.n`；支持的全部左值形态见[复合赋值](../06-statements/index.md)。

### The method "f" claims the virtual dispatch slot of ...

```nlang
class A {
    public virtual int f(int x) { return x; }
}
class B : A {
    public int f(float x) { return 1; }
}

int main() {
    return 0;
}
```

```text
Error: The method "f" claims the virtual dispatch slot of "A.f(Int32): Int32" with a different signature "f(Float): Int32". Align the signature to override, or rename the method.
	See also the declaration of "A.f(Int32): Int32".
Error: The class "B" does not implement the method "f(Int32): Int32" required by its inheritance contract.
```

子类方法与祖先虚方法或接口契约同名但签名不同。虚分派按名进行，签名不一致会错读实参的位模式。不符的声明处报主消息（末句即修正提示）并附一行`See also the declaration of ...`指向契约声明，类声明处再跟一条`required by its inheritance contract`；契约是接口方法时锚点写作`"IF.val(Int32): Int32"`（见下一条）。修正签名与契约完全一致（覆写），或给方法改名。详见[类](../04-types/class.md)「虚方法与重写」。

### The method "f" claims the virtual dispatch slot of ... with a different signature ... Virtual dispatch is name-based

```nlang
class A {
    public virtual int f(int x) { return 1; }
    public int f(string s) { return 2; }
}

int main() {
    return 0;
}
```

```text
Error: The method "f" claims the virtual dispatch slot of "A.f(Int32): Int32" with a different signature "f(String): Int32". Virtual dispatch is name-based — rename the overloads, or make the family non-virtual.
	See also the declaration of "A.f(Int32): Int32".
```

**同一个类体**内一个方法名的两个重载，其中至少一个带`virtual`。虚分派在运行期按方法名选择实现：一个名字在一个类内只能对应一个实现，第二个签名永远不会被调用（调用点按第一个签名布置实参，错配的签名只会错读实参的位模式）。给各签名改出独立的名字，或让整个族都去掉`virtual`——完全非虚的族可正常重载。渲染签名用内部类型名（`Int32`、`String`、`Float`）；`static`成员与实例`virtual`成员混名同样被拒（`static`计入签名差异）。详见[类](../04-types/class.md)「虚方法与重写」。

### The class "F" does not implement the method "val(Int32): Int32" required by interface "IF"

```nlang
interface IF {
    public int val(int x);
}
class F implements IF {
    public int other() { return 0; }
}

int main() {
    return 0;
}
```

```text
Error: The class "F" does not implement the method "val(Int32): Int32" required by interface "IF".
```

```nlang
interface IF {
    public int val(int x);
}
class F implements IF {
    public int val(string s) { return 1; }
}

int main() {
    return 0;
}
```

```text
Error: The method "val" claims the virtual dispatch slot of "IF.val(Int32): Int32" with a different signature "val(String): Int32". Align the signature to override, or rename the method.
	See also the declaration of "IF.val(Int32): Int32".
Error: The class "F" does not implement the method "val(Int32): Int32" required by its inheritance contract.
```

类经`implements`声明实现的接口方法缺失或签名不符。缺失时类声明处报接口锚定的消息；实现存在但签名不符时，报`claims the virtual dispatch slot`族（同上一条，锚点为接口方法）；不符的实现继承自父类（类内未重声明）时改为报`The class "C" does not implement the method "val(Int32): Int32" required by interface "IF" (found "val(String): Int32" with a different signature).`。在类（或其父类）中提供完全一致签名的实现；注意同名方法不得与接口契约重载并存。详见[接口](../04-types/interface.md)「声明与实现契约」。

### switch与enum

```nlang
int main() {
    List<int> xs = {};
    switch (xs) {
        case 1:
            return 1;
        default:
            return 2;
    }
}
```

```text
Error: switch discriminant must be int, float, string, or enum
```

switch判别式可以是整型家族（含char）、`float`/`double`、`string`或enum；bool、class、struct、`List`、`Dict`以及数组值被拒——class值用`if`/`else` + `equals()`代替，bool判别请展开为`if`/`else`。详见[switch](../06-statements/control-flow.md)。

### 字面量与常量适配

```nlang
int main() {
    byte b = 1000;
    return 0;
}
```

```text
Error: constant 1000 out of range for 'byte'
```

```nlang
int main() {
    int x = 1e30;
    return 0;
}
```

```text
Error: Incompatible type "1e+30".
```

```nlang
int main() {
    string s = "${123}";
    return 0;
}
```

```text
Error: invalid identifier "123" in ${...}: only ${name} supported (no expressions).
```

整型**字面量**赋给更窄目标时值必须在目标值域内（常量适配特例，`byte b = 5`合法）；无后缀小数与指数形式是`double`字面量，整数目标不接受浮点常量（`int x = 2e5`同样报Incompatible type）；字符串插值只支持`${name}`具名变量，不支持表达式。详见[基本类型](../04-types/primitives.md)「数字字面量」与[字符串](../04-types/string.md)「字符串插值」。

### 数值类型混合

```nlang
int main() {
    int i = 1;
    ulong u = 2;
    long x = i + u;
    return 0;
}
```

```text
Error: no implicit common type for "Int32" and "ULong".
```

```nlang
int main() {
    char c = 'a';
    bool z = c < 100;
    return 0;
}
```

```text
Error: a char value can only be compared with a char value.
```

```nlang
int main() {
    long l = 5000000000;
    float f = l;
    return 0;
}
```

```text
Warning: implicit conversion from 'Long' to 'Float' loses precision
```

```nlang
int main() {
    double d = 1.5;
    int x = 1 & d;
    return 0;
}
```

```text
Error: operator '&' requires integer operands, got "Double".
```

`int`/`long`与`ulong`混合的算术没有隐式公共类型——先显式统一符号域（`i as ulong`或`u as long`）；char不与数值隐式转换（比较先`c as int`取码点，算术同样如此）；int/uint/long/ulong→float与long/ulong→double的隐式赋值触发**有损警告**（不影响退出码，`ncc --no-warn`抑制这一族警告，显式`as`不警告）；位运算`&`、`^`、`|`、`~`只接受整型操作数（`null`报`null is not a valid bitwise operand.`），混合整型行的提升与算术完全一致（`-1 & 1099511627776L`是`long`，`int`与`ulong`的边界同样适用）。详见[类型](../04-types/index.md)「数值转换矩阵」与[运算符](../05-expressions/operators.md)「算术」「位运算符」。

### `as`转换

```nlang
int main() {
    int n = 7;
    string s = n as string;
    return 0;
}
```

```text
Error: `as` cannot perform implicit conversion `Int32` → `String`.
```

```nlang
int main() {
    string s = "5";
    int x = s as int;
    return 0;
}
```

```text
Error: Invalid cast: `String as Int32` is not allowed.
```

`as`覆盖矩阵不放行的对，也覆盖矩阵隐式已放行的两个标量基本类型之间的加宽（`b as int`即ubyte→int，`l as double`即long→double且不带精度损失警告，见§4.4）；它拒绝的是通往非标量类型的隐式边——上面的`n as string`——以及string→数值的`as`（用`s.toInt()`/`toLong()`/`toDouble()`方法族）。详见[类型强制转换](../04-types/casts.md)。

### 字典初始化器键类型不符

```nlang
int main() {
    Dict<int, int> d = {"1": 2};
    return 0;
}
```

```text
Error: Incompatible type "1".
```

字典初始化器的键是表达式，按与值相同的转换规则对照声明的键类型K检查——`Dict<int, int>`里的string键过不了该检查。写声明的键类型的键（`{1: 2}`），或把K声明为`string`。详见[集合初始化器](../05-expressions/initializers.md)。

### 未声明构造器的struct不能带实参

```nlang
struct Point { int x; int y; }
int main() {
    Point p = Point(2, 3);
    return 0;
}
```

```text
Error: struct "Point" has no constructor; Point() cannot take arguments
```

未声明构造器的struct只能用裸声明（`Point p;`）或花括号条目列表（`Point{x: 2, y: 3}` / `Point{2, 3}`）创建——不能带实参调用它。声明一个构造器即可调用它：`public Point(int a, int b) { x = a; y = b; }`让`Point(2, 3)`运行它（见[结构体](../04-types/struct.md)「创建与初始化」与[集合初始化器](../05-expressions/initializers.md)）。

### 类型别名

```nlang
using A = int;
using A = float;
```

```text
Error: The type alias "A" is defined more than once in this translation unit.
```

同一翻译单元内别名名不可重复；循环别名（`using A = B; using B = A;`）被拒。详见[声明](../03-program-structure/declarations.md)「类型别名」。

### 源文件编码

```nlang
int main() {
    string s = "中文内容";   // 文件被编辑器以GBK/ANSI编码保存
    return 0;
}
```

```console
$ ncc build src_not_utf8.n -o app.ncu
Error: Source file src_not_utf8.n is not valid UTF-8 (first invalid byte at line 2). Save the file as UTF-8.
Compilation failed.
```

`.n`源文件与`.nproj`项目文件在词法前做严格Unicode转换格式（UTF-8，Unicode Transformation Format）校验（执行点是ncc；nide的构建经由ncc，同样执行该校验）：无效字节会得到明确报错（含第一个无效字节所在行号），UTF-16保存的文件得到专门提示（`Source file ... is UTF-16, not UTF-8.`）——旧编码字节不会混入字符串常量。上面的代码块展示的是文件的逻辑内容；诊断来自磁盘上实际存储的字节——同一源文件改存为UTF-8后即可正常编译。文件开头的UTF-8字节顺序标记（BOM，byte order mark）被接受并跳过。详见[基本类型](../04-types/primitives.md)「表示链：从源码到控制台」。

### 函数字节码大小

```nlang
int main() {
    int x = 0;
    x = x + 1;   // 实际文件中这一行重复了数千次……
    return x % 2;
}
```

```console
$ ncc build big_loop.n -o big_loop.ncu
big_loop.n(line 1, char 1): Error: function 'main' compiled to 261048 bytes of bytecode, over the 65535-byte limit for jump offsets in one function (split it into smaller functions)
Compilation failed.
```

函数内部的跳转目标是16位程序计数器，因此单个函数编译出的字节码必须小于64KiB。编译器在构建期执行这一上限：超长函数会被拒绝，诊断点明函数的声明位置与实际字节数，而不是编出一个跳转回绕、静默执行错误分支的映像。修法是拆分函数体——抽出辅助函数再调用。只有病态巨大的平铺函数（数千条语句连排、没有任何调用）才逼近该上限，普通代码远未触及。详见[已知限制](known-limitations.md)「函数字节码大小上限」条。

## 限定名下找不到成员

包名下的类型没有所写的成员时，如果编译器在包的其他子模块里找到了同名类型声明该成员，诊断会直接指出成员的真实所在。例如`tm.Holder.deepTotal`拼错而`Holder`的静态成员`deepTotal`其实声明在子模块`tm.deep`里时：

```
m.n(line 4, char 22): Error: Cannot resolve the field: deepTotal.
m.n(line 4, char 21): Error: (note: "deepTotal" is a member of type 'Holder' in module 'tm.deep'; write 'tm.deep.Holder.deepTotal' and add 'import tm.deep;' (or 'import tm.*');)
```

补上诊断给出的`import`并写全限定名即可。候选只包括限定拼写真正可达的成员——类的静态字段与静态方法、枚举常量、接口的静态方法与常量；实例成员、构造函数和私有成员不会出现在注记里，可见性不足的类型同样保持沉默。多个子模块都声明该成员时，注记列出全部候选并要求写出`<module>`形式。限定符是struct时没有可点名的静态成员面，诊断改用区别性措辞（`'Dot' is a struct; a struct declares no static members to name;`）——struct的实例字段经类型名不可达，需持实例访问。
