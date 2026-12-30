# 速览：类型与变量

以下片段全部可直接编译运行（`ncc build` + `nvm`），可复制到nide或`.n`文件里试验；每节的正文给出实际输出与退出码，末尾给出「规范」对应章节的链接。

### 变量与类型

```nlang
import io;

int main() {
    int level = 3;              // 每个变量都声明类型，没有类型推断
    double scale = 1.5;         // 无后缀小数是double；float要写1.5f
    long total = 5000000000;    // 64位整型
    char grade = 'A';
    bool ok = level * 10 == 30; // 比较产生bool
    string title = "demo";
    const int MAX = 100;        // const：初始化后再赋值是编译错误
    io.printLine(title + ": " + level * 10 + " / " + scale);
    io.printLine(grade + " " + ok + " " + total);
    if (ok)
        return 30;              // 退出码30
    return 1;
}
```

输出`demo: 30 / 1.5`、`A true 5000000000`。标量基本类型共12个：整型家族（`byte` `ubyte` `short` `ushort` `int` `uint` `long` `ulong`）、`float`/`double`、`bool`与`char`（Unicode码点）；`string`是第13个基本类型（Unicode转换格式（UTF-8，Unicode Transformation Format）字节串，引用语义）。复合类型enum、struct、class在下面的章节与声明章节中有介绍。

详见[规范/类型](../specification/04-types/index.md)、[声明](../specification/03-program-structure/declarations.md)。

### 枚举

```nlang
import io;

enum Color { Red, Green, Blue }

int main() {
    Color c = Color.Blue;
    int n = c;                   // 枚举值就是整数
    io.printLine(c.toString());       // "Blue"
    io.printLine(n);                  // 2
    switch (c) {
        case Color.Red: return 1;
        case Color.Green: return 2;
        case Color.Blue: return 3;
    }
}
```

输出`Blue`、`2`，退出码3。枚举值是由编译器赋值的`int`常量（未显式指定时从0起自动递增）；值可直接转成`int`，`toString()`返回成员名，枚举也是合法的`switch`判别式。

详见[规范/枚举](../specification/04-types/enum.md)。

### 结构体

```nlang
import io;

struct Point {
    int x;
    int y;
}

int main() {
    Point p;                     // 零初始化
    p.x = 3;
    p.y = 4;
    Point q = p;                 // 深拷贝（值语义）
    q.x = 9;                     // 不影响p
    io.printLine(p.x + p.y);          // 7
    if (q.x == 9 && p.x == 3)
        return 34;
    return 1;
}
```

输出`7`，退出码34。结构体是值类型：声明一个变量会把所有字段零初始化，拷贝它（`Point q = p;`）会按值复制整个结构体——包括嵌套结构体字段——因此两份拷贝相互独立。除裸声明外，结构体还可以用花括号条目创建——按声明序的`Point{3, 4}`或按名字的`Point{x: 3, y: 4}`——并能声明构造器（`public Point(int a, int b) { x = a; y = b; }`）；与class不同，它没有其他方法。值语义与引用语义的分界见[规范/类型](../specification/04-types/index.md)。

详见[规范/结构体](../specification/04-types/struct.md)。

### 类型别名

```nlang
import io;

using Ints = int[];

int main() {
    Ints xs = [10, 20, 30];
    io.printLine(xs[0] + xs.length());  // 10 + 3 = 13
    if (xs.length() == 3)
        return 13;
    return 1;
}
```

输出`13`，退出码13。`using Name = Type;`给一个类型起第二个名字；别名在每个使用点按文本展开，因此`Ints xs = ...`就是`int[] xs = ...`。别名可用于基本类型、数组、泛型与`func<...>`类型形式。

详见[规范/声明](../specification/03-program-structure/declarations.md)。

### 字符串

```nlang
import io;

int main() {
    string who = "NLang";
    int year = 2026;
    io.printLine("hello, ${who}");      // 插值
    io.printLine("year: " + year);      // 拼接时int自动转string
    if ("${who} ${year}" == "NLang 2026")
        return 9;
    return 1;
}
```

输出`hello, NLang`、`year: 2026`，退出码9。字符串是UTF-8字节序列，`length()`/`substring()`/`indexOf()`都按字节计；按码点访问（`charAt`、`charCount`、`foreach (char c in s)`）见[string与char](../specification/04-types/string.md)的「char桥接」。

详见[规范/类型](../specification/04-types/index.md)、[库约定](../specification/library/11-conventions.md)。

