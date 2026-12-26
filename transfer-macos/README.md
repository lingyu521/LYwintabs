# LYwintabs Transfer for macOS

Mac 版用于局域网内互传文件和文件夹，目标系统为 macOS 14 及以上。按 Mac 的处理器选择 Apple 芯片 `arm64` 或 Intel `x64` 预览 ZIP，解压后得到 `LYwintabs Transfer.app`。Windows 端使用已启用互传的 LYwintabs。

## 操作

1. 让两台电脑处于同一可互通的局域网并打开互传。在 macOS 首次请求局域网权限时允许访问。
2. 在「发送」页拖入文件或文件夹，或从系统选择窗口添加。附近设备按名称排列，每台一行，可搜索或输入对方的局域网 IP 和端口。选中目标后点击「发送」。
3. 在接收端核对收件窗口中的发送方、文件和大小。可接收、另存为或拒绝。传输中可暂停、继续或终止接收。接收成功后可打开文件夹。
4. 默认保存到当前用户桌面。有需要时在「接收」页更改默认路径，或在「设置」中修改设备昵称。留空时使用计算机名。界面随系统语言在简体中文和英语之间选择，并随系统切换浅色或深色。

应用运行时可以接收请求。关闭主窗口退出并停止监听。文件保存后保留在所选路径下的独立批次目录。设备发现和手动地址入口取决于 macOS 局域网权限及网络可达性。[Apple 局域网权限说明](https://developer.apple.com/documentation/technotes/tn3179-understanding-local-network-privacy)

macOS 0.1.0-preview.2 与 Windows 0.1.0-preview.56 为同批测试版本。对方只接收部分文件时，待发送列表保留未确认项。目录内的文件按单个文件重试，原层级可能变化。上传连续两分钟没有进展会超时。网络切换后面板会更新本机地址和可用设备。

## 构建

准备 .NET 10 SDK、Python 3.11 或以上。在仓库根目录运行：

```text
python transfer-macos/package.py
```

脚本生成两种架构的自包含 `.app` ZIP 和 SHA-256 清单，默认输出到 `out/macos-transfer-<版本>/`。也可加 `--rid osx-arm64` 或 `--rid osx-x64` 只构建一个架构。两种架构按同一个版本计算保留名额。ZIP 保留 Unix 执行权限，含局域网权限描述、图标及许可文本。应用级 Developer ID 签名和 Apple 公证属于正式分发步骤，应在 macOS 发布环境执行。[本地保留规则](../docs/adr/0010-local-package-retention.md) · [Avalonia Mac 打包说明](https://docs.avaloniaui.net/docs/deployment/macos)

## 验证范围

Apple 芯片和 Intel 预览包均已交叉构建，核对了 Mach-O 架构、执行位、资源、许可与哈希。Windows 上使用实际 Mac 版控件分别和当前工作树、Windows preview.49 的互传核心做过环回测试，验证了双向发送、16 MiB 样本、中文文件名、接收确认、拒绝和远端取消，并渲染检查了浅色、深色和收件窗口。

真实 macOS 运行尚未验收。首次启动、本地网络权限、Finder 拖入、真实局域网设备发现、两种处理器的窗口及 Retina 外观需要 Mac 实机验证。预览包尚未进行 Developer ID 签名和 Apple 公证。[关联架构记录](../docs/adr/0009-macos-transfer-client.md)
