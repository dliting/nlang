# npkg —— 包管理器

npkg管理第三方库：把版本化包发布到注册表，为工程解析依赖闭包，装进本地商店并写锁。解析只发生在install这一步。编译器与运行期不做任何解析，它们只消费锁。改了依赖重新install，锁随之更新。

## 模型

- **包。**一个`.npkg`档案配一个名字和三段式版本`X.Y.Z`。`.nproj`声明`version`属性后，ncc把一份**身份清单**嵌进档案：成员`package.manifest`，内容是名字、版本与依赖表。档案自身就是身份权威。发布、注册表槽位、安装校验都读内嵌清单，不看你给文件起了什么名。
- **注册表。**一个目录树就是全部目录清单，没有服务进程。包放在`<注册表>/<名>/<版本>/<名>-<版本>.npkg`。`--registry`可多次给，按给定顺序查找；环境变量`NLANG_REGISTRY`（Windows以`;`切分，POSIX以`:`切分）排在所有旗标之后。同名同版本以首个命中的注册表为准。
- **版本不可变。**一个槽位被占用后，再次发布同一名字与版本会被拒绝。想替换就先删掉旧文件，没有`--force`。
- **商店。**install把每个解析到的包复制到`.nproj`旁的`packages/<名>/<版本>/<名>-<版本>.npkg`。使用方编译与运行都从商店取包。
- **锁。**`nlang.lock`写在`.nproj`旁边，逐包记录版本、校验和与来源注册表，再记一个工程依赖块的哈希。锁是ncc的输入，不是建议。

## 依赖声明

依赖在`.nproj`里声明，范围写在`range`属性上：

```xml
<?xml version="1.0" encoding="UTF-8"?>
<Project name="app" version="1.0.0">
  <Sources><File path="main.n"/></Sources>
  <Dependencies>
    <Dep name="libfoo" range="^1.0.0"/>
    <Dep name="libbar" range="1.3.0"/>
  </Dependencies>
</Project>
```

范围三种写法。`*`接受任意版本。`^X.Y.Z`是兼容版本，沿npm的caret规则：`^1.2.3`接受`1.2.3`起的一切`1.x`，`^0.2.3`只接受`0.2.x`，`^0.0.3`只接受它自身。裸`X.Y.Z`精确钉住该版本。版本三段各自非负，不允许前导零。

## 子命令

| 命令 | 行为 |
|---|---|
| `npkg install -p <project.nproj> [--registry <dir>]...` | 解析闭包、落商店、写锁 |
| `npkg publish <file.npkg> --registry <dir>` | 把档案放进注册表槽位 |
| `npkg list -p <project.nproj>` | 按锁逐行列出已装的包 |
| `npkg --version` | 打印工具版本 |

所有失败都打到stderr并以退出码1结束；npkg没有「带警告的成功」。

### install

```text
npkg install -p app.nproj --registry E:\registries\team
```

解析是确定性的贪心过程：同一名字的全部范围约束合并，取满足所有约束的最高版本；精确钉只收窄不放松。顶层声明的包先入队，每个包的内嵌清单再把传递依赖带进来，广度优先直至不动点，环自然收敛。同名多版本不会共存，锁里每个名字恰好一行。输出逐包一行：

```text
libfoo 1.0.0 (E:\registries\team) direct
libbar 1.0.0 (E:\registries\team) transitive
```

`direct`指工程顶层声明的包，`transitive`指被传递带入的包。重复install幂等：重新解析一遍，商店文件字节一致就跳过复制，锁重写出相同内容。

失败都有名字。依赖非空却没给注册表，报缺注册表并提示`--registry`或`NLANG_REGISTRY`。两个需求方的范围互不相容，报冲突并点名每个需求方与它的范围。注册表槽位里的档案内嵌清单与槽位身份不符，报身份不符并点名双方。没有注册表提供某个包，列出搜索过的全部注册表。

### publish

```text
npkg publish libfoo.npkg --registry E:\registries\team
```

档案没有`package.manifest`成员时拒绝发布。这是构建时没在`.nproj`里声明`version`的情形，报错会让你回去补声明。身份从内嵌清单读出，槽位由它推导。库要先能被别人install，先得有身份。

### list

```text
npkg list -p app.nproj
```

只读锁，不加载工程文件。逐包输出`名字 版本 校验和 来源`。锁缺失时报错并提示先install。

## 工作流

库作者一遍，使用方一遍。

库作者：在`.nproj`里声明`version`与依赖。带依赖声明的工程编译前必须有锁，所以先给自己装依赖，再编译，再发布：

```text
npkg install -p libfoo.nproj --registry <reg>
ncc build -p libfoo.nproj -o libfoo.npkg
npkg publish libfoo.npkg --registry <reg>
```

使用方：在`.nproj`里声明依赖，install后编译运行：

```text
npkg install -p app.nproj --registry <reg>
ncc -p app.nproj
```

改了依赖块或范围后直接编译会被ncc拒绝，报错指向npkg install。删掉商店里某个文件同样被点名。工程模式与锁校验的细节见[ncc](ncc.md)。产物交给nvm跑出进程时带上锁，见[nvm](nvm.md)的`--lock`。
