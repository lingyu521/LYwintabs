using System.Net.Http;
using System.Runtime.InteropServices;
using System.Security;
using System.Text.Json;
using static LYwintabs.Transfer.TransferLanguage;

namespace LYwintabs.Transfer;

internal sealed class DiagnosticsForm : Form
{
    private readonly Label details = new() { AutoSize = true, Dock = DockStyle.Fill, Padding = new Padding(0, 0, 0, 10) };
    private readonly Label status = new() { AutoSize = true, Dock = DockStyle.Fill, Padding = new Padding(0, 0, 0, 8) };
    private readonly ComboBox events = new() { Dock = DockStyle.Fill, DropDownStyle = ComboBoxStyle.DropDownList, Enabled = false };
    private readonly TextBox preview = new()
    {
        Dock = DockStyle.Fill, ReadOnly = true, Multiline = true, ScrollBars = ScrollBars.Both, WordWrap = false
    };
    private readonly Button export = new() { AutoSize = true, Enabled = false };
    private readonly Button send = new() { AutoSize = true, Enabled = false };
    private readonly Button copy = new() { AutoSize = true, Enabled = false };
    private readonly Button close = new() { AutoSize = true, DialogResult = DialogResult.Cancel };
    private readonly CancellationTokenSource closing = new();
    private readonly DiagnosticReceiptStore receiptStore = new();
    private Dictionary<string, DiagnosticReceipt> receipts = [];
    private readonly HashSet<string> eligibleExplorerCrashes = [];
    private DiagnosticReport? report;
    private DiagnosticEndpoint? endpoint;
    private bool busy;

    private sealed record Choice(string Key, OnlineDiagnostic Report)
    {
        public override string ToString() => Report.ToString();
    }

    internal DiagnosticsForm()
    {
        SuspendLayout();
        Text = L("诊断日志 · LYwintabs", "Diagnostics · LYwintabs");
        AutoScaleDimensions = new SizeF(96, 96);
        AutoScaleMode = AutoScaleMode.Dpi;
        ClientSize = new Size(688, 515);
        MinimumSize = new Size(580, 450);
        StartPosition = FormStartPosition.CenterScreen;
        Font = SystemFonts.MessageBoxFont;
        var content = new TableLayoutPanel { Dock = DockStyle.Fill, ColumnCount = 1, RowCount = 6, Padding = new Padding(18) };
        content.RowStyles.Add(new RowStyle(SizeType.AutoSize));
        content.RowStyles.Add(new RowStyle(SizeType.AutoSize));
        content.RowStyles.Add(new RowStyle(SizeType.AutoSize));
        content.RowStyles.Add(new RowStyle(SizeType.Percent, 100));
        content.RowStyles.Add(new RowStyle(SizeType.AutoSize));
        content.RowStyles.Add(new RowStyle(SizeType.AutoSize));
        content.Controls.Add(details, 0, 0);
        content.Controls.Add(new Label
        {
            Text = L("选择一条故障并预览上报内容", "Select an error to preview the upload"),
            AutoSize = true, Margin = new Padding(3, 5, 3, 3)
        }, 0, 1);
        events.AccessibleName = L("选择故障", "Select error");
        preview.AccessibleName = L("实际发送的 JSON", "JSON sent to the server");
        content.Controls.Add(events, 0, 2);
        content.Controls.Add(preview, 0, 3);
        content.Controls.Add(status, 0, 4);
        var buttons = new FlowLayoutPanel { Dock = DockStyle.Fill, AutoSize = true, WrapContents = false };
        export.Text = L("保存诊断 ZIP…", "Save diagnostics ZIP…");
        send.Text = L("在线上报…", "Report online…");
        copy.Text = L("复制编号和删除凭证", "Copy report ID and deletion key");
        close.Text = L("关闭", "Close");
        buttons.Controls.AddRange([export, send, copy, close]);
        content.Controls.Add(buttons, 0, 5);
        Controls.Add(content);
        CancelButton = close;
        details.Text = L("正在读取本地诊断记录…", "Reading local diagnostics…");
        Shown += async (_, _) => await LoadReportAsync();
        FormClosing += (_, _) => closing.Cancel();
        FormClosed += (_, _) => closing.Dispose();
        events.SelectedIndexChanged += (_, _) => UpdateActions(showReceiptState: true);
        export.Click += async (_, _) => await SaveAsync();
        send.Click += async (_, _) => await SendAsync();
        copy.Click += (_, _) => CopyCredentials();
        close.Click += (_, _) => Close();
        ResumeLayout(performLayout: true);
    }

    private async Task LoadReportAsync()
    {
        try
        {
            (report, endpoint) = await Task.Run(() => (DiagnosticReport.Collect(), DiagnosticEndpoint.Load()));
            if (IsDisposed) return;
            bool unreadable;
            try { (receipts, unreadable) = await Task.Run(() => receiptStore.Load(DateTimeOffset.UtcNow)); }
            catch (Exception ex) when (DiagnosticReceiptStore.IsStorageError(ex)) { unreadable = true; }
            if (IsDisposed) return;
            details.Text = L(
                $"本地 ZIP 包含 {report.Runtime.Length} 条运行记录、{report.WindowsEvents.Length} 条 Windows 事件摘要及版本信息。\n文件内容、文件夹路径、昵称与内存转储均不在报告内。",
                $"The local ZIP includes {report.Runtime.Length} runtime entries, {report.WindowsEvents.Length} Windows event summaries and version information.\nFile contents, folder paths, nicknames and memory dumps are excluded.");
            var known = receipts.Select(pair => new Choice(pair.Key, pair.Value.Report)).ToList();
            if (endpoint is not null)
            {
                foreach (var item in DiagnosticUpload.ChooseEvents(report, endpoint))
                {
                    string key = DiagnosticReceiptStore.Key(endpoint.Endpoint.AbsoluteUri, item);
                    if (item.ErrorCode == DiagnosticUpload.ExplorerCrashCode) eligibleExplorerCrashes.Add(key);
                    if (!receipts.ContainsKey(key)) known.Add(new Choice(key, item));
                }
            }
            events.Items.AddRange(known.OrderByDescending(choice => choice.Report.OccurredAt).ToArray());
            if (events.Items.Count != 0) events.SelectedIndex = 0;
            UpdateActions();
            if (unreadable) status.Text = L("部分本地回执无法读取。仍可导出诊断 ZIP。",
                "Some local receipts could not be read. You can still export a diagnostics ZIP.");
            else if (!report.EventScanCompleted) status.Text =
                L("Windows 事件读取未完成。仍可导出已读取的记录。", "The Windows event scan was incomplete. Available records can still be exported.");
        }
        catch (Exception ex) when (ex is IOException or UnauthorizedAccessException or SecurityException)
        {
            if (!IsDisposed) details.Text = L("无法读取诊断记录。", "Could not read diagnostics.");
        }
    }

    private void UpdateActions(bool showReceiptState = false)
    {
        var selected = events.SelectedItem as Choice;
        var saved = selected is not null ? receipts.GetValueOrDefault(selected.Key) : null;
        export.Enabled = !busy && report is not null;
        events.Enabled = !busy && events.Items.Count != 0;
        send.Enabled = !busy && selected is not null && endpoint is not null &&
            (selected.Report.ErrorCode != DiagnosticUpload.ExplorerCrashCode || eligibleExplorerCrashes.Contains(selected.Key)) &&
            (saved?.CanSend(endpoint, DateTimeOffset.UtcNow) ??
                DiagnosticReceiptStore.IsReportable(selected.Report, DateTimeOffset.UtcNow));
        copy.Enabled = !busy && saved is not null && !saved.Expired(DateTimeOffset.UtcNow);
        send.Text = saved is { AcceptedAt: null }
            ? L("重试上报…", "Retry report…") : L("在线上报…", "Report online…");
        preview.Text = selected is not null ? saved?.Body ?? JsonSerializer.Serialize(selected.Report, DiagnosticReport.Json) : endpoint is null
            ? L("当前安装包未配置在线上报服务器。可以保存诊断 ZIP，用于反馈问题。",
                "Online reporting is unavailable in this package. Save the diagnostics ZIP to share with support.")
            : L("当前版本近 7 天内没有可上报的故障。完整诊断可保存为 ZIP。",
                "There are no reportable errors for this version in the last seven days. Save a ZIP for full diagnostics.");
        if (showReceiptState)
        {
            status.Text = saved switch
            {
                { AcceptedAt: not null } => L($"已上报。编号 {saved.Report.EventId}。", $"Report sent. ID {saved.Report.EventId}."),
                { } when send.Enabled => L("尚未确认收件。可重试同一报告或复制回执信息。",
                    "Delivery is unconfirmed. You can retry the same report or copy the receipt information."),
                { } => L("这条报告目前无法重试。仍可复制有效的回执信息。",
                    "This report cannot be retried now. Available receipt information can still be copied."),
                _ => ""
            };
        }
    }

    private async Task SaveAsync()
    {
        if (report is not { } snapshot) return;
        using var dialog = new SaveFileDialog
        {
            Title = L("导出诊断日志", "Export diagnostic logs"), Filter = "ZIP (*.zip)|*.zip", DefaultExt = "zip",
            FileName = $"LYwintabs-Diagnostics-{DateTime.Now:yyyyMMdd-HHmmss}.zip", RestoreDirectory = true
        };
        if (dialog.ShowDialog(this) != DialogResult.OK) return;
        busy = true;
        UpdateActions();
        try
        {
            string path = dialog.FileName;
            await Task.Run(() => snapshot.Export(path));
            if (!IsDisposed) status.Text = L("诊断 ZIP 已保存。", "Diagnostics ZIP saved.");
        }
        catch (Exception ex) when (ex is IOException or UnauthorizedAccessException or SecurityException)
        {
            if (!IsDisposed) status.Text = L($"保存失败（0x{ex.HResult:X8}）。请选择可写入的位置。",
                $"Save failed (0x{ex.HResult:X8}). Choose a writable location.");
        }
        finally
        {
            busy = false;
            if (!IsDisposed) UpdateActions();
        }
    }

    private async Task SendAsync()
    {
        if (endpoint is not { } target || events.SelectedItem is not Choice selected || !send.Enabled) return;
        var expected = receipts.GetValueOrDefault(selected.Key)?.Report ?? selected.Report;
        string receiver = target.Endpoint.Authority;
        string details = "";
        if (expected.FailureStep is { } step) details += "\n" + L($"故障步骤（failureStep） {step}", $"Failure step (failureStep) {step}");
        if (expected.SystemErrorCode is { } code) details += "\n" + L($"系统错误码（systemErrorCode） {code}", $"System error code (systemErrorCode) {code}");
        string consent = L(
            $"将预览中的这一条故障发送至 {receiver}，用于分析软件故障。预计保存 {target.RetentionDays} 天。",
            $"Send the single error shown in the preview to {receiver} for troubleshooting. The retention period is {target.RetentionDays} days.") +
            details + "\n\n" + L("可使用报告编号和删除凭证请求删除。是否发送？",
                "You can request deletion with your report ID and deletion key. Send this report?");
        if (MessageBox.Show(this, consent, Text, MessageBoxButtons.YesNo, MessageBoxIcon.Question,
            MessageBoxDefaultButton.Button2) != DialogResult.Yes) return;
        busy = true;
        UpdateActions();
        CancellationToken token = closing.Token;
        try
        {
            DiagnosticReceipt pending;
            try
            {
                pending = await Task.Run(() => receiptStore.Prepare(target, expected, DateTimeOffset.UtcNow));
            }
            catch (Exception ex) when (DiagnosticReceiptStore.IsStorageError(ex))
            {
                if (!IsDisposed) status.Text = L("无法保存本地回执。请检查存储权限或空间后重试，也可导出诊断 ZIP。",
                    "The local receipt could not be saved. Check storage permissions and space, or export a diagnostics ZIP.");
                return;
            }
            if (IsDisposed || token.IsCancellationRequested) return;
            receipts[selected.Key] = pending;
            if (pending.AcceptedAt is not null)
            {
                status.Text = L($"已上报。编号 {pending.Report.EventId}。", $"Report sent. ID {pending.Report.EventId}.");
                return;
            }
            if (pending.Report.EventId != expected.EventId)
            {
                status.Text = L("另一个诊断窗口已保存这条报告。请核对更新后的预览，再确认重试。",
                    "Another diagnostics window saved this report. Review the updated preview and confirm the retry.");
                return;
            }
            status.Text = L("正在上报…", "Sending…");
            using var client = DiagnosticUpload.CreateClient();
            await DiagnosticUpload.SendAsync(client, target, pending, token);
            try
            {
                var accepted = await Task.Run(() => receiptStore.MarkAccepted(pending, DateTimeOffset.UtcNow));
                if (!IsDisposed)
                {
                    receipts[selected.Key] = accepted;
                    status.Text = L($"上报成功。编号 {expected.EventId}。", $"Report sent. ID {expected.EventId}.");
                }
            }
            catch (Exception ex) when (DiagnosticReceiptStore.IsStorageError(ex))
            {
                if (!IsDisposed) status.Text = L($"平台已收件。编号 {expected.EventId}。本地成功状态保存失败，可复制凭证或重试同一报告。",
                    $"The server accepted report {expected.EventId}. The local status could not be saved. Copy the receipt or retry the same report.");
            }
        }
        catch (HttpRequestException ex) when (ex.StatusCode is { })
        {
            if (!IsDisposed) status.Text = L($"上报接口返回 HTTP {(int)ex.StatusCode.Value}。可以保存诊断 ZIP。",
                $"The server returned HTTP {(int)ex.StatusCode.Value}. You can save the diagnostics ZIP.");
        }
        catch (Exception ex) when (ex is HttpRequestException or JsonException or OperationCanceledException or IOException)
        {
            if (!IsDisposed && !token.IsCancellationRequested)
                status.Text = L("未收到有效回执。可重试同一报告，或保存诊断 ZIP。",
                    "No valid receipt received. Retry the same report or save the diagnostics ZIP.");
        }
        finally
        {
            busy = false;
            if (!IsDisposed) UpdateActions();
        }
    }

    private void CopyCredentials()
    {
        if (events.SelectedItem is not Choice selected ||
            !receipts.TryGetValue(selected.Key, out var saved) || saved.Expired(DateTimeOffset.UtcNow)) return;
        try
        {
            var deletionPage = new Uri(new Uri(saved.Endpoint), "/diagnostics/#delete");
            DiagnosticClipboard.Copy(Handle, $"{deletionPage.AbsoluteUri}\r\n{saved.Report.EventId}\r\n{saved.DeletionKey}");
            status.Text = L("已复制编号和删除凭证。请留存以便申请删除。", "Report ID and deletion key copied. Keep them to request deletion.");
        }
        catch (ExternalException)
        {
            status.Text = L("剪贴板忙，请重试。", "Clipboard is busy. Try again.");
        }
    }

    private static string L(string chinese, string english) => English ? english : chinese;
}
