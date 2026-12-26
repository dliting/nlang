> 译文仅供参考，以英文规范为准（informative translation; the English specification is normative）。

# 2. 语法

## 2.1 记法

语法以扩展巴科斯-诺尔范式（EBNF）书写。定义具有形式`name = body ;`。在体中：

- `|`分隔备选项；
- `[ x ]`使`x`可选（零次或一次）；
- `{ x }`将`x`重复零次或多次；
- `( x | y )`分组，并在体内分隔备选项。

终结符以双引号写出其确切词素，例如`"if"`或`"+"`。记号类别以尖括号写出：`<identifier>`（§1.3）以及字面量记号`<int-literal>`、`<long-literal>`、`<ulong-literal>`、`<float-literal>`、`<double-literal>`、`<char-literal>`与`<string-literal>`（§1.5）。数组类型后缀`"[]"`与`"[,,]"`是单个记号；后者代表一个逗号数从一个起、数量任一的记号（§1.6）。类型实参位置上的`"<"`是类型实参括号，不是比较运算符（§1.6）。

开始符号是`CompileUnit`。下文每个定义都是一条语言产生式；有两处解析器恢复细节属资料性、不是语法的一部分：解析器额外接受一条`error ';'`语句以便在语法错误后重新同步；它还保留了一条已移除的`import "string";`拼写，作为报告该移除的仅诊断用产生式。

## 2.2 编译单元

```ebnf
CompileUnit     = ImportList UsingList TopMemberList ;
ImportList      = { "import" ImportTail ";" } ;
ImportTail      = ImportPath [ "." "*" ] ;
ImportPath      = <identifier> { "." <identifier> } ;
UsingList       = { Using } ;
Using           = "using" NameExpr ";"
                | "using" NameExpr "=" Type ";" ;
TopMemberList   = { TopItem } ;
TopItem         = NamespaceMember | TopModuleVar | Statement
                | "@" "invariant" "(" Expression ")" { "@" "invariant" "(" Expression ")" } ClassDecl
                | [ Contracts ] ( TopBareFunc | TopModFunc ) ;
Contracts       = "@" ( "requires" | "ensures" | "decreases" ) "(" Expression ")"
                  [ Contracts ] ;
TopBareFunc     = TopBareHeader Paragraph
                | "func" TopBareHeader ";"
                | TopGenericBareHeader Paragraph
                | "func" TopGenericBareHeader ";" ;
TopBareHeader   = ( HeadType | "void" ) <identifier> "(" [ FormalParamList ] ")" ;
TopGenericBareHeader = ( HeadType | "void" ) <identifier> TypeParams
                       "(" [ FormalParamList ] ")" ;
TopModFunc      = TopModHeader FunctionBodyOrSemi
                | TopGenericModHeader FunctionBodyOrSemi ;
TopModHeader    = ( AccessType [ NodeFlags ] | NodeFlags )
                  ( HeadType | "void" ) <identifier> "(" [ FormalParamList ] ")" ;
TopGenericModHeader = ( AccessType [ NodeFlags ] | NodeFlags )
                      ( HeadType | "void" ) <identifier> TypeParams
                      "(" [ FormalParamList ] ")" ;
TopModuleVar    = [ AccessType ] [ NodeFlags ] HeadType <identifier>
                  [ "=" Expression ] ";"
                | "static" [ "const" ] HeadType <identifier>
                  [ "=" Expression ] ";"
                | "const" HeadType <identifier> [ "=" Expression ] ";" ;
```

顶层函数不带访问修饰符且不带标志时即为*裸函数*（第7章）；`TopModHeader`要求二者至少居其一，这正是区分两种形式的判据。两个泛型变体在函数名与形参表之间带类型参数表（`TypeParams`，与泛型类的声明一致），声明泛型自由函数。表中每个参数可在名字后携带一个内联约束（`T: number`、`T: Pred`）；该位接受的拼写由`TypeConstraint`（§2.4）定义。

写在文件作用域的变量声明是*模块变量*（§3.1）：其编译单元的顶层成员，而非语句。访问修饰符可选；`static`修饰符被接受且冗余——它指称同一份单元所属的存储——`const`加上常量约束（§6.1）。关键字顺序固定：`static const T x = e;`被接受，`const static`是语法错误。`native`与`virtual`标志在模块变量上被拒绝：`The "native" modifier is not allowed on module variables.`，同一句把名字换成`virtual`。`&`声明符、定长声明符与逗号分隔的多声明符表没有模块变量形式：写在文件作用域时它们仍是语句（§2.5），进脚本体（§3.2）。

在文件作用域，`T item(obj.x);`中的首个实参`obj.x`也可以作为形参类型的开头。请写成`T item = T(obj.x);`明确表示调用。下面的规则只描述用于错误诊断的前缀，不属于可接受的语法。

```ebnf
RejectedFormal  = QualifiedType | IdentifierExpr "<" Type ;
```

## 2.3 类型与类型实参

```ebnf
Type            = ( NameExpr | QualifiedType
                  | IdentifierExpr "<" TypeArgs TypeClose
                  | "func" "<" FuncTypeArgs TypeClose )
                  { "[]" | "[,,]" } ;
TypeArgs        = TypeList | "void" | "void" "," TypeList ;
TypeList        = TypeArg { "," TypeArg } ;
TypeArg         = Type ;
FuncTypeArgs    = FuncTypeList | "void" | "void" "," FuncTypeList ;
FuncTypeList    = FuncTypeArg { "," FuncTypeArg } ;
FuncTypeArg     = Type | Type "&" ;
TypeRef         = Type [ "&" ] ;
TypeName        = NameExpr | QualifiedType ;
NameExpr        = IdentifierExpr ;
QualifiedType   = NameExpr "." <identifier> { "." <identifier> } ;
NameList        = ImplementsName { "," ImplementsName } ;
ImplementsName  = TypeName | TypeName "<" TypeList ">" ;
BaseName        = TypeName | TypeName "<" TypeList ">" ;
HeadType        = ( IdentifierExpr [ "<" TypeArgs ">" ]
                  | "func" "<" FuncTypeArgs TypeClose | MemberExpr )
                  { "[]" | "[,,]" } ;
```

`TypeArgs`允许`void`作为第一个类型实参（泛型类型的无结果形式），也允许`void`后接其余实参；哪些泛型类型接受哪些形式由第4章定义。`HeadType`是局部声明中可用的类型拼写形式；它与`Type`的唯一区别是允许以`MemberExpr`为基础（经由成员表达式到达的限定名）。

`FuncTypeArgs`是`TypeArgs`的函数类型孪生：它的实参允许`&`标记（§4.7.9）——`func<int, int&>`。普通泛型实参保持`TypeArg`，不接受`&`：`List<int&>`是语法错误（§4.12.5）。`TypeRef`是`Type`带`&`的形式，用于声明处命名类型的位：形参、方法返回类型、`foreach`头与局部声明（§4.7.9）。

在嵌套类型`Box<Box<int>>`中，每个`>`结束一个类型实参表。在表达式`x >> 1`中，两个相邻的字符表示右移。

## 2.4 声明

```ebnf
NamespaceMember = EnumDecl | StructDecl | ClassDecl | InterfaceDecl ;
AccessType      = "private" | "protected" | "public" ;
NodeFlag        = "const" | "static" | "virtual" | "native" | "override" ;
NodeFlags       = NodeFlag { NodeFlag } ;

ClassDecl       = [ AccessType ] "class" <identifier> TypeParamsOpt
                  ClassInheritOpt ImplementsOpt "{" ClassMemberList "}" ;
TypeParamsOpt   = [ TypeParams ] ;
TypeParams      = "<" TypeParam { "," TypeParam } TypeClose ;
TypeClose       = ">" ;
TypeParam       = <identifier> ConstraintOpt ;
ConstraintOpt   = [ ":" TypeConstraintList ] ;
TypeConstraintList = TypeConstraint { "&" TypeConstraint } ;
TypeConstraint  = "number" | "ordered" | ConstraintName ;
ConstraintName  = TypeName | TypeName "<" TypeList ">" ;
ClassInheritOpt = [ ":" BaseName ] ;
ImplementsOpt   = [ "implements" NameList ] ;
ClassMemberList = ClassMember { ClassMember } ;
ClassMember     = [ Contracts ] RawClassMember ;
RawClassMember  = [ AccessType ]
                  ( [ NodeFlags ] MethodDecl | FieldDecl ) ;
MethodDecl      = [ TypeRef | "void" ] <identifier>
                  "(" [ FormalParamList ] ")" FunctionBodyOrSemi ;
FieldDecl       = Type <identifier> [ "=" Expression ] ";" ;

StructDecl      = [ AccessType ] "struct" <identifier> TypeParamsOpt
                  "{" StructMemberList "}" ;
StructMemberList = StructMember { StructMember } ;
StructMember    = StructField | StructCtor ;
StructField     = [ AccessType ] Type <identifier> [ "=" Expression ] ";" ;
StructCtor      = [ AccessType ] [ NodeFlags ] <identifier>
                  "(" [ FormalParamList ] ")" FunctionBodyOrSemi ;

InterfaceDecl   = [ AccessType ] "interface" <identifier> TypeParamsOpt
                  "{" [ InterfaceMemberList ] "}" ;
InterfaceMemberList = InterfaceMember { InterfaceMember } ;
InterfaceMember = [ Contracts ] RawInterfaceMember ;
RawInterfaceMember= [ AccessType ] [ NodeFlags ]
                  ( ( Type | "void" ) <identifier>
                    "(" [ FormalParamList ] ")" FunctionBodyOrSemi
                  | ConstDecl ) ;
ConstDecl       = Type <identifier> [ "=" Expression ] ";" ;

EnumDecl        = [ AccessType ] "enum" <identifier> "{" EnumMemberList
                  EnumMethodSection "}" ;
EnumMemberList  = EnumMember { "," EnumMember } ;
EnumMember      = <identifier> [ "=" Expression ] ;
EnumMethodSection = [ ";" [ EnumMethodList ] ] ;
EnumMethodList  = EnumMethod { EnumMethod } ;
EnumMethod      = [ Contracts ] RawEnumMethod ;
RawEnumMethod   = [ AccessType ] ( TypeRef | "void" ) <identifier>
                  "(" [ FormalParamList ] ")" FunctionBodyOrSemi ;

FormalParamList = FormalParam { "," FormalParam } ;
FormalParam     = [ NodeFlags ]
                  TypeRef <identifier> [ "=" Expression ] ;
FunctionBodyOrSemi = Paragraph | ";" ;
```

`class`体要求至少一个成员；`interface`体可以为空。顶层类型声明可带访问修饰符，与顶层函数一致（§7.1）。不带返回类型的方法声明命名一个构造器（§4.8.6）。

## 2.5 语句

```ebnf
Statement       = ";" | ReturnStmt | InvokeStmt | LocalDeclStmt
                | AssignStmt | CompoundAssignStmt | AssertStmt
                | SubscriptAssignStmt | IfStmt | WhileStmt | DoStmt
                | ForStmt | ForeachStmt | SwitchStmt | BreakStmt
                | ContinueStmt | TryStmt | ThrowStmt | DeferStmt
                | SuperCallStmt
                | Paragraph ;
StatementList   = { Statement | "@" "assert" "(" Expression ")" ";"
                  | LoopClauses WhileStmt } ;
LoopClauses     = "@" "invariant" "(" Expression ")"
                  { "@" "invariant" "(" Expression ")" }
                  [ "@" "decreases" "(" Expression ")" ] ;
Paragraph       = "{" StatementList "}" ;

LocalDeclStmt   = HeadType [ "&" ] LocalDeclList ";"
                | "const" HeadType LocalDeclList ";"
                | DeclLocalConst
                | "static" HeadType LocalDeclList ";"
                | "static" "const" HeadType LocalDeclList ";" ;
DeclLocalConst  = "const" HeadType "&" LocalDeclList ";" ;
LocalDeclList   = LocalDecl { "," LocalDecl } ;
LocalDecl       = <identifier>
                  [ "=" Expression | "=" BracedInitExpr
                  | "(" [ ConcreteParamList ] ")"
                  | "[" Expression [ "," ConcreteParamList ] "]"
                    [ "=" Expression | "=" BracedInitExpr ] ] ;

AssignStmt      = ( IdentifierExpr | MemberExpr )
                  "=" ( Expression | BracedInitExpr ) ";" ;
CompoundAssignStmt = ( IdentifierExpr | MemberExpr | SubscriptExpr )
                     CompoundOp Expression ";" ;
CompoundOp      = "+=" | "-=" | "*=" | "/=" | "%=" | "<<=" | ">>=" ;
SubscriptAssignStmt = Expression "[" SubscriptItemList "]"
                      "=" ( Expression | BracedInitExpr ) ";" ;
InvokeStmt      = InvokeExpr ";" | MemberExpr ";" ;
SuperCallStmt   = "super" "(" [ ConcreteParamList ] ")" ";" ;
ReturnStmt      = "return" ( Expression | BracedInitExpr ) ";"
                | "return" ";" ;

IfStmt          = "if" "(" Expression ")" Statement
                  [ "else" Statement ] ;
WhileStmt       = "while" "(" Expression ")" Statement ;
DoStmt          = "do" Statement "while" "(" Expression ")" ";" ;
ForStmt         = "for" "(" InitFor ";" Expression ";" FiniFor ")" Statement ;
InitFor         = ε | Type LocalDeclList | InvokeExpr
                | IdentifierExpr "=" Expression ;
FiniFor         = ε | InvokeExpr | IdentifierExpr "=" Expression
                | IdentifierExpr CompoundOp Expression ;
ForeachStmt     = "foreach" "(" TypeRef <identifier> "in"
                  ( Expression | BracedInitExpr ) ")" Statement ;

SwitchStmt      = "switch" "(" Expression ")"
                  "{" CaseClauseList DefaultCase "}" ;
CaseClauseList  = { CaseClause } ;
CaseClause      = "case" CaseLabelList ":" StatementList ;
CaseLabelList   = Expression { "," Expression } ;
DefaultCase     = [ "default" ":" StatementList ] ;

TryStmt         = "try" Statement CatchClauseList FinallyClauseOpt ;
CatchClauseList = { CatchClause } ;
CatchClause     = "catch" "(" CatchTypeList <identifier> ")"
                  WhenClauseOpt Statement ;
CatchTypeList   = Type { "|" Type } ;
WhenClauseOpt   = [ "when" "(" Expression ")" ] ;
FinallyClauseOpt = [ "finally" Statement ] ;
ThrowStmt       = "throw" [ Expression ] ";" ;
DeferStmt       = "defer" Expression ";" ;
AssertStmt      = "assert" "(" Expression ")" ";" ;
BreakStmt       = "break" ";" ;
ContinueStmt    = "continue" ";" ;
```

`for`语句要求给出条件：`for (i = 0; ; i += 1)`是语法错误。`else`归属于最近的外层`if`（§2.7）。局部声明最多带一个前导关键字：静态局部的两种形式是`static T x = e;`与`static const T x = e;`，顺序固定——`const static`是语法错误（§6.1）。`defer`的操作数必须是一个调用，对值或非调用成员访问使用`defer`是编译错误。`catch`头部可用`|`并列多个异常类型，过滤器在类型命中之后执行（§8）。`ε`表示空体。

## 2.6 表达式

```ebnf
Expression      = ParenthesesExpr | MemberExpr | LiteralExpr
                | InvokeExpr | IdentifierExpr | SubscriptExpr
                | "this" | "null"
                | "[" [ InitEntryList ] "]"
                | <identifier> "{" [ InitEntryList ] "}"
                | <identifier> "<" TypeList ">" "{" [ InitEntryList ] "}"
                | Expression BinaryOp Expression
                | UnaryOp Expression
                | Expression "as" TypeName [ "[]" | "[,,]" ]
                | Expression "as" AsGenericTarget
                | Expression "is" ( TypeName | AsGenericTarget )
                  [ "[]" | "[,,]" ]
                | QualifiedGenericReceiver "(" [ ConcreteParamList ] ")"
                | StringExpr
                | "func" "<" FuncTypeList ">" "(" [ ConcreteParamList ] ")" ;
BinaryOp        = "+" | "-" | "*" | "/" | "%"
                | "<" | "<=" | ">" | ">=" | "<<" | ">>"
                | "==" | "!=" | "&" | "^" | "|" | "&&" | "||" ;
UnaryOp         = "-" | "+" | "!" | "~" ;
AsGenericTarget = IdentifierExpr "<" TypeList ">" [ "[]" | "[,,]" ] ;
QualifiedGenericReceiver = IdentifierExpr "<" TypeList ">" ;

ParenthesesExpr = ParenPrefix | LambdaExpr ;
ParenPrefix     = "(" [ InnerList ] ")" ;
InnerList       = InnerListElem { "," InnerListElem } ;
InnerListElem   = Expression | ParenHeadType <identifier> ;
LambdaExpr      = ParenPrefix "->" ( Expression | Paragraph ) ;
ParenHeadType   = ( IdentifierExpr [ "<" TypeArgs ">" ]
                  | "func" "<" FuncTypeArgs TypeClose | MemberExpr )
                  { "[]" | "[,,]" } ;
LiteralExpr     = <int-literal> | <long-literal> | <ulong-literal>
                | <float-literal> | <double-literal>
                | <char-literal> | <string-literal>
                | "true" | "false" ;
StringExpr      = <string-literal> | InterpBody <interpolation-end> ;
InterpBody      = ( <string-piece> | "${" Expression "}" )
                  { <string-piece> | "${" Expression "}" | "${" "}" } ;
IdentifierExpr  = <identifier> | TypeKeyword ;
TypeKeyword     = "int" | "byte" | "ubyte" | "short" | "ushort"
                | "uint" | "long" | "ulong" | "float" | "double"
                | "string" | "bool" | "char" ;
MemberExpr      = Expression "." ( InvokeExpr | IdentifierExpr )
                | QualifiedGenericReceiver "." ( InvokeExpr | IdentifierExpr ) ;
InvokeExpr      = <identifier> "(" [ ConcreteParamList ] ")" ;
SubscriptExpr   = Expression "[" SubscriptItemList "]" ;
SubscriptItemList = SubscriptItem { "," SubscriptItem } ;
SubscriptItem   = Expression | SliceItem ;
SliceItem       = SliceHead ":" SliceStop SliceStepOpt ;
SliceHead       = [ Expression ] ;
SliceStop       = [ Expression ] ;
SliceStepOpt    = [ ":" SliceStep ] ;
SliceStep       = [ Expression ] ;

BracedInitExpr  = "{" InitEntries "}" ;
InitEntries     = [ InitEntryList ] ;
InitEntryList   = InitEntry { "," InitEntry } ;
InitEntry       = Expression [ ":" ( Expression | BracedInitExpr ) ]
                | BracedInitExpr ;

ConcreteParamList = ConcreteParam { "," ConcreteParam } ;
ConcreteParam   = <identifier> "=" ( Expression | BracedInitExpr )
                | Expression | BracedInitExpr ;
RetiredInitArg     = ConcreteParam | QualifiedType ;
RetiredInitArgList = RetiredInitArg { "," RetiredInitArg } ;
```

`IdentifierExpr`容纳基本类型关键字，使类型名可以出现在期望表达式头部的位置（静态风格的成员访问与类型实参头部）。`func<...>(...)`形式是函数值表达式（第7章）。`AsGenericTarget`是泛型`as`目标，即`e as Box<int>`及其数组后缀形式`e as Box<int>[]`；内建模板与用户声明模板同样适用。`QualifiedGenericReceiver`是表达式位的显式实例化拼写——`Pair<int, string>.sig()`与`Hold<int>(5)`（§4.12.2，§4.12.3）。在表达式位，`<`是否开启拼写按形状规则判定，不做大小写检验也不查名字表：成对尖括号段在`.`或`(`之前闭合时保持拼写解读，标识符后其余的`<`一律按比较解读。因此`a < b > c`这类比较链保持比较解读，而实参为比较运算的调用可能与形状相撞——`both(a < b, c > (d))`会被读成拼写`a<b, c>(d)`。此时编译器具名指出碰撞而非笼统的`Cannot resolve the type`错误：头部名字解析为值时，诊断说明这一点并给出加括号形式`f((a < b), (c > d))`；头部名字解析为函数时，诊断说明调用不携带类型实参拼写；名字解析为不接收类型实参的类型时，诊断说明该类型不是泛型。接收者名字的解析与裸模板名一致。

括号组与lambda参数表共用一个前缀。括号内的记号先按表达式列表读取；闭括号后出现`->`即确认参数解读，同一前缀成为lambda——`(x, y) -> x + y`——其余后随记号保持组解读。组必须恰好携带一个表达式：空组、类型标注、多元素组各有一条具名诊断。参数表中每个元素必须是裸名字（`x`）或带类型的名字（`int x`、`int& x`）；任何其他表达式形状——`1`、`x.y`、`f()`、比较链`T<int> x`——都会被作为无效参数表拒绝，且元素不能带默认值（语言没有赋值表达式可用来书写）。参数表的类型头保留HeadType的拼写，泛型拼写保留给内建模板名（List、Dict、Array、Channel、Future、func）与**用户声明的单层泛型头**：用户泛型名在组内随`<`先按比较链解读，箭头确认参数解读后由折叠通道重建为泛型类型头——`(Box<int> b) -> b.get()`是合法的lambda参数注解。嵌套的用户泛型头（`Pair<Box<int>, string> p -> ...`）仍是无效参数表：扫描器的闭尖括号深度识别只对内建模板名武装，用户名的`>>`按移位运算符解读，重建通道没有可解析的形状。lambda自身的`<T>`式类型参数不在文法之内——lambda没有自己的类型参数表。lambda的语义——期望类型、捕获与错误清单——见§7.4。

## 2.7 运算符优先级

运算符按下列分组结合，从最高优先级到最低；组内适用所列的结合性。

| 优先级 | 运算符 | 结合性 |
|---|---|---|
| 调用、下标、成员 | `( )` `[ ]` `.` | 左结合；调用`( )`不可结合 |
| 转换 | `as` | 左结合 |
| 一元 | `!` `-` `+` `~` | 右结合 |
| 乘性 | `*` `/` `%` | 左结合 |
| 加性 | `+` `-` | 左结合 |
| 移位 | `<<` `>>` | 左结合 |
| 关系 | `<` `<=` `>` `>=` | 左结合 |
| 相等 | `==` `!=` | 左结合 |
| 位与 | `&` | 左结合 |
| 位异或 | `^` | 左结合 |
| 位或 | `\|` | 左结合 |
| 逻辑与 | `&&` | 左结合 |
| 逻辑或 | `\|\|` | 左结合 |

复合赋值是语句而非表达式：其右操作数是一个完整的`Expression`，因此复合赋值不嵌套。`if`的`else`绑定到最近的、尚无`else`的外层`if`。
