# ndisasm —— 反汇编

ndisasm把`.ncu`反汇编为可读的字节码转储，回答「编译器实际生成了什么」。用它核对ndb `x`命令中的指令地址、检查加载期链接前的导入引用、排查序列化或模块加载问题。

```text
ndisasm <module.ncu | package.npkg>
ndisasm -func <name> <module.ncu | package.npkg>
```

两种调用：全量转储，或`-func <name>`只保留一个函数节（其余节仍在）。**`-func`必须写在模块路径前面**——放在后面会被静默忽略，输出与全量转储相同。`-func <name>`按函数表键逐字匹配：用户函数的键带模块或包路径限定（如`hello.main`），非限定名匹配不到——此时不报错，只是不打印函数节。输入也可以是`.npkg`包归档：先打印一行`package:`，随后按成员表顺序逐个转储成员映像（每个成员自带一套完整小节）；某个成员损坏时报错但不阻断其余成员的转储，退出码反映失败。单个映像的输出节顺序固定：`module:` → `structs:` → `classes:` → `string constants:` →逐个函数节。

函数头一行给出全部元数据（`file=`镜像编译时传入的源路径形态；内建函数带`intrinsic=N`而无`file=`；native绑定函数带`native`）：

```text
function hello.main (frameSize=64, params=0, returnType=i32, file=hello.n)
  bytecode:
    0000: const_i32 42 ; line 2
    0005: assign 48
    ...
```

源码位置存在函数的行号表里，不在指令流里，因此转储中永远不会出现位置锚点指令。ndisasm读取行号表，在每条语句的首条指令后打印`; line N`注释；其余行只显示指令本身。以`--no-debug-info`编译的模块行号表为空，转储只有裸指令，没有行号注释。

函数含try块时，指令清单之后还会转储`try blocks:`异常处理表（每行`[起止 pc) handler=... class=... catchLocal=...`）。

全量转储会列出全部内建类方法（均`(no bytecode)`，一个hello就有数十个），所以日常看单个函数用`-func`过滤。
