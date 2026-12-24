# v0.14.27 下标与声明符收口概要设计

## 一、背景与范围

盘点发现两件可以立即交付的前端工作：

- **#18 标量下标**：`x[0]`、`x[0] = 5` 当前编译通过，运行期按数组句柄访问空指针。下标解析对非数组基类型不设结果类型也不报错。
- **#2/#3 声明符回归钉**：实测当前已符合主流（`int a[3], b;` 中 b 为 `int`；`int a, b[3];` 合法），只需语料钉住，不改语义。

#7 顶层直接初始化首实参、#8 插值表达式经独立评审确认需要词法/文法级改造，移入 v0.14.28，本版不做。

## 二、裁决

### D-1 下标合法面

下标读数只在四条路径上合法，按现有顺序：

1. `string` 的字节读（`s[i]`，ubyte）；
2. `List`/`Dict` 的 `get` 语法糖；
3. 花式读下沉（`a[indices]` → `tensor.index.gather1d`）；
4. 数组基：`NK_ArrayTypeToken` 或 `Array<T>` 实例（`ArrayInstantiationElem`）。

四条之外的值基（标量、struct、class、enum、null）统一报：

```
subscript requires an array, string, List or Dict base, got "Int32".
```

- 读数门加在 `BindSubscriptElemType` 的 else 分支，保留 token/generic 两臂。
- 写数门加在 `Access(SnSubscriptAssignStmt)`：`RejectStringBase` 与创建孪生拒绝之后，`Apply*StoreCasts` 之前；合法面为 `IsArrayValued()` 或 `List`/`Dict` 类基。
- 复合赋值 `x[0] += 1` 的左值先经过读数门，自动拒绝，不另加入口。
- `Type[n]` 创建孪生由 `TrySizedArrayCreation` 先消费，不受影响。

### D-2 声明符回归钉

不加代码，只加语料：

- `int a[3], b;`：a 为 `int[3]`、b 为 `int`；`b = 42` 通过、`b.length()` 拒绝。
- `int a, b[3];`：尺寸只作用于 b。
- 既有 `0.10.7 D2` 实现即真源。

### D-3 v0.14.28 前置结论（#7/#8）

评审结论直接约束下一版设计：

- **#8 插值**不能复用 `ParseFragment`：它强制比较读法（泛型 `<` 失效），且 `BuildStringExpr` 拿到的是已反转义的文本（内层字符串转义丢失）、位置重映射以字符串字面量为起点会错列。下一版必须新增“保留原文的插值通道”：词法层保留 raw 文本或引入嵌套扫描模式，子解析使用非强制比较读法，`${...}` 内按平衡花括号＋字符字面量＋注释扫描。
- **#7 首实参**的“表达式优先文法”不可行：`HeadType Identifier '('` 后的 `.`/`<` 与 `FormalParamList` 共享 LALR 状态，翻转会破坏限定/泛型首形参（`TopBareHeader`）。下一版采用定向修复：新增受门的顶层 `error ';'` 产生式，保留 `$1/$2` 与括号跨度，用不强制比较读法的片段解析重写为 `SnLocalDeclStmt` + `LocalDecl{pCtorArgs}`；仅当恢复终止符是 `';'`（不是函数体 `'{'`）时触发。

## 四、测试

- #18：标量/struct/class 读、标量写、标量复合写五条拒绝；`subscript_surface_ok` 正控覆盖数组、`Array<T>`、List、Dict、string 字节、slice 视图。
- #2/#3：三条声明符语料。
- Debug 全量 ctest＋全量 e2e；规格 §5.7 与“已知限制”同步。

## 五、风险

- 写数门的合法面必须覆盖 `Array<T>` 泛型与 List/Dict 类基，避免误杀。
- null/未解析基类型只报新门诊断一次，不让后续 Apply 路径重复报错。

## 六、验证实录

- Debug全量ctest 187/187。
- 全量e2e 2812 passed / 0 failed / 3 env-gated skip。
- 新增语料：下标读/写/复合写三类拒绝＋正向面控制；声明符三条回归钉。
