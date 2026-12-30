> 译文仅供参考，以英文规范为准（informative translation; the English specification is normative）。

# 18. 并发类

并发库是两个标准库包，语义由第10章固定：`thread`包回答谁来跑、结果在哪取，`concurrent`包回答跑起来之后怎么配合。每个操作的语义——挂起、调度、失败传播、同步——都在第10章；本章固定导入形态、声明位置与签名面，并为每个类各设一页。§18.1与§18.2固定两个包的表面；§18.3–§18.11逐页定义各个类。

## 18.1 thread包

`thread`是标准库包（§3.9.4）：`import thread;`把它带入作用域，每个函数都以全限定名调用（`thread.spawn(f)`）。包名是单段的（§3.3）。它的声明是标准库位于`stdlib/thread.n`的`.n`源码；每个函数都是`native`函数（§7.5），其实现内建于虚拟机本身，而非随工具链发布的原生库。该包声明的句柄类——`Thread`、`Future<T>`与`Promise<T>`（§10.1、§10.5）——与函数同源，经同一次导入进入作用域。名为`thread`的用户包会与标准库撞名，被重复包规则（§11.1）拒绝。

该包的函数面：

- `thread.spawn(f)`接受一个零参函数值（§7.4）。`func<void>`委托产出`Thread`句柄；`func<T>`委托产出`Future<T>`句柄（§10.5）。带类型的形态由编译器在声明的基础形态`Thread spawn(func<void> f)`之上绑定。
- `thread.join(t)`接受一个`Thread`句柄。
- `thread.isFailed(t)`接受一个`Thread`句柄并返回`bool`；`thread.getFailure(t)`返回一个`Exception`（§10.1）。
- `thread.yield()`不接受参数。
- `thread.id()`返回一个`int`。
- `thread.sleep(ms)`接受一个以毫秒计的`int`。

每个函数的行为——停泊、唤醒、重新抛出失败的目标、宿主级错误——都在§10.1；用法与示例在§18.3。

## 18.2 concurrent包

`concurrent`是标准库包（§3.9.4）：`import concurrent;`把它带入作用域。它的声明是标准库位于`stdlib/concurrent.n`的`.n`源码。它的句柄类——`Mutex`、`ReentrantMutex`、`Semaphore`、`AtomicInt`、`Channel<T>`——与异常子类`ChannelClosedException`（§8.3）在包源码中声明为native类，其实现内建于虚拟机，与`thread`的函数一样；它们的构造器与方法经实例调用，而非以全限定名调用。

`WaitGroup`是该包唯一的普通NLang类——不是虚拟机句柄——构建于`Mutex`与`Channel`之上（§10.2、§10.4）。它是一个计数屏障：`add(n)`累计未结单位，每个单位`done()`一次，`wait()`停泊直到计数到达零。约定是`add`先于`wait`、`done`与`add`配对：不配对的`done`会让`wait`提前放行，缺失的`done`会让它永远停泊——程序在§10.1的退出策略下结束。

导入`concurrent`不会把`thread`带入作用域（§3.3）：为`WaitGroup`派生工作的代码要自己导入`thread`。各类的契约在§18.6–§18.11。
