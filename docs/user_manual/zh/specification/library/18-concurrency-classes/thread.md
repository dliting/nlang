> 译文仅供参考，以英文规范为准（informative translation; the English specification is normative）。

# 18.3 thread包

`thread`操作在虚拟上下文上跑工作。其语义在§10.1，包形态——导入、声明位置、原生实现——在§18.1；本页固定每个函数的用法。下面每个示例都已导入`thread`。

| 成员 | 形态 | 语义 |
|---|---|---|
| `thread.spawn(f)` | `func<void>`无参委托 → `Thread`；`func<T>`无参委托 → `Future<T>` | 派生新虚拟线程，立即返回其句柄对象；返回类型决定句柄形态 |
| `thread.join(t)` | `Thread` | 挂起等待目标完成；目标失败时向本上下文重抛原异常对象 |
| `thread.cancel(t)` | `Thread` → `bool` | 请求目标在下一个安全点取消；运行/排队、阻塞原生、`join`/`sleep`停泊的目标接受，已终结或已请求的返回`false`（§10.5.1） |
| `thread.isCancelled(t)` | `Thread` → `bool` | 请求存在或目标以取消终结时为`true` |
| `thread.detach(t)` | `Thread` → `bool` | 把`t`从当前任务域移除，父任务不再等待；已终结或自身在收口时返回`false`（§10.5.2） |
| `thread.yield()` | — | 长计算循环里的主动交接：给其他任务运行的机会。阻塞调用（`sleep`、`recv`、`get`、`lock`、`acquire`）会自动交接；紧凑计算循环即使不写`yield`，也会在连续执行约1000次循环迭代后被调度器抢占——`yield`只是更早交接 |
| `thread.id()` | → `int` | 当前上下文的标识符；main恒为0，派生上下文非0 |
| `thread.sleep(ms)` | `int`毫秒 | 挂起到截止时间——轮询控速、延时重试的常用手段；`sleep(0)`等价于让出；负时长是编译期之后的运行期错误 |

## thread.spawn

上手就三步：写一个无参函数或方法，`thread.spawn`它拿到句柄，再用`thread.join`（有返回值时用`Future`的`get()`）等结果。安装包自带的`examples/conc_spawn_join.n`和`examples/conc_future.n`就是这个套路。

参数必须是无参委托——自由函数引用、绑定方法引用或持有委托的变量皆可。委托无返回值（`func<void>`）时得到`Thread`句柄；有返回值（`func<T>`）时得到`Future<T>`句柄，返回值经`get()`取回（见[Future](future.md)）：

```nlang
import io;
import thread;

class Worker {
    public int tag;
    public void run() {
        io.write(tag.toString());
    }
}

int main() {
    Worker w = Worker();
    w.tag = 7;
    Thread t = thread.spawn(w.run);
    thread.join(t);
    return 0;
}
```

派生上下文与调用者共享同一堆：字段、容器与通道两边都直接可见。编译期拒绝非委托实参与带参数委托；指向`native`或内建函数的委托在运行期被拒绝。

## thread.join

`join`挂起当前上下文直到目标完成。多个上下文可以`join`同一个目标，全部都会被唤醒。目标**失败**（未捕获异常退出）时，`join`向每个等待者重抛**原异常对象**——类型、`message`、`backtrace`与`asyncBacktrace`字段都保持原样，因此`catch`到的就是派生上下文里抛出的那个实例。等待的位置记进`asyncBacktrace`（`awaited by <等待位置> from task <等待者编号>`），报告以`Async cause:`行打印（§8.1）：

```nlang
import io;
import thread;

void worker() {
    throw Exception("wboom");
}

int main() {
    Thread t = thread.spawn(worker);
    try {
        thread.join(t);
        return 1;              // join 会重抛失败的上下文：此路不可达
    } catch (Exception e) {
        if (e.message == "wboom") {
            return 30;         // 正是 worker 里抛出的那个实例
        }
        return 1;
    }
}
```

`join`已完成的目标立即返回，不重复等待；当前上下文`join`自己的句柄（等待自己完成）是运行期错误。失败上下文保留的异常对象由调度器持有到运行结束（上下文记录不剪除），供任何迟到的`join`重抛。

## 探测任务失败

有时等待并不是合适的动作：监视循环想在不挂起的前提下查看任务状态。`thread.isFailed`与`thread.getFailure`是对派生任务失败状态的非阻塞读取：

| 成员 | 形态 | 语义 |
|---|---|---|
| `thread.isFailed(t)` | `Thread` → `bool` | 目标以未捕获异常结束后为`true`；运行中与干净完成均为`false`。纯读取——从不把失败标记为已观测 |
| `thread.getFailure(t)` | `Thread` → `Exception` | 目标的原异常对象（与`join`重抛的是同一实例），目标尚未失败时为`null`。取回即观测：经此处取走的失败不再出现在运行结束报告里 |

两个函数的句柄校验与`join`相同（null句柄抛`NullPointerException`；已死的上下文id是运行期错误）。它们从不挂起，轮询循环里用是安全的：

```nlang
import io;
import thread;

void fragile() {
    throw Exception("disk full");
}

int main() {
    Thread t = thread.spawn(fragile);
    int spins = 0;
    while (!thread.isFailed(t) && spins < 10000) {
        spins = spins + 1;
        thread.yield();
    }
    if (thread.isFailed(t)) {
        Exception e = thread.getFailure(t);
        io.printLine(e.message);       // disk full
    }
    return 0;
}
```

两个读取回答的问题不同，天然成对：`isFailed`区分「已失败」与「运行中或干净完成」；`getFailure`用失败原因区分「已失败」与其他一切（null即未失败）。经`getFailure`取回会把失败标记为已观测——这样取走失败的任务豁免于运行结束时的无人观测报告。`join`与`Future.get`同样会标记观测；只有`isFailed`不碰状态，因为「探知事实」不等于「取走原因」。
