# ADR 0001 原生 Windows 文件资源管理器作为宿主

状态 **已采用**

记录日期 2026-11-28

## 背景

用户通过 `Win+E`、任务栏或双击目录打开系统资源管理器。LYwintabs 要在同一个窗口补充标签和横向书签，同时沿用原生地址栏、搜索、导航及文件操作。

## 决定与理由

发布路径采用 C++20、Win32 和 x64 进程内 Shell 扩展。`LYwintabs.Explorer.dll` 创建插件控件并与已存在的资源管理器窗口交互。COM 菜单命令保留手动入口。原生启动器负责发现可挂接的资源管理器窗口并自动启用插件，打开窗口时仍启动系统 `explorer.exe`。这让现有系统入口和原生目录浏览逻辑继续由 Windows 负责。[原生解决方案](../../LYwintabs.sln) · [Shell 扩展](../../explorer/ExplorerExtension.cpp) · [启动器](../../explorer/AutoLauncher.cpp)

## 未采用的方案

- **独立 C++ 窗口托管 `IExplorerBrowser`。** 早期原型能复用 Shell 文件视图，但标签与导航位于自己的顶层窗口，无法满足从系统入口打开同一个原生资源管理器窗口的要求。原型仍在 `app/`，其中收藏存储及资源文件也被插件复用。[独立原型](../../app/LYwintabs.vcxproj) · [当前插件项目](../../explorer/LYwintabs.Explorer.vcxproj)
- **C# / WPF 独立文件管理器。** 曾讨论用于首版界面。原生宿主确定后，Explorer 段选择与 Win32 窗口和 COM 生命周期直接交互的原生 DLL。独立的互传面板采用另一套进程与框架边界。[ADR 0004](0004-transfer-process-and-framework.md)

## 影响与验证

插件与 Explorer 共用进程，回调和窗口清理的失败可能影响整个资源管理器。修改时需要验证重复挂接、窗口销毁、Explorer 重启和卸载恢复，避免在挂接或绘制回调执行网络及大文件工作。部分布局依赖实际 Explorer 窗口结构，按系统构建验证。[平台布局](0002-platform-tabs-and-layout.md) · [安装与卸载](0006-installation-and-lifecycle.md)

Windows preview.57 允许在插件设置中暂停当前窗口。确认后撤栏、恢复原视口并保留当前目录，其他窗口不变。Windows 10 会丢弃本窗口的插件标签和已关闭记录。新开窗口或通过文件区空白处菜单可重新启用。用户可以用同一窗口比较浏览响应。

稳定视图复用已挂接的子窗口，定期复查。窗口菜单期间继续延后刷新。Win10 的稳定标签每 500 毫秒核对一次目录，标题改变或有待完成的导航时优先跟进。复用同一视图的 IFolderView 接口，目录身份每次重读。Shell 查询失败时逐步延长重试间隔，上限 4 秒。Shell 的单次 COM 调用仍可能阻塞，需结合[本地耗时记录](0007-local-first-diagnostics.md)核对。
