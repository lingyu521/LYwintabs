# ADR 0004 用独立 C# WinForms 进程运行局域网互传

状态 **已采用**

记录日期 2026-11-28

## 背景

互传包括后台监听、接收提示、异步网络与文件处理，以及独立的设置和传输界面。关闭面板后仍要能收到请求。主产品继续由系统文件资源管理器承载。

## 决定与理由

使用 .NET 10 和 C# WinForms，独立发布 `LYwintabs.Transfer.exe`。互传进程运行托盘、接收弹窗和网络服务。资源管理器插件与启动器按需调用它，首次或后台启动通过不同命令参数区分。每个会话内按安装目录区分实例，并用命名互斥量和事件协调面板唤醒与退出。这样可以复用现有 C# 互传核心，将网络等待、磁盘读写和 WinForms 消息循环放在 Explorer 进程之外。[项目配置](../../transfer/LYwintabs.Transfer.csproj) · [进程入口](../../transfer/Program.cs) · [构建与使用](../../transfer/README.md)

## 未采用的方案

- **把互传 UI、监听与文件处理放进原生 Explorer DLL。** 原生控件适合横向栏内的少量入口。把网络服务和文件处理放在同一进程，会扩大失败影响范围，也无法直接复用已有 C# 实现。
- **用 WPF 重做互传窗口，或随产品启动一套官方 LocalSend 客户端。** 当前界面沿用已选定的 C# WinForms。直接部署另一客户端会引入单独的 UI、独立更新和第二组后台生命周期，需要重新对齐本项目的启动、托盘及收件流程。[协议复用边界](0005-lan-transfer-protocol.md)

## 影响与验证

Windows preview.56 将显式选择的默认接收目录按用户保存到 `%LOCALAPPDATA%\LYwintabs\Transfer\receive-directory.json`。首次使用默认桌面，单批另存为不写回偏好。偏好损坏或目录不可用时提示重新选择，避免落到意外位置。[偏好读写](../../transfer/ReceiveDirectoryPreference.cs)

收发历史保留原 `history.jsonl` 格式，按文件尾向前读取，每页至多 80 条，单次读取窗口 512 KiB。清空前确认记录没有变化，只清除历史。保留旧记录供用户主动查找，避免打开页面就全量加载或自动丢弃旧记录。存储隔离检查通过，界面实测待完成。[历史记录](../../transfer/TransferHistory.cs)

自包含发布需要随包分发对应 .NET 运行时及许可文本。变更进程参数、实例范围或前台通知时，应从资源管理器、托盘和启动器按实际入口测试，检查面板关闭后的收件弹窗、进程退出和安装升级期间的活动传输处理。[第三方许可](../../THIRD-PARTY-NOTICES.md) · [安装生命周期](0006-installation-and-lifecycle.md)

本决定继续约束 Windows。macOS 客户端拥有独立的界面和生命周期，直接复用互传核心。[macOS 客户端](0009-macos-transfer-client.md)
