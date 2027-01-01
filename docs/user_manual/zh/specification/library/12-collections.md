> 译文仅供参考，以英文规范为准（informative translation; the English specification is normative）。

# 12. 集合

`List<T>`、`Dict<K, V>`与`Set<T>`是三个内建容器类：`containers`预置包声明的泛型类（§4.12.1、§4.12.6），其中`List`与`Dict`的方法由运行期内在通道应答，`Set`在预置包内以源码写出、方法转发到一张`Dict`键表（§12.3）。本章定义它们的方法面——每个方法的签名、效果与失败行为——元素与键如何匹配，以及以`Object`实例化时容器如何混装不同类型的值。类型参数规则、构造与下标语法糖留在泛型一章（§4.12.2–§4.12.5、§4.12.7）。

经由`null`容器引用调用任何方法，抛出可捕获的`NullPointerException`，消息为`NLang VM: null reference error`——与其他类引用一致（§4.8.10、§8.3）。容器的存入或取出按§9.1的类别移动值。下标形式`li[i]`与`d[k]`是`get`与`set`的语法糖（§5.7、§4.12.7），容器方法按通常规则接受具名实参（§7.2）。

结构体元素遵循记录稳定化（§4.7.4）：`set`把值原位写入该位置已有的记录——记录句柄不变，此前经`get`把元素读入变量的代码不会看到`set`后的改动（按值拷贝的独立性）；每个位置（含新键）的记录在建立时起就与源独立，源值与容器元素从不共享记录。

`get`——以及与之等价的下标语法糖——是**保引用读取**：把结果赋给值变量照常拷贝，但绑定到引用（`int& r = li[2]`、`Point& p = d["k"]`）即别名该元素的存储（§4.7.9）。这样建立的绑定在此后容器的整个生命期里始终指名那个元素：

| 绑定建立后的操作 | 绑定指名的对象 |
| --- | --- |
| 对同一位置或键`set` | 同一存储——写入是原位的，绑定读到新值 |
| 增长（`add`、存入新键） | 同一元素——存储不因扩容而移动 |
| 移除更前面的位置（`removeAt`） | 下移后位置上的那个元素——绑定跟随元素，不跟随位置 |
| 移除被绑定的元素或键、或`clear()` | 不再指名任何元素——绑定脱离，经它的写入不再到达容器 |

经显式`get`的读取（`li.get(2)`、`d.get("k")`）与此相同——两种写法是同一次读取（§5.7）。

## 12.1 List

`List<T>`（§4.12）是可增长、有序、可按索引访问的`T`类型元素序列。

| 方法 | 签名 | 效果 | 失败行为 |
| --- | --- | --- | --- |
| `add(value)` | `void add(T value)` | 追加`value` | — |
| `get(i)` | `T& get(int i)` | 位置`i`处的元素——保引用读取（见下文）；负位置从末尾计数 | 范围`-len`..`len-1`，越界抛出`IndexOutOfBoundsException` |
| `set(i, value)` | `void set(int i, T value)` | 替换`i`处的元素（struct值原位写入该位置已有的记录，§4.7.4）；负位置从末尾计数 | 范围`-len`..`len-1`，越界抛出`IndexOutOfBoundsException` |
| `length()` | `int length()` | 元素数 | — |
| `removeAt(i)` | `void removeAt(int i)` | 移除`i`处的元素，后续元素下移；它是操作参数，范围保持严格（不按负下标计数） | 越界抛出`IndexOutOfBoundsException` |
| `indexOf(value)` | `int indexOf(T value)` | 匹配`value`的首个位置，没有则为`-1` | — |
| `contains(value)` | `bool contains(T value)` | 是否有某个位置匹配`value` | — |
| `copy()` | `List<T> copy()` | 新列表，元素句柄照抄（浅拷贝；const聚合容器字段的读取即返回此副本，§4.8.12） | — |
| `clear()` | `void clear()` | 移除所有元素 | — |
| `toString()` | `string toString()` | `[e1, e2, ...]`（§11.2） | — |

`indexOf`与`contains`按区分种类的相等性匹配：

- 标量基本类型元素比较值位，`NaN`不等于自身；
- `string`元素比较内容（§4.3）；
- `func`元素比较句柄内容——指向同一函数的两个引用互相匹配（§4.5）；
- 结构体元素按字段值比较（§4.12.5）——字段完全相等的新构造结构体会`contains`匹配已存储元素；
- 类与数组元素按恒等比较——用户的`equals`重写不参与比较（§4.11.2）。

同样的匹配决定`Dict`的键（§12.2）。

`T`写`Object`时，列表可以混装不同类型的值：基本类型与`string`在`add`时隐式装箱，类实例直接存引用，而取出的元素静态类型是`Object`——要用`as`拆箱才能当作具体类型使用（§4.11.4）。`contains`与`indexOf`按值比较装箱的基本类型元素。

```nlang
int main() {
    List<Object> bag = {};
    bag.add(42);                     // int装箱存入
    bag.add("hi");                   // string混装
    int back = bag.get(0) as int;    // 42
    if (back == 42 && bag.contains(42)) {
        return 42;
    }
    return 1;
}
```

## 12.2 Dict

`Dict<K, V>`（§4.12）把`K`类型的键映射到`V`类型的值。

| 方法 | 签名 | 效果 | 失败行为 |
| --- | --- | --- | --- |
| `set(key, value)` | `void set(K key, V value)` | 把`value`存到`key`下；重新存一个键会替换值并保持该键的位置 | — |
| `get(key)` | `V& get(K key)` | `key`下所存的值——与`List`相同的保引用读取（见§12.1） | `key`没有条目抛出`Exception` |
| `getOrDefault(key, defaultValue)` | `V getOrDefault(K key, V defaultValue)` | `key`下所存的值；没有条目时返回`defaultValue`，不建立条目、不抛出——与`get`的缺键抛出相对。返回值是拷贝，不是保引用读取 | — |
| `containsKey(key)` | `bool containsKey(K key)` | `key`的条目是否存在 | — |
| `remove(key)` | `int remove(K key)` | 移除`key`的条目；移除了产出`1`，键未找到产出`0` | — |
| `clear()` | `void clear()` | 移除所有条目 | — |
| `copy()` | `Dict<K, V> copy()` | 新字典，条目句柄照抄（浅拷贝；const聚合容器字段的读取即返回此副本，§4.8.12） | — |
| `count()` | `int count()` | 条目数 | — |
| `keys()` | `List<K> keys()` | 一个新的`List<K>`，含按插入序的各键 | — |
| `toString()` | `string toString()` | `{k1: v1, k2: v2, ...}`，按插入序（§11.2） | — |

键匹配就是§12.1的区分种类的相等性。内建容器接受结构体类型实参，因此结构体键按字段值比较（§4.12.5）；`func`键比较句柄内容——指向同一函数的两个引用是同一个键。存储规则键值两侧一致：插入新键时条目持有键记录的私有副本——此后改动插入所用变量不会改写已存条目，`d[k] = v`与`d.set(k, v)`两种写法语义相同；向已存在的键重新存值只替换值记录，已存的键记录不动。

`keys()`是整个dict接口的顺序保证：返回的列表按插入序持有全部键——把一个值存到已经存在的键下不会移动该键（§6.4）——且该列表是副本，此后对源dict的`set`与`remove`不影响它。`foreach (K k in dict)`经一次`keys()`快照以同样的方式迭代键（§6.8），`toString`也按同一顺序渲染条目（§11.2）。不提供`values()`；请迭代键并调用`get`取值。

`K`或`V`写`Object`时，`List`的装箱规则同样适用（§12.1）。

*资料性：*`Dict`的每次`set`、`get`、`containsKey`与`remove`都对条目做线性扫描——对典型的小脚本可以接受；不提供O(1)哈希表查找。

## 12.3 Set

`Set<T>`（§4.12）持有不重复的元素：`add`一个已相等的元素不产生任何变化。元素的判等就是§12.1的区分种类的相等性——与`Dict`的键规则同一条（§12.2）：结构体元素按字段值比较，`string`按内容，类与数组元素按恒等。

`Set<T>`由`containers`预置包以源码写出，每个方法转发到内部一张私有的`Dict<T, int>`键表（元素在集合中即元素是键表的键），所以它的存储与顺序规则就是`Dict`键的规则（§12.2），没有自己的存储语义。

| 方法 | 签名 | 效果 | 失败行为 |
| --- | --- | --- | --- |
| `add(item)` | `bool add(T item)` | `item`不在集合中时按插入序追加；返回是否新增了元素 | — |
| `contains(item)` | `bool contains(T item)` | `item`是否在集合中 | — |
| `remove(item)` | `bool remove(T item)` | `item`在集合中时移除；返回是否发生了移除 | — |
| `count()` | `int count()` | 元素数 | — |
| `clear()` | `void clear()` | 移除所有元素 | — |
| `copy()` | `Set<T> copy()` | 新集合，元素句柄照抄（浅拷贝） | — |
| `values()` | `List<T> values()` | 一个新的`List<T>`，按插入序持有全部元素 | — |
| `toString()` | `string toString()` | `[e1, e2, ...]`（§11.2） | — |

三处返回值族与`Dict`的同形方法不同，各有理由：`add`返回`bool`（`Dict`的`set`是`void`），因为「是否插入了」正是集合要回答的全部信息；`remove`返回`bool`而非`Dict`的`0`/`1`的`int`，因为集合没有存值可交还；`values()`对应`Dict.keys()`——同样是按插入序的新快照列表——命名取自元素的视角，集合的成员就是元素本身。`Dict`自身仍不提供`values()`（§12.2）。

迭代经`values()`快照进行：`foreach (int x in s.values())`（§6.4、§12.2）；`Set`值本身不在`foreach`可迭代的源头之列（§6.4）。

`T`写`Object`时，`List`的装箱规则同样适用（§12.1）。

*资料性：*查找随`Dict`的线性扫描（§12.2），`add`、`contains`与`remove`都是O(n)，`values()`每次调用拷贝整个键表；不提供O(1)哈希查找。
