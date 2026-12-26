using System.Collections.ObjectModel;
using System.Net;
using System.Net.NetworkInformation;
using Avalonia.Automation;
using Avalonia.Controls;
using Avalonia.Input;
using Avalonia.Interactivity;
using Avalonia.Platform.Storage;
using Avalonia.Threading;
using LYIsland.Transfer;
using static LYwintabs.Transfer.Mac.TransferText;

namespace LYwintabs.Transfer.Mac;

internal sealed record QueuedPath(string FullPath)
{
    public string Name => Path.GetFileName(Path.TrimEndingDirectorySeparator(FullPath));
    public string? Parent => Path.GetDirectoryName(FullPath);
}

public sealed partial class MainWindow : Window
{
    private readonly ObservableCollection<QueuedPath> _queue = [];
    private readonly LanNode _node;
    private TransferProfile _profile;
    private LanPeer[] _visiblePeers = [];
    private IncomingWindow? _incomingWindow;
    private CancellationTokenSource? _sendCancellation;
    private int _updatePending;
    private bool _ready;
    private bool _starting;
    private bool _connecting;
    private bool _refreshing;
    private bool _disposing;
    private bool _canClose;
    private string? _notice;
    private bool _noticeError;
    private TransferPhase _lastPhase;
    private long? _networkRevision;
    private string _localAddresses = "";

    public MainWindow() : this(TransferProfile.Load()) { }

    internal MainWindow(TransferProfile profile, LanNode? node = null)
    {
        _profile = profile;
        var alias = string.IsNullOrWhiteSpace(_profile.Nickname) ? Environment.MachineName : _profile.Nickname;
        var folder = Path.IsPathFullyQualified(_profile.ReceiveDirectory ?? "")
            ? _profile.ReceiveDirectory! : TransferProfile.DefaultReceiveDirectory();
        _node = node ?? new(new LanNodeOptions(TransferProfile.DataDirectory, folder, alias));

        InitializeComponent();
        Queue.ItemsSource = _queue;
        Nickname.Text = _profile.Nickname;
        DragDrop.AddDragOverHandler(DropArea, DragOver);
        DragDrop.AddDropHandler(DropArea, DropFiles);
        Localize();
        _ready = true;
        _node.Changed += NodeChanged;
        Opened += OnOpened;
        RenderState();
    }

    private void Localize()
    {
        Title = T("局域网互传 · LYwintabs", "LAN File Transfer · LYwintabs");
        Subtitle.Text = T("局域网互传", "LAN File Transfer");
        SendTab.Header = T("发送", "Send");
        ReceiveTab.Header = T("接收", "Receive");
        SettingsTab.Header = T("设置", "Settings");
        QueueHeading.Text = T("待发送文件", "Send queue");
        QueueEmpty.Text = T("将文件或文件夹拖到这里，或使用上方按钮添加。", "Drop files or folders here, or add them above.");
        AddFiles.Content = T("添加文件…", "Add files…");
        AddFolder.Content = T("添加文件夹…", "Add folders…");
        Remove.Content = T("移除所选", "Remove selected");
        PeerHeading.Text = T("附近设备", "Nearby devices");
        Refresh.Content = T("刷新", "Refresh");
        Search.Watermark = T("搜索设备名称或 IP", "Search by name or IP");
        Address.Watermark = T("输入局域网 IP 或 IP:端口", "Enter a local IP or IP:port");
        Connect.Content = T("连接", "Connect");
        Send.Content = T("发送", "Send");
        ReceiveHeading.Text = T("你的设备", "Your device");
        ReceiveHint.Text = T("应用运行时可接收请求。每次接收前都需要你的确认。", "Keep the app running to receive requests. Each transfer needs your approval.");
        ReceiveDirectoryHeading.Text = T("默认接收位置", "Default save location");
        ChangeFolder.Content = T("更改位置…", "Change location…");
        OpenFolder.Content = T("打开接收目录", "Open receive folder");
        NicknameHeading.Text = T("设备昵称", "Device name");
        NicknameHelp.Text = T("附近设备会看到此名称。留空时使用计算机名。", "Nearby devices see this name. Leave it empty to use the computer name.");
        Nickname.Watermark = Environment.MachineName;
        SaveNickname.Content = T("保存", "Save");
        Retry.Content = T("重试监听", "Retry listener");
        Reveal.Content = T("打开位置", "Open location");
        Cancel.Content = T("终止", "Cancel transfer");
        AutomationProperties.SetName(Queue, QueueHeading.Text);
        AutomationProperties.SetName(Peers, PeerHeading.Text);
        AutomationProperties.SetName(Search, Search.Watermark);
        AutomationProperties.SetName(Address, Address.Watermark);
        AutomationProperties.SetName(Nickname, NicknameHeading.Text);
    }

    private async void OnOpened(object? sender, EventArgs e)
    {
        RenderState();
        await StartListenerAsync();
    }

    private async Task StartListenerAsync()
    {
        if (_starting || _disposing || _node.IsListening) return;
        _starting = true;
        _notice = null;
        RenderState();
        try
        {
            await _node.StartAsync();
        }
        catch (Exception error)
        {
            SetNotice(T("无法启动接收。请检查局域网权限和端口。", "Could not start receiving. Check local network access and port availability."), error);
        }
        finally
        {
            _starting = false;
            RenderState();
        }
    }

    private void NodeChanged(object? sender, EventArgs e)
    {
        if (Interlocked.Exchange(ref _updatePending, 1) != 0) return;
        Dispatcher.UIThread.Post(() =>
        {
            Interlocked.Exchange(ref _updatePending, 0);
            if (_disposing) return;
            RenderState();
            UpdateIncomingPrompt();
        });
    }

    private void RenderState()
    {
        if (!_ready || _disposing) return;
        var status = _node.Status;
        var phase = status.Phase;
        if (_lastPhase != phase && phase is TransferPhase.WaitingForAcceptance or TransferPhase.AwaitingDecision or TransferPhase.Transferring)
            _notice = null;
        _lastPhase = phase;
        var sending = _sendCancellation is not null;
        var receiving = status.Direction == "receive" && phase is TransferPhase.Transferring or TransferPhase.Paused;
        LocalDevice.Text = ReceiveAlias.Text = _node.Alias;
        ListenerStatus.Text = _node.IsListening ? T("接收已就绪", "Ready to receive") :
            _starting ? T("正在连接局域网…", "Starting local network…") : T("接收未开启", "Listener offline");
        ListenerStatus.Classes.Set("success", _node.IsListening);
        if (IsVisible) UpdateLocalAddresses();
        LocalAddress.Text = _localAddresses;
        LocalAddress.IsVisible = _localAddresses.Length > 0;
        ReceiveDirectory.Text = _node.ReceiveDirectory;

        UpdatePeers();
        QueueCount.Text = T($"{_queue.Count} 项", $"{_queue.Count} items");
        QueueEmpty.IsVisible = _queue.Count == 0;
        AddFiles.IsEnabled = AddFolder.IsEnabled = Queue.IsEnabled = !sending;
        Remove.IsEnabled = !sending && Queue.SelectedItems?.Count > 0;
        Refresh.IsEnabled = _node.IsListening && !_refreshing;
        Connect.IsEnabled = _node.IsListening && !_connecting;
        Send.IsEnabled = _node.IsListening && !_node.IsBusy && !sending && Peers.SelectedItem is LanPeer && _queue.Count > 0;
        SendTo.Text = Peers.SelectedItem is LanPeer peer ? peer.Alias : T("先选择设备", "Select a device");

        Status.Text = _notice ?? FormatStatus(status);
        Status.Classes.Set("error", _notice is not null ? _noticeError : phase == TransferPhase.Failed);
        Progress.IsVisible = phase is TransferPhase.WaitingForAcceptance or TransferPhase.Transferring or TransferPhase.Paused;
        Progress.IsIndeterminate = phase == TransferPhase.WaitingForAcceptance || phase == TransferPhase.Transferring && status.TotalBytes <= 0;
        Progress.Value = status.TotalBytes > 0 ? Math.Clamp(100d * status.BytesTransferred / status.TotalBytes, 0, 100) : 0;
        Retry.IsVisible = !_node.IsListening && !_starting;
        Reveal.IsVisible = phase == TransferPhase.Completed && status.SavedDirectory is not null;
        Pause.IsVisible = receiving;
        Pause.Content = phase == TransferPhase.Paused ? T("继续", "Resume") : T("暂停", "Pause");
        Cancel.IsVisible = receiving || _sendCancellation is { IsCancellationRequested: false };
    }

    private void UpdatePeers()
    {
        var query = Search.Text?.Trim() ?? "";
        var all = _node.Peers;
        var visible = all.Where(peer => peer.Alias.Contains(query, StringComparison.CurrentCultureIgnoreCase) ||
            peer.AddressLabel.Contains(query, StringComparison.OrdinalIgnoreCase)).ToArray();
        if (!visible.Select(PeerIdentity).SequenceEqual(_visiblePeers.Select(PeerIdentity)))
        {
            var fingerprint = (Peers.SelectedItem as LanPeer)?.Fingerprint;
            _visiblePeers = visible;
            Peers.ItemsSource = visible;
            Peers.SelectedItem = visible.FirstOrDefault(peer => peer.Fingerprint == fingerprint);
        }
        PeersEmpty.IsVisible = visible.Length == 0;
        PeersEmpty.Text = !_node.IsListening ? T("监听就绪后会显示附近设备。", "Nearby devices appear when the listener is ready.") :
            query.Length > 0 ? T("没有匹配的设备。", "No matching devices.") :
            T("请在同一局域网打开对方的 LYwintabs，或输入对方地址。", "Open LYwintabs on the other device on this network, or enter its address.");
    }

    private static (string, string, string) PeerIdentity(LanPeer peer) => (peer.Fingerprint, peer.Alias, peer.AddressLabel);

    internal static string FormatStatus(TransferStatus status)
    {
        var progress = $"{Size(status.BytesTransferred)} / {Size(status.TotalBytes)}";
        if (status.BytesPerSecond > 0) progress += $"  ·  {Size((long)status.BytesPerSecond)}/s";
        return status.Phase switch
        {
            TransferPhase.WaitingForAcceptance when status.FileCount == 0 => T("正在准备文件…", "Preparing files…"),
            TransferPhase.WaitingForAcceptance => T($"等待 {status.PeerAlias} 接收…", $"Waiting for {status.PeerAlias} to accept…"),
            TransferPhase.AwaitingDecision => T($"{status.PeerAlias} 请求发送文件。", $"{status.PeerAlias} wants to send files."),
            TransferPhase.Transferring => status.Direction == "receive" ? T($"正在接收  {progress}", $"Receiving  {progress}") : T($"正在发送  {progress}", $"Sending  {progress}"),
            TransferPhase.Paused => T($"接收已暂停  {progress}", $"Receiving paused  {progress}"),
            TransferPhase.Completed => status.Direction == "receive" ? T("接收完成。", "Files received.") : T("发送完成。", "Files sent."),
            TransferPhase.PartiallyCompleted => FormatSendProgress(status),
            TransferPhase.Rejected when status.Direction == "send" =>
                T("对方未接受请求，或确认已超时。", "The recipient did not accept the request, or the request timed out."),
            TransferPhase.Rejected => T("接收请求已拒绝。", "The request was declined."),
            TransferPhase.Cancelled => WithSendProgress(status, T("传输已终止。", "Transfer cancelled.")),
            TransferPhase.Failed when status.Direction == "send" => WithSendProgress(status, FormatSendFailure(status.Message)),
            TransferPhase.Failed => T("传输失败。", "Transfer failed."),
            _ => T("选择文件和目标设备即可发送。", "Choose files and a device to send.")
        };
    }

    private static string FormatSendProgress(TransferStatus status) =>
        T($"已确认发送 {status.CompletedFiles}/{status.FileCount} 个文件。待完成文件可重试。",
            $"Confirmed {status.CompletedFiles} of {status.FileCount} files sent. You can retry the remaining files.");

    private static string WithSendProgress(TransferStatus status, string message) =>
        status.Direction == "send" && status.CompletedFiles > 0 ? $"{message} {FormatSendProgress(status)}" : message;

    private static string FormatSendFailure(string? message)
    {
        // The shared status currently carries human-readable text, without a failure code.
        if (message?.Contains("没有可发送的文件", StringComparison.Ordinal) == true)
            return T("所选目录中没有可发送的文件。请选择有文件的目录或直接添加文件。",
                "The selected folders contain no files to send. Choose a folder with files or add files directly.");
        if (message?.Contains("存在同名文件", StringComparison.Ordinal) == true)
            return T("队列中有同名文件。请分批发送。", "The queue contains files with the same name. Send them in separate batches.");
        if (message?.Contains("上传长时间无进展", StringComparison.Ordinal) == true)
            return T("上传因长时间无进展而超时。请检查网络连接后重试。",
                "The upload timed out after a period without progress. Check the network connection, then retry.");
        if (message?.Contains("等待接收方响应超时", StringComparison.Ordinal) == true)
            return T("等待对方响应超时。请确认对方设备在线后重试。",
                "Timed out waiting for the recipient. Make sure the other device is online, then retry.");
        if (message?.Contains("超时", StringComparison.Ordinal) == true)
            return T("发送超时。请检查对方设备和网络连接后重试。",
                "The send timed out. Check the other device and the network connection, then retry.");
        return T("发送失败。请检查所选文件和网络连接后重试。",
            "Could not send the files. Check the selected files and network connection, then retry.");
    }

    private void SetNotice(string? message, Exception? error = null)
    {
        _notice = error is null ? message : $"{message} {error.Message}";
        _noticeError = error is not null;
        RenderState();
    }

    private async void AddFilesClicked(object? sender, RoutedEventArgs e) => await PickPathsAsync(false);
    private async void AddFolderClicked(object? sender, RoutedEventArgs e) => await PickPathsAsync(true);

    private async Task PickPathsAsync(bool folders)
    {
        try
        {
            IReadOnlyList<IStorageItem> items = folders
                ? await StorageProvider.OpenFolderPickerAsync(new() { Title = T("选择文件夹", "Choose folders"), AllowMultiple = true })
                : await StorageProvider.OpenFilePickerAsync(new() { Title = T("选择要发送的文件", "Choose files to send"), AllowMultiple = true });
            AddPaths(items);
        }
        catch (Exception error) { SetNotice(T("无法打开选择窗口。", "Could not open the picker."), error); }
    }

    private void DragOver(object? sender, DragEventArgs e)
    {
        e.DragEffects = _sendCancellation is null && e.DataTransfer.Contains(DataFormat.File) ? DragDropEffects.Copy : DragDropEffects.None;
        e.Handled = true;
    }

    private void DropFiles(object? sender, DragEventArgs e)
    {
        if (e.DataTransfer.TryGetFiles() is { } files) AddPaths(files);
        e.Handled = true;
    }

    private void AddPaths(IEnumerable<IStorageItem> items)
    {
        if (_sendCancellation is not null || _disposing) return;
        var existing = _queue.Select(item => item.FullPath).ToHashSet(StringComparer.Ordinal);
        foreach (var item in items)
        {
            if (item.TryGetLocalPath() is not { } path || !existing.Add(path)) continue;
            _queue.Add(new(path));
        }
        SetNotice(null);
    }

    private void RemoveClicked(object? sender, RoutedEventArgs e)
    {
        if (_sendCancellation is not null || Queue.SelectedItems is null) return;
        foreach (var item in Queue.SelectedItems.OfType<QueuedPath>().ToArray()) _queue.Remove(item);
        RenderState();
    }

    private void QueueSelectionChanged(object? sender, SelectionChangedEventArgs e) => RenderState();
    private void PeerSelectionChanged(object? sender, SelectionChangedEventArgs e) => RenderState();
    private void SearchChanged(object? sender, TextChangedEventArgs e) => RenderState();
    private async void RetryClicked(object? sender, RoutedEventArgs e) => await StartListenerAsync();

    private async void RefreshClicked(object? sender, RoutedEventArgs e)
    {
        _refreshing = true;
        SetNotice(T("正在查找附近设备…", "Looking for nearby devices…"));
        try
        {
            await _node.DiscoverAsync();
            SetNotice(T("已发出设备发现请求。", "Discovery request sent."));
        }
        catch (Exception error) { SetNotice(T("无法刷新设备。", "Could not refresh devices."), error); }
        finally { _refreshing = false; RenderState(); }
    }

    private async void ConnectClicked(object? sender, RoutedEventArgs e)
    {
        var input = Address.Text?.Trim() ?? "";
        if (!TryParseEndpoint(input, out var address, out var port))
        {
            SetNotice(T("请输入局域网 IP，例如 192.168.1.25 或 192.168.1.25:53318。", "Enter a local IP, such as 192.168.1.25 or 192.168.1.25:53318."));
            return;
        }
        _connecting = true;
        SetNotice(T("正在连接设备…", "Connecting…"));
        try
        {
            var peer = await _node.AddPeerAsync(address, port);
            if (peer is null)
            {
                SetNotice(T("未连上。请核对对方地址、局域网权限和监听状态。", "Could not connect. Check the address, local network access, and the other listener."));
                return;
            }
            Search.Text = "";
            RenderState();
            Peers.SelectedItem = _visiblePeers.FirstOrDefault(candidate => candidate.Fingerprint == peer.Fingerprint);
            SetNotice(T($"已连接 {peer.Alias}。", $"Connected to {peer.Alias}."));
        }
        catch (Exception error) { SetNotice(T("连接失败。", "Connection failed."), error); }
        finally { _connecting = false; RenderState(); }
    }

    private static bool TryParseEndpoint(string input, out string address, out int port)
    {
        address = "";
        port = 53317;
        if (IPAddress.TryParse(input, out var standalone)) { address = standalone.ToString(); return true; }
        if (!IPEndPoint.TryParse(input, out var endpoint) || endpoint.Port == 0) return false;
        address = endpoint.Address.ToString();
        port = endpoint.Port;
        return true;
    }

    private async void SendClicked(object? sender, RoutedEventArgs e)
    {
        if (_disposing || !_node.IsListening || _node.IsBusy || _sendCancellation is not null ||
            _queue.Count == 0 || Peers.SelectedItem is not LanPeer selected) return;
        var peer = _node.Peers.FirstOrDefault(candidate => candidate.Fingerprint == selected.Fingerprint);
        if (peer is null) { SetNotice(T("此设备已离线。", "This device is offline.")); return; }
        using var cancellation = new CancellationTokenSource();
        _sendCancellation = cancellation;
        var paths = _queue.Select(item => item.FullPath).ToArray();
        SetNotice(null);
        try
        {
            var result = await _node.SendWithResultAsync(peer, paths, cancellation.Token);
            if (_node.Status.Direction == "send") _notice = null;
            ApplySendResult(_queue, result);
        }
        catch (OperationCanceledException) when (cancellation.IsCancellationRequested)
        {
            if (_node.Status.Direction != "receive")
                SetNotice(T("传输已终止。", "Transfer cancelled."));
        }
        catch (Exception error)
        {
            if (_node.Status.Direction != "receive")
            {
                _notice = FormatSendFailure(error is TimeoutException or OperationCanceledException ? "超时" : error.Message);
                _noticeError = true;
            }
        }
        finally { _sendCancellation = null; RenderState(); }
    }

    internal static void ApplySendResult(ObservableCollection<QueuedPath> queue, BatchSendResult result)
    {
        if (result.AllSent)
        {
            queue.Clear();
            return;
        }
        if (result.RemainingPaths is { } remaining)
        {
            queue.Clear();
            foreach (var path in remaining) queue.Add(new(path));
        }
    }

    private void PauseClicked(object? sender, RoutedEventArgs e) => _node.SetReceivingPaused(_node.Status.Phase != TransferPhase.Paused);

    private async void CancelClicked(object? sender, RoutedEventArgs e)
    {
        if (_sendCancellation is { } sending && !sending.IsCancellationRequested)
        {
            // The send owns this token until its result has been applied to the locked queue.
            sending.Cancel();
            RenderState();
            return;
        }
        var status = _node.Status;
        if (status.Direction != "receive" || status.Phase is not (TransferPhase.Transferring or TransferPhase.Paused)) return;
        try { await _node.CancelAsync(); }
        catch (Exception error)
        {
            if (ReferenceEquals(_node.Status, status))
                SetNotice(T("无法终止传输。", "Could not cancel the transfer."), error);
        }
    }

    private async void SaveNicknameClicked(object? sender, RoutedEventArgs e)
    {
        var alias = TransferSafety.CleanAlias(Nickname.Text);
        try
        {
            var profile = _profile with { Nickname = alias };
            profile.Save();
            _profile = profile;
            Nickname.Text = alias;
            await _node.UpdateAliasAsync(string.IsNullOrWhiteSpace(alias) ? Environment.MachineName : alias);
            SetNotice(T("已保存设备昵称。", "Device name saved."));
        }
        catch (Exception error) { SetNotice(T("无法保存设备昵称。", "Could not save the device name."), error); }
    }

    private async void ChangeFolderClicked(object? sender, RoutedEventArgs e)
    {
        try
        {
            var folder = await PickReceiveFolderAsync(this);
            if (folder is null) return;
            var profile = _profile with { ReceiveDirectory = folder };
            profile.Save();
            _profile = profile;
            _node.UpdateReceiveDirectory(folder);
            SetNotice(T("已更新默认接收位置。", "Default save location updated."));
        }
        catch (Exception error) { SetNotice(T("无法更改接收位置。", "Could not change the save location."), error); }
    }

    internal static async Task<string?> PickReceiveFolderAsync(Window owner)
    {
        var folders = await owner.StorageProvider.OpenFolderPickerAsync(new()
        { Title = T("选择接收位置", "Choose a save location"), AllowMultiple = false });
        var path = folders.FirstOrDefault()?.TryGetLocalPath();
        if (path is not null) TransferSafety.EnsureNoReparsePoints(path);
        return path;
    }

    private async void OpenFolderClicked(object? sender, RoutedEventArgs e) => await OpenDirectoryAsync(_node.ReceiveDirectory);
    private async void RevealClicked(object? sender, RoutedEventArgs e) => await OpenDirectoryAsync(_node.Status.SavedDirectory);

    private async Task OpenDirectoryAsync(string? path)
    {
        if (path is null || !Directory.Exists(path)) { SetNotice(T("接收目录尚不存在。", "The receive folder does not exist yet.")); return; }
        try
        {
            if (!await Launcher.LaunchDirectoryInfoAsync(new(path)))
                SetNotice(T("无法打开目录。", "Could not open the folder."));
        }
        catch (Exception error) { SetNotice(T("无法打开目录。", "Could not open the folder."), error); }
    }

    private async void UpdateIncomingPrompt()
    {
        var request = _node.PendingIncoming;
        if (_incomingWindow is { } current)
        {
            if (current.RequestId != request?.RequestId) current.Close();
            return;
        }
        if (request is null || !IsVisible) return;

        if (WindowState == WindowState.Minimized) WindowState = WindowState.Normal;
        Pages.SelectedItem = ReceiveTab;
        Activate();
        var prompt = new IncomingWindow(request, _node.ReceiveDirectory);
        _incomingWindow = prompt;
        try
        {
            var decision = await prompt.ShowDialog<ReceiveDecision?>(this);
            if (decision is null) _node.RejectIncoming(request.RequestId);
            else _node.AcceptIncoming(request.RequestId, decision.Folder);
        }
        catch (Exception error)
        {
            _node.RejectIncoming(request.RequestId);
            SetNotice(T("无法打开接收提示。", "Could not open the receipt prompt."), error);
        }
        finally
        {
            _incomingWindow = null;
            if (_node.PendingIncoming is { } next && next.RequestId != request.RequestId)
                Dispatcher.UIThread.Post(UpdateIncomingPrompt);
        }
    }

    private void UpdateLocalAddresses()
    {
        var revision = _node.NetworkRevision;
        if (_networkRevision == revision) return;
        _networkRevision = revision;
        try
        {
            var addresses = _node.GetLocalIPv4Addresses()
                .Distinct(StringComparer.Ordinal).Take(3).Select(address => $"{address}:{_node.Port}");
            _localAddresses = string.Join("  ·  ", addresses);
        }
        catch (NetworkInformationException) { _localAddresses = ""; }
    }

    protected override async void OnClosing(WindowClosingEventArgs e)
    {
        base.OnClosing(e);
        if (_canClose) return;
        e.Cancel = true;
        if (_disposing) return;
        if (_starting || _node.IsBusy || _sendCancellation is not null)
        {
            SetNotice(T("请等待启动完成，或完成、拒绝、终止当前传输后再退出。", "Wait for startup, or finish, decline, or cancel the current transfer before quitting."));
            return;
        }
        _disposing = true;
        _node.Changed -= NodeChanged;
        try { await _node.DisposeAsync(); }
        catch (Exception error) { System.Diagnostics.Debug.WriteLine(error); }
        _canClose = true;
        Dispatcher.UIThread.Post(Close);
    }
}
