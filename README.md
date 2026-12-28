# LYwintabs

LYwintabs 为 Windows 自带的文件资源管理器增加横向收藏栏和局域网互传。Windows 10 还能使用插件标签页，Windows 11 沿用系统原生标签页。Mac 用户可单独下载 **LYwintabs Transfer**，与 Windows 双向收发文件和文件夹。

## 下载预览版

| 平台 | 版本 | 下载 | 发布说明与校验 |
| --- | --- | --- | --- |
| Windows 10 / 11 · x64 | 0.1.0-preview.57 | [安装包 EXE](https://github.com/lingyu521/LYwintabs/releases/download/v0.1.0-preview.57/LYwintabs-Win10-x64-0.1.0-preview.57-Setup.exe) | [发布说明](https://github.com/lingyu521/LYwintabs/releases/tag/v0.1.0-preview.57) · [SHA-256](https://github.com/lingyu521/LYwintabs/releases/download/v0.1.0-preview.57/sha256.txt) |
| macOS 14+ · Apple 芯片 | 0.1.0-preview.2 | [arm64 ZIP](https://github.com/lingyu521/LYwintabs/releases/download/macos-v0.1.0-preview.2/LYwintabs-Transfer-macOS-0.1.0-preview.2-arm64.zip) | [发布说明](https://github.com/lingyu521/LYwintabs/releases/tag/macos-v0.1.0-preview.2) · [SHA-256](https://github.com/lingyu521/LYwintabs/releases/download/macos-v0.1.0-preview.2/SHA256SUMS.txt) |
| macOS 14+ · Intel | 0.1.0-preview.2 | [x64 ZIP](https://github.com/lingyu521/LYwintabs/releases/download/macos-v0.1.0-preview.2/LYwintabs-Transfer-macOS-0.1.0-preview.2-x64.zip) | [发布说明](https://github.com/lingyu521/LYwintabs/releases/tag/macos-v0.1.0-preview.2) · [SHA-256](https://github.com/lingyu521/LYwintabs/releases/download/macos-v0.1.0-preview.2/SHA256SUMS.txt) |

**Windows**　安装门槛为 Windows 10 1809（内部版本 17763）及以上的 x64 系统。当前用户安装可自选目录，全用户安装需要管理员权限。安装完成后插件在后台启用。通过 `Win+E`、双击文件夹或桌面快捷方式即可使用。设置中可切换简体中文和 English、调整主题、收藏栏和开机启动。

**从当前用户版切换到全用户版**　请先在 Windows「设置 → 应用」中卸载当前用户版，再选择「为所有用户安装」。如果两个范围已经并存，请保留全用户版。安装器会提示冲突，不会自动卸载。[查看升级步骤](docs/releases/v0.1.0-preview.57.md#安装与升级)

**macOS**　在苹果菜单的「关于本机」中确认芯片类型。解压后打开 `LYwintabs Transfer.app`，使用局域网互传时允许访问本地网络。Mac 版仅提供文件互传。两个预览包尚未使用 Developer ID 签名，也未通过 Apple 公证，macOS 可能阻止首次打开。[Mac 使用说明](transfer-macos/README.md)

### 本次更新

**Windows preview.57** 减少浏览目录时的重复查询，把局域网互传的后台检查和启动移出资源管理器窗口线程。打开插件「设置 → 关于」可核对当前窗口实际加载的版本。遇到卡顿时，可以暂时停用当前窗口的插件，对比同一目录的打开速度。

[Windows 更新记录](docs/releases/v0.1.0-preview.57.md) · [macOS preview.2 更新记录](docs/releases/macos-v0.1.0-preview.2.md)

### Windows 诊断与反馈

先记下卡顿发生的时间和当时的操作，再到资源管理器中的 **LYwintabs 设置 → 导出诊断日志 → 保存诊断 ZIP**。也可右键点击互传托盘图标打开设置。日志包含插件挂接、刷新及新文件视图首次绘制的慢操作记录。首次绘制时文件列表可能还未加载完毕。反馈时请注明 Windows 构建号和「关于」中的运行版本，跨端收发问题请注明两端版本和传输方向。

此预览包仅提供本地诊断导出。自行部署日志管理平台时，可按[诊断平台接入说明](docs/diagnostics-reporting.md)配置用户确认后逐条上报。

![最终用户许可协议安装页](docs/assets/eula.png)

## 功能介绍

### 标签页

在同一个资源管理器窗口中可以同时打开多个目录。例如，把「下载」和「文档」放在两个标签页里，点击标签就能切回对应的目录，继续使用系统地址栏、搜索或文件列表。

Windows 10 的原生标题栏下方依次排列标签栏、横向收藏栏、系统功能区、地址栏和文件区。标签栏提供以下操作。

- 点击 `+` 打开「此电脑」，再进入要浏览的目录。右键选择「复制标签」可在相邻位置打开同一目录。
- 点击标签切换目录，点击标签上的关闭按钮或右键选择「关闭标签」。关闭当前标签后会切换到相邻标签，关闭最后一个标签会关闭窗口。
- 右键标签可关闭其他标签或右侧标签。右键标签或标签栏空白处可恢复刚关闭的标签，最多保留当前窗口最近关闭的 20 个标签。
- 左右拖动标签可以调整顺序。标签宽度按目录名称和可用空间调整，放不下的标签可从标签栏的下拉列表切换。
- 标签文字使用微软雅黑。选中标签的左右下角以外扩圆弧接到收藏栏。

Windows 11 的新建、切换和关闭标签页使用系统原生控件。横向收藏栏可以与原生标签页一起使用。

### 收藏夹与书签管理

横向收藏栏用于保存常用目录。书签文件夹可以把相关路径集中放在同一组里，点击文件夹可展开并选择其中的书签。

收藏栏左侧有局域网互传、设置和添加书签按钮。按钮组和右侧书签区用一条竖线分隔，书签文字使用微软雅黑。

- 要**收藏当前目录**，点击收藏栏左侧的星标，或右键点击书签区空白处并选择「添加当前地址到书签…」。地址栏旁显示星标时，也可从那里添加。保存时可选收藏栏根目录或已有的书签文件夹。
- **单击书签**可在当前标签中跳转。右键选择「编辑…」可修改名称或目标路径。Windows 10 还可选择「在后台标签打开」，继续浏览当前标签里的目录。
- **拖动书签**到相邻项的边缘可调整顺序，拖到书签文件夹中间可移入该文件夹。可从收藏栏空白处的右键菜单进入「书签管理器」，创建多层书签文件夹，或移动、编辑、移除收藏项。

同一组内新建、重命名或移入书签文件夹时会检查重名。不同组可以使用相同名称，原有同名项会保留。可以在插件设置里显示或隐藏收藏栏，也可切换紧凑和加高两种高度。

全用户安装时，每个 Windows 账户仍有自己的书签、语言和外观设置。不同账户不会共享打开的标签页。书签保存在 `%LOCALAPPDATA%\LYwintabs\favorites.json`。

### 局域网互传

在 Windows 上点击收藏栏左侧的互传图标，或双击 Windows 通知区域的 LYwintabs 图标，即可打开互传面板。打开已启用 LYwintabs 的资源管理器窗口或切换目录时，插件会检查并按需启动后台互传。后台互传开启时，关闭面板也能收到文件请求弹窗。

1. **在「发送」页查找设备。** 附近设备按名称排列，每台设备占一行，支持按名称或 IP 搜索。也可以直接输入对方的局域网 IP 或 `IP:端口`。
2. **发起传输**时，添加要发送的文件或文件夹，也可从资源管理器拖入发送清单。选中目标设备并发送后，等待对方确认。
3. **接收文件**时，弹窗显示发送者、文件数量、大小和保存位置。可选择接收、另存为或拒绝。默认保存到当前用户的桌面，每批文件放进单独的子文件夹。「另存为…」只调整本批文件的保存位置。
4. **管理接收进度**时，可暂停、继续或终止。终止后会清理未传完的临时文件。

可在 Windows 互传设置中修改设备昵称和默认接收位置。未填写昵称时优先显示域账户的显示名称，缺失时使用计算机名。Mac 用户可在「设置」页修改昵称，在「接收」页更改默认位置。关闭 Mac 主窗口会停止监听。

两端按文件确认发送结果。对方只接收部分文件时，未确认的文件留在队列中。Windows 可以分页查看收发记录，清空记录会保留实际文件。默认接收位置按用户保存。

设备发现与文件传输参考 **LocalSend v2** 公开协议，互传核心沿用同作者 LYIsland 的 C# 实现。[LocalSend 官方项目](https://github.com/localsend/localsend) · [LocalSend 协议规范](https://github.com/localsend/protocol) · [LYwintabs 互传使用说明](transfer/README.md)

## 兼容性

Windows preview.57 和 macOS preview.2 均已通过各自的构建及隔离检查。实机升级、Mac 首次打开和两端双向互传仍待验证。安装门槛按内部版本和架构判断。

建议沿用原安装范围升级。当前用户版可自选目录，全用户版使用 Program Files。升级前请先结束传输，关闭互传面板、书签菜单和编辑对话框。全用户安装需要从已登录的 Windows 桌面发起，无法核对该账户时会中止。详见[当前用户升级流程](docs/adr/0012-private-upgrade-handoff.md)和[安装范围检查](docs/adr/0014-install-scope-conflicts.md)。

preview.28 已在 Windows 10 22H2（19045.6456）验证静默安装、中英文双向切换、收件弹窗和卸载，双语功能在 Windows 11 待测。preview.27 的 EULA 页面已在 Windows 10 22H2 实测，原生文件夹导航和互传自动启动已在 Windows 10 22H2 和 Windows 11 25H2 验证。

preview.35 已在 Windows 10 22H2（19045.6456）验证浅色和深色布局、最大化和还原、窄窗口、原生功能区展开和折叠、标签切换与关闭、停用后原生布局恢复，以及默认目录下的静默安装与卸载。

## 从源码构建

### Windows

在 Visual Studio 2026 中打开 `LYwintabs.sln`，选择 `Release | x64` 生成 Explorer 插件和启动器。原生项目使用 C++20、MSVC v145 和 Windows SDK 10.0.26100.0。输出在 `out/explorer/x64/Release/`。

互传模块使用 .NET 10 和 C# WinForms。准备 Python 3.11 及以上、.NET 10 SDK 和 Inno Setup 7。在仓库根目录运行以下脚本，依次校验版本、执行隔离回归、编译两个原生项目、发布自包含互传程序并打包。若编译器未加入 PATH，传入 `-Iscc` 和 ISCC.exe 的完整路径。

```powershell
.\scripts\build_windows.ps1 -BuildTag (Get-Date -Format 'yyyyMMdd-HHmmss-fff')
```

Windows 版本以 [VersionInfo.h](explorer/VersionInfo.h) 的 `LYWINTABS_VERSION` 为准。改版后执行 `python scripts/windows_version.py --sync` 同步派生版本。已有编译产物时也可用以下入口打包。互传发布目录需包含相应运行库许可，详见[互传构建说明](transfer/README.md)。

```powershell
$buildTag = Get-Date -Format 'yyyyMMdd-HHmmss-fff'
python .\scripts\package_windows.py `
  --build-tag $buildTag `
  --plugin .\out\explorer\x64\Release\LYwintabs.Explorer.dll `
  --launcher .\out\explorer\x64\Release\LYwintabs.Launcher.exe `
  --transfer .\out\release\Transfer
```

构建标识应与本次输出对应。若编译器未加入 PATH，用 `--iscc` 指定 `ISCC.exe`。Windows 安装包默认保存到 `out/windows-<版本>/`。用 `--source` 指定 `out/<候选>/source` 时，安装包按该源码版本生成，并默认保存在候选目录。打包和校验完成后按版本轮换本地安装包、ZIP 和可识别的旧构建输出。需要单独导出历史版时，可用 `--output` 指定 `out` 之外的目录。[本地保留规则](docs/adr/0010-local-package-retention.md)

### macOS

准备 .NET 10 SDK 和 Python 3.11 及以上版本，运行 `python transfer-macos/package.py` 生成 arm64 与 x64 两种自包含应用 ZIP 和校验清单。详见 [Mac 构建说明](transfer-macos/README.md#构建)。

## 开源许可

LYwintabs 采用 [Apache License 2.0](LICENSE)。安装向导显示[最终用户许可协议（EULA）](EULA.txt)，内含中文说明及 Apache-2.0 原文。图标、运行库及安装程序的适用许可见[第三方许可声明](THIRD-PARTY-NOTICES.md)。

开发者 王凌宇 · [提交问题](https://github.com/lingyu521/LYwintabs/issues)
