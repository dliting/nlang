# 速览：函数与模块

本页用可运行片段速览函数特性与模块；每节正文给出实际输出与退出码，末尾链接规范对应章节。

### 函数

```nlang
import io;

void divmod(int a, int b, int& q, int& r) {
    q = a / b;
    r = a - q * b;
}

int add(int a, int b = 10) {
    return a + b;
}

int main() {
    int q = 0;
    int r = 0;
    divmod(17, 5, q, r);            // q=3, r=2
    io.printLine("17 = 5*" + q + " + " + r);
    if (add(q) == 13 && r == 2)     // b缺省为10
        return 13;
    return 1;
}
```

输出`17 = 5*3 + 2`，退出码13。引用参数让一次调用带回多个结果；参数可带默认值（还支持具名实参）；函数可重载，支持递归与`void`返回。

详见[规范/函数](../specification/07-functions/index.md)。

### 函数值

```nlang
import io;

using Op = func<int, int>;

int doubleIt(int x) { return x * 2; }
int apply(Op f, int x) { return f(x); }

int main() {
    int a = apply(doubleIt, 21);   // 42 —— 自由函数引用
    if (a == 42)
        return 42;
    return 1;
}
```

输出：无；退出码42。函数可以当作值传递：`func`关键字（`func<Ret, Args...>`）命名一种函数类型，自由函数或绑定方法（`c.foo`）都能绑到它上面。函数值可存进变量、字段与集合（`List<func<int, int>>`、`func<int, int>[]`）。

详见[规范/函数值与委托](../specification/07-functions/function-values.md)。

### native函数

`calc.n`：

```nlang calc.n
native int natAdd(int a, int b);          // 无函数体：实现由宿主提供

int quad(int x) { return natAdd(x, x); }  // NLang函数可以包装native函数
```

输出：无——本片段只展示声明侧（能通过编译；真正调用需要宿主侧实现）。`native`函数没有函数体，实现由宿主进程提供：自由函数以`<包名>.<函数名>`为键，命令行工具在搜索路径上定位`nlang_<首段>.dll`——首段即`<包名>`第一个点之前的段（§7.5）——嵌入宿主则按名称注册实现。标准库的`io.printLine`就是这样一个native函数（`stdlib/io.n`中声明为`native void printLine(string)`，实现随`nlang_io.dll`分发）。调用直接交给内建实现执行，不在NLang侧产生函数调用（不占用调用栈）；NLang侧的包装函数（如`quad`）则是普通函数。

详见[规范/函数](../specification/07-functions/index.md)。

### 模块

一个工程里的多个`.n`文件按相对路径组成模块：同目录文件天然互见，其他目录（或外部`.ncu`/`.npkg`）需要显式`import`并以模块路径限定调用。

`main.n`：

```nlang modules/main.n
import io;
import utils.helper;

int main() {
    io.printLine(twice(21));            // 同目录helper.n：非限定调用，免import
    io.printLine(utils.helper.answer());// 子目录：import后用模块路径限定
    if (utils.helper.answer() == 42)
        return 42;
    return 1;
}
```

`helper.n`（与main.n同目录）：

```nlang modules/helper.n
int twice(int x) { return x * 2; }
```

`utils/helper.n`（模块路径`utils.helper`）：

```nlang modules/utils/helper.n
int answer() { return 42; }
```

工程文件`modules.nproj`把三个源文件列进`Sources`：

```xml
<?xml version="1.0" encoding="UTF-8"?>
<Project name="modules">
  <Sources>
    <File path="main.n"/>
    <File path="helper.n"/>
    <File path="utils/helper.n"/>
  </Sources>
</Project>
```

构建运行（产物是`.npkg`程序包）：

    ncc build -p modules.nproj -o modules.npkg
    nvm modules.npkg                # 输出42、42，退出码42

工程文件的完整参考见[ncc](../cli-tools/ncc.md)页。标准库包（`io`/`math`/`fs`/`thread`/`concurrent`）同样要先`import`才能调用——本页每个用到`io.printLine`的片段顶部的`import io;`就是它；漏写会得到编译错误「Package 'io' is not imported」。

`import`还支持递归通配：`import utils.*;`一次性导入`utils/`及其全部嵌套子目录（调用仍写全限定`utils.helper.f()`）。重复导入、通配与精确混合都是幂等的，效果取并集。

完整的可见性矩阵（谁需要import、允许什么调用形式）与全部六类报错文案，见[规范/声明](../specification/03-program-structure/declarations.md)的「import声明」一节。

详见[规范/声明](../specification/03-program-structure/declarations.md)、[库约定](../specification/library/11-conventions.md)。

