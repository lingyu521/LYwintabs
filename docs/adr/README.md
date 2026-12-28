# 架构决策记录（ADR）

这里记录 LYwintabs 的关键技术选择、选择理由、放弃的方案和维护边界。初始记录于 2026-11-28 整理。各文档的记录日期是整理日期，决定本身可能早于该日。「未采用的方案」同时记录历史原型和可替代路径，经过试做的方案会注明。

| 编号 | 决策 | 状态 |
| --- | --- | --- |
| 0001 | [以原生 Windows 文件资源管理器为宿主](0001-native-explorer-host.md) | 已采用 |
| 0002 | [按 Windows 版本分配标签页职责](0002-platform-tabs-and-layout.md) | 已采用 |
| 0003 | [按用户保存版本化书签树](0003-per-user-bookmark-tree.md) | 已采用 |
| 0004 | [以独立 C# WinForms 进程运行局域网互传](0004-transfer-process-and-framework.md) | 已采用 |
| 0005 | [复用 LYIsland 互传核心并参考 LocalSend v2](0005-lan-transfer-protocol.md) | 已采用 |
| 0006 | [按构建隔离安装文件并区分用户范围](0006-installation-and-lifecycle.md) | 已采用。全用户安装和 preview.52 的后台启用见安装记录 |
| 0007 | [诊断默认留在本地，由用户确认逐条上报](0007-local-first-diagnostics.md) | 已采用。文件项右键菜单诊断和 GitHub 包的上报配置见诊断记录 |
| 0008 | [插件和互传窗口分别处理 DPI 与可用空间](0008-dpi-and-viewport.md) | 已采用。互传的完整适配见候选包说明 |
| 0009 | [macOS 提供独立互传应用并共享协议核心](0009-macos-transfer-client.md) | 已采用。首个 macOS 预览的验证范围见记录 |
| 0010 | [打包成功后轮换本地构建产物](0010-local-package-retention.md) | 已采用。Windows 和 macOS 各保留最近 5 个版本 |
| 0012 | [当前用户升级时先撤下旧栏再启用新构建](0012-private-upgrade-handoff.md) | 已采用。preview.55 候选补充 0006 的当前用户覆盖升级流程，待用户实测 |
| 0013 | [Windows 与 macOS 独立编号，联合测试记录版本配对](0013-platform-versioning.md) | 已采用。Windows preview.56 和 macOS preview.2 同批发布 |
| 0014 | [在全用户安装前识别桌面用户的旧版](0014-install-scope-conflicts.md) | 已采用。[Windows preview.57](../releases/v0.1.0-preview.57.md)，实机待验证 |

## 版本口径

Windows preview.57 的安装范围约束见 0014，窗口刷新、互传补启与本地耗时记录分别见 0001、0004、0007。

书签重名规则见 0003，互传历史及偏好见 0004，传输校验与异常恢复见 0005，诊断归因见 0007，Mac 适配见 0009。下载、发布说明和兼容性见[项目说明](../../README.md#下载预览版)。

记录以仓库工作树为基线，并标注已核对的 Windows 和 macOS 本地候选实现及版本。候选包的构建记录、代码核对、实机结果和公开发布各自以对应证据为准。公开版本的行为需核对对应标签和安装包。[项目说明](../../README.md)

## 维护规则

新记录使用下一个四位编号，命名为 `NNNN-简短英文主题.md`。正文记录日期、状态、背景、决定、理由、未采用的方案、影响和验证边界。可用状态为「提议」「已采用」「已替代」。一份 ADR 记录一项主要决策，相关决定通过链接关联。架构调整与 ADR 更新在同一次变更交付。替代历史决定时保留原文并补上互相指向的链接。[项目阅读规则](../../AGENTS.md)
