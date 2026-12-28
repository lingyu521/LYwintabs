# LYwintabs 诊断日志和上报接入

## 本地反馈

资源管理器插件、启动器和局域网互传分别在 `%LOCALAPPDATA%\LYwintabs\Diagnostics` 保留运行日志。每个组件保留当前记录与一份轮转记录，约 256 KiB 一份。插件写入挂接结果，启动器写入监听生命周期和启动错误，互传记录服务启动、停止及捕获到的操作失败。记录包括 UTC 时间、组件版本、进程 ID、事件代号及错误码。

Windows preview.50 候选增加右键阶段记录。`native_context_*` 对应资源管理器收到的菜单消息，`tab_context_*`、`bookmark_*` 对应插件内菜单。`_begin` 和 `_returned` 分别表示进入和返回，记录的 `Code` 是十六进制线程 ID，供与同进程的阶段配对。正常菜单也会记录这些事件，只有进入或缺少返回时需结合发生时间、界面和 Windows 事件判断。资源管理器的菜单消息返回后，系统可能仍在处理或显示菜单。写日志交给后台线程，事件包含在本地导出中。

preview.51 通过同一资源管理器线程的现有窗口消息观察点补记文件视图及其子窗口收到的菜单消息 `file_view_context_received`，以及观察到的右键松开 `file_view_right_released`。这些阶段只标识文件视图收到的消息。观察到后，插件额外延后定时刷新 500 毫秒，给系统准备文件项菜单留出时间。日志仍只记录版本、事件、时间和进程及线程编号。

设置中的「导出诊断日志」可保存 ZIP，其中的 `LYwintabs-diagnostics.json` 包含版本、系统构建号、架构、近期结构化运行记录，以及 Windows Application 中近七天相关的 1000、1001 和 1002 事件摘要。Windows 事件部分记录扫描是否完成。ZIP 与上报均排除用户文件、目录、设备昵称、网络地址和内存转储。带有 Explorer 系统模块的崩溃或卡死摘要供本地排查。

### Windows preview.57 的本地耗时记录

在资源管理器的插件设置里打开「关于」核对实际加载的版本。复现卡顿后选择「导出诊断日志」，按发生时间查看同一进程的 `durationMs`。原始 `Code` 为十六进制毫秒数。只记录耗时达到 100 毫秒的样本，同一窗口的刷新和首绘分别在 5 秒内最多记一条。

| 事件 | 计时区间 |
| --- | --- |
| `bar_attach_ms` | 插件栏开始初始化到返回 |
| `bar_refresh_ms` | 定时或布局消息调用插件刷新到返回，含同步等待 |
| `view_first_paint_ms` | 插件观察到新建文件视图至首次可见绘制消息到达，排除已隐藏、销毁和超过 60 秒的样本 |

首绘可能仍是空白，不能用它判断文件已枚举完成。复用同一视图、队列繁忙、窗口长时间无响应或进程提前退出时可能没有记录。请一并反馈系统版本、操作时间和复现步骤。计时不记录路径、文件内容、第三方进程清单或键盘输入。

## 客户端配置

GitHub 预览包提供本地导出。

打包时可用 Inno Setup 参数 `/DDiagnosticsConfig=<配置文件的完整路径>` 将配置写入安装目录的 `Transfer\diagnostics-endpoint.json`。部署方确定正式地址、保留期和同意版本。省略该参数可构建离线包。

```json
{
  "endpoint": "https://diagnostics.example.com/api/v1/diagnostics/events",
  "environment": "preview",
  "consentVersion": "prototype-v1",
  "retentionDays": 30
}
```

安装包未配置地址时可使用本地导出。客户端验证 HTTPS 和指定路由，提交时禁用自动重定向。每次点击上报都会确认接收主机和保留期，只提交预览中的单条事件。

从 preview.39 起，用户确认后，诊断窗口先用 Windows DPAPI 当前用户范围加密保存请求正文、编号和删除凭证，再发起上报。收到匹配的回执后标记成功。重新打开窗口可以复制回执，或者再次确认并重试原请求。超过服务端七天接收期限的待确认报告仍可复制凭证，直到本地记录到期。回执保存在 `%LOCALAPPDATA%\LYwintabs\Diagnostics\Receipts`，按接收配置的保留期清理，随用户配置文件保存。

## 对齐现有原型

- 原型当前路径为 `POST /api/v1/diagnostics/events`，请求为 camelCase JSON，协议版本 1，产品标识为 `lywintabs`。`X-Report-Deletion-Key` 使用每次报告生成的 256 位随机凭证，以 64 个十六进制字符传递。客户端校验 2xx 回执中的 `eventId`。
- 从 preview.41 起，`transfer_listen_failed` 允许两个独立的可选字段。故障步骤 `failureStep` 可为 `update_alias`、`prepare_transfer_identity` 或 `start_listener`。确认来源的 `systemErrorCode` 使用 `win32:5`、`winsock:10048` 或 `hresult:0x80070005` 形式。字段缺失时省略，预览和确认框均展示可用值。升级前保存的报告沿用原始正文、编号和删除凭证。
- 删除沿用 `POST /api/v1/diagnostics/delete`，请求体为 `{ "eventId": "<UUID>", "deletionKey": "<64 个十六进制字符>" }`。正式用户入口为 `/diagnostics/#delete`，代理和应用日志应排除删除凭证。
- 原型产品注册表需增加 `lywintabs`、实际安装目录构建标识及下表场景，允许发布维护者登记新版本和对应构建标识。Windows 版本目前为固定枚举，应补入实际测试及支持范围，至少包括 Windows 10 20H2、22H2 和 Windows 11 25H2。客户端 ZIP 保留 Windows 完整构建号。
- Windows preview.56 只有在故障模块明确指向 `LYwintabs.Explorer.dll`、模块时间戳与本机构建匹配、同一进程生命周期内有当前版本的挂接证据时，才将 Explorer 崩溃列为在线候选。菜单记录仍供本地排查，不能单独用作归因证据。本次测试包未配置上报端点。传输进程的崩溃同样核对运行记录。系统日志提供的异常码和故障偏移可用于后续细分归组，建议下一版协议增加受限的 `nativeExceptionCode` 和 `faultOffset`，后者仅用于同构建内定位。先以产品、环境、事件代号和异常类型归组。当前 `stackFrames` 为空数组，Windows 事件摘要未提供调用栈。

| errorCode | module | severity | exceptionType | summary |
|---|---|---|---|---|
| explorer_attach_failed | explorer | error | PluginError | Explorer extension attachment failed |
| explorer_extension_crash | explorer | fatal | WindowsApplicationError | File Explorer reported a fault in the LYwintabs extension |
| launcher_failed | launcher | error | LauncherError | LYwintabs launcher failed |
| transfer_listen_failed | transfer | error | TransferError | LAN transfer listener failed to start |
| transfer_operation_failed | transfer | error | TransferError | LAN transfer operation failed |
| transfer_service_failed | transfer | error | TransferError | LAN transfer service failed |
| transfer_process_crash | transfer | fatal | WindowsApplicationError | Windows reported a crash in the LAN transfer process |
