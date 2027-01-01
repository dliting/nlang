> 译文仅供参考，以英文规范为准（informative translation; the English specification is normative）。

# 18.4 Future

`Future<T>`是`thread`标准库包的句柄类（§18.1）：名字随`import thread;`进入作用域，`Future`由`thread.spawn`在有返回值的委托（`func<T>`）上产生。语义在§10.5。

## 何时使用

需要任务的返回值才能往下算，就用`Future`：先把活派出去，接着做不依赖它的部分，到真正要用值的地方再`get()`——等待正好落在依赖点上。多个上下文可以等同一个`Future`，全部被唤醒并拿到同一个值。只想知道任务跑完没跑完、不要结果的话，`thread.join`更轻。

## 句柄

`spawn`一个有返回值的委托（`func<T>`）得到`Future<T>`——返回值的取回句柄：

| 成员 | 语义 |
|---|---|
| `get()` | 阻塞取值：目标未完成则挂起，完成后按声明类型`T`交付返回值；目标失败时向本上下文重抛原异常对象（`join`同款） |
| `isDone()` | 非挂起探测：目标已完成（正常、失败或取消）返回`true`，否则`false` |
| `cancel()` | 请求目标取消，返回请求是否被接受（§10.5.1）；`Promise`产生的future返回`false` |
| `isCancelled()` | 请求存在或目标以取消终结时为`true` |

```nlang
import io;
import thread;

int produce() {
    thread.sleep(10);
    return 42;
}

int main() {
    Future<int> f = thread.spawn(produce);
    io.write(f.get().toString());
    return 0;
}
```

`get()`是诚实的阻塞式等待（[并发模型](../../10-concurrency/index.md#并发模型阻塞式书写无异步着色)一节「无异步着色」的落点）：调用者挂起，值就绪后原地续行——这就是NLang的`await`。多个上下文可以`get()`同一个`Future`，全部都会被唤醒并拿到同一个值；`get()`已完成的目标准确返回，可重复调用。失败上下文的结果值不可取——`get()`重抛原异常对象（类型、`message`、`backtrace`与`asyncBacktrace`字段原样）；等待位置记进`asyncBacktrace`，报告以`Async cause:`行打印（§8.1）。`get()`自己派生的`Future`（把`Future`交回其派生者）是运行期错误，消息点名规则；此时没有任何事件能唤醒它，虚拟机会以死锁报告拦下（见[主退出策略与死锁报告](../../10-concurrency/suspension.md#主退出策略与死锁报告)）。

值不来自派生出去的函数时，用[Promise](promise.md)手工构造并完成`Future`；要在多个`Future`间「任意一个先就绪」，用`Future.selectAny`（同样见[Promise](promise.md#futureselectany多路等待)）。
