> 译文仅供参考，以英文规范为准（informative translation; the English specification is normative）。

# 4.8 类

## 4.8.1 声明与引用语义

类是用`class`声明的引用类型（§2.4）。类类型的值是对该类一个实例的引用，或`null`。默认值是`null`。类住在堆上，经其引用到达；它携带字段、构造器与方法，以及单条继承线。

```nlang
class Node {
    public int value;
    public Node next;

    public Node(int v) {
        this.value = v;
    }

    public int getValue() {
        return this.value;
    }
}

class SpecialNode : Node {
    public int extra;
}
```

类是单继承：至多一个父类，在声明中命名（§4.8.5）。每个类最终都根植于`Object`（§4.11）。

类值在整个语言中遵循引用语义：

- **赋值**（`obj2 = obj1`）复制引用；两个变量此后指代同一对象。
- **参数传递**传递引用：被调方可以修改对象的字段，调用方能看到改动。
- **返回值**返回引用，不做拷贝。
- **作为结构体字段**：结构体存储该引用，结构体拷贝会浅拷贝它（§4.7.4）。

## 4.8.2 访问修饰符

不写访问修饰符的成员是`private`：类成员默认private，接口成员默认public（§4.9.2）。访问修饰符管辖类的成员：

- `public`——在类自身可见的任何地方都可到达；
- `private`——只在声明类的方法内部可到达；
- `protected`——在声明类内部、以及其子类体内部可到达，按非限定名或经基类类型名到达；其他任何地方不可到达。

同样的规则跨模块边界成立：导入的类只有其`public`成员可到达，例外是子类体内的`protected`成员（§4.8.11）。不是`public`的构造器不能在类外调用。

修饰符同样管辖顶层声明（§2.2），只是默认相反：不带修饰符书写的顶层类、结构体、接口、枚举或函数是`public`。`private`的顶层声明只在声明它的单元内可到达，导入方的限定名永远找不到它。`protected`的顶层声明对所属包的模块可到达：把模块的点分路径按首段切分，首段相同即同包——`net.tcp`与`net.udp`同包，`web.form`与`web.form.body`同包，跨枝的`web.session`与`web.form.multipart`也同包；而`net`与`network.x`只共享字符串前缀，不是同包。包外的模块无论走限定名还是非限定名都找不到`protected`的顶层声明（§3.9.3）；同包兄弟模块到达它仍要走正常渠道——限定拼写先把属主模块打开（精确导入或通配符），裸名还要一条精确导入或同目录（§3.3）。

*资料性：*诊断会点名涉事成员，例如`constructor of class "C" is not accessible`。包外的限定名写一个非公共类型的名字，报`Type 'Vault' is not a member of package 'lib'.`；在包外的模块里调用一个非公共函数，报`The function "hiddenHelper" does not exist or is not accessible.`；裸名已越过可见性渠道而被包规则拒绝时，诊断改为点名成员与所属包，报`Function 'familyHelper' lives in module 'xlib' but is not public there; only modules of package 'xlib' may use it unqualified.`。

## 4.8.3 字段与字段初始化器

字段可以携带初始化器（§2.4）。实例字段的初始化器是单一字面量——任意类型，允许一元取负——或单一可在编译期折叠的成员引用：`static const`成员或枚举成员，拼写可为裸名、类型名限定，或经`import`的模块限定；被引用的成员须在初始化器所在处可访问。折叠把引用换成该成员的字面值，默认值因此不含运行期读取。建立在这类引用之上的复合表达式——例如`Sizes.PAGE + 1`——仍是常量表达式错误，实例字段与`this`则完全不可引用。静态字段的初始化器则在首次使用时运行，可为运行期表达式，lambda也在其列（见下文「懒惰初始化」）。默认值在体运行之前注入类的每个构造器，基类在前：调用`super(...)`的构造器在该调用之后紧接着接受注入，没有`super(...)`的则在体首注入；存在字段默认值时，`super(...)`必须是构造器的第一条语句。没有声明构造器的类获得一个合成的`public`零参构造器，携带这些默认值。`native`或无体的构造器不能携带字段默认值。

```nlang
class Sizes {
    public static const int PAGE = 4096;
}

class Cfg {
    public int x = 5;
    public string s = "hi";
    public float f = -1.5;
    public int page = Sizes.PAGE;   // 折叠为4096
}
```

默认值由合成的构造器携带，因此`Cfg()`与花括号形态`Cfg{}`都会应用它们。

## 4.8.4 实例创建

构造器调用`C(args)`分配对象并运行选中的构造器（§5.8）；对没有声明构造器的类，`C()`分配对象并把字段零初始化。在类体内部，类自身的名字仍然指代一次构造器调用。构造调用的实参位携带对应形参的声明类型，函数引用与lambda可直接书写在实参位上，无须先绑给`func`局部（§7.4）。

```nlang
Node a = Node(42);        // 构造调用：堆上分配并运行构造器
Node b(42);               // 直接初始化声明，与上一行等价
Node c;                   // 只声明：c是null
```

锚定花括号形态`C{field: value, ...}`在构造之后按名字填充字段；该类必须有一个无参构造器，显式的或合成的——本页的`Node`带`Node(int v)`有参构造，不适用此形态。声明位形式对逗号分隔列表的每个声明符都开放；声明符的形态见§3.8。

## 4.8.5 继承与实例布局

类的基类由`: Base`给出，且继承是单继承：一个基类，没有多类继承。一个类可以实现任意多个接口，`implements I1, I2`（§4.9.1）。没有显式基类的类隐式扩展`Object`；把`Object`显式写为基类与隐式派生等价（§4.11）。

基类可以是泛型实例化，两种形态：*封闭*——`class Sub : Box<int>`，类型实参在声明处钉死；*开放*——`class Wrap<T> : Box<T>`，基类随自身的类型参数实例化，`Wrap<Dog>`的基类即`Box<Dog>`。继承成员按代入后的实参出现：`Wrap<Dog>`从`Box<Dog>`继承的`value`字段是`Dog`类型；`super(...)`调用代入后的基类构造器（§4.8.6），`w as Box<Dog>`的向上转换按代入后的基类解析（§4.5）。这样的继承关系跨模块存活（§4.8.11）。基类位置不接受裸模板名——`class Sub : Box`按泛型使用的通用规则拒绝（§4.12）；基类实参回引所属模板——`class Wrap<T> : Box<Wrap<T>>`——构成实例化环，同样在编译期拒绝。

*资料性：*对象的内存布局是`[类型ID, 祖先字段..., 父类字段..., 自身字段...]`。首格的类型ID记录对象的实际类，虚分派在运行期据此选中实现（§4.8.9）。

## 4.8.6 构造器与super()

构造器是不带返回类型声明的成员（§2.4），以类的名字命名。构造器是可选的，可以重载（§7.3）。祖先的构造器不会自动调用：没有显式`super(...)`时，继承的字段保持其默认值。

构造器内的`super(args);`在同一对象上调用直接父类的构造器；它只在有父类的类的构造器中有效，只接受按位置的实参（§7.2），且其实参表必须匹配某个父构造器。父类属于内建`Exception`家族时，其构造器是`Exception(string message, Exception cause = null)`——`super(msg)`与`super(msg, cause)`皆可（§8.3）。对没有构造器的父类使用`super()`是合法的空操作；这种情况下带实参是编译期错误。

```nlang
class Base {
    public int v;
    public Base(int x) { this.v = x; }
}
class Kid : Base {
    public Kid(int x) {
        super(x * 2);        // 调用Base(int)
    }
}
```

*资料性：*`super(...)`可以出现在构造器体的任意语句位置，除非该类携带字段默认值——此时它被钉在第一条语句（§4.8.3）。`super(...)`不接受具名实参。

## 4.8.7 名字解析与this

在方法或构造器内部，指代所在类的字段——包括继承的字段——的非限定标识符，是一次隐式的`this.field`访问；同名的局部或参数遮蔽该字段（§3.7）。隐式形态适用于读、赋值、复合赋值与默认形参表达式。

## 4.8.8 静态成员

`static`方法属于类而非实例：它经类型名调用，没有`this`，类内对它的非限定调用直接指代它。当参数表不同时，静态方法与实例成员可以同名；签名完全相同的相撞是编译期错误。静态成员不参与虚分派（§4.8.9）；子类继承其父类的静态成员。声明在包中的类还可以经模块限定名到达：包路径一经打开（§3.3），`p.K.member`与裸`K.member`指同一个成员——该规则对静态方法、静态字段与枚举成员同等（§3.6）。

```nlang
class Util {
    public static int twice(int x) { return x * 2; }
    public static int quad(int x) { return twice(twice(x)); }  // 类内非限定调用
    public int inst() { return 1; }
}
class Base {
    public static int bid() { return 7; }
}
class Sub : Base {
    public int pad;
}
int main() {
    return Util.twice(21) + Util.quad(2) + Sub.bid();  // 42 + 8 + 7
}
```

*资料性：*两种调用形态严格区分：经对象调用静态方法会被拒绝（`must be called through the type name`），经类型名调用实例方法同样被拒（`must be called through a receiver object`）。class体内的直接初始化退役拼写（`class C { Vec p(base.x); }`）报退休诊断而非裸语法错误。实例字段两种拼写遵循同一接收者规则：`Box.v`与`lib.Box.v`都报`the instance field "v" must be accessed through a receiver object`，静态字段则经类型名读取。在静态方法内使用`this`是编译错误（`this is not available in a static method`）。

### 静态字段

`static`字段的存储槽位在类自身上，而非每个实例一份：任何方法、任何实例以及经类型名的读写都指向同一个槽位。静态字段的声明与实例字段相同，多一个`static`标志（§2.4）；初始化器可省略，省略时从该类型的默认值起步。

```nlang
class Counter {
    public static int total;          // 默认0
    public int serial;
    public Counter() {
        Counter.total = Counter.total + 1;
        this.serial = Counter.total;  // 共享状态，按实例读取
    }
}
```

经类型名访问（`Counter.total`）是通用形态，类可见处皆可用。类内部非限定名字直接指代静态字段，如同任何成员。经对象访问会被拒绝，与经接收者调用静态方法的拒绝方式相同。struct完全不能声明静态成员——struct字段上的该标志是编译期错误；泛型类不能声明静态字段，因为其成员属于所有实例化共享的那一份擦除实现。

继承的静态字段仍归声明它的类所有：`Sub.total`与`Base.total`指同一个槽位，初始化器（如果有）也属于声明类。

struct类型的静态字段遵循struct值模型（§4.7.4）：向槽位存储会深拷贝记录，槽位拥有独立的一份副本——之后对存储源的改动不会渗透进来；经槽位的成员写入（`Registry.anchor.x = 5`）改动槽位自己的记录。无初始化器的声明从struct零值起步：每个字段取默认值，嵌套struct也不例外（§4.7.2）。

### 静态常量

`static const`字段在静态字段之上加不可变：初始化器之外的赋值是编译期错误，声明必须带初始化器。初始化器走两条通道之一：

- 可常量折叠的表达式（字面量、字面量上的算术……）在编译期折叠进声明的常量——没有存储，也没有运行期代码；
- 其余表达式像静态字段的初始化器一样懒惰初始化（见下），同样的恰好一次保证，之后每次读取都只读。

struct类型的`static const`永远走懒惰通道：struct值无法折叠，初始化器在首次使用时构建记录一次，值语义与静态字段相同——把常量读入变量会深拷贝（§4.7.4）。

### 懒惰初始化

带初始化器的静态字段（或未折叠的静态常量）*懒惰*初始化：程序启动时什么也不运行，该类任意静态成员的首次使用触发类的初始化器，逐个运行每个初始化器一次。*首次使用*指任意静态成员的读或写、静态方法的调用、实例的构造——包括经子类`super(...)`的构造。多个上下文同时到达首次使用时，一个运行初始化器，其余等待；随后各自观察到的都是存储后的值。

```nlang
class Config {
    public static int size = compute();   // 在Config首次使用时运行
    public static int compute() { return 40; }
}
int main() {
    return Config.size;                   // 初始化器在这里运行，一次
}
```

初始化器的存储由初始化器自身发布；若它抛出，异常——抛出的对象本身，或在其经初始化协议逃逸时包裹它的`InitializationException`（§8.3）——传播到首次使用点，类的初始化状态复位：下次使用重新运行初始化器。*重试会重复副作用：*抛出前已部分成功的初始化器在重试时从头运行，可观察的效应可能发生两次。无初始化器的普通计数字段在重试中保留已存储的值，这是检测重复尝试的常用手法。

在初始化尚未完成时读取带初始化器的静态字段——直接读，或经两个类的初始化器互相引用形成的环——看不到初始化器存储之前的值。该读取在读取点抛出`InitializationException`（§8.3），与其他异常一样可捕获；`A`的初始化器读`B.b`而`B`的读`A.a`的环，就在更深的那次读取处以这种方式浮现。

模块变量（§3.1）整体沿用本协议：编译单元如同拥有其模块变量的类，首次使用该单元的任意模块变量即触发该类的初始化。

## 4.8.9 虚方法、重写与抽象方法

`virtual`标志标记一个方法做动态分派。经由类引用的调用，从对象的运行时类向上遍历类层次来选择实现：**名字与参数类型**都匹配的最派生方法胜出。对非虚方法的调用绑定到静态声明的类型，从不做动态分派：与某个非虚祖先方法同名的子类方法，在经由子类类型的调用中遮蔽它，而经由祖先类型的调用仍运行祖先的实现。

```nlang
class Animal {
    public virtual int sound() {
        return 0;
    }
}
class Dog : Animal {
    public override int sound() {
        return 1;
    }
}
```

取代继承的虚方法、继承的抽象方法或已实现接口方法的成员必须写`override`。该修饰符是强制的：漏写是编译期错误；没有覆盖对象的`override`同样是错误。被覆盖的方法仍可继续被覆盖；`virtual`与`override`并用是冗余的，会被拒绝。覆盖必须精确匹配继承的参数类型、参数个数与返回类型。

```nlang
class Puppy : Dog {
    public override int sound() {
        return 2;
    }
    public int sound(string mood) {   // 不同签名：重载
        return 3;
    }
}
```

虚槽以名字加参数类型为键，因此同名不同参数表的方法是独立重载，不需要`override`。接口实现遵循同一规则：实现接口成员的类方法写`override`，一个同签名方法可以同时满足多个接口（§4.9.1）。`Object`协议方法是虚的，遵循同一规则（§4.11.2）。接口声明上不写`override`。

*资料性：*调用点把静态绑定的签名交给运行期，运行期沿类链寻找最近的匹配记录。因此签名不一致在声明处报告，而不会静默错读实参的位模式。

### 抽象方法与抽象类

没有方法体的方法声明——参数表后直接跟分号——声明的是*抽象方法*：一个只指名分派槽位而不提供实现的签名。语言没有`abstract`关键字，缺失的方法体就是声明本身。抽象方法隐含虚方法：与任何虚方法一样参与动态分派，子类中提供实现的方法遵循上文的重写规则（同签名）。

```nlang
class Shape {
    public virtual int area();   // 抽象：无方法体
}
class Rect : Shape {
    int m_w;
    int m_h;
    public Rect(int w, int h) { m_w = w; m_h = h; }
    public override int area() { return m_w * m_h; }
}
```

声明了抽象方法的类——或继承了抽象方法而未实现它的类——是*抽象类*。实例化抽象类是编译期错误，诊断指名第一个未兑现的义务：

```text
Cannot instantiate the abstract class "Shape": the abstract
method "area" has no implementation.
```

只有为每个抽象义务都提供实现的派生类才能实例化。再往下的派生类也可以把方法重新保持抽象，整条继承链随之保持抽象。接口成员按定义就是抽象签名（§4.9.2），接口义务可以由从祖先继承的抽象方法兑现——类在具体实现出现之前保持抽象，期间不能实例化。

有两种成员形态不能抽象。构造器是分配步骤而非分派目标，无体构造器拼写是编译期错误（`The constructor of "Rect" cannot be abstract`）。`static`方法没有分派槽位，拒绝抽象声明（`The static method "lookup" cannot be abstract`）。`native`声明只登记记录，永远不是抽象。

## 4.8.10 同一性、相等与null

两个类引用按身份比较：当且仅当两者指代同一实例或同为`null`时`==`成立。方法`equals`是另一个独立的、需显式参与的操作（§4.11.2）；重写它不改变`==`，值相等需要显式调用`equals`。

经由`null`引用访问成员或调用方法时，是执行期错误；错误以`NullPointerException`抛出（第8章）。

*资料性：*`null`即堆索引0。未捕获的`NullPointerException`使程序以退出码101终止（第9章）。`string`句柄的`null`则读作空串（§4.3）。

## 4.8.11 跨模块的类

导入模块的类是完整类型：`import lib;`之后，`lib.B`的`public`实例字段可读写、`public`实例方法可调（含继承成员、默认参数与重载），虚调用与同单元内一样动态分派。

```nlang
import lib;
class D : lib.B {
    public override int f(int x) { return x + 10; }   // 重写lib.B.f
}
int main() {
    D d = D();
    return d.f(3);
}
```

```nlang lib.n
class B {
    public virtual int f(int x) { return x; }
}
```

`class D : lib.B`继承导入的基类，`class C implements lib.I`实现导入的接口；重写与`implements`约定跨模块边界的强制与同单元完全一致。抽象声明同样跨越边界：`lib`中的基类可以声明抽象方法，导入单元中的子类在同样约定下必须实现它们（§4.8.9）。可见性到哪都是同一套规则：导入类只有`public`成员对导入方可达，`protected`成员在子类体内可达，非`public`构造器不能跨边界调用（§4.8.2）。

## 4.8.12 const类与const结构体

`const class`与`const struct`声明类型级不可变的聚合：实例字段的绑定在构造期之后只读。

```nlang
const class Note {
    public string text;
    public Note(string t) { text = t; }   // 构造器内可写
}
const struct Vec {
    int x;
    int y;
}
```

- 可写窗口是声明该字段的类型自己的构造器体加上字段初始化器：字段默认值在构造期注入时照常应用（§4.8.3）。任何其他位置的写入——方法体、别的类、别的模块——都是编译期错误，诊断点名字段与其属主。子类构造器不能改写继承来的字段；补充数据经`super(...)`转发（§4.8.6）。
- 标记不冻结变量绑定：`Note n = a; n = b;`合法——类型级const与`const`局部（绑定级，§6.1）是两回事。`static`成员不受影响。
- 继承双向密封：const类只能被const类继承——`class D : B`中基类`B`为const而`D`未标const是编译期错误，const子类继承普通基类同样被拒绝（根类`Object`豁免：它不声明字段，§4.11）。struct没有继承，各自密封（§4.7）。const标记随编译模块的类型记录携带（§28.4），因此导入方对导入的const聚合的写入同样被拒绝（§4.8.11）。
- const聚合上`List`或`Dict`字段的成员读取被重写为一次浅拷贝——内建`copy()`（§12.1、§12.2）：外界拿到的是快照，改动副本永远不影响聚合自身。两次读取得到不同的副本，副本之间的`==`比较没有意义。`string`字段（如`Exception.message`，§8.3）本身不可变，直接只读。
- 字段类型面受约束，且在声明期检查，以保证密封无法穿透：字段不能是数组、非const的class类型或接口类型——可变句柄会穿透密封，接口引用也可能由可变实现类支撑——`List`与`Dict`字段的元素类型同样必须是不可变面。合法面是基元、`string`、枚举、const类与const结构体、元素合规的容器以及`func`类型。内建`Exception`家族全部是const类（§8.3），这正是自引用的`Exception cause`字段合法的原因。

*资料性：*密封写入的诊断点名字段与属主，例如`The field "text" is immutable: it belongs to the const class "Note" and only that class's constructors may write it.`
