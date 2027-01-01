# 验证指南

`ncc --verify`在程序运行之前检查代码里的承诺：函数的前后条件、循环不变量、数组读取的边界、异常的去向。检查由Z3求解器驱动，只分析源码，不执行用户程序。默认检查覆盖源码里每个顶层的带体函数，写不写契约都会进入检查；类方法由接口与类检查单独负责，尚未进入默认扫描。多文件项目可在NIDE中按项目清单整体验证，命令形态与JSON报告的全部字段见[ncc](../cli-tools/ncc.md)。

## 写下第一个契约

契约写在函数签名之前。`@requires`声明调用方必须满足的前提，在调用点检查；`@ensures`声明函数返回时的承诺，其中`result`指返回值。普通编译只查名称与类型，不验证真假，也不生成执行代码，无需Z3。

```nlang
@requires(x >= 0 && x <= 1000)
@ensures(result == x + x)
int twice(int x) {
    return x * 2;
}

int main() {
    return twice(21);
}
```

对这段源码运行验证，`twice`与`main`都得到`passed`。把`@ensures`改成`result == x * 3`再跑一次，报告会给出一个让承诺失效的输入，这就是反例驱动的检查：工具找一个能让条款为假的调用，找不到才承认条款成立。

前提要写真实的约束。上例把输入域收紧到千以内，调用`twice(5000)`会在调用点报前提失败，而不是在函数体里查出错误结果。

## 循环不变量

`while`循环用`@invariant`描述每一圈都成立的条件，写在循环语句之前。验证器在首次判断前检查它，并在每条回到循环头的路径（包括`continue`）上检查它保持。`@decreases`给终止性度量，需要进入循环体时非负、每圈严格减小。两种注解同样不生成运行时代码。

```nlang
@requires(n >= 0)
@ensures(result == n)
int countTo(int n) {
    int i = 0;
    @invariant(0 <= i && i <= n)
    @decreases(n - i)
    while (i < n) { i += 1; }
    return i;
}

int main() {
    return countTo(7);
}
```

省略`@decreases`时不检查终止性。嵌套循环、`for`与循环体内的调用同样按不变量推理，缺不变量时相关义务如实记「无法判定」。

## 读诊断

下面这段代码没有写任何契约。默认扫描照样把它查一遍，并在除法处找到一个真实缺陷：

```nlang
int broken(int x) {
    return 10 / x;
}

int main() {
    return broken(2);
}
```

JSON报告里的关键行如下：

```json
{
  "function": "Int32 broken(Int32 x)",
  "conclusion": "defective",
  "checks": [
    {
      "property": "nonzero_divisor",
      "status": "Failed",
      "category": "nonzero_divisor",
      "message": "…",
      "values": {"x": "0"},
      "location": {"file": "demo.n", "line": 2, "column": 12}
    }
  ]
}
```

`Failed`表示找到了反例：`x`为`0`时除法会失败。`values`就是那个反例输入，`location`指向出事的语句。同一个函数的每条检查都带这三个字段，读报告的顺序是先看`conclusion`，再看`Failed`行的反例。

函数级结论有三种：`passed`全部查完且成立；`defective`有检查失败；`incomplete`没有失败但没查完，对应「未能检查完」。整体验证结论是`gate`字段，退出码与它联动：

| 退出码 | 含义 |
|---|---|
| 0 | 验证通过 |
| 1 | 有缺陷，或配置被拒绝 |
| 2 | 未能检查完 |
| 3 | 工具出错，例如求解器失败 |

检查行里还会遇到这些状态：`Verified`命题成立；`Unknown`未能判定，原因是写法超出验证器的表达力，或受同路径前面某个无法判定写法的影响；`Feasible`入口路径可行（入口检查的正常状态）；`MayWrap`可能发生机器整数回绕；`Unreachable`该路径不可达。`Unknown`的义务不硬判，行内`category`与`message`写明具体写法与位置。这是「未能检查完」的来源，它不算缺陷也不静默。

## 惯用写法不算缺陷

有些失败是设计的一部分。显式抛出的异常和可能失败的运行时断言不会把函数打成缺陷，它们分别进入「可能抛出的异常」与「可能失败的断言」两个清单：

```nlang
int risky(int x) {
    if (x == 0) { throw Exception("zero"); }
    assert(x >= 0);
    return x;
}

int main() {
    return 0;
}
```

这段源码验证通过，退出码为0。JSON里`possibleExceptions`列出`throw`的位置，`possibleAssertFailures`列出`assert`的位置。清单只是告知调用方需要处理的情形，不改变门禁。

异常被接住时，故障按正常路径证明。下面`safe`的除法在`x`为`0`时会失败，但`catch`接住了它，验证给出`passed`：

```nlang
int safe(int x) {
    try {
        return 10 / x;
    } catch (Exception e) {
        return 0;
    }
}

int main() {
    return 0;
}
```

`catch`的类型接不住对应故障时照样报错：除零要`DivByZeroException`或其祖先才接得住，数组越界对应`IndexOutOfBoundsException`，空引用对应`NullPointerException`。

## 边界与已知限制

验证器当前覆盖：标量计算与控制流、稳定一维整数数组的读取（空引用与下标越界）、同源码单元内的接口承诺与类不变量、异常路径、带`@invariant`的`while`循环、契约调用（被调方带契约时调用点查前提、信承诺；无契约时内联函数体证明）。

超出表达力的写法产生「未能检查完」，不算缺陷也不静默，行内状态是`Unknown`，常见类别是`unbound_scalar`、`unsupported_construct`与`unsupported_statement`。已知限制包括：数组写入只对局部创建的数组开放，形参数组写入与跨干扰点的内容依赖按「无法判定」处理；`switch`按整数判别推理，字符串与浮点判别记「无法判定」；类方法体检查随对象模型进入默认扫描。各面的最新边界见[ncc](../cli-tools/ncc.md)。

## 人工智能（AI，artificial intelligence）助手可以改什么

契约是对代码行为的事实声明，验证报告是反驳或确认这些声明的证据。助手可以：修改实现让既有契约成立；按真实约束新增或加强契约、不变量与卫语句；把「未能检查完」的写法改写成验证器认识的等价形式。

助手不可以：删弱或删除既有契约让报告变绿；改验证目标清单绕开受保护性质；把「未能检查完」当作通过；在反例仍然成立时宣称代码正确。看到`Failed`行先判断是实现错了还是契约错了：反例在真实调用里不会出现时，补`@requires`；反例真实存在时，改实现。改契约的理由必须独立于「让报告变绿」。
