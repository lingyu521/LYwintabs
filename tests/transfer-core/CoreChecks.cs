// Only the test assembly substitutes the transports. No listener, user identity or LAN traffic.
global using HttpClientHandler = LYIsland.Transfer.ScriptedHandler;
global using UdpClient = LYIsland.Transfer.ScriptedDiscovery;
using System.Net;
using System.Net.Http.Json;
using System.Net.Sockets;
using System.Security.Cryptography;
using System.Security.Cryptography.X509Certificates;
using System.Text.Json;
using Microsoft.AspNetCore.Http;

namespace LYIsland.Transfer;

internal sealed class ScriptedDiscovery : IDisposable
{
    private readonly TaskCompletionSource<UdpReceiveResult> _read = new(TaskCreationOptions.RunContinuationsAsynchronously);
    public ScriptedDiscovery(AddressFamily family) { }
    public ScriptedDiscovery(IPEndPoint endpoint) { }
    public bool ExclusiveAddressUse { get; set; }
    public bool MulticastLoopback { get; set; }
    public int Ttl { get; set; }
    public ScriptedDiscovery Client => this;
    public void SetSocketOption(SocketOptionLevel level, SocketOptionName name, object value) { }
    public void Bind(IPEndPoint endpoint) { }
    public static bool FailJoin;
    public IPAddress? Joined;
    public void JoinMulticastGroup(IPAddress group, IPAddress local)
    {
        if (FailJoin) throw new SocketException();
        Joined = local;
    }
    public Task SendAsync(byte[] bytes, IPEndPoint remote, CancellationToken token) => Task.CompletedTask;
    public Task<UdpReceiveResult> ReceiveAsync(CancellationToken token) => _read.Task.WaitAsync(token);
    public void Dispose() => _read.TrySetCanceled();
}

internal sealed class ScriptedHandler : System.Net.Http.HttpClientHandler
{
    public static string Scenario = "";
    public static int Uploads;
    private sealed class SlowSink : MemoryStream
    {
        public override async ValueTask WriteAsync(ReadOnlyMemory<byte> buffer, CancellationToken token = default)
        {
            await Task.Delay(100, token);
            await base.WriteAsync(buffer, token);
        }
    }

    protected override async Task<HttpResponseMessage> SendAsync(HttpRequestMessage request, CancellationToken token)
    {
        switch (request.RequestUri!.Segments.Last())
        {
            case "prepare-upload":
                Uploads = 0;
                var offer = (await request.Content!.ReadFromJsonAsync<PrepareRequest>(token))!;
                var accepted = offer.Files.Where(x => Scenario != "partial" || x.Value.FileName.EndsWith("b.txt"));
                return new(HttpStatusCode.OK) { Content = JsonContent.Create(new PrepareResponse("batch",
                    accepted.ToDictionary(x => x.Key, _ => "accepted"))) };
            case "upload":
                Uploads++;
                if (Scenario == "interrupt" && Uploads == 2) return new(HttpStatusCode.InternalServerError);
                if (Scenario == "stall") await Task.Delay(Timeout.Infinite, token);
                using (Stream sink = Scenario == "slow" ? new SlowSink() : Stream.Null)
                    await request.Content!.CopyToAsync(sink, token);
                if (Scenario == "no-ack") await Task.Delay(Timeout.Infinite, token);
                return new(HttpStatusCode.OK);
            case "cancel": return new(HttpStatusCode.OK);
            default: throw new InvalidOperationException();
        }
    }
}

public sealed partial class LanNode
{
    private static void Check(bool condition, string label)
    {
        if (!condition) throw new Exception("FAIL " + label);
        Console.WriteLine("PASS " + label);
    }

    public static async Task Main()
    {
        var root = Directory.CreateTempSubdirectory("core-checks-").FullName;
        using var rsa = RSA.Create(2048);
        var request = new CertificateRequest("CN=local-test", rsa, HashAlgorithmName.SHA256, RSASignaturePadding.Pkcs1);
        await using var node = new LanNode(new(root, root, "Fake", AllowLoopback: true))
        {
            IsListening = true, Port = 53317, UploadIdleTimeout = TimeSpan.FromMilliseconds(500),
            _identity = request.CreateSelfSigned(DateTimeOffset.UtcNow.AddMinutes(-1), DateTimeOffset.UtcNow.AddMinutes(10))
        };
        node.Fingerprint = TransferSafety.CertificateFingerprint(node._identity);
        await node.CheckSendAsync(root);
        await node.CheckReceiveAsync(root);
        await node.CheckDiscoveryAsync();
    }

    private async Task CheckSendAsync(string root)
    {
        var peer = new LanPeer(new string('A', 64), "Receiver", "127.0.0.1", 53317, DateTimeOffset.UtcNow)
            { SupportsAppendedSha256 = true };
        var history = new List<CompletedTransferFile>();
        FileCompleted += history.Add;
        string folder = Directory.CreateDirectory(Path.Combine(root, "队列")).FullName;
        var empty = await SendWithResultAsync(peer, [folder]);
        Check(!empty.AllSent && empty.RemainingPaths is null && Status.Phase == TransferPhase.Failed && !IsBusy, "F09 empty folder");
        await SendAsync(peer, [Path.Combine(folder, "absent")]);
        Check(Status.Phase == TransferPhase.Failed && !IsBusy, "F09 missing file");
        string a = Path.Combine(folder, "a.txt"), b = Path.Combine(folder, "b.txt");
        File.WriteAllText(a, "abc");
        File.WriteAllText(b, "test");
        ScriptedHandler.Scenario = "partial";
        var partial = await SendWithResultAsync(peer, [folder]);
        Check(!partial.AllSent && partial.RemainingPaths!.SequenceEqual([a]) &&
            Status is { Phase: TransferPhase.PartiallyCompleted, FileCount: 2, CompletedFiles: 1, BytesTransferred: 4, TotalBytes: 7 }
            && history.Count == 1 && history[0].LocalPath == b && history[0].Sent, "F08/F09 selective ack and retry");
        ScriptedHandler.Scenario = "interrupt";
        var interrupted = await SendWithResultAsync(peer, [a, b]);
        Check(!interrupted.AllSent && interrupted.RemainingPaths!.SequenceEqual([b]) && history.Count == 2 &&
            Status is { Phase: TransferPhase.Failed, FileCount: 2, CompletedFiles: 1, BytesTransferred: 3 }, "F08 interruption after ack");
        using var afterFirst = new CancellationTokenSource();
        void StopAfterFirst(CompletedTransferFile _) => afterFirst.Cancel();
        FileCompleted += StopAfterFirst;
        var cancelled = await SendWithResultAsync(peer, [a, b], afterFirst.Token);
        FileCompleted -= StopAfterFirst;
        Check(!cancelled.AllSent && cancelled.RemainingPaths!.SequenceEqual([b]) &&
            Status is { Phase: TransferPhase.Cancelled, CompletedFiles: 1, FileCount: 2 }, "F08 cancel after ack");
        ScriptedHandler.Scenario = "stall";
        await SendAsync(peer, [a]).WaitAsync(TimeSpan.FromSeconds(3));
        Check(Status.Phase == TransferPhase.Failed && Status.Message!.Contains("超时") && !IsBusy, "F11 stalled upload");
        using var cancel = new CancellationTokenSource(100);
        await SendAsync(peer, [a], cancel.Token);
        Check(Status.Phase == TransferPhase.Cancelled && !IsBusy, "F11 user cancellation");
        ScriptedHandler.Scenario = "no-ack";
        await SendAsync(peer, [a]).WaitAsync(TimeSpan.FromSeconds(3));
        Check(Status.Phase == TransferPhase.Failed && Status.BytesTransferred == 0 && history.Count == 3, "F11 stalled response");
        ScriptedHandler.Scenario = "slow";
        File.WriteAllBytes(a, new byte[TransferBufferSize * 8]);
        Check(await SendBatchAsync(peer, [a]) && Status.Phase == TransferPhase.Completed && history.Count == 4,
            "F11 slow transfer beyond timeout with progress");
        FileCompleted -= history.Add;
    }

    private DefaultHttpContext Request(byte[] body)
    {
        var context = new DefaultHttpContext();
        context.Connection.RemoteIpAddress = IPAddress.Loopback;
        context.Connection.ClientCertificate = _identity;
        context.Request.Body = new MemoryStream(body);
        context.Request.ContentLength = body.Length;
        context.Response.Body = new MemoryStream();
        return context;
    }

    private async Task<int> OfferAsync(bool append, params FileInfoDto[] files)
    {
        _prepareAttempts.Clear();
        var context = Request(JsonSerializer.SerializeToUtf8Bytes(new PrepareRequest(Info(), files.ToDictionary(f => f.Id), append), Json));
        var preparation = PrepareUploadAsync(context);
        if (PendingIncoming is { } pending) AcceptIncoming(pending.RequestId);
        await preparation.WaitAsync(TimeSpan.FromSeconds(3));
        return context.Response.StatusCode;
    }

    private async Task<int> PutAsync(string id, byte[] body, CancellationToken token = default)
    {
        var context = Request(body);
        context.Request.QueryString = new($"?sessionId={_incoming!.Id}&fileId={id}&token={_incoming.Tokens[id]}");
        context.RequestAborted = token;
        await UploadAsync(context);
        return context.Response.StatusCode;
    }

    private async Task CheckReceiveAsync(string root)
    {
        var history = new List<CompletedTransferFile>();
        FileCompleted += history.Add;
        byte[] data = [1, 2, 3];
        byte[] hash = SHA256.HashData(data);
        var file = new FileInfoDto { Id = "one", FileName = "子目录/nested/file.bin", Size = data.Length };
        var valid = file with { Sha256 = Convert.ToHexString(hash).ToLowerInvariant() };
        Check(await OfferAsync(false, file) == 400 && !IsBusy, "F10 missing legacy digest");
        Check(await OfferAsync(false, file with { Sha256 = "bad" }) == 400 && !IsBusy, "F10 malformed legacy digest");
        await OfferAsync(false, file with { Sha256 = new string('0', 64) });
        string batch = _incoming!.Directory!;
        Check(await PutAsync("one", data) == 422 && history.Count == 0 && !Directory.Exists(batch) && Directory.Exists(root),
            "F10/F16 mismatch removes only owned empty directories");
        await OfferAsync(true, file);
        batch = _incoming!.Directory!;
        Check(await PutAsync("one", [..data, ..new byte[32]]) == 422 && !Directory.Exists(batch) && history.Count == 0,
            "F10 invalid trailer");
        foreach (bool append in new[] { false, true })
        {
            await OfferAsync(append, append ? file : valid);
            Check(await PutAsync("one", append ? [..data, ..hash] : data) == 200 &&
                Status.Phase == TransferPhase.Completed && File.ReadAllBytes(history.Last().LocalPath).SequenceEqual(data),
                append ? "F10 streaming checksum" : "F10 legacy checksum");
        }
        await OfferAsync(false, valid);
        batch = _incoming!.Directory!;
        Check(await PutAsync("one", data, new(true)) == 409 && !Directory.Exists(batch) && !IsBusy, "F16 cancel nested incoming file");
        await OfferAsync(false, valid);
        batch = _incoming!.Directory!;
        SetReceivingPaused(true);
        var paused = PutAsync("one", data);
        Check(Directory.EnumerateFiles(batch, "*.partial", SearchOption.AllDirectories).Any(), "F16 temporary file exists during pause");
        FinishIncoming(_incoming!, TransferPhase.Cancelled, "cancel");
        Check(await paused == 409 && !Directory.Exists(batch), "F16 delayed cleanup after active writer exits");
        await OfferAsync(false, valid, valid with { Id = "done", FileName = "kept.bin" });
        batch = _incoming!.Directory!;
        string existing = Directory.CreateDirectory(Path.Combine(batch, "子目录")).FullName;
        await PutAsync("done", data);
        await PutAsync("one", data, new(true));
        Check(Directory.Exists(existing) && !Directory.EnumerateFileSystemEntries(existing).Any() &&
            File.ReadAllBytes(Path.Combine(batch, "kept.bin")).SequenceEqual(data) && history.Count == 3,
            "F16 pre-existing directory and completed file survive cancellation");
        await OfferAsync(false, valid);
        batch = _incoming!.Directory!;
        string occupied = Path.Combine(batch, file.FileName);
        Directory.CreateDirectory(Path.GetDirectoryName(occupied)!);
        File.WriteAllText(occupied, "original");
        Check(await PutAsync("one", data) >= 400 && File.ReadAllText(occupied) == "original" &&
            !Directory.EnumerateFiles(batch, "*.partial", SearchOption.AllDirectories).Any(), "F16 destination collision");
        await OfferAsync(false, valid);
        var session = _incoming!;
        string parent = Path.Combine(session.Directory!, "parent");
        CreateBatchDirectory(session, parent);
        CreateBatchDirectory(session, Path.Combine(parent, "child"));
        string moved = Path.Combine(root, "moved");
        Directory.Move(parent, moved);
        try
        {
            Directory.CreateSymbolicLink(parent, moved);
            FinishIncoming(session, TransferPhase.Cancelled, "cancel");
            Check(Directory.Exists(Path.Combine(moved, "child")) && new DirectoryInfo(parent).LinkTarget != null,
                "F16 substituted link and its empty target survive");
        }
        catch (Exception ex) when (ex is UnauthorizedAccessException or IOException)
        {
            FinishIncoming(session, TransferPhase.Cancelled, "cancel");
            Console.WriteLine("SKIP symbolic link creation: " + ex.Message);
        }
        FileCompleted -= history.Add;
    }

    private async Task CheckDiscoveryAsync()
    {
        int events = 0;
        Changed += (_, _) => events++;
        await RefreshNetworkAsync([], false);
        Check(NetworkRevision == 1 && events == 1 && GetLocalIPv4Addresses().Count == 0, "F15 offline start");
        var first = new LocalInterface("wifi", IPAddress.Parse("192.168.1.2"), 24);
        ScriptedDiscovery.FailJoin = true;
        await RefreshNetworkAsync([first], false);
        Check(_discoverySocket is null && _discoveryError != null, "F15 failed multicast membership");
        Check(!await RefreshNetworkAsync([first], false) && events == 2, "F15 failed retry without revision churn");
        ScriptedDiscovery.FailJoin = false;
        await RefreshNetworkAsync([first], false);
        Check(_discoverySocket?.Joined?.Equals(first.Address) == true && _discoveryError == null &&
            GetLocalIPv4Addresses().Single() == first.Address.ToString(), "F15 retry without address change");
        var previous = _discoverySocket;
        Check(!await RefreshNetworkAsync([first], false) && events == 3, "F15 unchanged interface");
        using var active = new CancellationTokenSource();
        _outgoing = active;
        var second = first with { Id = "ethernet" };
        await RefreshNetworkAsync([second], false);
        Check(previous != _discoverySocket && IsBusy && !active.IsCancellationRequested, "F15 same-IP adapter replacement during send");
        previous = _discoverySocket;
        await RefreshNetworkAsync([second], true);
        Check(previous != _discoverySocket && NetworkRevision == 5 && events == 5 && IsListening, "F15 resume with same address");
        var newAddress = second with { Address = IPAddress.Parse("192.168.2.9") };
        await RefreshNetworkAsync([newAddress], false);
        Check(GetLocalIPv4Addresses().Single() == "192.168.2.9" && _discoverySocket?.Joined?.Equals(newAddress.Address) == true,
            "F15 changed address rejoined on correct interface");
        previous = _discoverySocket!;
        previous.Dispose();
        await _discoveryTask!;
        await RefreshNetworkAsync([newAddress], false);
        Check(_discoverySocket != null && previous != _discoverySocket && events == 7, "F15 replace failed reader");
        await RefreshNetworkAsync([], false);
        Check(_discoverySocket == null && NetworkRevision == 8 && IsBusy, "F15 offline again");
        _outgoing = null;
    }
}
