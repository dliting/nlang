# 速览：控制流

本页用可运行片段速览控制流；每节正文给出实际输出与退出码，末尾链接规范对应章节。

### 控制流

```nlang
import io;

int classify(int n) {
    int result = 0;
    switch (n) {
        case 0:
            result = 100;       // 命中后只执行本分支
        case 1, 2:              // 多值标签
            result = 200;       // 分支末尾自动跳出，不会落入default
        default:
            result = 300;
    }
    return result;              // classify(2) = 200；若会穿透，这里将是300
}

int main() {
    int total = 0;
    for (int i = 0; i < 3; i = i + 1)
        total = total + i;      // 0+1+2
    while (total < 10)
        total = total + 5;      // 10
    int[] evens = [2, 4, 6];
    foreach (int e in evens)
        total = total + e;      // 25
    io.printLine(classify(2));      // 200
    if (total == 25)
        return 25;
    return 1;
}
```

输出`200`，退出码25。`switch`支持多值标签，判别式可以是整型家族（含char）、`float`/`double`、`string`或enum，case体不穿透——无需`break`收尾（Java/C#语义）；`foreach`可遍历数组、`List<T>`、`Dict`的键与string的码点。条件位置只接受`bool`——比较与谓词已经产生bool，写`if (count)`不合法（用`if (count != 0)`）。`if`/`for`/`while`/`do-while`的具体语义（各子句求值时机、循环头声明变量的作用域、块作用域）在语句页详解。

详见[规范/语句](../specification/06-statements/index.md)。

### 异常

```nlang
import io;

int risky(int mode) {
    try {
        if (mode == 1)
            throw Exception("manual");
        int[] a = int[2];
        return a[9];                // 越界 → IndexOutOfBoundsException
    } catch (IndexOutOfBoundsException e) {
        return 2;
    } finally {
        io.printLine("finally always runs");
    }
}

int main() {
    if (risky(0) != 2)
        return 1;
    try {
        throw Exception("boom");
    } catch (Exception e) {
        io.printLine(e.message);
        return 5;
    }
    return 1;
}
```

输出`finally always runs`、`boom`，退出码5。内建异常类有`NullPointerException`、`DivByZeroException`、`IndexOutOfBoundsException`、`AssertionException`、`InvalidCastException`、`IOException`，都继承自`Exception`，`concurrent`包的`ChannelClosedException`同样继承自`Exception`；用户类也可继承`Exception`（`class MyException : Exception`）。哪个操作抛哪个类，见[异常](../specification/08-exceptions/index.md)与[库异常](../specification/library/20-library-exceptions.md)两页。

详见[规范/异常](../specification/08-exceptions/index.md)。

