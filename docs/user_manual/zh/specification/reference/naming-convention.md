> 译文仅供参考，以英文规范为准（informative translation; the English specification is normative）。

# 命名约定


NLang方法采用**camelCase**、类型采用**PascalCase**——Java风格大小写与C#风格访问器命名的混合体。这一组合让类型与方法在视觉上立即可分（`MyClass.myMethod()`一目了然），也覆盖最大的开发者人群（Java + JS + C++）。

| 类别 | 风格 | 示例 |
|----------|-------|----------|
| 类型（class / struct / enum / interface） | PascalCase | `MyClass`、`List<T>`、`Color` |
| 方法——动作/命令（有副作用或多参数） | camelCase，裸动词 | `add(x)`、`clear()`、`readInt()`、`run()` |
| 方法——纯访问器（无副作用、无参数、有返回值） | camelCase加`get`/`set`前缀 | `getHashCode()` |
| 方法——谓词（返回`bool`） | camelCase，裸单词 | `contains(x)`、`startsWith(s)`、`fs.exists(p)` |
| 自由函数 | camelCase | `io.printLine(s)`、`fs.isFile(p)`、`computeTotal()` |
| 变量/参数/局部变量 | camelCase | `firstName`、`itemCount` |
| 入口函数`main` | 小写（唯一例外） | `int main()` |
| 枚举值 | PascalCase | `Color.Red`、`Day.Monday` |
| 泛型类型参数 | 单个大写字母 | `T`、`K`、`V` |
| 私有字段 | camelCase，无前缀 | `class Foo { int count; }` |

**依据**：
- PascalCase类型 + camelCase方法 → `MyClass.myMethod()`让类型与方法的区分立即可见；`MyClass.MyMethod()`则有歧义。
- 覆盖Java + JS + C++约定（最大公约数）。
- `main`例外保留了C/C++/Java通用的入口函数约定。
- 访问器保留`getXxx` / `setXxx`前缀（C#风格）：目前只有`getHashCode`使用这一形式；其他访问器（`length`、`count`、`position`、`keys`）用裸camelCase。
- 内建类方法的谓词一律裸名——`contains`与`startsWith`本身已足够清晰；包（自由）函数在裸名过于含糊时可以用`is` / `has`前缀：`fs.isFile`、`fs.isDirectory`、`io.hasInput`。（例外：`equals`沿用Object虚方法协议，返回int 0/1——见[Object与装箱](../04-types/object.md)。）

**标准库表面记注**：
- 界限把形态写进名字：相对时长是`timeoutMs`（0意味着永久等待——`net`超时族），绝对墙钟截断是`deadlineMs`（`io.parkForIo`与net内部面；net脚本层在等待前把`timeoutMs`换算成`deadlineMs`）。
- 少数名字保留了已退役关键字的形状。`string.replace`把目标形参拼作`new_`，是`new`还构造对象那个时代的化石（该关键字后来退役为普通标识符）。`http.client`把DELETE动词拼作`del`——如今是方法行命名的选择，而非关键字回避：保留字表（第1章）里没有`delete`。
