# ADR 0013 Windows 与 macOS 独立编号，联合测试记录版本配对

状态 **已采用**，记录日期 2026-12-27。

## 背景

[GitHub 历史版本](https://github.com/lingyu521/LYwintabs/releases)中 Windows 已有 preview.27、preview.28 和 [preview.52](https://github.com/lingyu521/LYwintabs/releases/tag/v0.1.0-preview.52) 三个预发布标签。此次配对之前，仅 .52 附有安装包和校验文件。Windows 本地测试已到 preview.55，Mac 独立互传应用到 preview.1。两个产品的功能范围、打包形式和实机验收进度都不同。

## 决定与理由

- 首批配对为 Windows `0.1.0-preview.56`、macOS `0.1.0-preview.2`。以后平台独立递增，Apple 芯片及 Intel 同一批 Mac ZIP 共用一个版本。仅一端有变化时，另一端可保留原版本。每次对外分发的二进制有实质变更就使用新号，避免同名文件指向不同内容。
- Windows 的源版本由 [VersionInfo.h](../../explorer/VersionInfo.h) 给出，使用 [windows_version.py](../../scripts/windows_version.py) 同步安装器和 .NET 版本。Mac 从 [项目文件](../../transfer-macos/LYwintabs.Transfer.Mac.csproj) 读取，归档名显示完整版本，`Info.plist` 显示 `0.1.0` 和构建号 `2`。
- 跨平台反馈同时记录两端版本、传输方向、架构、共享源码标识与各包摘要。产品版本和 [LocalSend 协议字段](../../transfer/Core/Models.cs) 独立。涉及共享核心时，两端分别验证构建，再由用户验证真实互通。
- 公开发布保留既有 Windows 标签形式 `v0.1.0-preview.N`，Mac 使用 `macos-v0.1.0-preview.N`。两个标签指向同一份源码提交，每端单独列出适用平台、附件和 SHA-256。

## 未采用的方案

双端统一跳到 .56 会掩盖 Mac 仅有一轮独立测试的历史。直接跳到 0.2.0 也无法说明本轮互传可靠性和稳定性修复的范围。独立编号的代价是反馈和回归必须同时标明两个版本，因此每次联合测试保留配对记录。

## 影响与验证

沿用[两端分别保留最近五版](0010-local-package-retention.md)的策略。首次稳定版前需核对最后预览版到稳定版的系统文件版本和包构建号顺序，防止数字修订号回落。测试范围见 [Windows 发布说明](../releases/v0.1.0-preview.56.md) 和 [Mac 发布说明](../releases/macos-v0.1.0-preview.2.md)。
