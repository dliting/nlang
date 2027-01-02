# 2. Syntax

## 2.1 Notation

The grammar is written in extended Backus–Naur form (EBNF). A
definition has the shape `name = body ;`. In a body:

- `|` separates alternatives;
- `[ x ]` makes `x` optional (zero or one);
- `{ x }` repeats `x` zero or more times;
- `( x | y )` groups and separates alternatives inside a body.

A terminal is written in double quotes with its exact lexeme, such
as `"if"` or `"+"`. A token class is written in angle brackets:
`<identifier>` (§1.3) and the literal tokens `<int-literal>`,
`<long-literal>`, `<ulong-literal>`, `<float-literal>`,
`<double-literal>`, `<char-literal>` and `<string-literal>` (§1.5).
The array type suffixes `"[]"` and `"[,,]"` are single tokens; the
second stands for one token with any number of commas from one
(§1.6). A `"<"` in a type-argument position is the type-argument
bracket, not the comparison operator (§1.6).

The start symbol is `CompileUnit`. Every definition below is a
language production; two parser-recovery details are informative and
not part of the grammar: the parser additionally accepts an `error
';'` statement to resynchronize after a syntax error, and it keeps a
removed `import "string";` spelling as a diagnostic-only production
that reports the removal.

## 2.2 Compilation Units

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

A top-level function is *bare* when it carries no access modifier and
no flags (chapter 7); `TopModHeader` requires at least one of the
two, which is what separates the two forms. The two generic variants
carry a type-parameter list (`TypeParams`, the declaration shape
a generic class uses) between the function name and the formal list,
declaring a generic free function. Each parameter in the list may
carry one inline constraint after its name (`T: number`, `T: Pred`);
`TypeConstraint` (§2.4) defines the spellings the position accepts.

A variable declaration written at file scope is a *module variable*
(§3.1): a top-level member of its compilation unit, not a statement.
The access-qualified modifier is optional; the `static` modifier is
accepted and redundant — it names the same unit-owned storage — and
`const` adds the constant constraint (§6.1). The keyword order is
fixed: `static const T x = e;` is accepted, `const static` is a
syntax error. The `native` and `virtual` flags are rejected on a
module variable: `The "native" modifier is not allowed on module
variables.`, the same sentence naming `virtual`. A `&` declarator,
a sized declarator and a comma-separated multi-declarator list have
no module-variable form: written at file scope they remain
statements (§2.5) and join the script body (§3.2).

At file scope, a first argument such as `obj.x` in `T item(obj.x);` can also begin a parameter type. Use `T item = T(obj.x);` to make the call explicit. The following rule describes a rejected prefix for diagnostics only. It does not extend the accepted syntax.

```ebnf
RejectedFormal  = QualifiedType | IdentifierExpr "<" Type ;
```

## 2.3 Types and Type Arguments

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

`TypeArgs` allows `void` as the first type argument (the result-less
form of a generic type) and `void` followed by the remaining
arguments; chapter 4 defines which generic types accept which forms.
`HeadType` is the type spelling usable in a local declaration; it
differs from `Type` only in admitting a `MemberExpr` base (a
qualified name reached through a member expression).

`FuncTypeArgs` is the `func`-type twin of `TypeArgs`: its arguments
admit the `&` marker (§4.7.9) — `func<int, int&>`. Plain generic
arguments keep `TypeArg`, which admits no `&`: `List<int&>` is a
syntax error (§4.12.5). `TypeRef` is the `&`-bearing form of `Type`
used where a declaration names a type: formal parameters, method
return types, `foreach` heads and local declarations (§4.7.9).

In a nested type such as `Box<Box<int>>`, each `>` closes one list. In `x >> 1`, the adjacent characters form a right shift.

## 2.4 Declarations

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

A `class` body requires at least one member; an `interface` body may
be empty. Each top-level type declaration may carry an access
modifier, like a top-level function (§7.1). A method declaration
with no return type names a constructor (§4.8.6).

## 2.5 Statements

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

The `for` statement requires its condition: `for (i = 0; ; i += 1)`
is a syntax error. An `else` belongs to the nearest enclosing `if`
(§2.7). A local declaration takes at most one leading keyword: the
static-local forms are `static T x = e;` and `static const T x = e;`
in that fixed order — `const static` is a syntax error (§6.1).
Only a call can be deferred: `defer` on a value or a non-call member
access is a compile error. A `catch` head may list several exception
types separated by `|`, and its filter runs after the type match (§8).
`ε` denotes the empty body.

## 2.6 Expressions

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

`IdentifierExpr` admits the primitive type keywords so that a type
name can appear where an expression head is expected (static-style
member access and type-argument heads). The `func<...>(...)` form is
a function value expression (chapter 7). `AsGenericTarget` is the
generic `as` target — `e as Box<int>` and its array-suffixed form
`e as Box<int>[]`; it covers built-in and user-declared templates
alike. `QualifiedGenericReceiver` is the explicit instantiation
spelling in expression position — `Pair<int, string>.sig()` and
`Hold<int>(5)` (§4.12.2, §4.12.3). In expression position, whether
`<` opens a spelling is decided by a shape rule, with no case test
and no name lookup: a balanced angle-bracket run closing right
before `.` or `(` keeps its spelling reading, and every other `<`
after an identifier is comparison. So comparison chains such as
`a < b > c` keep their comparison reading, and a call whose
arguments are comparisons can collide with the shape — `both(a < b,
c > (d))` reads as the spelling `a<b, c>(d)`. The compiler names
that collision instead of reporting a bare cannot-resolve error:
when the head names a value, the diagnostic says so and shows the
parenthesized form `f((a < b), (c > d))`; when it names a function,
the diagnostic says a call carries no type-argument spelling; when
it names a type that takes no type arguments, the diagnostic says
the type is not generic. The receiver name resolves like a bare
template name.

A parenthesized group and a lambda parameter list share one prefix.
The tokens inside `( )` are first read as an expression list; a `->`
after the closing parenthesis confirms the parameter reading and the
same prefix becomes a lambda — `(x, y) -> x + y` — while any other
follower keeps the group reading. A group must carry exactly one
expression: an empty group, a type annotation, and a multi-item group
are each named by a diagnostic. In a parameter list every item must be
a bare name (`x`) or a typed name (`int x`, `int& x`); any other
expression shape — `1`, `x.y`, `f()`, or the comparison chain
`T<int> x` — is rejected as an invalid parameter list, and no item can
carry a default value (there is no assignment expression to write one
with). A parameter-list type head keeps the HeadType spellings, with
the generic spelling reserved to the built-in template names (List,
Dict, Array, Channel, Future, func) and to **single-level
user-generic heads**: inside a group a user template name followed
by `<` first reads as a comparison chain, and once the arrow
confirms the parameter reading, the fold channel rebuilds it as a
generic type head — `(Box<int> b) -> b.get()` is a legal lambda
parameter annotation. A nested user-generic head
(`Pair<Box<int>, string> p -> ...`) stays an invalid parameter list:
the scanner arms the glued-closer depth only for built-in template
names, a user name's `>>` reads as the shift operator, and the
reinterpretation channel has no parseable shape. The lambda's own
`<T>`-style type parameters are not part of the grammar — a lambda
has no type-parameter table of its own. The lambda's semantics —
expected type, capture and the error list — are §7.4.

## 2.7 Operator Precedence

Operators bind in the following groups, from highest precedence to
lowest; within a group the listed associativity applies.

| Precedence | Operators | Associativity |
|---|---|---|
| call, subscript, member | `( )` `[ ]` `.` | left; the call `( )` non-associative |
| cast | `as` | left |
| unary | `!` `-` `+` `~` | right |
| multiplicative | `*` `/` `%` | left |
| additive | `+` `-` | left |
| shift | `<<` `>>` | left |
| relational | `<` `<=` `>` `>=` | left |
| equality | `==` `!=` | left |
| bitwise AND | `&` | left |
| bitwise XOR | `^` | left |
| bitwise OR | `\|` | left |
| logical AND | `&&` | left |
| logical OR | `\|\|` | left |

Compound assignment is a statement, not an expression: its right
operand is a complete `Expression`, so compound assignments do not
nest. The `else` of an `if` binds to the nearest enclosing `if` that
has no `else` yet.
