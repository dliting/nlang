> 译文仅供参考，以英文规范为准（informative translation; the English specification is normative）。

# 3.8 声明

import指令、using指令与作用域的规范性规则见§3.3–§3.5。

类型声明——`enum`、`struct`、`class`、`interface`——各有独立页面：[枚举](../04-types/enum.md)、[结构体](../04-types/struct.md)、[类](../04-types/class.md)、[接口](../04-types/interface.md)。本节覆盖其余声明：import、变量、类型别名。

### import声明

```nlang
import io;                 // 标准库模块
import lib;                // 源码、lib.ncu或库包成员
import utils.helper;       // 点分模块路径
import utils.*;            // 递归通配符
```

`import`声明**本文件**可以引用哪些模块——导入集属于所在翻译单元，从不会泄漏给其他文件。各种提供形态共用一套语法：

| 来源 | 模块路径 | 示例 |
|---|---|---|
| 项目或库源码 | 相对项目根或搜索根的点分路径：目录路径加文件名主干 | `utils/helper.n` → `utils.helper`；根目录`lib.n` → `lib` |
| 已编译库 | 文件名是完整模块路径的独立`.ncu`，或任意库`.npkg`中同名成员；档案文件名无关 | `utils.helper.ncu`或成员`utils.helper` → `utils.helper` |
| 标准库 | 同一套源码或包成员规则，其目录在默认搜索路径上 | `io.n`或成员`io` → `io` |

可见性：

| 引用 | 需要导入？ | 调用形式 |
|---|---|---|
| 同一文件 | 否 | 非限定名 |
| 同目录其他项目文件 | 否（隐式） | 非限定名**或**限定名 |
| 跨目录、同一项目，精确导入 | **是**（`import utils.helper;`） | 非限定名**或**限定名：`f()` / `utils.helper.f()` |
| 跨目录、同一项目，通配导入 | **是**（`import utils.*;`） | 仅限定名：`utils.helper.f()` |
| 外部模块 | **是**（`import lib;`） | 非限定名**或**限定名：`f()` / `lib.f()` |
| 标准库`io`/`math`/`fs`/`thread`/`concurrent` | **是**（`import io;`） | 非限定名**或**限定名：`printLine(...)` / `io.printLine(...)` |

- 非限定名解析覆盖本文件、同目录文件，以及本文件按精确路径导入的每个模块：`import lib;`之后，非限定名`f()`与限定名`lib.f()`均可调用。通配导入不贡献任何自由函数的非限定名——仅放行限定调用；类型名不受这条限制，模块一经装载，其类型即可按非限定名访问（§3.9.3）。无属主符号（`Exception`类家族等根级内建、native宿主绑定）保持全局非限定名可见。
- 通配符`import utils.*;`是模块路径空间中的**递归前缀匹配**：所有名字等于`utils`或以`utils.`开头的可用路径都进入导入面（`utils`、`utils.helper`、`utils.sub.x`等）。它只缩写导入清单——调用时仍写完整路径。源码单元与库包成员共同构成这份并集。
- `import utils;`匹配根模块`utils`；要访问`utils/`之下的模块，请用完整路径或通配符。
- 重复导入是幂等的；精确导入与通配符重叠时取并集；导入自身模块路径或同目录文件是无害的冗余。
- 解析先在整个搜索路径上考虑源码。没有源码匹配项时，再按目录顺序查独立`.ncu`映像与库包成员表。因此即使产物位于更前目录，源码仍然胜出；产物臂内部则由第一个目录胜出。
- 两个源码单元解析出同一个点分模块路径时是编译错误，诊断会点名两条路径。胜出产物目录中的两个库包携带同一成员时也会报错，并点名两个档案。带入口记录的程序包可执行，不是编译期导入提供方。
- 被导入的库代码不进入消费方的单元映像：映像只记录导入引用，运行期由加载器沿同一搜索路径重新定位各模块（机制见[命令行工具/ncc](../../cli-tools/ncc.md)的「产物与加载期链接」）。

*资料性：*诊断信息（示例）：

```
Module 'utils.helper' is not imported. Add 'import utils.helper;' (or 'import utils.*;') at the top of this file.
Package 'io' is not imported. Add 'import io;' at the top of this file.
Module 'utils.helper' not found. Check the project Sources list or -I import path.
String import is removed. Use 'import <module>;' with an identifier path.
Function 'add' is not visible here. It lives in module 'utils.helper'. Add an explicit import ('import utils.helper;') or qualify the call ('utils.helper.add').
ambiguous call to function "dup": module 'alpha.dup' and module 'beta.dup' both match with equal distance; qualify the call with the module path.
"Int32 dup()" conflicts with an existing definition of the same name.
```

### 变量声明

```nlang
int x = 5;
float y = 3.14;
string s = "hello";
Color c = Color.Red;       // enum
Point pt;                   // struct（字段默认值，或0）
Node n = Node(7);        // class（堆上分配）
Node n2;                    // class（null）
```

struct变量取字段默认值——未声明初始化器时所有字段 = 0，声明了则为所声明的默认值。class变量默认为null。

构造统一用赋值初始化：`Foo f = Foo(args);`；零参数用`Foo f = Foo();`。C++式`Foo f(args);`/`Foo f();`声明形态已退场，报`direct initialization is retired; write 'T name = T(args);'.`；模块层、函数体与struct体/class体内的同形写法（`struct S { Vec p(base.x); }`、`class C { Vec p(base.x); }`）都报同一条退休诊断，而非裸语法错误。无函数体的函数声明写法保留`func`标记（`func Foo f();`）。

一条声明可以用逗号列出多个声明符，且每个声明符都可以使用首声明符的任意形态——裸声明、`= 值`、`= {…}`初始化器、`[n]`定长、`[n] = [...]`定长带条目：

```nlang
int a, b = 5;               // a为0，b为5
int xs[3], ys[2];           // 两个长度不同的数组
Vec v = Vec(2), w = Vec();  // 都用赋值初始化构造
List<int> l, m = {1, 2};    // m获得花括号初始化器
int p[3], q;                // p是int数组，q是普通int
```

每个声明符的类型是语句头类型加上它自己的括号：`int a[3], b;`中的`b`是普通`int`，不是数组。头类型本身是数组时（`int[] a, b;`），全部声明符都是数组。

任何声明引入的名字——变量、参数、字段、循环变量——都不能复用可见的类型名：`class Counter`可见时，`int Counter = 5;`报`"Counter" names a type; it cannot be used as a variable name.`

### 默认值

声明不带初始化时，各类型的默认值如下（不产生任何编译告警）：

| 类型 | 默认值 |
|---|---|
| 8个整型（`byte`、`ubyte`、`short`、`ushort`、`int`、`uint`、`long`、`ulong`） | 0 |
| `float`、`double` | 0 |
| `bool` | false |
| `char` | 码位0 |
| `string` | 空字符串`""` |
| enum | 底层int值0 |
| struct | 每个字段的默认值（未声明初始化器时0） |
| class、interface、`Object` | null |
| 数组、`List`、`Dict` | null |
| `func` | null |

引用类型的默认值是null：`== null`可以直接判断；不判空就使用——调用方法、取成员、取下标、取长度——会在运行期抛出`null reference error`并附回溯。string的默认值是空字符串`""`，可直接使用（`.length()`得0）；null不属于string的值域（见[字符串](../../specification/04-types/string.md)）。enum的默认值是底层int值0：成员自动递增（从0起）时恰好是首个成员——`Color c;`之后`c == Color.Red`成立；显式赋非零值的enum，默认0可能不落在任何成员上。

类型特定的声明形式及其语义在各类型页：[枚举](../04-types/enum.md)、[结构体](../04-types/struct.md)、[类](../04-types/class.md)、[接口](../04-types/interface.md)。

### default(T)表达式

`default`后跟括号里的一个类型，按上表给出该类型的默认值：`default(int)`是`0`，`default(string)`是`""`，`default(List<int>)`是`null`，`default(Pt)`（结构体）是一份零记录——逐字段默认值的私有拷贝，与未初始化的局部同名结构体同值。具体类型的`default`在编译期直接定值，效果与零初始化声明完全一致。

类型参数同样可以出现在括号里——泛型方法体或泛型类体内`default(T)`读取实例化时绑定的类型实参，按运行期的实际种类给出该种类的默认值：`Box<Pt>`内读出零记录，`Box<int>`内读出`0`，引用种类内读出`null`。类型参数与方法自有类型参数（§4.12.13）走同一张表。

### 类型别名

`using Name = Type;`声明**类型别名**——任何类型表达式的简写，凡是期望类型的位置都可用：

```nlang
using Grid = Dict<string, List<int[]>>;
using Ints = int[];
using BinOp = func<int, int>;

Grid g;                  // 与完整类型完全等价
List<Grid> lg;           // 泛型实参内亦然
int apply(BinOp f) { ... }   // 参数与返回类型
```

**语义：**
- 别名在**名称解析前**统一展开：每个使用点都被替换为它指向的类型，因此行为与写出完整类型完全一致。
- 作用域是**翻译单元**——同一程序的不同模块里，同一别名可以映射到不同类型。
- 右侧可以**前向引用**文件中后声明的类型（与直接写出该类型相同）。
- 别名可以引用**另一个别名**，但后者必须在文件中**更早**声明（文本顺序）；前向的别名引用是编译错误。
- 别名不得与同一翻译单元内的class、函数、其他别名、内建类型名（`List`、`Dict`、`func`、`int`、……）、预置包声明的类名（`Object`、异常家族、`String`、`Array`、……）或已索引的库包名（标准库`math`/`io`/`fs`/`thread`/`concurrent`，以及搜索路径上发现的第三方库包）撞名。
- 打开作用域的`using Foo;`形式（无`=`）是另一条指令：它必须指明一个包，而当前实现下这样的指令一律被拒绝（§3.4）。

**限制：**
- 右侧必须是一个**类型**：**基本类型名**（`int`、`float`、`string`等）、**class/struct/enum类型名**（`using X = Counter;`）、**数组类型**（`int[]`）、**泛型实例化**（`List<int>`）或**函数类型**（`func<int, int>`）。**成员路径**（`using X = ns.Inner;`）不支持——声明本身能通过语法检查，但每个使用点都无法解析出类型。
- 别名只能出现在类型位置；值表达式永远不会解析到别名。
- *资料性：*锚定在使用点的诊断有时会指向`using`行（展开克隆优先采用别名目标的位置）。

### 预置包与同名优先级

每次构建自动导入两个预置包（随工具链发布）：`lang`（`stdlib/lang.n`）声明异常家族、层次根`Object`与声明持有类`String`与`Array`；`containers`（`stdlib/containers.n`）声明基础容器`List<T>`、`Dict<K,V>`与`Set<T>`。包内一律是普通class声明——构造器元数与方法面就是文件里声明的样子。见[库约定](../library/11-conventions.md)。

自己的代码在根级别声明同名class会**遮蔽**预置声明——任何位置都是最内层声明获胜（类型引用、构造调用、成员查找）：

```nlang
class Exception { }          // 合法：遮蔽预置的Exception

Exception e = Exception();   // 解析到你自己的class
```

同名规则是统一的：

- **类型位置与构造调用**都绑定到最内层声明。
- **变量命名**：变量不能取任何在该处可见的类型名。即使有上面的遮蔽，`int Exception = 1;`仍是编译错误——该名字仍然解析到一个类型。
- **类型别名**不能取预置包声明的名字（`using Exception = int;`是编译错误），无论是否遮蔽。

自己包内的声明（包`alib`里的`alib.Object`）不遮蔽任何东西——只有根级别声明才遮蔽；限定名`alib.Object`与预置类两者互不干扰。
