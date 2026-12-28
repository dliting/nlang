/*---
    stdlib_completion_v01630_design.md — v0.16.30 概要设计：
    标准库补全与命名整备（用户 2026-12-28 指令：
    「完善标准库，原来实现的比较仓促，不太规范。例如
    "print"改成"printLine"或"println"好一些。此外，还缺少
    文件路径、文件属性等常见文件相关操作。常见标准库中，
    能用nlang实现，并且不太影响性能的，尽量用nlang实现。
    请按自主开发流程进行。」）
    证据：F:\temp\sdd_v01630\census_stdlib.md（46 份 stdlib 源全读
    ＋编译器退役机制与命名审计）、census_blast.md（io.print 全库
    552 文件 1517 处爆破半径与零期望牵连证明）
    状态：独立评审已吸收（v01630-review 报告 F:\temp\sdd_v01630\
    design_review.md，2026-12-28，总裁决「需改后可」；C-1＋I-1~I-7
    全数回写，M-1~M-6 随行；自主开发流程：设计→独立评审→吸收→
    计划→执行，不交互）
-----------------------------------------------------------------------------*/

# v0.16.30 标准库补全与命名整备 概要设计

基准：master `587dff5e`（v0.16.28 收口树，未推送），分支 `v0.16.30`。
两份普查构成证据底座：census_stdlib.md 是 stdlib 全表面的逐成员深读，
census_blast.md 是 io.print 改名的全库爆破测绘。本设计只做裁决，
执行细节归计划文档。

## 一、背景与范围

用户指令四点，展开为三线工程加两笔顺带修复：

| 线 | 指令原点 | 普查证据 | 处置 |
| --- | --- | --- | --- |
| 输出函数改名 | print 改 printLine 或 println | io.print 实为 stdout＋换行＋flush，且编译器按名字硬编码「强制三函数」隐式转换例外（ExprResolverPackageAdmission.cpp:40-46）；全库 1517 处/552 文件，期望列零牵连 | 定名 printLine（§二），eprint 随行，write 保留；配编译期具名退役表（§三） |
| 文件操作 | 缺文件路径、文件属性 | fs 仅 12 个原生函数：路径只有 join，属性只有 size 与 modifiedTimeMs，无 copy/move/removeTree，listFiles 只列文件不递归 | 补路径族、属性族、操作族（§五） |
| nlang 优先 | 能用 nlang 实现且不太影响性能的尽量用 | fs.join 是全树最大的「指令三」倒挂：纯字符串逻辑住在 C++ 非阻塞注册里；json/url/http/regex/web 五包已 100% .n | join 迁入 fs.n，新路径族全部 .n 先行（§五） |

非目标：system 包补全（env/exit/Duration/时区，普查 §6 确认为空地，
另行立项）；math 缩写族与 Object.equals 返回 int（§四缓议行，理由在
表）；递归 walk、temp 文件、权限与属主属性（§五缓议）；tensor
max/min 一名三义（kernel 文档已钉住按元素类型区分，不动）；e2e
机制与工具面（本版不碰运行器）。

## 二、命名裁决总表

普查命名审计（census_stdlib.md §3）五项，加三项相关小项，逐项裁决：

| # | 普查发现 | 裁决 | 半径 | 理由 |
| --- | --- | --- | --- | --- |
| 1 | io.print 隐瞒换行＋flush，且名字挂在编译器强制转换例外上 | 改 printLine | 1517 处/552 文件（census_blast 全量测绘） | printLine 全库零占用。println 与 test_editor.cpp:736,950 和 test_nculoader.cpp 四处合成夹具同名，占用后每次 grep 审计都添噪音，且 println 不是 camelCase。宅法 casing 与审计洁净度双取 printLine |
| 2 | List.length 与 Dict.count/Set.count 尺寸动词分裂（JsonArray.length 与 JsonObject.count 同病，HttpHeaders.count 亦同） | count→length 统一 | 实测 `.count()` 全库 151 处/46 文件（C++ 同形 Qt spy/chrono 101 处排除；nlang 面＝约 45 处调用＋8 行手册方法表＋四处声明），`.length(` 1421 处——count→length 是便宜方向；语料确有用户自定义同名（interface_multi.n 的 ICountable 全链），精确逐处清单落 census_count.md | Array/List/JsonArray 已是 length。统一后「均匀容器的尺寸查询一律 length()」成为一条规则；FormData.fieldCount/fileCount/partCount 保留（数的是子集，不是容器尺寸） |
| 3 | thread.isFailed（is- 谓词）与 thread.failure（裸名词）不对称 | failure→getFailure | e2e 5 处 | get- 是宅法取值器前缀（Object.getHashCode、Dict.getOrDefault）；getFailure 让谓词/取值器对齐 |
| 4 | tensor 标量臂两拼法：addScalar 等全词 vs scatterIntoS/assignIntoS 单字母 S | *S→*Scalar | **三层锁步**：index.n 八行声明＋tensor_native.cpp:445/:453 注册键＋编译器下推硬键 StatementResolverTensorAssign.cpp:186,:292,:338-339,:365,:393（fancy/slice 赋值按字面名查 ModuleFunctionsInPackage 并合成 invoke）；语料零直接调用、手册零面，但 op_tensor_fancy_assign.n:27,34,42,48 标量臂 RHS 正钉此下推 | 同一「标量臂」概念两种拼法；漏编译器层则标量臂 fancy/slice 赋值退化成「requires the tensor package」错诊断（io.print 同型硬键故障），三层必须同笔 |
| 5 | math 缩写族 absi/absf/mini/maxi/minf/maxf/clampi/clampf | 缓议 | e2e 实测 46 处/6 文件 | 统一机制树内已证，无需立项前置：tensor kernel 本身就是宿主模块（tensor_native.cpp 与 math_native.cpp 同机制），tensor.n 创建族即「同名 .n 超载→各自派生异名 native（fullI/L/F/D）」先例（tensor_native.cpp:361-364），net 下划线 native＋.n 包装同理。缓议纯因范围与 churn（46 处）；C 系 abs/fabs 先例可辩护现状。递延表按此措辞登记 |
| 6 | Object.equals/String.equals 返回 int 而非 bool；Dict.remove 返回 int 而 Set.remove 返回 bool | 缓议 | 跨全树 | 前奏协议改动，触及所有 override 与全语料，量级自成一版 |
| 7 | 关键字回避拼法无记注：web 的 del（delete）、String.replace 形参 new_、Url.resolve 形参 ref | 手册记注 | 0（纯文档） | 语言层关键字碰撞是既定事实，命名规范页补约定记注（§六） |
| 8 | timeoutMs（相对）与 deadlineMs（绝对）两套名，区分只在注释里 | 手册记注 | 0（纯文档） | 区分真实且各处按义使用，命名规范页补约定记注（§六） |

**write 不改名（显式裁定）**：census §3.1 提过 writeLine 一类随行方案，
不取。Line 后缀的含义是「追加换行并 flush」，write 无此行为，名字
本就诚实（fwrite 与 sys.stdout.write 同义先例）。改名后 io 输出面为
printLine（stdout＋行）、write（stdout 裸写）、eprintLine（stderr＋行），
§14.1 的强制转换例外按新三名字同步硬编码。

## 三、io 输出函数改名与编译期具名退役

### 3.1 改名与锁步

三个功能性改名点必须同一笔提交（census_blast §7 交叉告诫：漏一处
即静默改变调用点语义）：

1. `stdlib/io.n:13` `native void print(string s);` → `printLine`；
   eprint 同笔。io.n 内 write/eprint 注释里引用 print 的对应关系行
   随之改写。
2. `src/native/io/io_native.cpp:216,218` 注册键 print/eprint →
   printLine/eprintLine（C++ 函数 IoPrint/IoEprint 不动）。
3. `src/compiler/builder/ExprResolverPackageAdmission.cpp:44` 强制
   三函数名检查 print/write/eprint → printLine/write/eprintLine。

漏掉第 3 处，隐式转换例外随旧名死去：限定拼法 `io.printLine(42)`
这类非字符串实参命中 RejectPackageStringCoercion 硬错（裸拼法不经
三函数 admission——裸调用走用户函数一般转换规则，
ExprResolverPackageAdmission.cpp:29-30——硬错半径是限定拼法，
但语料限定拼法的量足以让这一漏不可接受）。同笔改写 io.n:10-11
陈旧注释（现文说「class, interface or enum value must call
.toString() first」，实况是编译器自动转换标量/数组/枚举/类，只
拒绝 interface/struct/null）。

**裸拼法同死**：declarations.md:40 让 import 后的标准库函数可裸调用。
语料唯一活裸调用在 `tests/e2e/proj_bare_import_sub/sub/deepmain.n:9`
（ctest 对 proj_bare_import_sub_run 钉 PASS_REGULAR_EXPRESSION
"bare-after-import"）。机械替换同时覆盖 `io.print(` 与裸 `print(` 两
种拼法，且不得触碰语料中用户自定义的 print 成员（interface_basic.n、
interface_multi.n、interface_param.n 的接口方法声明及其 override，
census_blast §8）。

### 3.2 编译期具名退役表

函数名退役没有语法形状可挂语法臂（`io.print(s)` 是完全合法的模块
限定调用），机制走解析器侧具名诊断。先例双全：解析器级具名退役先例
＝out 实参标记（ExprResolverValues.cpp:184-193）；按名字硬编码 io
行为先例＝IsIoCoercingTrioCall。本版设计一张退役表，两种键型：

| 键型 | 本版表项 | 诊断文本形 |
| --- | --- | --- |
| 包函数 | ("io","print")→printLine；("io","eprint")→eprintLine；("thread","failure")→getFailure | `io.print is retired; write io.printLine(...).` |
| 类成员 | ("Dict","count")、("Set","count")、("JsonObject","count")、("HttpHeaders","count")→length | `Dict.count() is retired; write .length() instead.` |

落点与边界：

- **触发位置（单收敛点）**：裸名（ResolveFailedInvoke，
  ExprResolverInvoke.cpp:295→:333）、模块限定
  （ExprResolverPackageAdmission.cpp:253）、thread 命名空间
  （ExprResolverThreadNs.cpp:102）、fancy-read
  （ExprResolverFancyRead.cpp:259）四条调用失败路径全部汇聚于
  LogInvokeFailure（ExprResolverInvokeDiag.cpp:265）——包键查表挂
  在它入口处、先于 MaybeLogPackageHint（:287）：包提示受进口状态
  抑制（io 已 import 时静默），退役指引不得受抑制（旧名已删，
  BindingPackageForName 自然消音，退役表是指引唯一来源）。
  deepmain.n 的裸调用由此同样得指引。类成员键第二挂点：成员未
  命中诊断族（「Type '%s' is not a member of package '%s'」，
  ExprResolverQualified.cpp:207 一带），先于泛型文本查表。
- **只在调用形状触发**：`io.printLine.nope()` 这类链式成员访问是
  命名空间名解析失败，不是调用，查表不触发（
  TryResolveModuleCallTarget 要求 Inner 是 InvokeExpr，
  ExprResolverStdLib.cpp:64-70）。原边界回归 io_func_chain_
  member_error.n 的活动行是旧名，机械爆破后改写新名——它测的
  「退役名在链形下不得触发退役指引」边界由**新增 e2e 钉**接手
  （任务 2 落）：退役名＋链形（io.print.nope）→ 泛型成员诊断、
  不得出现退役文本。
- **旧名删除，非双名共存**：io.n 不再声明 print，v0.16.26 直接
  初始化拼写退役即此模式：具名诊断，无别名宽限期。
- **函数值引用不触发**（`fn = io.print;` 不走调用解析，落泛型缺失
  诊断）。形态罕见，可接受。
- **诊断是新文本，零钉冲突**：784 行 compile_error 中 675 行钉诊断
  子串，无一含 print（census_blast §3 逐行验过）。

### 3.3 爆破执行要点

census_blast 已全量测绘，执行照单：

- **同笔原子性**：改名（编译器＋stdlib＋注册）与语料爆破必须同一
  笔提交，提交间全绿（bisectable）。改动面＝tests/e2e 366 份 .n＋
  3 份 .py 生成器、tests 其余 32 文件（test_vm/test_nide/test_embed/
  verification/probes/bench/check_*/fixtures）、examples 48、tools
  全部 7 处（gate_multigpu.sh 的 heredoc、net_bench_10k.n、
  nlang-docs 两份夹具、两份验证器脚本）、cmake 注释 1、README＋
  README.zh-CN、手册 en/zh 各 35 文件（nlang_docs_pytest 编译手册
  代码块，手册必须同行）。
- **不动面**：清单/侧车/时间门逐类验零，不碰；docs/dev 15 文件与
  CHANGELOG 双语是历史记录，不改；test_editor.cpp 自造 io.n 夹具
  （声明 println）自洽自足不依赖真 stdlib，printLine 定名使其保持
  「显然是假名」的辨识度，不碰；ndb 的 p/print 命令与 regex 的
  "print" 字符类是无关同名面，不碰。
- **对账收口**：替换脚本按 census_blast 分区表出前后计数（e2e 875、
  其余 tests 126、examples 178、docs 112×2 等），1517 处全数迁移、
  零漏零多，作为提交前自验。
- **e2e 条目名与 .n 文件名全部保持**（12 个含 print 的条目名不是期
  望，钉住的期望零含 print，census_blast §4）。

## 四、容器尺寸动词统一与小型改名

### 4.1 count→length

统一原则：均匀容器的尺寸查询一律 length()。Array/List/JsonArray 已
合规，本版补齐四个，全部挂类键退役：

- **Dict**：改编译侧绑定行的**键串**——BindingTable.cpp:126
  `{"containers","Dict.count",INTR_Dict_Count}` 的 "Dict.count" 改
  "Dict.length"；intrinsicId（INTR_Dict_Count＝59，
  include/nlang/core/Intrinsics.h:85）冻结不动，VM 分发 case
  （IntrinsicsContainer.cpp:435-441，**单数文件名**）原封不动，仅
  case 内 ReadDictHandle 的诊断字串 "count"→"length" 随行（纯
  文案，零 ABI 影响）。id 纪律：表内 id 冻结、新 id 一律
  append-only（IntrinsicsFileStream.cpp:36-37 readArray＝175 先例）
  ——本改法不新增 id。陈旧 .ncu 零影响（.ncu 携带 id 不携带名）；
  SymbolIndex/NIDE 补全随 .n 声明自动走。
- **Set**：.n 转发体改名（Set 本就是 Dict 上的 PURE 层）。
- **JsonObject / HttpHeaders**：.n 改名。
- FormData 三复合计数器保留（§二 #2）。

执行序：计划期先落精确爆破普查（`.count()` 62 处须逐处鉴别归属类，
语料里可能有用户自定义 count 方法），再改名＋语料替换同笔，e2e
52-dict-key-gate 的 io_print_array 行期望 `[1, 2]` 靠三函数转换例外
自动随新名走，无额外改动。

### 4.2 thread.getFailure 与 tensor 标量臂

- thread.failure→thread.getFailure：功能性改名**两处**——thread.n:26
  声明＋BindingTable.cpp:39 绑定行键串 "thread.failure"；VM 侧
  IntrinsicsThread.cpp 的 id 与实现不动（诊断文案随行）。退役表挂
  包键（§3.2 单收敛点，ThreadNs 路径同达）；语料 5 行＋内嵌 8 行
  ＋文档约 12 处随行（census_count.md §3）。
- tensor scatterIntoS→scatterIntoScalar、assignIntoS→
  assignIntoScalar：**三层锁步**——index.n:123-126,170-173 八行
  声明、tensor_native.cpp:445/:453 注册键、编译器下推硬键
  StatementResolverTensorAssign.cpp:186,:292,:338-339,:365,:393。
  语料零直接调用，但 op_tensor_fancy_assign.n:27,34,42,48 与
  op_tensor_fancy_capture 的标量臂 RHS 正钉此下推（漏编译器层即
  红）；19-tensor.md 不列此二内建，零手册面。

### 4.3 缓议登记

math 缩写族与 equals-int 的缓议理由在 §二表（math 按 I-4 改写后
的措辞登记：机制先例树内已证，缓议纯因范围与 churn，无立项前置）。
这两项连同 §五缓议项，在收口时按 npkg 先例进 roadmap 递延表登记。

## 五、fs 补全面与 .n 优先

### 5.1 join 迁移（最大倒挂销账）

fs.join 是纯字符串逻辑的非阻塞注册，本版迁入 stdlib/fs.n 作 .n 体：
算法按词法移植（正斜杠规范、右侧根段＝以 '/' 起的右段整体替换左段，
与 stdlib_fs_join.n:12 现钉一致），删除原生注册。**等价范围裁决
（评审 I-6）**：等价面＝受钉的全正斜杠表面；Windows 形输入行为
改变并改善——原实现经 fs::path 把反斜杠当 Windows 分隔符、盘符
右段当根段，且该行为平台相依（POSIX 上反斜杠就是普通字符），.n
词法版两平台同答（反斜杠＝普通字符、根段只认 '/'），跨平台确定
性反而提升；树内零反斜杠/零盘符调用方（实测）。七钉全绿为准，另
补两平台同答的反斜杠钉（迁移与钉同笔，不要求旧实现过新钉）。
fs 包由此获得第一个 .n 层。

### 5.2 路径族（新面，全部 .n）

约定：fs 路径族沿 join 的既定约定做正斜杠词法处理，不内建盘符与
反斜杠的平台语义（web.static 的盘符扫描是调用方逻辑，不入 fs）。
isAbsolute 对 `X:/`、`//` 前形的识别是**词法识别**（只看字符形状、
不做任何系统调用），不是平台语义——两者并存不悖。
语义取 Go filepath 先例（主流、边界清楚、basename＋extension 可
拼回）：

| 成员 | 语义 |
| --- | --- |
| `string basename(path)` | 末段：去尾斜杠后取最后一段；""→"."，"/"→"/" |
| `string dirname(path)` | 末段之前；无斜杠或空→"." |
| `string extension(path)` | 末段自最后一个 '.' 起的含点子串，无则 ""；与 basename 可拼回 |
| `string normalize(path)` | 词法清洗：重复斜杠折叠、"." 消解、".." 回退（越根裁剪）；不触文件系统、不解析符号链接 |
| `bool isAbsolute(path)` | 词法判定：'/' 起、`X:/` 盘符形、`//` UNC 前形 |
| `string absolute(path)` | 原生单点（需 cwd，按宅法转正斜杠）：已根化则 normalize，否则 normalize(cwd＋path) |

计划期为每条把 Go 语义表抄成边值测试矩阵，e2e 落新家族文件。

### 5.3 属性族与操作族（新面，原生）

属性镜像 modifiedTimeMs 的命名形：

| 成员 | 语义 |
| --- | --- |
| `long createdTimeMs(path)` | Windows 取创建时刻；POSIX 无创建时刻，取 st_ctime 并在文档注明平台差异（Python os.stat 同先例） |
| `long accessedTimeMs(path)` | 最近访问时刻 |
| `bool isReadOnly(path)` | 只读查询；缺失路径返回 false（与 exists/isFile/isDirectory 同属不抛谓词族） |

操作族：

| 成员 | 语义 |
| --- | --- |
| `void copy(src, dst)` | 文件到文件。dst 已存在抛 IOException（std::filesystem::copy_file 缺省语义，无静默覆盖，用户先 remove）；目录不支持，文档注明 |
| `void move(src, dst)` | 同卷改名原子；跨卷回退复制。dst 为已存在文件则替换（Go os.Rename/os.replace 语义）；目录改名同卷支持 |
| `void removeTree(path)` | 递归删除；缺失＝静默 no-op（与 remove/makeDirs 宽容度一致）；空路径拒绝（IOException）；文档明示危险面 |
| `List<string> listDirs(path)` | 子目录名、非递归、排序，与 listFiles 逐条对称（符号链接同略） |

缓议（收口时进递延表）：split（无调用方，basename/dirname 可组
合）、递归 walk（组合面已够，排序与过滤语义需独立设计）、temp
文件（清理生命期需独立设计）、权限/属主属性（POSIX 位与 Windows
ACL 的平台矩阵，暂缓）。

注册通道（沿 fs_native.cpp:304-306 现约）：触盘的属性族与操作族
走 regBlocking（VM 停泊调用上下文并释放锁），absolute（取 cwd＋
词法清洗，纯计算）走 reg。宿主 DLL 无过期守卫（stale 拒绝只覆盖
npkg 包与工具输入，声明漏注册的失败形态是调用时运行期抛错
「native function not registered」）——**逐函数 e2e 钉是实际守卫**，
任务 6 的 e2e 家族按逐函数覆盖写。

### 5.4 web 三处私有助手收敛

web.static mimeFor 的叶段/点扫描、web.form FormFile.tailOf、
web.form Form.stripPath 是三份「路径尾段」树内重实现
（census_stdlib §5）。fs.basename/extension 落地后同笔收敛：三处
改调 fs 路径族，私有助手删除。web 引 fs 是**既有**依赖边
（web/form.n:31、web/static.n:14 今天就 import fs 并调用 join）——
本条是复用既有边，非新增；fs.n 的 .n 体只依赖 String，无环。

## 六、顺带修复与文档整备

1. io.n:10-11 强制转换注释改写，随 3.1 同笔。
2. FileStream 模式文档从实况：io.n:137-138 现文说
   「"read"/"write" 大小写不敏感」，VM 实况只收 "r"/"w"/"a" 且
   大小写敏感（IntrinsicsFileStream.cpp:51-52），"a"＝追加未记。
   改文档记 r/w/a 三形与 a 释义，VM 不动；落笔前 grep 语料确认
   无 "read"/"write" 模式用法。
3. 手册命名规范页补三条约定记注：关键字回避形参（new_/ref）与
   web 的 del、timeoutMs 相对/deadlineMs 绝对、（del 已含）。
4. 手册整备面（census_blast §5 规范定义页清单全量）：14-io 中央页
   （包形、三函数例外、printLine 定义）、declarations.md:40 裸/限定
   双拼法表、naming-convention 示例、known-limitations、
   primitives:146、string.md:45、function-values:396、
   library-mechanism:217、vm-architecture、fs 页新面、thread/
   tensor/json/http 各改名页；en/zh 双镜像逐处对齐；README＋
   README.zh-CN 的 import 表。nlang_docs_pytest 以真实 ncc/nvm
   编译运行手册代码块（tools/nlang-docs/tests/test_snippets_audit.py:
   15-23）——该门在无 NLANG_NCC/NLANG_NVM 环境可见跳过，故手册
   逐页对齐仍是独立验收项，不以该门为唯一防线。
5. CHANGELOG 与 docs/dev 是历史记录不触碰；README 是现行文档必须
   改。

## 七、任务分解与验收

任务序（计划文档细化，此处定序与依赖）：

1. 退役表机制（解析器侧查表＋诊断＋单测，先 RED 后 GREEN）
2. io 三函数锁步改名＋io.n 注释改写＋退役表项＋全库爆破＋手册
   README 同笔 → 全量 e2e＋nlang_docs_pytest
3. count→length：Dict 绑定行键串＋三处 .n 声明体＋退役表项＋语料
   与手册方法表同笔 → e2e（interface_multi.n 整文件排除）
4. thread.getFailure（声明＋绑定行）＋tensor 标量臂三层锁步＋退役
   表项 → e2e（op_tensor_fancy_assign 家族为编译器层护网）
5. fs .n 层：join 迁移＋路径族实现＋边值测试（含反斜杠两平台钉）
6. fs 原生新面：属性族＋操作族（regBlocking）＋absolute（reg）＋
   **逐函数** e2e 新家族（逐函数钉是实际守卫）
7. web 收敛＋FileStream 模式文档修复
8. 手册双镜像整备＋命名记注（若未随任务 2 同笔的部分）
9. 收口：VERSION、CHANGELOG 双语、roadmap 行→已交付、规范锚点
   随版递增、SYNC_BASELINE 刷新

验收判据：

- 双面 e2e 全绿（Windows 验收树全量；WSL 按定点重测政策跑改动面）
- 出货表面 `io.print`/`io.eprint`/`thread.failure`/四类容器
  `.count()` 零残留——例外区：docs/dev 与 CHANGELOG（历史）、
  docs/roadmap.md 的 v0.16.30 立项行自引（收口改「已交付」时自然
  消解，收口验收核它）、interface_multi.n 的用户自定义
  ICountable.count()（整文件白名单）
- `io.println` 零出现——例外＝合成夹具（test_nculoader.cpp:208,
  216,233,357 与 test_editor.cpp 自造 io.n 夹具声明及注释）；
  printLine 占用核查限定出货表面（设计文档与 roadmap 自引除外）
- 退役诊断实测：限定与裸两拼法的 io.print( 报 printLine 指引、
  Dict.count() 报 length 指引；新链形边界钉（退役名＋链形→泛型
  成员诊断、无退役文本）绿；proj_bare_import_sub 回归钉绿
- 675 个 compile_error 钉中无一钉 io.print 诊断文本（6 个 IPrint
  钉是用户接口名，无关面）
- nlang_docs_pytest 三面绿（非唯一防线，见 §六）
- 手册 en/zh 改动处逐一对齐；fs 新面文档 en/zh 同笔
- 爆破对账：census_blast 分区计数前后对平；`.count()` 对账按
  census_count.md 口径（151 总量 −101 C++ 同形 −历史区＝nlang 面
  替换目标全数迁移）
