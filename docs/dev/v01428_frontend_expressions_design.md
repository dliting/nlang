# v0.14.28 插值表达式概要设计

## 一、背景与范围

承接 v0.14.27 的评审结论，本版做 #8 的第一阶段：`${...}` 接受成员访问、调用、算术/比较与泛型调用。不引入运行时机制。

#7 的受门 rescue 经实测无法覆盖 `Vec p(base.x);`（错误发生在限定类型读取的更深状态，error 恢复已越过 `(`），移入 v0.14.29 做解析器方案裁决。`${...}` 内的字符串/char 字面量与嵌套插值需要保留原文的词法通道，也随 v0.14.29 交付。

## 二、#8 插值：词法级插值通道

### 现状与问题

`BuildStringExpr` 在语法动作里扫描**已反转义**的字符串缓冲，只认 `${identifier}`。复用 `ParseFragment` 不可行：它强制比较读法（泛型 `<` 失效）、拿到的是反转义文本（内层字符串转义丢失）、位置重映射以字面量为起点会错列。

### 方案：词法分段 token

词法器在字符串状态（STRING_S）内遇到 `${` 时切换为表达式扫描，按段产出：

- `TT_StringPiece`：一段已反转义的普通文本（可为空段省略）；
- `OT_InterpStart`：`${`；
- 表达式 token：复用 INITIAL 的全部规则；
- `OT_InterpEnd`：深度归零的 `}`；
- `OT_InterpStringEnd`：带插值字符串的结束引号。

语法新增一个字符串表达式非终结符，按段左折叠成现有 `OP_Add` 树：

```
StringExpr: TT_String                      // 无插值快路径，保持现状
          | InterpBody OT_InterpStringEnd
InterpBody: TT_StringPiece
          | OT_InterpStart Expression OT_InterpEnd
          | InterpBody TT_StringPiece
          | InterpBody OT_InterpStart Expression OT_InterpEnd
```

### 词法契约

- 普通段继续走现有反转义规则（`\n`/`\uXXXX`/代理对等）；表达式段由正常词法规则扫描，字符串字面量、字符字面量、注释内的 `}` 不参与深度。
- `${` 后维护花括号深度：`{` 加一、`}` 减一；深度归零的 `}` 产出 `OT_InterpEnd` 并切回 STRING_S。圆括号/方括号不参与深度，但表达式内部的字符串/字符/注释整体跳过。
- 嵌套字符串插值：表达式段内的字符串再次进入 STRING_S，天然递归；深度上限沿用字符串/嵌套帽，超限报具名错误。
- `$$` 仍是字面 `$`；新增 `\${` 作为字面 `${` 的唯一写法（词法在字符串段识别，不进入表达式模式）。未知转义维持现有报错。
- 未闭合 `${`、空 `${}`、`${}` 内只有空白、表达式解析失败，各给具名诊断并定位到插值起点。
- 仅含 `$` 而无 `${` 的字符串仍走 `TT_String` 快路径。

### 语法与 AST

- `InterpBody` 的每个表达式节点直接挂到 `OP_Add` 左折叠；首段不是字符串字面量时前置空字符串字面量（现有规则），保证结果是字符串上下文。
- 表达式节点由真实解析器产生，位置就是源位置，不做重映射。
- 语法冲突：`OT_InterpStart` 只出现在字符串表达式的专用状态，不与普通 `{`/`}` 竞争；改动后记录 bison 移进/归约计数，不得新增未裁决冲突。

### 诊断

- `unterminated interpolation: missing '}'`
- `empty interpolation ${}: expression required.`
- `invalid interpolation expression: <原文>`（子解析失败）
- 未定义标识符等仍由真实 resolver 报原错误。

## 三、v0.14.29 前置：#7 顶层首实参（本版未做）

### 现状

`Vec p(1);` 在顶层按 Statement→LocalDeclStmt 解析；`Vec p(base.x);` 的首实参 `Identifier '.'`/`Identifier '<'` 与 `FormalParamList`（函数头）共享 LALR 状态，被读成限定/泛型类型后报语法错。函数体内无函数头竞争，因此合法。表达式优先文法不可行（会破坏限定/泛型形参）。

### 方案：顶层 error 产生式 + 片段重解析

新增受门的顶层产生式：

```
TopItem: HeadType TT_Identifier '(' error ';' { ... }
```

- 仅在错误恢复的终止符是 `';'`（不是函数体 `'{'`）时触发；保留 `$1`（类型）与 `$2`（名字）。
- 捕获从 `(` 到 `;` 的源跨度，去掉外层括号后调用**不强制比较读法**的片段解析（新增 `ScriptParser::ParseExpressionFragment`），要求得到一个或多个表达式。
- 合成 `SnLocalDeclStmt`，`LocalDecl{name, pCtorArgs}`，与现有顶层 `T a(args);` 语句路径同形；位置沿用原声明。
- 片段解析失败则不合成节点，保留原语法错误并补一句提示（`declare with '=' or parenthesize a type argument`）。
- 函数头路径不受影响：`{` 终止符不触发该产生式。

### 验收

- 顶层/函数体：`base.x`、`a<b`、`a<b>c`、`f()`、`g[0]`、`a & b`、多实参、命名实参。
- 错误形态：真正缺失右括号、类型实参歧义仍报原诊断。
- 既有 `err_top_direct_init_member_arg`、`err_top_level_member_arg`、`err_top_level_rel_arg` 语料迁移（前两条转正例，rel 条转为重载诊断或删除）。
- `interp_invalid_ident`（`${123}`）在 #8 后成为合法表达式，迁移。

## 四、测试与验收

1. TDD：先加失败语料/单测，再实现。
2. 词法/语法：bison 冲突计数记录；flex 状态转换单测（未闭合、嵌套、字符/注释内 `}`、`\${`）。
3. Debug 全量 ctest＋全量 e2e 收口；规格 §5.4/§3.2/§5.7 与“已知限制”同步，中英成对。
4. 不带插值的字符串性能与行为零变化（快路径 corpus）。

## 五、风险

- Flex 状态切换与错误恢复要保证 `yytext`/位置正确；插值起始位置按 `${` 的实际列记录。
- 顶层 error 产生式可能新增 LALR 冲突；若无法收敛，改用“顶层直接初始化统一走 Statement 路径”的受限产生式，并记录裁决。
- 插值嵌套深度需要显式线程化，不能依赖子解析器的独立实例。

## 六、验证实录

- Debug全量ctest 187/187。
- 全量e2e 2817 passed / 0 failed / 3 env-gated skip。
- 新增语料：成员访问、调用、算术、泛型调用、数值字面量正例；空插值与char字面量负例。
- 未做：#7、${...}内字符串/char字面量与嵌套插值，随v0.14.29。
