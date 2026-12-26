using System.Net;
using System.Net.NetworkInformation;
using System.Net.Sockets;
using System.Text.Json;

namespace LYIsland.Transfer;

public sealed partial class LanNode
{
    private const int DiscoveryPort = 53317;
    private static readonly IPAddress DiscoveryGroup = IPAddress.Parse("224.0.0.167");
    private UdpClient? _discoverySocket;
    private Task? _discoveryTask;
    private readonly SemaphoreSlim _probeSlots = new(4, 4);
    private readonly Dictionary<string, DateTimeOffset> _probeCooldown = new();

    private sealed record LocalInterface(string Id, IPAddress Address, int PrefixLength);
    private LocalInterface[] _interfaces = [];
    private long _networkRevision;
    private int _networkChanged;
    private Task? _networkMonitor;
    private string? _discoveryError;
    private DateTimeOffset _retryMembershipAt = DateTimeOffset.MaxValue;

    internal long NetworkRevision => Interlocked.Read(ref _networkRevision);

    public IReadOnlyList<string> GetLocalIPv4Addresses() =>
        (NetworkRevision == 0 ? LocalInterfaces() : Volatile.Read(ref _interfaces))
            .Select(item => item.Address.ToString()).Distinct().ToArray();

    private static LocalInterface[] LocalInterfaces()
    {
        try
        {
            return NetworkInterface.GetAllNetworkInterfaces()
                .Where(n => n.OperationalStatus == OperationalStatus.Up && n.NetworkInterfaceType != NetworkInterfaceType.Loopback)
                .SelectMany(n => n.GetIPProperties().UnicastAddresses
                    .Where(a => a.Address.AddressFamily == AddressFamily.InterNetwork && TransferSafety.IsLocalAddress(a.Address, false))
                    .Select(a => new LocalInterface(n.Id, a.Address, a.PrefixLength)))
                .OrderBy(item => item.Id, StringComparer.Ordinal).ThenBy(item => item.Address.ToString(), StringComparer.Ordinal)
                .ToArray();
        }
        catch (Exception ex) when (ex is NetworkInformationException or SocketException or PlatformNotSupportedException) { return []; }
    }

    private void OnNetworkChanged(object? sender, EventArgs e) => Interlocked.Exchange(ref _networkChanged, 1);

    private async Task MonitorNetworkAsync()
    {
        // A single owner replaces UDP memberships. Kestrel and active transfers stay live.
        using var timer = new PeriodicTimer(TimeSpan.FromSeconds(5));
        bool subscribed = false;
        try
        {
            try
            {
                NetworkChange.NetworkAddressChanged += OnNetworkChanged;
                subscribed = true;
            }
            catch (Exception ex) when (ex is NetworkInformationException or PlatformNotSupportedException or SocketException) { }
            var previous = DateTimeOffset.UtcNow;
            while (await timer.WaitForNextTickAsync(_lifetime.Token).ConfigureAwait(false))
            {
                var now = DateTimeOffset.UtcNow;
                bool refresh = Interlocked.Exchange(ref _networkChanged, 0) != 0 || now - previous > TimeSpan.FromSeconds(10);
                previous = now;
                if (await RefreshNetworkAsync(LocalInterfaces(), refresh) && _options.EnableDiscovery)
                    await AnnounceAsync(true);
            }
        }
        catch (OperationCanceledException) { }
        finally { if (subscribed) NetworkChange.NetworkAddressChanged -= OnNetworkChanged; }
    }

    private async Task<bool> RefreshNetworkAsync(LocalInterface[] interfaces, bool refresh)
    {
        bool changed = NetworkRevision == 0 || !_interfaces.SequenceEqual(interfaces);
        bool shouldListen = _options.EnableDiscovery && interfaces.Length > 0;
        bool retry = shouldListen && (_discoveryTask is not { IsCompleted: false } || DateTimeOffset.UtcNow >= _retryMembershipAt);
        if (!changed && !refresh && !retry) return false;

        var old = _discoverySocket;
        _discoverySocket = null;
        old?.Dispose();
        if (_discoveryTask is not null) await _discoveryTask;
        _discoveryTask = null;
        if (_lifetime.IsCancellationRequested) return false;

        Volatile.Write(ref _interfaces, interfaces);
        if (changed || refresh) _peers.Clear();
        lock (_probeCooldown) _probeCooldown.Clear();
        _retryMembershipAt = DateTimeOffset.MaxValue;
        _discoveryError = null;
        if (shouldListen) StartDiscovery(interfaces);
        if (!changed && !refresh && old is null && _discoverySocket is null) return false;
        Interlocked.Increment(ref _networkRevision);
        RaiseChanged();
        return true;
    }

    private void StartDiscovery(LocalInterface[] interfaces)
    {
        UdpClient? socket = null;
        try
        {
            socket = new UdpClient(AddressFamily.InterNetwork);
            socket.ExclusiveAddressUse = false;
            socket.Client.SetSocketOption(SocketOptionLevel.Socket, SocketOptionName.ReuseAddress, true);
            socket.Client.Bind(new IPEndPoint(IPAddress.Any, DiscoveryPort));
            int joined = 0;
            foreach (var address in interfaces.Select(item => item.Address).Distinct())
            {
                try { socket.JoinMulticastGroup(DiscoveryGroup, address); joined++; }
                catch (SocketException) { _retryMembershipAt = DateTimeOffset.UtcNow.AddSeconds(30); }
            }
            if (joined == 0) throw new SocketException((int)SocketError.AddressNotAvailable);
            _discoverySocket = socket;
            _discoveryTask = ReadAnnouncementsAsync(socket);
        }
        catch (Exception ex) when (ex is SocketException or NetworkInformationException)
        {
            socket?.Dispose();
            _discoverySocket = null;
            _discoveryError = "自动发现暂不可用，可通过局域网 IP 地址连接。";
        }
    }

    public async Task DiscoverAsync()
    {
        EnsureStarted();
        if (_options.EnableDiscovery) await AnnounceAsync(true);
        await Task.WhenAll(Peers.Select(peer => ProbePeerAsync(peer.Address, peer.Port, peer.Fingerprint, _lifetime.Token)));
        RaiseChanged();
    }

    private async Task AnnounceAsync(bool announce)
    {
        if (!IsListening || _lifetime.IsCancellationRequested) return;
        byte[] bytes = JsonSerializer.SerializeToUtf8Bytes(Info(announce), Json);
        foreach (var address in Volatile.Read(ref _interfaces).Select(item => item.Address).Distinct())
        {
            try
            {
                using var client = new UdpClient(new IPEndPoint(address, 0));
                client.MulticastLoopback = false;
                client.Ttl = 1;
                client.Client.SetSocketOption(SocketOptionLevel.IP, SocketOptionName.MulticastInterface, address.GetAddressBytes());
                await client.SendAsync(bytes, new IPEndPoint(DiscoveryGroup, DiscoveryPort), _lifetime.Token);
            }
            catch (Exception ex) when (ex is SocketException or OperationCanceledException or ObjectDisposedException) { }
        }
    }

    private async Task ReadAnnouncementsAsync(UdpClient socket)
    {
        try
        {
            while (!_lifetime.IsCancellationRequested && ReferenceEquals(socket, _discoverySocket))
            {
                var packet = await socket.ReceiveAsync(_lifetime.Token);
                if (packet.Buffer.Length > 8192 || !TransferSafety.IsLocalAddress(packet.RemoteEndPoint.Address, _options.AllowLoopback)) continue;
                DeviceInfo? info;
                try { info = JsonSerializer.Deserialize<DeviceInfo>(packet.Buffer, Json); }
                catch (JsonException) { continue; }
                if (info is null || !ValidInfo(info) || info.Fingerprint.Equals(Fingerprint, StringComparison.OrdinalIgnoreCase)) continue;
                string source = TransferSafety.NormalizeAddress(packet.RemoteEndPoint.Address).ToString();
                string key = source + "|" + info.Fingerprint + "|" + info.Alias;
                bool schedule;
                lock (_probeCooldown)
                {
                    var now = DateTimeOffset.UtcNow;
                    schedule = !_probeCooldown.TryGetValue(key, out var last) || now - last >= TimeSpan.FromSeconds(3);
                    if (_probeCooldown.Count > 1024) _probeCooldown.Clear();
                    if (schedule) _probeCooldown[key] = now;
                }
                if (schedule && await _probeSlots.WaitAsync(0))
                {
                    // UDP identity is untrusted until the HTTPS handshake pins the advertised certificate.
                    _ = ProbeAnnouncementAsync(source, info);
                }
            }
        }
        catch (Exception ex) when (ex is OperationCanceledException or ObjectDisposedException) { }
        catch (SocketException)
        {
            if (!_disposed && ReferenceEquals(socket, _discoverySocket))
            {
                _discoveryError = "自动发现已中断，可手动刷新或通过 IP 地址连接。";
                RaiseChanged();
            }
        }
    }

    private async Task ProbeAnnouncementAsync(string address, DeviceInfo info)
    {
        try
        {
            var peer = await ProbePeerAsync(address, info.Port, info.Fingerprint, _lifetime.Token);
            if (peer is not null && info.Announce == true) await AnnounceAsync(false);
        }
        catch (Exception ex) when (ex is ObjectDisposedException or InvalidOperationException or System.Security.Cryptography.CryptographicException) { }
        finally { _probeSlots.Release(); }
    }
}
