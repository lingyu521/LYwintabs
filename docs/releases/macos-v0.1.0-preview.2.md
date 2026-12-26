## LYwintabs Transfer · macOS 14 及以上

[Apple 芯片下载](https://github.com/lingyu521/LYwintabs/releases/download/macos-v0.1.0-preview.2/LYwintabs-Transfer-macOS-0.1.0-preview.2-arm64.zip) · [Intel 下载](https://github.com/lingyu521/LYwintabs/releases/download/macos-v0.1.0-preview.2/LYwintabs-Transfer-macOS-0.1.0-preview.2-x64.zip) · [SHA-256 校验文件](https://github.com/lingyu521/LYwintabs/releases/download/macos-v0.1.0-preview.2/SHA256SUMS.txt) · [配套的 Windows 版](https://github.com/lingyu521/LYwintabs/releases/tag/v0.1.0-preview.56)

这是 LYwintabs 首个公开的 Mac 互传预览包。Mac 版仅提供局域网文件互传，无需安装 Finder 扩展。

### 使用方法

1. 在苹果菜单的「关于本机」中确认芯片，选择相应的 ZIP。解压后打开 `LYwintabs Transfer.app`。**两个包均未使用 Developer ID 签名，也未通过 Apple 公证，macOS 可能阻止首次打开。**
2. 将两台设备接入可互通的同一局域网，允许应用访问本地网络。打开 Windows 的互传面板，保持 Mac 应用运行。关闭 Mac 主窗口会停止接收。
3. 在「发送」页拖入文件或文件夹，搜索附近设备或手动输入地址。接收端可确认、另存为或拒绝。默认接收位置为桌面，可在「接收」页更改。

### 本版变化

- 与 Windows preview.56 共用互传核心。部分发送成功后保留未确认的文件，发送空目录后可继续下一批。
- 网络变化或唤醒后刷新本机地址和设备发现。接收时校验内容，旧协议缺少有效摘要时拒收。
- 取消接收时清理本批创建的空目录，保留已有目录和已接收文件。

### 预览版说明

上传连续两分钟没有进展会超时，长时间暂停也可能触发。部分目录重试时，未确认项按单个文件重新排队，原有目录层级可能变化。请留意不同子目录下的同名文件。

两个 ZIP 均已核对架构、执行权限、许可、完整性和 SHA-256。实机首次启动、局域网权限、Finder 拖放与 Windows 双向互传仍待验证。反馈时请注明 macOS 版本、芯片类型和发送方向。

| 架构 | ZIP SHA-256 |
| --- | --- |
| Apple 芯片 arm64 | `662eb8108ba471810e99218b3bfcbb12283b703853b1e96480dd8ff940dbe2b7` |
| Intel x64 | `c9896fa61acac210ac1d9ab86cb023bfcb0443c6b1d96a2b30c5cf5a5abb9543` |
