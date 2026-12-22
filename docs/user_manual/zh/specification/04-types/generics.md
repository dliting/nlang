> 译文仅供参考，以英文规范为准（informative translation; the English specification is normative）。

# 4.12 泛型

## 4.12.1 泛型类与实例化

用*类型参数*声明的类——`class Box<T> { ... }`、`class Pair<K, V> { ... }`——是*泛型类*。使用泛型类时在名字后的尖括号里给出*类型实参*：`Box<int>`、`Pair<string, int>`。标准库的容器就是泛型类：`List<T>`、`Dict<K, V>`与`Set<T>`是预置名字，无需导入即可见（§4.12.6）；`Channel<T>`（`concurrent`包）与`Future<T>`（`thread`包）的用法相同。

每个实例化都是一个不同的类型（§4.1）：`List<int>`与`List<string>`不同且互不兼容，`Dict<string, int>`与`Dict<string, long>`亦然。调用按替换后的签名检查：`nums`声明为`List<int>`时，`nums.add("wrong")`是编译期错误。

实例化还能充当基类：`class Sub : Box<int>`把基类钉死为一个具体实例化，`class Wrap<T> : Box<T>`让它随自身的类型参数实例化——继承成员按代入后的实参出现，规则见§4.8.5。

泛型实例就是普通的类实例：引用类型的值，默认值`null`，可赋值给`Object`（§4.8，§4.11）。

*资料性：*泛型类作为一条模板行只编译一次，所有实例化共享它。容器元素统一以引用形式存储，标量基本类型元素在存入时装箱（§4.11.3）；垃圾回收把容器元素作为附加根追踪。

## 4.12.2 声明泛型类

类型参数写在类名后的尖括号里（§2.4），并在一切可出现类型的位处充当普通类型：字段、形参、返回值与局部类型。成员像其他类一样携带体——方法与构造器针对类型参数只编译一次。泛型类的每个方法必须是`native`或带有方法体。成员名不得与类型参数同名。每张类型参数表至多声明127个类型参数（§4.12.13），该上限覆盖类、接口、方法与自由函数的每一张表。

```nlang
class Pair<K, V> {
    public K key;
    public V value;
    public Pair(K k, V v) {
        this.key = k;
        this.value = v;
    }
    V get() { return this.value; }
}
```

类型是裸类型参数的字段不能携带初始化器：声明语境里类型参数没有具体种类，初始化器无法对照实例化核对；构造器可以为其赋值。具体类型的字段可以像任何字段一样携带初始化器（§4.8.3）。同理，类型是裸类型参数的形参不能携带默认值（§7.2）。从未赋值的类型参数字段读作实例化时所用类型实参的默认值——与`default(T)`同一张表（§3.2）：整型实参读`0`，`string`实参读`""`，枚举实参读其底层零值，结构体实参读一份零记录（各字段为各自类型的默认值，私有拷贝），类、接口与数组实参读`null`。

类型参数可以在类型位充当数组元素类型——`T[]`是合法的字段类型——但针对类型参数的数组创建被拒绝：元素种类要到实例化时才已知（§4.10.2）。

类型参数的形参可以携带`&`与`const`标记：`T&`形参的语义随实例化绑定的实参种类而定（§4.7.9）。绑定按槽拷贝的种类——标量、`string`、枚举、结构体——时是真别名，通过形参的写直达调用方；绑定恒等种类——类、接口、数组——时`&`是等价记号（§4.7.9），对形参整体的赋值只改写局部形参，经形参的成员访问仍作用于调用方的对象。实例化点因此对每个绑定恒等种类的非`const` `T&`形参发出警告（`the T& formal of "set" binds an identity type; writes through it reach only the local formal.`）。`const T&`形参只读（§7.2）：没有可分岔的写，恒等绑定时同样不警告。泛型自由函数的`T&`形参遵从同一规则（§4.12.10）。

判等运算符对类型参数操作数是合法的：`==`与`!=`作用于`T`与`T`、`T`与`null`（两个方向）时，方法体在运行期读取接收者对象携带的实例化信息，按实例化时的实参种类分派——标量按内联值比较，`string`按内容，结构体按字段值，类与数组按恒等，枚举按内联值。`null`一侧按解析出的种类做引用域判空（标量实参的值永不为`null`）。拼接与打印同样按实参种类转换：`"v=" + item`与`item + "!"`两序都把`T`值经其实际种类的字符串形态（标量渲染、字符串本身、结构体的`<struct>`、类的虚`toString`、枚举的数值、数组的格式遍历）并入结果，`print`直印同理。其余依赖种类的运算符——关系与算术——维持编译期拒绝，报`operator '...' cannot be applied to a type parameter: the operand kind is not known until the instantiation.`。转型能换回具体种类：已知实例化时`item as string == "a"`重新按内容比较。`T`值的存储、传参与返回不依赖种类，保持合法。

上述分派都在方法或构造器体内进行——实例体内读取的实例化信息来自接收者对象（`this`）。`static`体内没有接收者，其实例化上下文改由调用点提供：经裸类名的调用从实参推断类型实参——每个类型参数都要有供给实参——经显式实例化拼写的调用则直接钉死：`Pair<int, string>.sig()`。上下文就位后，判等、拼接、打印、`as`转型与`typeName`在`static`体内与实例体内完全一致地工作（§4.12.9）。

```nlang
class Pair<K, V> {
    public static string sig() {
        return typeName(K) + "," + typeName(V);
    }
    public static K firstOf(K k, V v) {
        return k;
    }
}
int main() {
    if (Pair<int, string>.sig() == "int,string"
            && Pair.firstOf(4, "x") == 4) {   // firstOf从实参推断
        return 2;
    }
    return 1;
}
```

让某个类型参数没有供给实参的调用是编译期错误，错误信息点名修法（`cannot infer type argument for "K, V" in "Pair.eq(...)"; spell the instantiation: Pair<K, V>(...)`）。泛型类的函数可以引用为`func`值——经实例化拼写（`func<int> f = Box<int>.tag;`），或当签名提及每个类型参数时经裸名由期望类型供给实参（`func<int> f = Box.pick;`，规则见§7.4）——该值指代这一个实例化（§4.12.9）。受约束的类型参数在这条通道上同样设门：违例的绑定在引用处被拒，与调用处一致。

*资料性：*泛型成员上的默认实参只在常量表达式形态下随实例化携带——字面量、常量之上的运算符树，或对常量、形参、字段、枚举成员的引用。其他形态——调用表达式或转换——不被携带：经实例化的调用省略这类实参时按缺少实参报错。

## 4.12.3 构造

泛型实例经裸模板名的构造器调用创建，实例化取自声明的目标类型：

```nlang
class Box<T> {
    T value;
    public Box(T v) { this.value = v; }
    public T get() { return this.value; }
}

int main() {
    Box<int> b = Box(7);    // 实例化取自声明的类型
    return b.get();
}
```

裸名本身不携带类型实参：实例化从声明的目标——被初始化的声明、赋值目标或形参类型——读出。没有声明目标的裸名构造器调用是编译期错误（`generic class "Box" cannot be constructed by bare name`）。没有声明构造器的泛型类同样接受零参形态：`Cell<char> cc = Cell();`。

显式实例化拼写无需声明目标即可构造——拼写的类型实参在调用点钉死实例化：`Box<int> b = Box<int>(7);`。限定目标同样以该形态构造导入的模板（`boxlib.Box<int>(5)`，§4.12.8）。两种形态共用一条构造路径；构造出的对象同样携带实例化信息（§4.12.9）。

容器还经初始化器形态构造：`List<int> nums = {};`与`List<int> seed = List();`等价，方括号字面量`[1, 2, 3]`按字面量装满列表（见[集合初始化器](../05-expressions/initializers.md)）。

## 4.12.4 嵌套与自引用

类型实参本身可以是实例化：`Box<Box<int>>`、`List<List<int>>`、`Dict<string, List<int>>`。类型实参表内的`>>`拆成两个`>`记号；表外`>>`仍是右移运算符（第5章）。

泛型类可以用相同的类型实参引用自身——`class Node<T> { public Node<T> next; }`——两个泛型类也可以同样互相引用。字段类型嵌套了所声明类的一个新实例化时被拒绝：`class A<T> { public A<A<T>> next; }`报实例化深度错误。

*资料性：*实例化嵌套至多展开16层；超过上限报`The generic instantiation depth exceeds the limit of 16 nested instantiations.`

## 4.12.5 类型实参

类型实参可以是标量基本类型、`string`、枚举、类类型、接口类型、结构体类型、数组类型、函数类型，或另一个泛型实例化。`void`类型实参是编译期错误（§7.4）。类型实参不携带`&`标记：`List<int&>`是语法错误——引用不能被存储为元素（§4.7.9）；带`&`形参的函数类型同样进不了实参位——`Caster<func<int, int&>>`是编译期错误（`a type argument of "Caster" cannot contain a reference parameter.`）。`&`拼写只出现在直接声明的函数类型里（§7.4）。

函数类型实参被接受：函数值与类值同样是一枚堆句柄，赋值、传参与字段存储搬运的都是引用（§4.4）。结构体类型实参也被接受——构造函数形参、局部绑定与`foreach`循环变量各自建立新记录并从源拷贝，字段存储与字段间搬运按§4.7.4原位更新，字段的值槽位持有一份私有副本。内建容器同样接受结构体类型实参（`Dict`与`Set`中的结构体键按字段值比较，§12.2、§12.3）。

数组类型实参——`List<int[]>`——把数组值作为裸引用存储；基本类型装箱规则不适用于它们。方括号拼写与泛型拼写是同一类型（§4.10.1），`List<Array<int>>`与`List<int[]>`是一类型两写法。经`get`或下标取出的元素保留其数组类型，因此`foreach (int[] row in grid)`可直接迭代它们（第6章）。`indexOf`与`contains`按句柄恒等比较数组元素。锯齿类型实参（`List<int[][]>`）与其他锯齿声明一样被拒绝（§4.10.1）——泛型服装下的同一锯齿形状同样如此：`Array<Array<int>>`就是`int[][]`，无论写在何处都是编译期错误。无标注的`Array<T>`是普通的类型实参：泛型类内的`List<Array<T>>`声明类型参数的数组列表。

实例化在声明位与表达式位的数组形态中都可以充当元素类型：声明位`List<int> arr[2];`；表达式位`List<int>[2]`创建一个长度为2的`List<int>`元素数组，任意秩皆可——`List<int>[1, 2]`创建秩2数组——限定导入头同样适用——`lib.Box<int>[2]`（§4.10.2）。类型别名可以命名一个实例化（§3.4）：`using IL = List<int>;`之后，`IL`既作类型也用作构造目标。

## 4.12.6 内建容器List、Dict与Set

`List<T>`是可增长、有序、可按索引访问的`T`类型元素集合，`Dict<K, V>`是把`K`类型的键映射到`V`类型值的关联数组，`Set<T>`是不重复元素的集合——元素的判等随`Dict`的键规则（§12.2），它由预置包以源码形态写出，方法转发到一张`Dict`键表（§12.3）。三者都是预置名字，无需导入即可见（§3.9.4），也都是普通的泛型类：每个实例化都是相异的类型（§4.12.1），构造遵循§4.12.3，类型实参遵循§4.12.5。

方法面——每个方法的签名、效果与失败行为，元素与键的区分种类的相等性匹配，`Dict`键的插入序，以及以`Object`实例化时混装不同类型的值——由[第12章 集合](../library/12-collections.md)定义。

## 4.12.7 下标语法糖

`List`上的`li[i]`与`Dict`上的`d[k]`是`get`/`set`方法之上的语法糖，下标赋值是`set`之上的语法糖：

```nlang
List<int> li = {};
li.add(2);
li.add(5);
int v = li[1];          // == li.get(1)   -> 5
li[0] = 9;              // == li.set(0, 9)

Dict<string, int> d = {};
d["a"] = 3;             // == d.set("a", 3)
int x = d["a"];         // == d.get("a")  -> 3
```

越界读写与缺失的dict键的抛错行为与方法形式完全一致（§12）。由于编译器会从容器的类型剥出元素类型，下标能与语言其余部分自由组合：

```nlang
List<List<int>> m = ...;
m[0][1] = 47;           // 链式下标写

List<Point> pts = ...;
pts[0].x = 9;           // 经下标接收者的成员写

List<int> arr[2];       // 实例化的数组（声明形式）
arr[0] = {};
arr[0].add(1);
arr[0][1];              // 穿过数组元素的容器下标
```

复合下标赋值（`li[0] += 1`）与数组同一策略（第5章，§4.10.5）。

## 4.12.8 跨编译单元的泛型

在一个编译单元声明的泛型类，在另一个单元导入后完全可用：`import boxlib;`之后，`Box<int>`指代所导入模板的一个实例化，构造、成员调用与类型检查和同单元内完全一致。

```nlang
import boxlib;
int main() {
    Box<int> bi = Box(3);
    return bi.get();
}
```

```nlang boxlib.n
class Box<T> {
    T value;
    public Box(T v) { this.value = v; }
    public T get() { return this.value; }
}
```

被导入的函数递归携带真实的形参与返回类型——实例化、数组类型与嵌套数组都在内——所以导入方的调用点检查与声明单元的调用一致。签名本身也可以指名实例化：形参、返回或字段类型为`Box<int>`（或接口实例化，§4.12.11）的函数把实例化带过单元边界，使用方按实例化后的类型检查，与声明单元一致。泛型自由函数跨单元同样完全可用：导入的签名携带其类型参数，使用方调用点的推断、转发与`typeName`分派与声明单元内完全一致（§4.12.10）。

**限定拼写**直接指名导入的模板：`import boxlib;`之后，`boxlib.Box<int>`在一切类型位可用——字段、形参、返回与局部类型、`as`转型目标、`implements`子句——也在指名类型的表达式位可用：构造（`boxlib.Box<int>(5)`）、实例化上的静态成员访问（`boxlib.Box<int>.tag()`）、带拼写类型实参的泛型函数调用（`boxlib.identity<int>(7)`，§4.12.10）。导入仍是前提：限定拼写指名本文件未导入的模块时，报指名该模块与导入补救措施的编译错误，而非解析失败（`Module 'boxlib' is not imported. Add 'import boxlib;' at the top of this file before using type 'Box'.`）。使用方也可以声明自己的同名模板：此时裸拼写`Box<int>`绑定使用方自己的模板，限定拼写指名导入的那个，两者是不同的类型——一方的值不能转换为另一方（名目恒等，§4.12.9）。

`implements`子句随类一起跨过单元边界：一个单元里声明的类实现某接口——裸接口或实例化接口（§4.12.11）——其编译记录携带该边，使用方持有导入类的实例时，可用`as`转型到导入的接口并经接口值分派，与声明单元内一致（§4.9.4）。

*资料性：*单元同时携带一张模板表——每行是该单元注册的一个实例化（规范拼写与拼接记录）。链接时各单元的行合并；跨单元构造的对象照常携带实例化信息（§4.12.9），判等、转型与`typeName`的行为跨单元一致。

*资料性：*一个模板的所有实例化共享同一条编译产物；每对象的状态存在实例里。对模板成员的绑定方法引用可用：`func<int> f = b.get;`（§7.4）。实例化在运行期不是透明的：每个由实例化构造的对象都携带一份*实例化信息*——模板名与逐实参的种类和规范拼写——供判等分派、转型与`typeName`读取（§4.12.2，§4.12.9）。

## 4.12.9 运行时类型信息与类型参数

`typeName`以类型表达式为实参，返回它的规范拼写字符串。具体类型的拼写编译期折叠——`typeName(int)`是`"int"`，`typeName(int[,])`是`"int[,]"`（秩进括号），内建容器`List`、`Dict`与`Set`保持裸名：`typeName(List<List<int>>)`是`"List<List<int>>"`，`typeName(Set<int>)`是`"Set<int>"`。用户单元的泛型模板拼写带所属包路径前缀（§3.9.3）：在由`demo.n`编译的单元里，`typeName(Box<int>)`是`"demo.Box<int>"`；从包`alib`导入的同名模板拼写为`"alib.Box<int>"`——两个包声明同名模板得到两个不同的拼写，`typeName`、转型与判等一体遵行。含类型参数的形态在运行期经接收者的实例化信息解析：

```nlang
class Box<T> {
    public T value;
    public Box(T v) { this.value = v; }
}
class Hold<T> {
    public string showArg() { return typeName(T); }        // "int" / "demo.Box<int>"
    public string showInner() { return typeName(Box<T>); } // "demo.Box<int>"
    public string showArray() { return typeName(T[]); }    // "int[]" / "demo.Box<int>[]"
}
```

裸`T`读接收者实参的拼写；`T`嵌在实参内（`Box<T>`、`T[]`）按同样的实参逐层组合，含类型参数的数组把元素拼写接上括号对。在`static`体内，运行期形态读取调用点的实例化上下文——由调用的裸名推断或显式拼写填入（§4.12.2）——`typeName(T)`因此与实例体内完全一致地可用。`typeName`是保留字（§2.4）。

方法体内以类型参数为实参构造实例化——`List<T> items = {};`——与具体实例化共用一套构造路径：对象携带的实例化信息在构造点按拼接记录组合（`T`取自接收者实参，数组包装元素拼接记录，嵌套照此递归），之后这个对象的判等、转型与`typeName`行为与写出具体类型的实例完全一致。

`as`转型把类型参数当作目标时——`o as T`——按接收者实参的种类分派到既有转型运行时：装箱标量与`string`拆箱，结构体做行检查，类沿超类链并比较实参自身的实例化，接口沿类链上的implements行检查成员资格并比较接口边的实参，函数逐位比较签名，数组按元素类型，枚举沿整型值。目标不符时抛可捕获的`InvalidCastException`，消息写明目标拼写；`null`操作数穿透。转型区分实例化：`Box<int>`的实例不能转成`Box<string>`，即使两者共享同一模板。已知实例化的转型（`item as string`）不受此节约束，按§5的正常转型规则。

`catch`的类型位不接受泛型实例化——包括类型参数本身：`catch (Box<int> e)`是编译期错误（`catch on a generic instantiation type ... cannot tell instantiations apart`）。异常分派沿模板行匹配，无法区分同一模板的不同实例化，接受拼写会许诺运行期做不到的区分（§8.3）。

*补偿模式：*泛型类不能声明静态字段——其成员属于所有实例化共享的那一份擦除实现——因此需要跨实例存活的按实例化区分的状态，放进一个非泛型辅助类：以拼写为键的字典，泛型类把`typeName(T)`作为键传入。只读取实例化的行为不需要辅助类：`static`方法按调用点上下文分派（§4.12.2），实例方法按接收者分派：

```nlang
class TypeCounter {
    private static Dict<string, int> counts = {};
    public static void bump(string key) {
        if (counts.containsKey(key)) { counts.set(key, counts.get(key) + 1); }
        else { counts.set(key, 1); }
    }
    public static int count(string key) {
        if (counts.containsKey(key)) { return counts.get(key); }
        return 0;
    }
}
class Holder<T> {
    public void note(T item) {
        TypeCounter.bump(typeName(T));   // 每个实例化一个键
    }
}
```

键是`typeName(T)`的规范拼写，因此`Holder<int>`与`Holder<Box<int>>`各占一档。

## 4.12.10 泛型自由函数

顶层函数也可以是泛型的：类型参数写在函数名后的尖括号内，在签名与函数体的任何类型位置——形参、返回与局部类型——指代普通类型。函数体只编译一次，所有调用共享，与泛型类的成员一致。

```nlang
T pick<T>(T a, T b) { return a; }
string tag<T>(T v) { return typeName(T); }

int main() {
    if (pick(3, 7) == 3                     // T = int
            && pick("a", "b") == "a"        // T = string
            && tag(9) == "int") {           // typeName读调用点
        return 1;
    }
    return 0;
}
```

调用可以拼写类型实参：`pick<int>(3, 7)`由拼写直接绑定`T`。拼写个数必须与声明一致——`T wide<T>(T v)`配`wide<int, string>(7)`报`The generic function "wide" expects 1 type argument(s), but got 2.`。非泛型函数落在同一形状下会直接说明（`The function "twice" is not generic: it takes no type arguments.`），同名`func`值则完全不能携带类型实参——该拼写意指泛型函数（`The func value "f" cannot take type arguments: ...`）。拼写是全有或全无：一次调用要么按声明元数拼写全部类型实参，要么一个也不拼、全部从实参推断（不带拼写的`pick(3, 7)`推断`T = int`，是默认形态）。

推断是精确匹配：两个实参给同一类型参数供不同种类不会调和（`conflicting type arguments for T: "Int32" vs "String" (inference is exact match; pass arguments of one type).`）。实参能有什么类型，就能供给什么——标量原语、`string`、枚举、类、接口、结构体、数组类型与嵌套实例化：`rows`与`cols`都声明为`int[]`时，`pick(rows, cols)`推断出`T = int[]`。

lambda实参在第二段进入推断。类型参数之上的`func`形参——`func<T, T>`——在类型参数已知之前无法为其lambda实参定型，所以调用先从非lambda实参（或拼写实参）绑定类型变量，代换进该形参，再让lambda对照代换后的期望函数类型检查：`T runTwice<T>(func<T, T> g, T v)`配调用`runTwice((x) -> x + 1, 20)`时，`T = int`由`20`绑定，lambda在`func<int, int>`下定型。所有来源都无法绑定某个类型变量时——每个实参都是lambda且没有拼写——报指名补救措施的明确诊断，而非lambda错误的级联噪声（`cannot infer the type argument T for the function "runTwice": a deferred argument binds it only through its formal; pass a non-deferred argument or spell the type arguments explicitly.`）。

只在返回类型中出现的类型参数从调用的期望类型推断：`List<T> makeList<T>()`配`List<int> xs = makeList();`时，`T = int`由赋值目标绑定。直接丢弃结果则没有推断来源——调用处报`cannot infer type argument for T: T appears only in the return type; assign the result to a typed target.`。裸类型参数形参不携带默认值，同§4.12.2。

函数体内，类型参数的行为与`static`成员体内完全一致（§4.12.2）：实例化上下文来自调用点，`T`上的判等、拼接、打印、`as`转型与`typeName`按调用推断出的种类分派。编译期拒绝也相同——关系与算术运算符作用于`T`报类型参数错误，而存储、传递与返回`T`值保持合法。

泛型函数可以调用其他泛型函数，转发自己的类型参数；递归合法，`T`类型的结果可作为外层推断的实参参与组合：

```nlang
T head<T>(T a, T b) { return a; }
T twice<T>(T v) { return head(v, v); }    // twice把T转发给head
string label<T>(T v) { return typeName(T); }
// label(twice(9)) == "int"：内层调用先推断，外层在其结果上组合
```

泛型自由函数在期望函数类型处可以引用为`func`值（`func<int, int> h = twice;`）：类型实参从期望的函数类型推断，与泛型类的函数一致（§4.12.2）；族约束与调用点同样设门；该值指代这一个实例化（§7.4）。跨编译单元时，导入的泛型自由函数在导入方完全可用：推断、转发与`typeName`分派经由导入的签名进行，与声明单元内一致；模块限定调用同样接受拼写类型实参——`lib.identity<int>(7)`——规则相同（§4.12.8）。

## 4.12.11 泛型接口

接口可以用泛型类的方式声明类型参数（§4.12.2）：参数写在接口名后的尖括号里，在成员签名中充当普通类型。实例成员仍是抽象签名（§4.9.2），可在参数与返回类型中使用类型参数；静态方法带体，与泛型类的成员一样只对参数编译一次。

```nlang
interface Pair<T, U> {
    public T first(T a, U b);
    public U second(T a, U b);
    public static T echo(T v) { return v; }
}
```

类以实例化形式实现泛型接口：类型实参写在`implements`子句处，固定该类必须满足的契约——每个实例签名都按替换后的类型校验。

```nlang
class Both implements Pair<int, string> {
    public int first(int a, string b) { return a; }
    public string second(int a, string b) { return b; }
}
```

每个实例化都是独立的接口类型（§4.12.1）：一个类可以并排实现`Pair<int, string>`与`Pair<string, int>`，一个实例化的值不能转换为另一个。实参个数必须与声明一致——对`interface Pair<T>`拼写`implements Pair<int, string>`报`The generic interface "Pair" expects 1 type argument(s).`。类漏实现成员时报普通契约诊断，签名是替换后的形状（§4.9.1）。

实例化本身就是类型，在一切类型位可用：`Wrapper<int>`可作字段、形参、返回或局部类型，该类型的值经普通接口模型分派（§4.9.4）。裸模板名不是类型——与泛型类同一条拼写规则，诊断指名接口族：`The interface "Wrapper" is a generic declaration; provide type arguments (like Wrapper<int>) at every use.`。跨编译单元时，implements子句接受限定实例化——`class Impl implements lib.Pair<int, string>`——导入的边随导入的类一起传播（§4.12.8）。

值与分派遵循普通接口模型：经接口类型值的实例调用按名字分派进实现类的记录（§4.9.4），`T`类型的位置按实例化固定的种类移动值——标量实参经引用模型存储，与容器元素一致（§4.12.1）。

静态成员经实例化拼写调用，调用点由此固定实例化，与泛型类的静态调用一致（§4.12.2）：

```nlang
Pair<int, string>.echo(7)     // T = int，    返回7
Pair<string, int>.echo("z")   // T = string，返回"z"
```

静态面保持普通规则：常量只能取具体类型——常量不能以类型参数为类型，实例化之前不存在值域；`T`类型形参不携带默认值（§4.12.2）。跨编译单元时，导入的模板与同单元内完全可用（§4.12.8）：`import lib;`之后，`Pipe<int>.echo(21)`以调用点的实例化调用导入接口的静态方法。

## 4.12.12 类型参数约束

类型参数可以在名字后声明约束，写在泛型声明的尖括号内——类（§4.12.2）、接口（§4.12.11）、泛型自由函数（§4.12.10）、方法自有参数（§4.12.13）与泛型结构体（§4.12.14）。每个类型参数携带一组合取约束（`&`分隔，下文），各参数都可以各带各的：

```nlang
class Sum<T: number> {
    public T a;
    public T b;
    public Sum(T x, T y) { a = x; b = y; }
    public T add() { return a + b; }
}
interface Measurer<T: number> { public T scale(T v); }
T pick<T: Pred>(T x, T y) { return x; }
```

约束要么是族关键词——`number`或`ordered`，两者都是保留字（§1.4）——要么是类或接口的名字。族约束只接纳族内的实参种类，并在体内解锁该族的运算符；名义约束接纳一切到达所指类或接口的实参，并解锁类型参数上的成员访问。

**合取。**约束位接受列表——`T: Pred & number`用`&`合取多个约束。逗号不能分隔它们（它是尖括号内的参数分隔符），`+`是算术记号，所以合取由`&`承载。族约束与名义约束可以自由组合，多个名义约束意味着实参必须到达每一个目标，各走各的到达行走。同一形态重复出现的约束折叠为一次检查——`T: number & number`就是一次检查。列表里的每一条约束都在实参变为具体之处判决，每条未满足的约束在该处报告自己的拒绝；不可满足的合取——比如两个没有实参能同时到达的名义目标——是合法声明，只是不接受任何实参。

**族约束。**`number`接纳十个数值标量种类——`byte`、`ubyte`、`short`、`ushort`、`int`、`uint`、`long`、`ulong`、`float`与`double`；`ordered`在这十个之外再接纳`char`、`string`与枚举——枚举按其底层整数值参与比较。没有其他种类进入任何一族：`bool`、结构体、类、接口、数组与函数类型在两族中都被拒，枚举仅被`number`拒，判决指名每一方：

`the type argument "string" does not satisfy the constraint "number" of the type parameter "T" of "Sum".`

检查在实参变为具体之处运行——类或接口的实例化点（§4.12.1）与自由函数的调用点推断（§4.12.10）。拒绝锚定在该处，判决末尾附上约束的声明位置——`(the constraint is declared at <file>:<line>)`。体内，`number`解锁`+`、`-`、`*`、`/`、`%`与一元`-`，以及位运算面`&`、`|`、`^`与一元`~`；两个族关键词都解锁关系四臂`<`、`<=`、`>`与`>=`——数值种类有序，`number`参数与`ordered`参数携带同一关系面。这一切都作用于`T op T`形态：同一受约束类型参数的两个操作数——也作用于受约束类型参数与数值字面量的混合形态，两序皆可。

`T op T`的结果类型是`T`——方法体对所有实例化只编译一次，共享的方法体能写出的唯一静态结果类型就是类型参数本身，`T s = a + b;`类型检查通过。每个实例化随后按自身实参的种类计算。宽种类与具体形态完全一致——`Sum<int>(7, 3).add()`是10，`Sum<uint>(5, 1).neg()`是4294967291（无符号一元负按模语义，与直接写在`uint`上一样），除零抛出与具体形态相同的可捕获异常。窄种类——`byte`、`ubyte`、`short`、`ushort`——按实参自身域折叠，而同一表达式写在具体种类上会提升入`int`：`Sum<byte>(100, 28).add()`是-128，有符号最小值÷−1单点同样回绕——`Sum<byte>(-128, -1).div()`是-128，不是数学商128。不许回绕的窄域算术用`int`实例化。

只有同参数内的形态解锁。数值字面量可与`number`约束的类型参数混合，两序皆可——`a + 1`与`1 + a`都可编译，关系臂同律（`a < 3`与`a + 1`同裁定），实例化种类在运算处校验字面量：字面量超出种类域（对`int`写带小数的字面量、对`byte`写超域的值）在运算读取之前抛出`DomainException`（§8.3）。位运算对一切`number`实例化都可编译；`float`与`double`实例化没有位运算行，运算在运行期抛出可捕获的`Exception`——族定义封闭面，实例化挑选种类。非字面量的具体操作数保持§4.12.2的类型参数拒绝，跨参数形态（`class Mix<K: number, V: number>`里的`k + v`）同样如此：一个运算符绑定一个类型参数。族能力之外的运算符换约束面文案——`operator "<<" is not available for the type parameter "T" under its constraint.`（移位在任何族之外：`number`承诺的是数值种类，不是每个整数专属运算符）——而`ordered`不解锁`+`：族的承诺是关系面，`+`在族内没有统一语义（对数值是加法，对字符串是拼接）。拼接保持既有通道（§4.12.2）：`"" + a + b`照旧把`T`值经实例化的字符串形态并入结果。判等通道同样不动——`==`与`!=`对一切类型参数按实例化种类分派，受不受约束都一样。

两族嵌套：`number`位于`ordered`之内，`number`约束的类型参数满足`ordered`约束的实参位（见开放位）；反向永不成立——`char`与`string`有序但无数值语义。

**名义约束。**约束位写类或接口的名字时，类型参数成为有界成员面：目标在声明处绑定一次，类型参数上的成员表达式按目标解析——方法调用按目标声明的签名解析，运行期按名字分派到实参的实现者；字段访问按目标扁平布局的偏移编译。解锁随类型参数贯穿形参、字段与局部，实例体与`static`体一致：

```nlang
interface Pred {
    public int hit();
}
class Doc implements Pred {
    public override int hit() { return 7; }
}
class Wrap<T: Pred> {
    public T f;
    public Wrap(T v) { f = v; }
    public int call(T v) { return v.hit(); }
}
int main() {
    Wrap<Doc> w = Wrap<Doc>(Doc());
    if (w.call(Doc()) == 7) { return 2; }
    return 1;
}
```

实参通过到达目标来满足名义约束：类目标接纳目标类及其每个派生类；接口目标接纳每个实现类。接口实参满足同一接口目标——`T: IPrint`下`Caster<IPrint>`合法——但永不进入类链行走，所以`T: Base`拒绝接口实参。实例化目标按代换比较：`T: Comparable<int>`要求实参实现`Comparable<int>`，实现`Comparable<string>`的被拒（§4.12.11）；类型参数可以出现在自身目标内——`class Ord<T: Comparable<T>>`——实参随后按自身类型实现该接口。`Object`指名类根（§4.11.1）：`T: Object`要求类实参——标量、结构体、数组与`string`全部被拒。未命中的目标把实参与约束一并指名，拒绝锚定在实例化处并附上约束的声明位置：

`the type argument "Point" does not satisfy the constraint "demo.IPrint" of the type parameter "T" of "Wrap".`

**约束目标。**约束位指名类、接口、`number`或`ordered`；其余一切都被拒，消息指名修法。类型关键词——`T: int`——报`a type keyword cannot name a constraint; use "number"/"ordered" or a class or interface name.`。结构体或枚举名，或声明的另一个类型参数，报`"Point" is not a class or an interface; a constraint names a class, an interface, or a family keyword.`。裸泛型声明名走provide-type-arguments族（§4.12.1）——对泛型`Box`写`T: Box`报`The class "Box" is a generic declaration; provide type arguments (like Box<int>) at every use.`——而实例化形`T: Box<int>`是合法约束。内建面类（§4.10.4）不能指名——`T: String`与`T: Array<int>`都报`"String" is a builtin face class; it cannot name a constraint.`——未解析的名字走普通not-found诊断。`Object`是内建名字中的例外：作为类链之根它指名一个真实的有界目标——即上面的类实参约束。

**开放位。**模板自身的类型参数可以顶替另一个模板的受约束实参位——基类边（`class Sub<T> : Box<T>`）、implements子句（`class Impl<T> : Ord<T>`）、转发调用。检查在每处模板引用运行，引用方声明必须用该类型参数自身的约束证明要求——无约束类型参数什么也不满足。族承诺证明族要求当且仅当它位于要求之内（`number`证明`ordered`）；名义承诺经实参同款的到达行走证明名义要求（`Pred`承诺证明`Pred`要求）；族承诺不证明名义要求，名义承诺也不证明族要求。未证成的承诺指名使用方自身的类型参数：

`the type parameter "T" of "Sub" does not satisfy the constraint "number" of the type parameter "T" of "Box".`

**跨编译单元。**声明的约束随模板走线格式（§28.3、§28.4），导入方按其重建声明，实例化咽喉照生产方内部的规则再审导入模板的实参（§4.12.8）。


## 4.12.13 方法级类型参数

成员方法——实例方法与静态方法——可以声明自己的类型参数——写在方法名后的尖括号内，与所属类的类型参数并存：类表为方法提供实例化上下文，方法表只服务于这一次调用的签名与体内类型位。构造器没有自有类型参数：它的类型参数就是所属类的。每个方法只编译一次，所有实例化与调用共享。

```nlang
class Cell<T> {
    public Cell() { }
    public T held;
    public R pick<R>(R a, R b) { return a; }
    public string tag<R>(R v) { return typeName(R); }
}
int main() {
    Cell<int> c = Cell<int>();
    c.held = 7;
    if (c.pick(3, 9) == 3                    // R = int，从实参推断
            && c.pick<string>("a", "b") == "a"   // 显式拼写
            && c.tag(2.5) == "double") {    // R = double
        return 1;
    }
    return 0;
}
```

非泛型类同样可以声明泛型方法——方法表不要求所属类是泛型类，两者互相独立。接口成员不携带方法级类型参数——接口成员上的`<R>`拼写是语法错误；面向接口的泛型操作用泛型自由函数（§4.12.10）。

**两张表与名字。**方法表与类表是两个独立的命名空间：同名即冲突，方法不得声明与所属类同名的类型参数，`class Pair<K, V> { public K pick<K>(K x) ... }`报重复声明。方法自有类型参数在其体内遮蔽同名外部一切；类类型参数在方法体内照常可见，未被方法表遮蔽时按所属实例化解释。

**推断与拼写。**调用默认从实参推断方法类型参数——`pick(3, 9)`推断`R = int`；推断是精确匹配，供出冲突种类时报与自由函数一致的诊断（§4.12.10）。拼写是全有或全无：`c.pick<string>("a", "b")`按声明元数全部拼写，个数不符报`The generic method "pick" expects 1 type argument(s), but got 2.`；一个也不拼则全部交给推断。非泛型方法落在同一形状下直接说明（`The method "plain" is not generic: it takes no type arguments.`）。`func`值不能携带方法类型实参——方法自有泛型不进入`func`引用通道（§7.4），绑定报拒绝诊断。

**调用位置。**实例方法经值接收者调用（`c.pick(3, 9)`），也经`this`接收者调用（方法体内`this.pick<R>(x)`转发自己的类型参数——拼写头按调用方的词法作用域解析，类的类型参数与方法自身的类型参数都可拼写）；静态方法经裸类名调用（`Box.sm(7)`，推断）或经实例化拼写调用（`Pair<int, string>.sm(7)`、`Tag<float>.echo<int>(5)`——接收者的实例化固定类表，方法头固定方法表）。泛型类的静态方法与泛型接口的静态方法照常要求类实参先行钉死（§4.12.2、§4.12.11），实例化接收者上的静态调用不放宽这一点。跨编译单元时导入的泛型方法在导入方完全可用：推断、拼写、约束检查经由导入的签名进行，与声明单元内一致（§4.12.8）。

**约束。**方法类型参数可以各自声明约束（§4.12.12），检查在每次调用的类型实参处运行——推断出的实参与拼写实参同门。声明处、覆写处与实现接口处，约束形状必须一致：覆写方法的表与被覆写方法同元数、同名不必、同约束。

**覆写与接口实现。**泛型方法覆写泛型方法时两表（类表与方法表）都参与形状比较：方法元数一致、类形一致、每个方法类型参数的约束一致。非泛型方法不能覆写泛型方法，反之亦然。实现接口方法同样要求方法表形状一致——带方法自有类型参数的方法不能顶替接口里不带类型参数的方法，反之亦然。

**体内语义。**方法体内，自有类型参数与类类型参数行为完全一致：推断绑定后按实参种类分派判等、拼接、打印、`as`与`typeName`；关系与算术运算符维持类型参数的编译期拒绝，除非声明了族约束（§4.12.12）。裸方法类型参数的形参不携带默认值（§7.2）；`default(R)`按实参种类给出该种类的默认值——与`default(T)`同一张表（§3.2）。类型是裸方法类型参数的字段不存在——方法没有字段。

**每表上限。**每张类型参数表——类表、接口表、结构体表、方法表、自由函数表——至多声明127个类型参数：`The declaration "m" declares 128 type parameters; at most 127 are supported ...`。运行期以单字节携带每表内序号：最高位选择帧描述符槽位（所属类或方法自有），0-126为表内可用序号，最高值保留为无序数标记。

## 4.12.14 泛型结构体

结构体可以像类一样声明类型参数——`struct Pair<K, V> { ... }`——拼写、约束（§4.12.12）与实参规则照类机制。差异在于值类型的模板能有什么运行时形态：

- **合成行。**泛型结构体没有自己的运行时形态。每一处实例化——声明、字段或表达式位上的`Pair<int, string>`——都在实例化点合成自己的具体结构体行：每个字段的种类代入实参，存储布局按这些种类沿§4.7的单元粒度计算。合成行按实例化的规范拼写去重，所以`Pair<int, string>`处处指名同一行——单元内如此，跨模块边界时两侧拼写相同实参之处也如此（§4.12.8）。
- **构造器。**模板的构造器就是实例化的构造器。构造器体只编译一次、服务每张合成布局：体内字段访问在运行期经行的布局表解析，一份体即可工作于按实例化互异的布局。合成行携带模板的构造器面。
- **闭包实参。**结构体实例化的实参必须闭合。类型参数不能站在嵌套结构体字段的实参位——`struct Box<T> { Pair<T, int> pair; }`在声明处被拒（`cannot lay out the struct instantiation "Pair<T,int>": the argument of field "pair" is an open type parameter; instantiate through a closed instantiation instead.`）——因为`T`未闭合时`Pair<T, int>`的布局无法计算。外推一层同理：类体内不能声明`Box<U>`（`U`是类自身参数）的字段——字段需要闭包行，开放实例化合成不出行。类字段没有这一限制（`class Sub<T> { Wrap<T> f; }`可编译：类字段是一个擦除槽位）——不对称是布局模型的自然后果，不是任意规则。
- **构造。**泛型结构体经实例化拼写构造——`Pair<int, string>(1, "a")`——只收位置实参（§4.7.3）。裸模板名不能构造；诊断指名拼写修法，与泛型类一致（§4.12.3）。
- **跨单元。**使用方实例化导入模板时合成自己的闭包行，身份走规范拼写：同实参的生产方行与使用方行合并为一（§4.12.8）。模板行自身——参数名与约束列表——随映像声明面走，无源包因此保持可实例化（§28.4）。
