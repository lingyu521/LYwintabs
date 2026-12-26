using Avalonia.Controls;
using Avalonia.Interactivity;
using LYIsland.Transfer;
using static LYwintabs.Transfer.Mac.TransferText;

namespace LYwintabs.Transfer.Mac;

internal sealed record ReceiveDecision(string? Folder = null);
internal sealed record IncomingFileDisplay(string Name, string Size);

internal sealed partial class IncomingWindow : Window
{
    private bool _closed;

    public IncomingWindow(IncomingTransfer request, string destination)
    {
        RequestId = request.RequestId;
        InitializeComponent();
        Height += Math.Clamp(request.Files.Count - 1, 0, 5) * 26;
        Title = T("接收文件 · LYwintabs", "Receive files · LYwintabs");
        Heading.Text = T($"{request.SenderAlias} 请求发送文件", $"Files from {request.SenderAlias}");
        Summary.Text = T($"{request.Files.Count} 个文件  ·  {Size(request.TotalBytes)}  ·  {request.SenderAddress}",
            $"{request.Files.Count} files  ·  {Size(request.TotalBytes)}  ·  {request.SenderAddress}");
        Location.Text = T($"保存到 {destination}", $"Save to {destination}");
        ToolTip.SetTip(Location, destination);
        Files.ItemsSource = request.Files.Select(file => new IncomingFileDisplay(file.Name, Size(file.Size))).ToArray();
        SaveAs.Content = T("另存为…", "Save to…");
        Decline.Content = T("拒绝", "Decline");
        Accept.Content = T("接收", "Accept");
        Closed += (_, _) => _closed = true;
    }

    internal string RequestId { get; }

    private void AcceptClicked(object? sender, RoutedEventArgs e) => Close(new ReceiveDecision());
    private void DeclineClicked(object? sender, RoutedEventArgs e) => Close();

    private async void SaveAsClicked(object? sender, RoutedEventArgs e)
    {
        SaveAs.IsEnabled = Accept.IsEnabled = Decline.IsEnabled = false;
        Error.IsVisible = false;
        try
        {
            var folder = await MainWindow.PickReceiveFolderAsync(this);
            if (!_closed && folder is not null) Close(new ReceiveDecision(folder));
        }
        catch (Exception error)
        {
            if (_closed) return;
            Error.Text = T("无法使用所选位置。", "Cannot use this location.") + " " + error.Message;
            Error.IsVisible = true;
        }
        finally
        {
            if (!_closed) SaveAs.IsEnabled = Accept.IsEnabled = Decline.IsEnabled = true;
        }
    }
}
