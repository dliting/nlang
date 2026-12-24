> 译文仅供参考，以英文规范为准（informative translation; the English specification is normative）。

# 4.11 Object与装箱

## 4.11.1 根类

`Object`是根类。每个不声明父类的类隐式从`Object`派生；把`Object`显式命名为父类与隐式派生等价（§4.8.5）。`Object`类型的值是任意类实例——包括`List`或`Dict`实例——的引用，或`null`。`Object`是引用类型：赋值与传参拷贝引用，默认值是`null`（§4.8.1）。

数组值同样是进入`Object`的引用：`Array<T>`值——方括号拼写或泛型拼写——不经分配即可赋给`Object`，用`as`读回（§4.11.4）。

接口引用与函数值不经拷贝进入`Object`：槽位携带同一句柄，读回的就是原值——同一实例的接口面，同一个函数值（§4.11.3，§4.11.4）。结构体值与标量基本类型、`string`或枚举值一样，经装箱进入（§4.11.3）。

*资料性：*`Object`是唯一没有父类的类，内建类——`List`、`Dict`、流类，以及`Exception`与它的内建子类——与用户类共用这一个层次。它的声明位于标准库的`lang`预置包，每次构建都自动导入。

## 4.11.2 协议方法

`Object`声明协议成员`equals`、`getHashCode`与`toString`。覆写必须完全一致的规范签名如下：

| 方法 | 规范签名 |
|------|---------|
| `equals` | `equals(Object): int` |
| `getHashCode` | `getHashCode(): int` |
| `toString` | `toString(): string` |

协议方法是虚的，遵循§4.8.9的重写规则：子类声明同签名的方法并写`override`。默认实现比较对象恒等：`equals`在接收者与实参指代同一对象时返回`1`，否则返回`0`；`getHashCode`返回对相等对象相等的`int`。`equals`返回`int`而非`bool`，其结果进入条件需要显式比较（`if (a.equals(b) != 0)`）；直接写`if (a.equals(b))`是编译期错误。

```nlang
class Point {
    public int x;
    public int y;
    int getHashCode() {              // 重写Object.getHashCode
        return this.x * 31 + this.y;
    }
}
```

默认的`toString()`输出`类名@堆位置`（如`Point@1a`）。`as string`转换与字符串位置的隐式转换都调用`toString`（§4.4，§4.5）。

名字与签名匹配某个协议成员的方法，即使声明为`private`或默认访问，也可在类外调用：协议派发按名字查找方法，不检查可见性。访问修饰符在协议声明上照常接受但不产生封装效果；普通成员照常受检（§4.8.2）。

`string`以值语义携带该协议：`string.equals(string)`比较内容，`string.getHashCode()`按内容哈希，这使string无需包装类即可用作`Dict`键（§4.3，§12.2）。

数组以恒等语义携带该协议：`toString()`渲染元素列表（`"[7, 0, 0, 0]"`），`equals`与`getHashCode`比较引用——两个元素完全相等的数组并不`equals`（§4.10.3）。只要接收者的静态类型让值的数组身份可见——`Object`、`Array<T>`或方括号拼写——调用就分派到数组实现（§4.10.1）。

进入`Object`的装箱值以值语义携带该协议：`equals`比较载荷——装箱struct逐字段比较，嵌套struct递归、string按内容，种类不同的盒永不相等；`getHashCode`按载荷哈希，相等的盒哈希一致；`toString`渲染载荷——装箱struct渲染`名字{字段=值, ...}`，装箱`string`给出内容本身，装箱标量按→string的格式化规则（§4.5）。函数值保持恒等语义：两次分别求值得到的函数值——即使指向同一个函数——并不`equals`，同一个函数值与自身`equals`。

class引用上的`==`不受`equals`重写影响：它比较恒等（§4.8.10），值相等需要显式调用`equals`。

*资料性：*把`equals`保持为独立的、需显式参与的方法，让用户类得以定义值相等而不破坏代码库其余部分的恒等相等测试。string的协议调用被内建化为值语义（内容比较、内容哈希）。

## 4.11.3 装箱

标量基本类型、`string`或枚举值进入`Object`位置时被*装箱*：值被包进一个堆对象，`Object`引用此后指代该对象。装箱在进入点——初始化、赋值或实参——隐式发生，且没有具名的包装类型。枚举按其整数值装箱。

```nlang
Object o = 5;            // int装箱
Object f = 3.14;         // double装箱
Object b = true;         // bool装箱
Object s = "hi";         // string装箱

int TakesObject(Object o) { return o.getHashCode(); }
int x = TakesObject(42); // 42在调用点装箱
```

装箱只在值进入`Object`位置的那一刻发生：`int`局部变量与算术运算始终保持裸值。`null`不装箱——`Object o = null`不分配堆对象；null的引用值就是0本身。

结构体值进入`Object`位置时同样装箱，且盒是*独立副本*：装箱拷贝整条记录，此后对源变量的改动不影响盒内值，反之亦然；嵌套struct与string字段随记录一起拷贝。接口引用与函数值进入`Object`不经拷贝——槽位直接携带同一句柄，接口值的盒就是原实例，函数值的盒就是原函数值。

```nlang
struct Point {
    int x;
    int y;
}
int main() {
    Point p;
    p.x = 4;
    p.y = 2;
    Object box = p;          // struct装箱：独立副本
    p.x = 9;                 // 源的改动不进盒
    Point q = box as Point;  // 拆箱拷出：q.x是4
    if (q.x == 4 && q.y == 2) { return 7; }
    return 1;
}
```

*资料性：*运行期表示是带标签的装箱槽位（首格是类型标签，其余格是载荷）。标量装箱槽位不持有引用；装箱struct记录的每个引用字段——嵌套struct索引与string、class、数组、函数句柄——以及装箱`string`的载荷则照常被垃圾回收追踪。

## 4.11.4 拆箱与向下转换

把装箱的值读回来需要`as`运算符：`as`把基本类型从`Object`拆箱，并把`Object`向下转换为类类型——包括泛型实例化目标，如`o as Box<int>`（§4.5）。从`Object`读回的枚举值给出它所装箱的`int`。遇到`null`接收者或盒内类型不符的拆箱抛可捕获的`InvalidCastException`，消息为`NLang VM: invalid unbox - expected X, got Y`（§4.5、§8.3）。数组从`Object`读回用同一个运算符配数组目标——`o as int[]`一次同时校验秩与元素类型，不符抛出可捕获的`InvalidCastException`（§4.5）。

装箱struct配struct名读回：`as`校验盒内记录的struct身份，通过后把记录作为新副本拷出；身份不符或`null`操作数都抛可捕获的`InvalidCastException`——struct拆箱没有null形态（§4.5）。接口目标与函数目标把进入时的句柄读回：`o as Greeter`沿操作数的类链检查它是否实现目标接口，`o as func<int, int>`把函数记录的签名与目标逐位比较——参数个数、每个位置的`&`限定符、每个形参与返回类型的叶拼写——不符同样抛可捕获的`InvalidCastException`；两者都让`null`按`null`通过。完整的`as`规则——拆箱、struct拆箱、类与数组向下转换、接口与函数目标，以及哪些转换是编译期错误——见[类型强制转换](casts.md)。

```nlang
interface Greeter {
    string Hello();
}
class En implements Greeter {
    public override string Hello() { return "hi"; }
}
int Twice(int v) { return v * 2; }
int main() {
    Greeter g = En();                     // 接口引用
    Object o = g;                        // 句柄直通：盒即原实例
    func<int, int> f = Twice;
    Object of = f;                       // 句柄直通：盒即原函数值
    if ((o as Greeter).Hello() == "hi"
            && (of as func<int, int>)(21) == 42) {
        return 8;
    }
    return 1;
}
```
