# ADR 0009 macOS 提供独立互传应用并共享协议核心

状态 **已采用**

记录日期 2026-11-29

## 背景

macOS 电脑需要和 Windows 上的 LYwintabs 互传文件。macOS 的交付范围为发送和接收文件、设备发现及相关设置。Windows 文件资源管理器插件受各自的宿主和安装生命周期约束。[Windows 进程划分](0004-transfer-process-and-framework.md)

## 决定与理由

- 用独立的 Avalonia 与 .NET 10 项目构建 macOS 应用，采用系统窗口栏、文件选择器和浅深色外观。界面从发送、接收、设置三个入口组织，发送页同时显示队列和目标设备，收件以包含发送方、清单、保存位置的窗口单独确认。[客户端项目](../../transfer-macos/LYwintabs.Transfer.Mac.csproj) · [交互界面](../../transfer-macos/MainWindow.axaml)
- macOS 项目直接编译 `transfer/Core` 中的源码，与 Windows 保持发现协议、身份指纹和传输校验共用。macOS 证书载入采用系统支持的临时钥匙串路径，TLS 使用两个平台均有的 TLS 1.2。对端身份校验与明确收件确认仍由现有协议实施。[互传协议](0005-lan-transfer-protocol.md) · [证书与临时文件](../../transfer/Core/TransferSafety.cs) · [TLS 设置](../../transfer/Core/LanNode.cs)
- 以独立 `.app` 提供 Apple 芯片和 Intel 两种自包含包，首版目标为 macOS 14 及以上。应用运行期间可确认并接收传输，退出前提示处理进行中的传输。使用 macOS 的本地网络权限机制。[打包脚本](../../transfer-macos/package.py) · [使用和验证](../../transfer-macos/README.md)

## 未采用的方案

- **将 Windows 的 WinForms 和 Explorer 集成整体迁移到 macOS。** Windows 窗口与宿主依赖无法复用，且超出 Mac 版的文件互传范围。
- **用 SwiftUI 重写传输端和协议。** SwiftUI 能使用原生控件，但另实现一份协议会增加证书、确认、旧端兼容和完整性校验的维护与验证成本。Avalonia 可以沿用现有 C# 核心并交付独立界面。
- **在 Mac 上只提供官方 LocalSend 客户端。** 依赖对端对 LYwintabs 协议变体的互操作测试，也无法共享本项目的收件和校验流程。当前采用同一核心代码并独立验证两个平台。

## 影响与验证

macOS preview.2 与 Windows preview.56 的[版本独立管理](0013-platform-versioning.md)。Mac 使用同一份共享核心的逐文件确认结果，在部分完成、中断和取消后保留未确认项，网络变化时更新地址。两个架构的自包含 ZIP 已交叉构建并核对架构、权限和完整性。未做 Developer ID 签名或 Apple 公证，真实 Mac 运行由用户验证。

Windows preview.55 整合时合入逐文件完成通知和批次发送接口，保留两端 TLS、macOS 设备标识和现有证书处理。共享源码同时通过 Windows 自包含发布与 macOS 项目编译。首版 Mac 安装归档未重建，实际双向传输需按具体配对版本验证。

`transfer-macos` 与 `transfer` 仅共享核心源码。打开 Finder、申请局域网权限、文件选择器与系统外观由 macOS 客户端处理。macOS 包的构建、真实设备权限和签名公证属于不同验证环节，按互传说明中的结果判定。[验证边界](../../transfer-macos/README.md#验证范围)
