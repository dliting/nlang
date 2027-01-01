# ncc —— 编译与执行

ncc把源码编译为字节码产物，可选立即执行。它是日常开发的入口：写好一个`.n`想马上看结果，直接`ncc <文件>`；要产出交给nvm运行或ndb调试的模块，用`build`形态；多文件项目交给`-p`。构建脚本与自动化流水线同样用它。产物分两种形态：单文件编译产出`.ncu`单元映像，项目编译产出`.npkg`程序包（见「产物与加载期链接」）。

## 调用形态

| 形态 | 命令 | 行为 |
|---|---|---|
| 编译并执行 | `ncc <source.n> [-o out.ncu] [-I <dir>...]` | 编译后立即运行 |
| 仅编译 | `ncc build <source.n> [-o out.ncu] [-I <dir>...]` | 产出 .ncu |
| 项目：编译并执行 | `ncc -p <project.nproj> [-o out.npkg] [-I <dir>...]` | 整项目编译后运行 |
| 项目：仅编译 | `ncc build -p <project.nproj> [-o out.npkg]` | 产出 .npkg |
| 仅执行 | `ncc run <program.ncu\|.npkg> [-I <dir>...] [--lock <nlang.lock>]` | 等价nvm；除`-I`、`--lock`与`--verbose`/`-v`外的多余参数报错 |

## 标志

| 标志 | 适用形态 | 说明 |
|---|---|---|
| `-o <path>` | 形态1-4 | 输出路径——单文件形态给`.ncu`、项目形态给`.npkg`；重复给报错 |
| `-p <nproj>` | 项目形态 | 不可与源文件位置参数同用；重复给报错 |
| `--no-warn` | 形态1-4 | 抑制隐式转换的精度损失警告（`loses precision`一族）；其余警告（如`Empty statement will be ignored.`）仍会报告 |
| `--no-debug-info` | 形态1-4 | 产出各函数行号表为空的模块：产物更小，但回溯无行号、断点与单步不可用（见[在nide中调试](../getting-started/debugging.md)） |
| `-I <dir>`（或`-I<dir>`连写） | 形态1-5 | 库搜索路径，可多次给：编译期查找被import的`.n`与外部`.ncu`/`.npkg`，运行期定位全部依赖成员与native动态库 |
| `--lock <path>` | 形态5 | 声明工程锁`nlang.lock`：其商店目录进入`project packages`搜索层，全部商店文件在执行前校验（见[npkg](npkg.md)） |
| `--verbose` / `-v` | 形态1-5 | 打印解析后的导入搜索路径——每行一个目录，括注来源层——随后照常执行（列表形态与nvm相同） |

形态5（`ncc run`）不接受`--no-warn`与`--no-debug-info`，与`-o`、`-p`一样按多余参数报错。错误与诊断信息打到stderr，`Compiled successfully:`成功行打到stdout。常见错误形态：

```text
Error: option -o given more than once.
Error: option -o requires a value.
Error: unexpected extra argument 'extra.n'.
Error: 'examples/hello_project/hello_project.nproj' looks like a project file; use -p examples/hello_project/hello_project.nproj
```

（把 .nproj当源文件位置参数喂入时，ncc直接提示改用`-p`。）

## 产物与加载期链接

NLang的产物**不含库代码**：每个参与编译的源文件产出一幅独立的**单元映像**，跨包符号（如`io.printLine`、`utils.helper.answer`）在映像里以**导入引用**记录。执行时，加载器沿库搜索路径发现全部依赖——`io.npkg`、`math.npkg`这样的标准库领域包、外部`.ncu`——与产物一起链接成唯一的运行期模块。nvm、`ncc run`与ncc的编译后立即执行走的都是同一条装载 + 链接路径，行为一致。

- **`.ncu`（单元映像）**——单文件编译的产物，承载入口单元。运行它时，它import的外部模块必须仍在搜索路径上可定位（标准库随工具链分发，自动找到；第三方库须`-I`指路或设`NLANG_PATH`）。
- **`.npkg`（包归档）**——项目编译的产物：项目里每个单元一个成员（成员名即模块路径），并带一条入口记录。库包使用同一容器但不带入口记录，其成员表就是编译期导入面。程序包可执行，不是编译期导入提供方。标准库的十三个包是：包含`thread`与`concurrent`的`concurrent.npkg`，以及以同名模块为主体的`io.npkg`、`math.npkg`、`fs.npkg`、`tensor.npkg`、`net.npkg`、`http.npkg`、`url.npkg`、`system.npkg`、`gzip.npkg`、`regex.npkg`、`json.npkg`与`web.npkg`——其中`http.npkg`另含子模块`http.client`，`web.npkg`另含§3.9.4列出的十一个子模块。

缺包时诊断一次报清，并列出已搜索的全部目录：

```text
Runtime error: nloader failed:
  module 'lib' not found (searched: <目录>, ...)
```

先检查`-I`与`NLANG_PATH`是否覆盖了依赖所在目录。

## 默认输出位置

不带`-o`时，产物位置按形态分两种：

- **单文件形态**（`ncc <source.n>` / `ncc build <source.n>`）：写在**当前工作目录**，文件名取源文件名主干——不是源文件旁边。在别的目录里找不到产物时先想到这一点。
- **`-p`形态**（`ncc -p <nproj>` / `ncc build -p <nproj>`）：写在**.nproj所在目录**，包名取项目名（产物为`.npkg`）；此时成功行显示产物的完整路径。

`.nproj`的`outputDir`属性可以重定向产物：相对路径相对项目文件解析，绝对路径则整体替换输出目录。

## 多文件项目 .nproj

```xml
<?xml version="1.0" encoding="UTF-8"?>
<Project name="hello_project">
  <Sources>
    <File path="main.n"/>
    <File path="utils.n"/>
  </Sources>
</Project>
```

`name`是输出模块名（缺省取文件名主干），`outputDir`可选重定向`.npkg`（相对项目文件），`File`路径相对项目文件所在目录。完整示例见`examples/hello_project/`。

## 工程依赖与锁

`.nproj`可以声明版本与依赖，交给[npkg](npkg.md)解析：

```xml
<?xml version="1.0" encoding="UTF-8"?>
<Project name="app" version="1.0.0">
  <Sources><File path="main.n"/></Sources>
  <Dependencies>
    <Dep name="libfoo" range="^1.0.0"/>
  </Dependencies>
</Project>
```

声明了`version`的工程，编译时把身份清单嵌进`.npkg`成员`package.manifest`（格式见[29章](../specification/formats/29-npkg.md)）。声明了`<Dependencies>`的工程，编译前必须先有`npkg install`写下的`nlang.lock`：ncc只消费锁，不解析、不碰注册表。锁不在、锁里记录的依赖块哈希与当前`.nproj`不符，或者商店里缺文件，都会在编译开始前报错，并指向`npkg install`。锁校验通过后，每个包的商店目录进入导入搜索的`project packages`层，被import的依赖从商店解析。

没有`<Dependencies>`的工程忽略身边的旧锁。

## 库搜索路径

被`import`的模块按一组有序目录查找。编译期先考虑所有源码匹配项；没有源码提供该模块时，ncc再查找独立`.ncu`映像与库包成员表。目录顺序是：`-I`指定的目录、`.nproj`的`<ImportPaths>`、工程依赖的商店目录（`project packages`层，来自锁校验）、源文件或项目目录、环境变量`NLANG_PATH`（Windows以`;`、POSIX以`:`分隔），最后是标准库目录等系统缺省。重复目录只保留第一次出现。产物臂内部靠前目录优先；源码则在整个搜索路径上优先于产物。商店里的同名包排在标准库之前是刻意设计：锁里装着的就是精确闭包，理应盖过随工具链分发的同名包。同一组目录在运行期继续服务依赖装载（`.ncu`文件与`.npkg`成员）和native动态库加载。`--verbose`（短写法`-v`）让ncc在开始编译之前打印这份解析后的顺序（每行括注来源层，如`(-I)`、`(project import paths)`、`(project packages)`、`(local directory)`、`(NLANG_PATH)`、`(system)`）。

`.nproj`可用`<ImportPaths>`持久化搜索目录（路径相对项目文件存储）：

```xml
<Project name="app">
  <Sources><File path="main.n"/></Sources>
  <ImportPaths><Dir path="../libs"/></ImportPaths>
</Project>
```

混合库的宿主原生库（§7.5）经`<Natives>`打包进档案：

```xml
<Project name="mylib">
  <Sources><File path="mylib.n"/></Sources>
  <Natives><Native path="nlang_mylib.dll"/></Natives>
</Project>
```

`Native`路径与`File`路径一样相对项目文件所在目录解析。库以原生成员身份随`.npkg`分发（§28.3）：没有导入会解析到它——导入只见单元成员——运行期先把它抽取到包缓存再装载（§28.5），使用方既不需要库文件本体，也不需要为它单列搜索目录。

完整的六层顺序、`native`库以及在nide中的图形配置，见[包与导入查找](../specification/03-program-structure/packages.md)。

使用`ncc --verify main.n`检查函数契约和断言。持续集成可使用`--strict --policy checks.xml --format=json`核对受保护目标。

## 验证函数

验证需要Z3。可用`--z3`指定可执行文件路径，也可以将其所在目录加入PATH。普通编译无需Z3。`--timeout-ms`设置单次查询的毫秒上限，默认为5000。验证模式只分析源码，不运行用户程序。

将已接受的源码和独立样例放在受信任的位置。下面的策略保护返回输入值的函数identity，基线文件路径相对于策略文件。

```xml
<verification baseline="accepted.n">
  <target name="Int32 identity(Int32 x)">
    <example name="zero" inputs="0" expected="0"/>
  </target>
</verification>
```

运行`ncc --verify --strict --policy checks.xml --format=json main.n`。样例输入按形参顺序排列，用空格分隔。省略expected表示应拒绝该输入。严格比较要求函数返回标量。从`ncc --verification-index main.n`复制完整的验证目标名，包括参数类型和参数名。例如，`Int32 identity(Int32 x)`和`Long identity(Long x)`分别选择两个重载。

人工智能（AI，artificial intelligence）起草的策略目标可以带`pending="true"`属性，表示它的契约和样例还没有经过独立确认。严格模式遇到这类目标会给出一条`MissingProperty`检查项并阻断合并门，不会把它当作通过依据。非严格模式下该属性无效。取值只有`true`和`false`。

JSON报告的`functions`按函数分组。每组包含签名`function`、结论`conclusion`和检查列表`checks`。有检查失败时结论为`defective`，否则有阻断项时为`incomplete`，其余为`passed`。遇到不支持的写法不再中止函数验证：该写法记为`Unsupported`，之后的义务记为`Unknown`；已经发现的失败仍使结论为`defective`。每条检查记录发起验证的`target`、被检查的`function`、稳定类别`category`、说明`message`和源码位置。同一个被调用函数可由不同目标触发检查。`totals`按状态统计检查次数，包含重复检查。整体验证结论见`gate`。

调用带契约的函数时，验证按契约推理：`requires`在调用点检查，`ensures`在被调方没有函数体可走时沿路径假设。JSON报告的`trusted`数组逐调用点列出这类可信依赖，含调用方、被调方、位置与消费的条款原文，`trustedCount`给出总数，文本格式只在非空时列出`Trusted`行。带函数体但无契约的函数不进这个数组，其函数体会在调用处内联证明。标准库的math标量面与各容器的`length`面已带首批契约，打包后的模块（格式2.37）把这些契约随摘要携带给没有源文件的使用方。

JSON中的gate表示整体能否通过，checks逐项列出验证目标、实际检查的函数、性质、位置、分支和候选值。整数值用十进制文本表示。MayWrap提示可能发生机器整数回绕。缺少目标、删除受保护性质、前提矛盾、未支持的操作、超时和工具错误都返回非零退出码。

在编辑器中右键可折叠契约或打开验证报告。

在源码目录执行以下命令，将报告保存在源码旁边，以便解析相对路径。

```sh
ncc --verify --format=json main.n > checks.json
```

在NIDE中保存项目和源码，确保ncc与NIDE在同一目录，并将Z3加入PATH。右键单击入口文件，选择**验证已保存的项目**。编辑器在后台对项目清单中的源码执行普通验证。独立文件只检查当前文件和标准库。双击诊断项定位源码，关闭窗口取消验证。输入变化后，请保存或重新加载再验证。严格复核需单独运行。

查看离线报告时，打开已保存的源码，右键选择**打开验证报告**，再选择检查、关联条款或分支。列表按报告内容显示性质、状态、原因、输入值和路径。定位时自动展开契约。位置缺失或指向其他文件时，当前标签页无法跳转。行号对应验证时的源码，修改后请重新生成报告。

可打开ncc生成的JSON或项目记录。每行标明门禁结果与验证模式。选择条件假设可以查看位置和失效字段。NIDE只检查报告结构与一致性，无法认证来源或发现源码变化。改动后须重新运行项目复核。

**折叠契约**隐藏独占一行的`@requires`和`@ensures`声明。选择**展开契约**或编辑文本即可恢复。查看报告无需运行Z3。

验证器可检查稳定的一维整数数组读取中的空引用和下标越界。

在调用`length()`和读取元素前使用短路条件。例如，`a != null && i >= 0 && i < a.length() && a[i] == 7`先判空再读取长度，检查下标后才读取元素。将`<`改成`<=`会放行非法下标`a.length()`。

下标越界检查与运行时的下标域一致：负下标从末尾数起，合法范围是`-a.length()`到`a.length()-1`。因此`i >= -a.length() && i < a.length()`这样的卫语句同样能通过验证。

对于`int[]`形参，报告用`array_nonnull`和`array_bounds`标识这两项检查。模型值包含`a.present`、`a.length`以及读取的元素值。普通模式支持在函数体内直接读取形参。数组写入、局部数组别名和可能改变内容的调用会阻断验证。

验证器可核对同一源码单元中的接口承诺和实现。

在包含接口及其实现的源码上运行`ncc --verify`。实现必须满足每个适用接口的契约。未标注的方法继承接口承诺。显式标注的标量契约必须接受接口允许的所有输入，并保留接口保证。验证器还会检查方法体。因此，两个接口的不相容承诺可在同一方法上暴露。

无参观察方法如`remaining()`必须返回只读的标量表达式。在继承的后置条件中，`old(remaining())`读取入口值，`remaining()`读取返回时的值。写入状态、调用其他函数或含多条语句的观察方法会阻断验证。检查范围限于当前源码单元中的实现，无法保证后续加载的未知实现。

类验证检查构造、不变量恢复以及字段写入范围的变化。

在顶层类声明前添加`@invariant(0 <= pos && pos <= size)`。构造函数必须建立该条件，不能预先假设它成立。验证器在方法入口假设该条件成立，并在每个正常返回点检查它。子类必须保持继承的不变量。验证器还会用子类加强后的条件复核继承的方法体。

观察方法可返回标量字段或字段的加减表达式。后置条件中的`old(remaining())`使用入口字段值。由`this`初始化的局部别名共享接收者状态。其他别名来源和效果未知的调用会阻断验证。

在指定已接受基准的严格策略中使用限定方法名，例如`<target name="Buffer.Bool skip(Int32 n)"/>`。验证器比较两个方法体写入的字段，包括通过接收者别名的写入。即使所有返回值仍满足接口，新增字段写入也会导致`write_scope`检查失败。此比较要求显式类不变量和方法体。受保护条款发生变化时需要复核。

验证器支持具体泛型返回表达式和已知目标的表达式回调。项目源码或工具变化会使旧验证证据失效。

使用`ncc --verify --dependency lib.n --format=json main.n`联合分析源码。可重复使用`--dependency`加入更多文件。验证器核对这些文件中实现的公共契约，支持只有一条返回表达式的具体泛型函数，以及作为回调传入且目标已知的表达式匿名函数。捕获的标量使用调用时的值。暂不支持未知目标、递归回调和块体匿名函数。

从仓库根目录执行以下命令，为单独存放项目源码的目录记录验证证据。

```sh
python tools/verify_project.py record --root sample --entry main.n --ncc path/to/ncc --z3 path/to/z3 --summary proof.json
```

把`record`改为`check`，可比对源码清单和工具指纹，再次执行验证。新增实现、修改依赖或删除源码会使旧摘要失效。复核改动并通过验证后再生成新摘要。工具将根目录下所有NLang源码作为同一组编译单元分析。动态加载的代码不在验证范围内，暂不读取已编译导入模块中的契约。
多源码验证会在JSON的`summary`中列出声明、契约、调用位置及实现关系。可用`import lib;`和`lib.helper(x)`调用同组lib.n中的自由函数。间接调用的静态目标可能为空。检查时会重新生成并比对摘要，摘要本身不能替代证明。

### NVM调度点的条件验证

```sh
ncc --verify --assume-nvm-boundaries --format=json main.n
```

默认验证拒绝依赖未建模的外部调用。显式启用后，验证器识别绑定到NVM内建操作的独立语句`thread.yield();`和`thread.sleep(1);`。休眠时长必须是非负的int字面量。同名用户函数不能获得内建操作的待遇。该选项不能与`--policy`或`--strict`组合。

假设字段原值为7，调用前把它复制到局部变量saved。恢复后仍可证明saved为7，但必须重新读取并检查字段。别名读取也遵守这个规则。入口快照保持原值，重新拿到锁不保证字段恢复原值。

带不变量的`while`即使没有显式让出，也可能在回跳时交接。若方法有已建模的接收者字段，报告用`nvm.loop.backedge`标出循环位置。它表示静态可能性，不记录实际执行次数。验证器在任意迭代开始时重新建模字段值，在普通回跳和`continue`回跳前完成清理，再用新字段值检查不变量和递减。即使循环实际执行零次，入口字段事实也可能丢失。`break`和`return`本身不增加回跳。

持有接收者字段的代码遇到未建模的普通函数调用或未受保护的异常构造时，验证器报告`Unsupported`。请在循环后重新检查共享字段，或在循环前保存所需的局部副本。

报告的`assumptions`逐项列出调用者、位置、符号、后端、模型版本和失效字段。结论以正常返回、局部标量隔离、外界干扰只发生于已建模的挂起点和循环回边为条件。若无法保证其他调度点不产生干扰，请勿采用该结论。验证器不证明任意线程交错下的正确性，不推断互斥锁协议，也不接受任意宿主native调用。运行时保护始终保留。

使用`tools/verify_project.py`时，记录和复核都需同时传入`--assume-nvm-boundaries --nvm path/to/nvm`。工具比对指定NVM文件的指纹和重新生成的假设，不执行该文件，也不能保证部署时选用的运行时与该文件一致。

#### 核对io.hasInput的宿主文件

```sh
ncc --verify --assume-nvm-boundaries --nvm path/to/nvm --io-native path/to/nlang_io.dll --io-reference reviewed --format=json main.n
```

先独立审查具备原版注册和宿主回调的NVM、原生io库以及配套标准库。将四份只读参考副本分别存为`reviewed/nvm`、`reviewed/nlang_io`、`reviewed/io.n`、`reviewed/io.npkg`。前两个参考文件不带扩展名，命令中实际文件使用本机文件名。验证前后，工具比对所选文件及编译器标准库与参考副本的内容。缺失、空文件、同一文件或硬链接、内容不同、存在遮蔽包的`io.ncu`均会阻止验证。

显式`import io;`后，可单独调用`io.hasInput();`或直接赋给局部变量，如`bool ready = io.hasInput();`。报告中的`nvm-io-v1`假设允许`regBlocking`调用交接调度。正常返回时，每次结果均为未知布尔值。调用前保存的局部标量仍有效，必须重新检查接收者字段及其别名。不能由此推断下次读取成功。条件、复合表达式、循环和异常处理中的调用仍不支持。

记录与复核项目时向`tools/verify_project.py`传入相同的四个选项。工具会重新验证并比对宿主和参考文件的指纹。验证期间须保证文件及路径不变，部署时须装载相同组合并保留原版回调。工具无法认证参考来源或部署时实际装载的库。

#### 调用效果、锁与数组

`summary.effects`列出函数签名、位置、可能交接标志和共享写入范围。调用入口可能交接。未知派发和原生目标按任意写入（`*`）处理。项目复核重算包含递归组的调用图，空写集本身不能授权调用。

启用`--assume-nvm-boundaries`后，带不变量的封闭类可用一把私有`concurrent.Mutex`保护私有标量字段。发布对象前只构造一次锁，写入前调用`guard.lock()`，在所有已建模的出口释放，可用`finally`清理。持锁让出时保留受保护的观察，加锁及解锁时丢弃旧值。前提是标准锁排他且全部写入者已检查。持锁让出的JSON事件中，`protectedFields`按字段列出写入它的构造器和持锁方法。即使是未调用的私有方法，只要存在未受保护的写入，就不能认定字段稳定。暂不覆盖类内循环、多锁、死锁和隐式运行时异常。

`@assert`和循环`@invariant`可用整数字面量下标读取一维`int[]`形参，例如`@assert(a[0] == 7)`。先证明非空和下标有效。NVM模式支持循环外一次绑定的局部别名和直接元素写入。写入`a[j]`后，若已证i与j相等，读取`a[i]`得到新值。若已证两者不同，则保留原值。关系未知时需考虑两种结果。其他数组形参可能指向同一数组，其元素旧值会失效。检查变量下标时，先在函数体中将元素读入局部变量，再对该变量断言。调度和循环回边丢弃元素事实，保留固定长度和局部引用。

严格项目验证时，向`record`和`check`都传入`--strict --policy path/to/checks.xml`。请把基准源码放在项目源码根目录之外。复核同时比对策略、基准、编译器、求解器和项目指纹。严格模式不能同时启用NVM假设。JSON列出`mode`、`assumptions`和`assumptionCount`。NIDE单独标明条件报告，拒绝缺少证据的通过报告。使用前请重新生成旧记录。

#### 审计验证器

在仓库根目录使用Python 3.13运行固定样本。每次输出使用新的JSON文件名。

```sh
python tools/verification_audit.py --ncc path/to/ncc --nvm path/to/nvm --z3 path/to/z3 --output first.json
python tools/verification_audit.py --ncc path/to/ncc --nvm path/to/nvm --z3 path/to/z3 --against first.json --output second.json
```

请使用同版本的ncc和nvm。工具每次都运行本地样本，不执行旧报告中的代码。跨构建对照时，将`--allow-build-change`与`--against`一起使用，仅允许编译器和运行时构建变化。求解器、标准库文件、平台及预算须一致。审计同时检查应通过和应拒绝的样本。退出码为0表示观测符合预期，不能据此判定项目验证通过或确认二进制文件的源码来源。

#### 重放差分测试

使用与审计相同的工具运行有界标量样本。保持生成器版本、Python版本和种子一致，按报告中从0开始的序号重建单个样本。

```sh
python tools/verification_differential.py --ncc path/to/ncc --nvm path/to/nvm --z3 path/to/z3 --seed 42 --count 16 --output run.json
python tools/verification_differential.py --ncc path/to/ncc --nvm path/to/nvm --z3 path/to/z3 --seed 42 --index 10 --output replay.json
```

前10例覆盖固定边界，之后按种子组合操作。工具核对独立整数计算、NVM实测值和验证器对正确或故意写错的后置条件的判定。即使分歧无法缩减，原样本仍保留。发现分歧、结果未决或工具变化时以非零状态退出。结果一致只覆盖生成的输入。

#### 预测修改影响

修改项目前运行第一条命令，保存后运行第二条命令。每次指定新的输出文件。工具会纳入根目录下所有`.n`文件。

```sh
python tools/verify_impact.py --ncc path/to/ncc --z3 path/to/z3 --root project --entry main.n --output before.json
python tools/verify_impact.py --ncc path/to/ncc --z3 path/to/z3 --root project --entry main.n --against before.json --output after.json
```

`prediction.candidates`列出预计结论不变的普通验证目标。例如，修改辅助函数会使调用者失效，同文件内的独立函数仍可保留候选资格。修改契约、更换编译器或求解器会使整个项目的预测失效。

每轮都执行普通模式全量验证，结论见`full.gate`。验证受阻、预测与实测不符或工具出错时，退出码非零。基线不能跳过检查。可用`ncc --verification-index project/main.n --dependency project/lib.n`单独查看绑定关系，输出的JSON不含验证结论。

#### 交互验证预览

修改同一工程时，可在终端中保持以下进程运行。

```sh
python tools/verify_preview.py --root project --entry main.n --ncc path/to/ncc --z3 path/to/z3
```

输入`check`并回车，保存代码后再次输入`check`。每轮输出一行JSON。`fresh`列出本轮重验的目标，`reused`列出复用了上轮结果的目标，`reason`说明原因。遇到`blocked`请检查`functions[].checks`，遇到`error`请查看`reason`。预览不提供门禁结论，提交前仍须按项目要求独立复核。

输入`clear`清空记录，`quit`退出，Ctrl+C取消并退出。只保留上一轮可复用的普通验证结果，默认最多128个目标，记录序列化后不超过8 MiB。使用`--capacity 0`关闭复用。位置变化、依赖不明或递归都会触发重验。

#### 查看和重放反例

第一条命令只验证当前源码。第二条命令还允许编译并运行重放程序，仅对可信源码使用。

```sh
python tools/verify_counterexample.py --source example.n --ncc path/to/ncc --z3 path/to/z3 --output model.json
python tools/verify_counterexample.py --source example.n --ncc path/to/ncc --z3 path/to/z3 --output replay.json --replay --nvm path/to/nvm
```

在`findings`中查看目标、位置、分支路径和参数值。`model_only`表示只有求解器反例，`reproduced`表示NVM实测返回值违反后置条件，`unresolved`表示验证未决。重放不会解除阻断，完整结论见`full.gate`。

重放仅支持单个接收并返回int的函数，带一个简单结果比较，可有一个参数比较前提和一个提前返回的if分支。每轮最多尝试两条反例。无法重放时请查看`reason`，重新运行需指定新报告文件。

#### 工程验证试点

在仓库根目录使用Python 3.13运行固定试点。工具保留原件，只在临时目录写入可追溯的契约，并拒绝覆盖已有报告。

```sh
python tools/verification_pilot.py --ncc path/to/ncc --nvm path/to/nvm --z3 path/to/z3 --output pilot.json
```

每轮使用不带边界假设的普通验证。报告逐目标列出性质、状态和成本，并把正向目标与互斥的对照分开。退出码为0表示全部预期吻合；为1表示某条应证目标被阻断；为2表示目标缺失、输入变化、异常或负对照未按预期失败等结构性问题。未支持的目标单独列出，不计作检出了反例。

#### 集成验收基准

在仓库根目录使用Python 3.13运行固定基准。每次输出使用新的JSON文件名，不读取或覆盖旧报告。

```sh
python tools/verification_acceptance.py --ncc path/to/ncc --nvm path/to/nvm --z3 path/to/z3 --output acceptance.json
```

基准在固定样本上测量冷启动、无修改复用、改独立叶函数、改契约和替换工具，并单独检查严格验证。只有无修改命中率达到99%、单叶编辑耗时降幅达到90%、没有过期成功且严格验证通过时，`decision.preview_default`才为`on`；否则复用保持显式开启。环境无法测量子进程内存时，`peak_memory_kb`为`null`。

## 信任边界

验证结论可以信任到什么程度，由下面的边界决定。

检查行（`checks`）里的每条结论都由本机运行的Z3求解器给出，验证不依赖任何云端服务，也不会把源码发送到别处。函数级结论与整体`gate`由这些检查行按固定规则归并，规则本身见[验证指南](../getting-started/verification-guide.md)。

三类内容不参与证明，报告会逐条列明：

- 标准库单元与没有函数体的声明（native、泛型、bodyless）作为可信依赖进入调用点，`trusted`列表按调用点列出了被消费的契约原文。导入模块的契约摘要带指纹校验，指纹不符或文件损坏时该调用按未知处理而不是沿用旧结论。
- `--assume-nvm-boundaries`引入的调度与io模型是假设，不是证明；每条假设出现在`assumptions`列表里，运行时防护全部保留。
- 验证器不认识的写法产生`Unknown`，行内`category`与`message`写明写法与位置，其后的义务不再硬判，整体结论是「未能检查完」（退出码2）。已知的表达力边界见[验证指南](../getting-started/verification-guide.md)。

默认扫描对没有契约的函数同样给出结论；「未能检查完」既不是缺陷也不是通过。修改契约、样例或验证目标清单产生的任何规格差异，`--review`会整份列出，报告非空时退出码为1。
