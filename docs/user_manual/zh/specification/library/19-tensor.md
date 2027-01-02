> 译文仅供参考，以英文规范为准（informative translation; the English specification is normative）。

# 19. tensor包

`tensor`包针对`int`、`long`、`float`与`double`四种元素种类的数组提供数值核函数。张量值就是普通数组（§4.10）：该包不引入新类型，元素用§5的下标读写，§4.10的数组成员原样适用。§19.1固定包形态；§19.2定义构造与形状操作；§19.3定义逐元素核函数与归约；§19.4定义矩阵乘积；§19.5定义示范层；§19.6固定错误模型；§19.7固定设备后端。

## 19.1 包形态

`tensor`是由四个模块构成的标准库包（§3.9.4）：包根声明同名的创建与激活包装函数（`tensor.full(shape, 2.5)`），`tensor.kernel`模块声明秩通用的操作核函数与逐元素比较面，`tensor.index`模块声明选择与改写族（按位置选择的`gather1d`、`where`、`sort`/`argsort`、`takeAlongAxis`、`unique`、`scatter`族与`assignInto`写入半），`tensor.device`模块声明流编排与驻留清点/传输调用。`import tensor;`把包装函数带入作用域，导入某个子模块则带入该模块的名字；每个函数都以声明它的模块的全限定名调用（`tensor.kernel.add(a, b)`、`tensor.index.where(mask, x, y)`、`tensor.device.deviceCount()`）。包名是单段的（§3.3）。它的声明是标准库的`.n`源码；核函数是由随工具链发布的原生库实现的`native`函数（§7.5），声明在`tensor.kernel`里。每个核函数都是阻塞的原生函数：它声明阻塞段（§10.1），所以在核函数运行期间调用上下文停泊、载体锁被释放。实参准入是§14.1的包规则。

每个家族都使用同名重载：编译器按实参类型挑选声明，所以元素种类来自带类型的实参——`full`的填充值、`arange`的数列三元组、其余各处的数组操作数。精确的实参匹配优先于更宽的匹配：`arange(0, 10, -3)`选中`int`重载，传`long`实参则选中`long`重载。带后缀的按种类声明（`fullI`、`arangeD`及其家族）是重载的内部实现，不属于文档面。

## 19.2 构造与形状

- `full(n, value)`返回由`value`的`n`个副本构成的秩1数组；`full(dims, value)`改为填充由`dims`描述的形状，`dims`是秩1的`int[]`。元素类型是`value`的类型；家族的每个成员都按该类型挑选。
- `arange(n)`是等差数列的下标拼写：`0`到`n - 1`、步长1、`int`元素——喂给`gather`与下标表面的形式。
- `arange(start, stop, step)`返回严格在`stop`之前的半开等差数列`start`、`start + step`、……；元素类型是三个参数的公共类型。`arange(0.0, 1.0, 0.25)`得到`0.0, 0.25, 0.5, 0.75`。
- 零填充的数组不需要核函数：定长创建`T[n]`即零初始化（§4.10）；全1数组即`full(n, 1)`。
- `uniform(dims, low, high)`按`full`的创建规则生成`dims`所述形状的数组（`dims`是秩1的`int[]`，元素数受§4.10创建上限约束），并按行主序以`low + (high - low) * u`填充每个元素——`u`逐元素取自宿主伪随机数生成器（PRNG），与`math.random`读取同一条种子流，播种后的运行经两个表面都可再生。元素种类跟随界的类型（`float`/`double`）；区间半开，`[low, high)`。
- `reshape(a, shape)`把`a`的元素按行主序读出并填入`shape`所述形状，`shape`是秩1的`int[]`；各维之积必须等于`a`的元素数，结果秩遵循§4.10的全局上限（带方括号标注的结果按标注核秩）。至多一个维度可为`-1`——由元素数除以其余各维之积推断，且必须整除。当元素本就按行主序无间隙地排列——程序创建的数组，或恰好连续选取元素的视图——结果是共享这些元素的视图；否则新建一份副本，结果绝不与`a`别名。
- `concat(a, b, axis)`沿`axis`拼接两个同秩数组：结果在`axis`维上取长度之和，其余各维取操作数的长度——这些长度必须相等。步长操作数（`transpose`的结果、步长切片）在设备后端上按记录的步长读取——拼接不做拷贝（§19.3）；宿主上先物化（一份看不见的稠密拷贝）。
- `flatten(a)`把任意秩数组的元素按行主序作为秩1数组返回——元素连续时是视图，否则是副本（与单维`reshape`同一条规则）。*资料性：*这对应NumPy的`ravel`而非NumPy的`flatten`——后者总是复制；NLang保留一词拼写与尽可能返回视图的语义。
- `transpose(a)`反转任意秩数组的各轴，`transpose(a, axes)`重排它们：`axes`是秩1的`int[]`，按结果读取的顺序把每个源轴各命名一次。两者都返回与`a`别名的视图——经转置元素的写入直达源（§4.10.9）。
- `slice(a, starts, stops, steps)`是切片下标（§4.10.9）的函数形式：三个秩1的`int[]`数组，每轴一个条目，归一化方式与视图结果都相同。
- `broadcastTo(a, shape)`返回`a`在`shape`所述形状下的视图，`shape`是秩1的`int[]`：目标各维必须等于源各维、或源该维为1（长度1的轴重复），并可在前面补足维度。重复的轴始终寻址同一个源单元；经跨多于一个位置的重复轴存储抛出`Exception`（§4.10.9），尺寸1的重复轴保持可写。元素读取、归约与序列化看到的是重复后的内容。
- `contiguous(a)`把`a`物化为稠密行主序数组：当`a`已是行主序连续——程序创建的数组，或元素本就按稠密顺序排布的视图（整行切片、任何偏移）——原样返回`a`，结果与它别名（经结果的写入直达`a`）；否则新建一份稠密副本，结果绝不与`a`别名。副本保留源的驻留（§19.7）：设备视图落地设备数组。*资料性：*这是核函数在背后默默做的事的显式形式——把步长视图喂给任何核函数都不需要拷贝，`contiguous`供调用者想要一份自己持有的稠密数组（留着、按下标取、或交给别处）时使用。

```nlang
import io;
import tensor;
import tensor.kernel;

int main() {
    int[] shape = int[2];
    shape[0] = 2; shape[1] = 3;
    double[,] m = tensor.full(shape, 2.5);   // 2x3，每个元素都是2.5
    int[] six = int[1];
    six[0] = 6;
    double[] flat = tensor.kernel.reshape(m, six);  // 单个维度 -> 秩1
    io.printLine(flat.length());                 // 6
    int[] inferred = int[2];
    inferred[0] = -1; inferred[1] = 2;
    double[,] rows = tensor.kernel.reshape(m, inferred);  // [-1, 2] -> [3, 2]
    io.printLine(rows.length());                 // 6
    return 0;
}
```

## 19.3 逐元素核函数与归约

- `add(a, b)`、`sub(a, b)`、`mul(a, b)`与`div(a, b)`逐元素施加运算符，返回操作数元素类型的数组。两个数组按§19.3.1广播；标量第二实参（`add(a, 0.5)`）施加到每个元素。整数`div`除零抛出`DivByZeroException`（§8.3）；`float`与`double`除法遵循IEEE，产出Inf或NaN（§4.2）。
- `exp(a)`与`log(a)`逐元素施加数学函数（`e`的元素次幂、自然对数），返回操作数元素类型的数组。它们只为`float`与`double`声明。
- `max(a, bound)`与`min(a, bound)`返回`a`的副本，每个元素在`bound`处被截断（从下方抬到界，从上方压到界）；元素类型是元素与界的公共类型。
- `sum(a)`以元素类型返回所有元素之和；空数组产出该类型的零值。`sum(a, axis)`沿一个轴求和并把它从形状中除去：秩2的`(3, 4)`沿轴0求和得到`(4,)`。该轴臂要求秩2或更高（§19.5.1）。
- `max(a)`与`min(a)`以元素类型返回最大与最小元素；空数组抛出`Exception`（§8.3）。
- `max(a, axis)`与`min(a, axis)`沿一个轴归约并把它从形状中除去，是与`sum(a, axis)`对称的轴臂；`int`与`long`拼写为`maxAxis(a, axis)`与`minAxis(a, axis)`，因为在int数组上，上文`max(a, bound)`的标量第二实参是截断界而非轴。具名轴臂四种元素种类全部声明，`float`与`double`也可直接调用`maxAxis(a, axis)`。与本族的每个轴臂一样（§19.5.1），它要求秩2或更高，且零尺寸源抛出`Exception`——扫描没有第一个元素可作起点。折叠以该轴的第一个元素为种子，只在遇到严格更大（更小）的元素时替换，因此开头的NaN毒化结果，而后到的NaN从不挑战：NaN输掉每一次比较，这是§19.5.3的有序比较规律，不是numpy的NaN传播规则。并列保留较早的元素——这正是折叠与`argmax`的首见索引律（§19.5.2）一致的原因。
- `mean(a)`对每种元素类型都以`double`返回算术平均值；空数组抛出`Exception`。
- `dot(a, b)`返回两个等长数组的内积。`int`与`long`重载以64位累加并返回`long`；`float`与`double`重载返回自身类型。空数组产出零。

对秩2操作数，逐元素核函数保持操作数的形状，归约则按行主序把各元素摊平后进行。视图是普通操作数：每个核函数按视图自己的形状与步长读取——归约与`dot`直接接受步长视图（`transpose`的结果、步长切片）且不做拷贝，设备后端上`matmul`与`concat`同样直接接受（§19.7）。宿主上`matmul`与`concat`会先物化步长操作数——一份程序看不见的稠密拷贝。把稠密副本当作值使用是显式的决定：`tensor.kernel.contiguous`（§19.2）按需物化步长视图。

```nlang
import io;
import tensor;
import tensor.kernel;

int main() {
    double[] a = tensor.arange(0.0, 1.0, 0.25);    // 0.0 0.25 0.5 0.75
    double[] b = tensor.full(4, 2.0);
    double[] c = tensor.kernel.add(a, b);                 // 2.0 2.25 2.5 2.75
    io.printLine(tensor.kernel.sum(c));                       // 9.5
    io.printLine(tensor.kernel.dot(a, a));                    // 0.875
    double[] e = tensor.kernel.exp(c);                    // 逐元素e^x
    double[] lo = tensor.kernel.max(a, 0.5);              // 0.5 0.5 0.5 0.75
    return 0;
}
```

### 19.3.1 广播

双数组核函数按右对齐的广播规则配对元素，与NumPy的规则相同：秩可以不同——维数较少的操作数在前面补上长度1的轴——每个对齐轴上两个长度必须相等、或其中之一为1；结果在每个轴上取较大的长度，长度1的操作数轴重复其单一取值。

import tensor.kernel;
```nlang
double[,] m = tensor.full([3, 4], 0.0);   // dims的写法见§19.2
double[] bias = tensor.full(4, 1.0);
double[,] biased = tensor.kernel.add(m, bias);   // (3,4)+(4,)：各行重复
```

既不相等也不为1的轴对抛出`Exception`，消息携带两个形状（§19.6）。

## 19.4 矩阵核函数

`matmul(a, b)`返回两个数组的矩阵乘积。两个矩阵轴就是最后两维：`[aRows, aCols] * [bRows, bCols]`产出`[aRows, bCols]`，且内部维度必须匹配。秩3及以上的实参按批处理：矩阵轴之前的各维构成批网格，两个网格按§19.3.1的方式右对齐——秩2实参就是一个矩阵，共享给对方的整个批。批轴必须相等、或其中之一为1；为1的一边拉伸到对方的长度，零角也不例外：批维为0的实参配秩2矩阵仍是空批——没有行可复制。其余情形抛出`Exception`，消息携带两个形状（§19.6）。秩1实参抛出`Exception`——两个向量的乘积是`dot`（§19.3）。算术遵循全语言统一的规则（§4.2）：`int`与`long`回绕，`float`与`double`遵循IEEE。步长操作数（`transpose`的结果、整行切片）在设备后端上按记录的步长读取——乘法不做拷贝（§19.3）；宿主上先物化（一份看不见的稠密拷贝）。

import tensor.kernel;
```nlang
int[,] m = [[1, 2], [3, 4]];
int[,] t = tensor.kernel.transpose(m);      // [[1, 3], [2, 4]]
int[] f = tensor.kernel.flatten(m);         // [1, 2, 3, 4]
int[,] p = tensor.kernel.matmul(m, m);      // [[7, 10], [15, 22]]
int[,,] batch = [[[1, 2], [3, 4]], [[5, 6], [7, 8]]]; // 批大小2
int[,,] q = tensor.kernel.matmul(batch, m); // (2,2,2)：q[0]=[7,10;15,22]，
                                     //       q[1]=[23,34;31,46]
```

## 19.5 示范层

该包的六个函数构成这一示范层。其中四个——`relu`、`softmax`、`sigmoid`与`crossEntropyLoss`——是用NLang本身编写的组合，声明在包根的`.n`文件里，像任何库函数一样可读可改（§3.9.4），组合native核函数而不新增核函数；`tanh`与`reluGrad`是声明在`tensor.kernel`里的native核函数。六个函数如下：

- `relu(a)`从下方把数组截到零（`max(a, 0)`），为`float`与`double`声明——整数元素没有激活语义。
- `softmax(x)`对平移后的元素（`x - max(x)`，防止大输入让`exp`溢出）取指数，再按它们的和归一；结果总和为1。双数组形式`softmax(x, axis)`改为沿轴归一：秩2的logit批次用`softmax(logits, 1)`对每行做softmax。轴臂要求秩>=2。
- `sigmoid(x)`即`1 / (1 + exp(-x))`，由整组原语组合而成。
- `tanh(x)`走向量化的tanh通道。
- `reluGrad(dOut, z)`是ReLU门反向：梯度恰好流向`z > 0`的位置（`z = 0`处门关）。
- `crossEntropyLoss(logits, labels)`计算独热`labels`对`softmax(logits)`的交叉熵：`-sum(labels * log(softmax(logits)))`。形参是秩1的：秩2的批次先经`flatten`摊平（§19.2）。

```nlang
import io;
import tensor;
import tensor.kernel;

int main() {
    double[] logits = [2.0, 1.0, 0.1];
    double[] labels = [1.0, 0.0, 0.0];
    double loss = tensor.crossEntropyLoss(logits, labels);
    io.printLine(loss);                    // ≈ 0.417（argmax的软目标）
    double[] shifted = tensor.kernel.sub(logits, [1.0, 1.0, 1.0]);  // [1, 0, -0.9]
    double[] act = tensor.relu(shifted);                     // [1, 0, 0]
    io.printLine(act[2]);                  // 0——截到零
    return 0;
}
```

## 19.5.1 数组算术运算符

算术运算符下沉到与`tensor`包相同的内核——数值数组上的`a + b`即`tensor.kernel.add(a, b)`，广播规则同§19.3.1，元素种类规则也一致。标量在任意一侧走标量臂（`2 * x`即`tensor.kernel.mulScalar(x, 2)`）；`s - a`与`s / a`下沉到`tensor.kernel.rsubScalar`/`tensor.kernel.rdivScalar`（标量在左），`-a`下沉到`tensor.kernel.neg`。一元负号与此处的所有逐元素形式一样，只为`int`、`long`、`float`、`double`声明。运算符要求先导入包——包内任意一条导入都驱动下沉（`import tensor;`、`import tensor.kernel;`、`import tensor.*;`……）——它们是`tensor.kernel.*`调用的拼写，不是独立的核心表面。

```nlang
import tensor;

int main() {
    float[] a = tensor.arange(0.0f, 2.0f, 1.0f);   // 0 1
    float[] b = a * 2.0f - a;                   // 仍是[0, 1]
    float[] c = 1.0f - a / 2.0f;
    a = a + b;
    float[,] m = float[2, 2];
    float[,] m2 = (m + m) * 2.0f;               // 秩2同样广播
    return 0;
}
```

*已知限制。*数组上的复合赋值（`a += b`）未做下沉——请使用运算符形式的普通赋值。元素种类`byte`/`ubyte`无数组算术。秩1数组配轴臂在整个归约族上一律被拒绝——`sum(v, 0)`与`max`/`min`/`maxAxis`/`minAxis`拼写抛出`Exception`，消息指回全归约形式（`sum(v)`、`max(v)`）；`argmax(v, 0)`与`argmin(v, 0)`则直接抛出`Exception`——这个动词没有全归约形式可回退。数组存储中的浮点下标（`grid[3.0, j]`）不做转换——请以`int`索引。

## 19.5.2 下标与比较原语

下标表面把训练与评估代码里最后的逐元素循环去掉——收集每一行的标签logit、找出一行的胜者、统计预测命中真值的行数。

两种下标世界容易混淆。语言自身的下标位置（`a[-1]`、`s[-1]`、`li[-1]`、切片的标量轴）会回绕：负索引从尾计数（§4.10.6）。本包的下标格——`gather`与`gather1d`的格、`takeAlongAxis`与`scatter`的格、`oneHot`的标签——是数据载荷而非位置，不回绕：负的格就是越界。归约与排序的`axis`参数同样不是下标位置，而是操作参数：有效范围是`0`到秩减一，负值被拒绝（不回绕），不小于秩的取值同样被拒绝。

- `gather(a, axis, indices)`对每个非轴位置取一个元素：`indices`为每个输出元素持有一个条目（其长度等于`axis`以外各维之积），`indices[i]`按行主序命名第i个非轴位置的轴下标，结果去掉轴维。对秩2的logit批次，`gather(logits, 1, labels)`逐行读出`logits[i, labels[i]]`——损失项的标签收集拼写。秩1源退化为普通花式索引：去掉唯一的轴后没有可走的位置，`gather(v, 0, indices)`返回`v[indices[i]]`，长度与`indices`一致。视图是普通操作数——寻址沿记录的步长进行。
- `gather1d(a, indices)`把那个秩1选择做成独立的原语：`indices`是`int`数组，每个下标一个输出元素，结果是长度与`indices`一致的新连续数组（拷贝而非视图）。语言的下标读取`a[indices]`正是解析为这个调用（§4.10.5）。越界下标抛出`IndexOutOfBoundsException`，消息点名下标与范围（这些载荷格不回绕），非空源配空`indices`得到空结果——`gather`家族的契约原样保留。带步长的视图按记录的步长寻址，产出结果始终连续。秩不是1的源抛出可捕获的基类`Exception`，消息点名`gather1d`、指回`gather`。
- `argmax(a, axis)`与`argmin(a, axis)`返回轴上胜者的int下标数组，覆盖其余各维——每个非轴位置一个下标；并列时保留扫描顺序的第一个，四种元素种类全部声明（含`long`）。胜者遵循与`max(a, axis)`相同的种子优先折叠（§19.3），NaN同样如此：开头的NaN保住胜者下标，后到的NaN从不领先。
- `sort(a, axis)`与`argsort(a, axis)`把每条轴线独立按升序整理，返回同形状的新数组（`sort`）或将它排好序的int32排列（`argsort`）。排序是稳定的——相等元素保持原有相对顺序；浮点遵循numpy的NaN规则：NaN单元排到线尾。秩1拼写经`gather`可往返：`gather(a, 0, argsort(a, 0))`即排好序的数组；更高秩的排列逐线以元素索引读出。
- `takeAlongAxis(a, axis, indices)`按配对的轴线读出：`out[line, k] = a[line, indices[line, k]]`。indices与源同形状（`argsort`的输出直接可用——`takeAlongAxis(a, axis, argsort(a, axis))`在任何秩都即排好序的数组），每个下标都做界检：越界抛出`IndexOutOfBoundsException`，消息点名下标与范围（这些载荷格不回绕）。
- `unique(a)`按行主序展平（任意秩）并返回排序后的去重值为秩1数组；`uniqueCounts(a)`返回对齐的计数——两者逐格一致，且`sum(uniqueCounts(a)) == a.length()`。一段NaN去重为线尾的单个NaN；空数组产出空结果。
- `eq(a, b)`对同元素种类的两个数组逐元素比较（适用§19.3.1的广播规则），返回int的0/1数组；浮点遵循IEEE的`==`——NaN与任何值都不相等。
- `oneHot(labels, n)`把秩1的int标签数组映射为float的`[len, n]`数组，每行的标签处置1——分类器训练步的目标拼写。

### 19.5.3 比较算子与掩码

在数值元素数组（`int`、`long`、`float`、`double`）上，六个比较算子都是逐元素的：`==`、`!=`、`>`、`>=`、`<`、`<=`逐格比较（适用§19.3.1的广播规则，任一侧可为标量），产出int的0/1掩码——与`eq`产出的掩码同型，所以`tensor.kernel.sum(a > 0)`数出正元个数，`where`直接消费这些掩码。浮点遵循IEEE排序：NaN在一切有序比较与`==`中为假、在`!=`中为真。非数值元素种类的数组，其`==`/`!=`保持恒等比较（同一数组的两个名字比较为真），`a == null`也保持null判别——两种形式都不降低为掩码。

```nlang
import tensor;
import tensor.kernel;
import tensor.index;

int main() {
    float[] f = tensor.arange(0.0f, 3.0f, 1.0f);
    int[] pos = f > 0.0f;              // [0, 1, 1]掩码
    float[] relu = tensor.index.where(pos, f, 0.0f);
                                       // relu拼写
    float[,] logits = tensor.full([2, 3], 0.0f);
    int[] labels = int[2];
    labels[0] = 2; labels[1] = 0;
    float[] picked = tensor.kernel.gather(logits, 1, labels);
                                       // logits[i, labels[i]]
    int[] pred = tensor.kernel.argmax(logits, 1);
                                       // 每行的胜者
    int hits = tensor.kernel.sum(tensor.kernel.eq(pred, labels));
                                       // 命中的行数
    float[,] hot = tensor.kernel.oneHot(labels, 3);
                                       // [len, 3]独热行
    return 0;
}
```

### 19.5.4 Where与Scatter

- `where(mask, x, y)`逐元素选择：掩码格非零取`x`，为零取`y`——relu习语即`where(f > 0.0f, f, 0.0f)`。掩码必须是`int`或`long`数组（比较算子的输出）；`x`与`y`是共享一种元素种类的数组或标量，三者一起广播（§19.3.1）。结果的元素种类即`x`/`y`的种类。
- `scatter(a, axis, indices, values)`是`gather`的写孪生：逐位置写入`out[position][indices[i]] = values[i]`，每个下标一个值，返回新数组（`a`不变——值语义，与所有张量函数一致）。`values`可为数组（长度与下标个数一致）或标量（广播到每个被写的格）。越界下标——负数或越过末端，任一界——抛出`IndexOutOfBoundsException`；这些载荷格不回绕。
- `scatterAdd(a, axis, indices, values)`是累加孪生：逐位置加上`out[position][indices[i]] += values[i]`，重复下标累加——每次贡献都落账，反向传播的拼写正需要它（embedding的backward对每个token出现加一次，绝非last-write）。值语义与`scatter`一致；越界抛出同一个异常。
- `scatterAddInto(a, indices, values)`是秩1数组的原地累加——梯度缓冲的拼写；加法落在`a`自身的格上，其余与`scatterAdd`一致。设备后端下标相撞时，浮点累加顺序在ULP级不确定（atomic的契约；PyTorch记载同样行为）——小整数的和保持精确。

语言的花式索引赋值降低到同一条写路径的原地形态：在秩1数值数组上，`a[indices] = values`（values为数组或标量）原地变异`a`自身的格——`indices`是位置清单：每个下标格命名一个被写的位。赋值对越界下标抛出同一个`IndexOutOfBoundsException`；基座不是秩1时抛出可捕获的基类`Exception`，指回`tensor.index.scatter`。它的读取孪生是下标读取`a[indices]`，解析为`gather1d`（§4.10.5、§19.5.2）。比较算符的0/1输出在这两种形态下本身就是位置清单：`a[a > 0]`读出的是位0和位1的元素（每个位按其在下标格中出现的次数读取），不是非零位的元素——按谓词选择要用`where`（读）或scatter家族（写）拼写，而`argsort`这类排列才是下标形态想要的位置清单。

切片左值形态经`tensor.index.assignInto`写穿视图（切片赋值语句，以及复合
`m[sel] += v`族：读取视图、逐格算术、经同一视图写回——base与下标
只求值一次，广播兼容的value由算符形状规则承载）。混合slice+整型
下标，以及数组值下标项在视图家族之外的定位，见数组章节的切片一节。

```nlang
import tensor;
import tensor.index;

int main() {
    int[] a = tensor.arange(0, 6, 1);
    int[] idx = int[2];
    idx[0] = 5; idx[1] = 0;
    int[] scattered = tensor.index.scatter(a, 0, idx, 42);
                                       // [42, 1, 2, 3, 4, 42]
    a[idx] = 42;                       // 原地：同一批格
    int[] zeroed = tensor.index.where(a > 4, a, 0);
                                       // 掩码选择
    return 0;
}
```

语言的切片赋值降低到免累加的写半边：`m[0:2, 1:3] = v`把`v`写到切片视图的格上（视图的步长把每次写入路由到拥有记录）。value广播覆盖每格（标量），或与视图广播兼容（数组：右对齐各维相等、或某侧为1，秩仍须精确）——其余抛出`Exception`。广播轴视图只读：赋值抛出异常而非写穿折叠。设备后端下写入经步长感知核落在拥有者的缓冲上。

## 19.6 错误行为

每次张量失败都是`Exception`家族的一个可捕获值（§8.3）。`null`数组实参抛出`NullPointerException`。负的创建长度、或越过§4.10创建上限的元素数，在创建位置抛出`IndexOutOfBoundsException`；负的`reshape`维度（单个推断的`-1`除外）抛出同一个类。`arange`在生成之前检查其元素数，数列会超出上限时抛出`Exception`。零的`arange`步长、或无法朝`stop`推进的步长，抛出`Exception`。双操作数核函数中的广播不匹配、`reshape`的形状其长度与目标秩不符、其乘积与元素数不符或其`-1`推断不整除、`transpose`的重排漏掉或重复某个轴、`broadcastTo`的目标形状源形状无法填满、`sum`、`maxAxis`、`minAxis`、`argmax`、`argmin`、`sort`、`argsort`、`takeAlongAxis`或`scatterAdd`的轴在数组的秩之外、`slice`的列表长度与秩不符、`concat`的操作数在秩或非`axis`维上不一致，以及对零尺寸源调用`max`、`min`、`maxAxis`、`minAxis`、`argmax`、`argmin`、`mean`、`sort`、`argsort`、`takeAlongAxis`或`scatterAdd`，都抛出`Exception`；形状与长度不匹配的消息会点名两侧，轴类消息会点名轴与秩。`gather`或`takeAlongAxis`的某个下标越过轴范围、`oneHot`的某个标签越过类别范围，或`scatter`、`scatterAdd`、`scatterAddInto`（含花式索引赋值）经越界下标写入，抛出`IndexOutOfBoundsException`，消息点名下标与范围；`gather`的下标个数与非轴位置个数不符，抛出`Exception`。`gather`的采集轴是零维时抛出`Exception`；零尺寸的源数组只要采集轴非零维，就采集出空结果（其非轴位置个数为零）。`uniform`的`low`大于`high`抛出`Exception`。切片赋值的value与视图形状不广播兼容、或视图只读（广播轴），抛出`Exception`；无tensor包时语句是编译期错误。

*资料性：*诊断消息的写法形如`matmul`的`tensor.kernel.matmul: shape mismatch (2x3 vs 2x2)`、逐元素核函数的`tensor: shape mismatch (2x3 vs 2x2)`。

> 实现注记。核函数在`nlang_tensor.dll`中以原生代码运行，经由固定视图读写数组载荷，所以一次核函数调用取代一整个解释器循环。*资料性：*对随包发布的构建实测，逐元素加法约为手写循环的49倍，`dot`约为117倍；这些数字描述当前实现，并非语言承诺。

## 19.7 设备后端

核函数可以运行在加速器上。语言本身没有变化——同样的程序、同样的数组、同样的结果——设备只是部署细节，不是程序细节。本节固定设备如何被选择、哪些数组驻留在其上，以及部署要发布什么。

### 选择

`nvm`用`--tensor-backend`指定后端（见[nvm页](../../cli-tools/nvm.md)）：

```
nvm --tensor-backend cuda app.npkg
```

同一个值也可以用环境变量`NLANG_TENSOR_BACKEND`设置；命令行标志覆盖该变量。接受的取值是`cpu`、`cuda`、`auto`与`mirror`。

默认值是`auto`。`auto`探测已安装的设备后端，使用第一个驱动成功启动的；若一个都没有，则无提示地落回`cpu`。因此一次构建处处可运行：在有GPU的机器上核函数被加速，在没有的机器上在宿主运行，程序不变。在CUDA插件缺席时选择`cuda`是错误而不是落回——点名一个你期望的后端却静默跑在宿主上，是一种谎话。插件在场但启动失败同理：`auto`向错误流写一行并继续跑在`cpu`上，因为装坏了值得一次报告。`mirror`是宿主侧的测试后端：它在普通宿主内存上跑遍每条设备路径，使得设备代码可以在没有GPU的机器上验收。`cpu`始终走宿主路径。

`tensor.device.backend()`按名报告活动后端（`"cpu"`、`"cuda"`或`"mirror"`），`tensor.device.deviceCount()`报告它有几个设备：`cpu`没有、`mirror`恰好一个、`cuda`报告CUDA设备数。两者合起来让程序可以陈述自己的设备选择；`deviceCount()`同时也是创建流时可点名设备的上界。

### 数组驻留在哪里

当有设备后端活动时，语言创建的四个数值元素种类（`int`、`long`、`float`、`double`）跟随设备（§4.10.2）：`float[3]`、`Array(dims)`与张量创建家族都铸出设备驻留数组。`byte`与`ubyte`数组从不离开宿主——它们是I/O缓冲域（文件与网络载荷），那里出现设备指针就成了外部解引用。

数组按需移动，而非意外移动。`tensor.device.toDevice(a)`把一份拷贝落到活动设备上，`tensor.device.toHost(a)`落回一份；已在目标上的操作数原样返回，所以两者都可无条件调用；在流作用域里，省略设备的写法跟随作用域的设备。点名设备的写法`tensor.device.toDevice(a, device)`把拷贝落到指定设备上：宿主操作数上传，设备操作数跨设备搬运——硬件允许点对点访问时直传，否则经锁页内存中转——设备编号必须小于`deviceCount()`，越界抛出。视图的`toDevice`把视图的元素物化进设备拷贝。操作数驻留不一致的核函数抛出`Exception`，点名两侧（设备侧带编号）与修法：

```
tensor: operands on different devices (cuda:0 vs host);
        move them with tensor.device.toDevice/toHost
```

### 读写一个设备数组

对设备数组做下标时，每次访问读写一个元素，每次都把该元素跨设备边界传输一次。这与PyTorch或CuPy数组上的`tensor[0]`是同一语义——透明的元素访问，不是整个数组的拷贝。打印或序列化一个设备数组时，载荷被一次性整块传输，而非逐元素。

*资料性：*逐元素索引设备数组的热循环，每个下标都付一次传输。把循环改写成张量核函数（`tensor.kernel.add`、`tensor.kernel.sum`等），数据就只移动一次。元素级下标适用于程序的交互与I/O边缘，而不是内循环。

### 执行模型

设备工作是异步的：张量操作把内核排入设备后即返回、不等它完成，一串设备操作因此流水线化，而不必每个操作付一次等待。整块传输（整数组staging或`toHost`/`toDevice`块）在第二条流上运行，与计算流已排队的内核重叠，事件握手保持两条流的先后。在程序能观察到结果的每个点上，结果都保证完整——读写一个元素、打印或序列化、`tensor.device.toHost`与`tensor.device.toDevice`、标量归约（`tensor.kernel.sum`、`tensor.kernel.dot`、`tensor.kernel.max`、`tensor.kernel.min`、`tensor.kernel.mean`）——这些点会等待此前排入的全部设备工作。程序观察不到做了一半的设备数组。设备内存是流有序的（底层即`cudaMallocAsync`/`cudaFreeAsync`）：分配与释放在流内排序，如同任何内核；同流复用由驱动自身的序列化保证安全；跨同步时内存保持驻留。

语言层面抛出的设备错误——整数除零、负的`gather`下标、越界的`oneHot`标签——都在操作当场抛出，与宿主路径一致。设备运行内核期间发现的故障（例如非法访问）在下一个观察点浮出，而不是在引发它的操作处——设备后端把失败保存在粘性寄存器里，每个观察点先以数据形式排空它再做自己的工作，故障不会丢失；见下方已知限制。同一契约覆盖设备自身的资源失败：设备内存耗尽在分配位点抛出；垃圾回收的释放路径从不抛异常——释放失败进入粘性寄存器，在下一个观察点浮出。

### 流编排

上面的执行模型把操作在一条设备流上流水线化。相互独立的任务块还能更进一步、并发运行：流编排原语让程序显式地、按作用域地控制每个操作落在哪条流上。

import tensor.device;
```nlang
int s = tensor.device.streamCreate();   //新流句柄
tensor.device.streamPush(s);            //此后操作排入s
//……任务块的工作排入这条流……
tensor.device.streamPop();              //回到外层流
tensor.device.streamJoin(s);            //主流等待s
tensor.device.streamDestroy(s);         //释放句柄
```

`streamPush`/`streamPop`像花括号一样嵌套：两者之间的所有操作都落在被推入的流上，嵌套的底层是主流。没有配对`streamPush`的`streamPop`抛出异常。`streamJoin`固定交接顺序：join之后，主流的操作能看到被汇合流写入的一切，因此join后再消费该流的产出没有数据竞争。

多设备后端上，创建可以点名流取自哪个设备：`tensor.device.streamCreate(device)`。句柄携带该设备，推入它就把该作用域新建的数组路由到那个设备。计算跟随操作数：推入作用域内，活在该设备上的操作数就把核函数带到那个设备上执行；仍活在别的设备上的操作数当场抛出`Exception`，点名两侧与修法——`tensor.device.toDevice(a, device)`把它搬过来。`tensor.device.deviceCount()`报告上界——`cpu`是`0`、`mirror`是`1`、`cuda`是CUDA设备数——越界的设备抛出；设备`0`在每个后端都可点名，`cpu`也不例外。新建的句柄在那个设备上指一条自己的流，与该设备的主流是两回事；主流在每个后端都有自己的名字：句柄`0`。推入`0`就把作用域路由到设备`0`上、跑在主流上；`cpu`与`mirror`上每个界内的创建都交回那个`0`。省略设备的写法的含义不变：在创建它的作用域所属的设备上创建，在主流上就是设备0。

并发之下随机数依然协调：push作用域内的`tensor.uniform`取到全局随机序列中一段私有、互不重叠的窗口，窗口在调用发生的时刻固定（按程序顺序，与执行顺序无关）——各任务块不会取到彼此的数。主流上（任何push作用域之外）取的uniform直接沿这条序列走。引擎每次运行从任意种子出发；`tensor.seed(s)`把它钉住——种子化的程序每一次运行都重放同样的取值，主流与每个push作用域皆然。

在`cpu`与`mirror`后端上，每个界内的流调用都成功且不做任何事——设备上界检查加入了这些写法本就处处共享的行为：同样的程序文本、同样的取值、同样的结果，`deviceCount()`的上界拒绝也一样——只有墙钟不同。`examples/mc_streams`用四条并发流在这个表面上估计π；`tests/bench/mc_streams_torch_bench.py`把它的墙钟与同一负载的PyTorch写法做对比。`examples/mnist_mlp/mnist_ddp.n`则把同一个表面用在两块设备上：MNIST感知机的每个小批次按设备各切一个分片，参数经点名设备的`tensor.device.toDevice`搬过去，梯度各自算完再以均值归并后更新——不足两块设备的机器得到带理由的跳过而非失败（守卫就是`tensor.device.deviceCount()`报出的设备数）。

### 部署

CUDA后端是一个插件：`nlang_tensor_cuda.dll`与`nlang_tensor.dll`同在原生目录里。Windows发布包同时携带这两个文件，因此一份安装产物服务两类机器：有CUDA驱动的机器上，默认的`auto`启用设备后端并在其上运行；没有GPU、或省略了插件的机器上，同一份包无需任何配置即落回`cpu`。宿主运行时从不链接GPU驱动，所以没有插件的构建在没有GPU的机器上照常运行。

后端契约与设备无关：将来的加速器（例如ROCm/HIP）只需按同一契约发布一个同目录的插件DLL（动态链接库），核心零改动。

### 跨后端一致性

设备路径抛出的异常类与消息文案和宿主路径逐字相同——整数除零的`DivByZeroException`、越界`gather`下标的`IndexOutOfBoundsException`——所以为宿主写的`catch`在设备上同样读得通。浮点结果跨后端可能在末位不同（宿主与设备使用不同的归约次序）；跨后端断言精确相等的程序，是在断言一个实现细节。

### 已知限制

* 设备运行内核期间发现的故障（例如非法访问）在下一个观察点上报——粘性寄存器在每个观察点以数据形式排空，故障不会丢失——延迟归因，与主流设备栈相同的取舍。在故障之后只做输出（打印）、再无任何张量操作的窄场景里，输出可能是错值而非抛异常。
