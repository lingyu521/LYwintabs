using System.Globalization;
using System.Net.Http;
using System.Security;
using System.Security.Cryptography;
using System.Text;
using System.Text.Json;
using System.Text.Json.Serialization;

namespace LYwintabs.Transfer;

internal sealed record DiagnosticEndpoint(Uri Endpoint, string Environment, string ConsentVersion, int RetentionDays)
{
    internal const string IngestPath = "/api/v1/diagnostics/events";

    internal static bool IsAllowedUri(Uri uri) => uri.IsAbsoluteUri && uri.Scheme == Uri.UriSchemeHttps &&
        uri.AbsolutePath == IngestPath && uri.UserInfo.Length == 0 && uri.Query.Length == 0 && uri.Fragment.Length == 0;

    internal static DiagnosticEndpoint? Load()
    {
        try
        {
            using var config = File.OpenRead(Path.Combine(AppContext.BaseDirectory, "diagnostics-endpoint.json"));
            if (config.Length > 4096) return null;
            var value = JsonSerializer.Deserialize<DiagnosticEndpoint>(config, DiagnosticReport.Json);
            if (value?.Endpoint is not { } uri || !IsAllowedUri(uri) ||
                value.Environment is not ("test" or "preview" or "production") ||
                value.RetentionDays is < 1 or > 365 || value.ConsentVersion is not { Length: > 0 and <= 40 } ||
                !value.ConsentVersion.All(c => char.IsAsciiLetterOrDigit(c) || c is '-' or '.')) return null;
            return value;
        }
        catch (Exception ex) when (ex is IOException or UnauthorizedAccessException or SecurityException or JsonException)
        {
            return null;
        }
    }
}

internal sealed record OnlineDiagnostic(int SchemaVersion, string ConsentVersion, Guid EventId, string ProductId,
    string Environment, string Version, string Build, string Os, string Architecture, DateTimeOffset OccurredAt,
    string ErrorCode, string Module, string Severity, string ExceptionType, string Summary, string[] StackFrames,
    [property: JsonIgnore(Condition = JsonIgnoreCondition.WhenWritingNull)] string? FailureStep = null,
    [property: JsonIgnore(Condition = JsonIgnoreCondition.WhenWritingNull)] string? SystemErrorCode = null)
{
    public override string ToString() => $"{OccurredAt.ToLocalTime():yyyy-MM-dd HH:mm:ss} · {Module} · {ErrorCode}";
}

internal static class DiagnosticUpload
{
    internal const string ExplorerCrashCode = "explorer_extension_crash";

    private static bool MatchesExplorerAttachment(DiagnosticReport report, CrashRecord crash)
    {
        if (report.ExplorerImageTimestamp is not > 0 ||
            !uint.TryParse(crash.ModuleTimestamp, NumberStyles.AllowHexSpecifier, CultureInfo.InvariantCulture,
                out uint timestamp) || timestamp != report.ExplorerImageTimestamp)
            return false;

        bool attachmentObserved = false;
        foreach (var record in report.Runtime)
        {
            if (record.Component != "explorer" || record.ProcessId != crash.ProcessId ||
                record.OccurredAt < crash.ProcessStartedAt || record.OccurredAt > crash.OccurredAt) continue;
            if (record.Version != report.Version) return false;
            if (record.Event is "attach_begin" or "attach_ready") attachmentObserved = true;
        }
        return attachmentObserved;
    }

    internal static OnlineDiagnostic[] ChooseEvents(DiagnosticReport report, DiagnosticEndpoint endpoint)
    {
        var items = new List<OnlineDiagnostic>();
        OnlineDiagnostic Event(DateTimeOffset time, string code, string module, string severity,
            string exceptionType, string summary) => new(1, endpoint.ConsentVersion, Guid.NewGuid(), "lywintabs",
                endpoint.Environment, report.Version, report.Build, report.Os, report.Architecture,
                time, code, module, severity, exceptionType, summary, []);

        foreach (var item in report.Runtime.Where(item => item.Version == report.Version))
        {
            var error = item.Event switch
            {
                "attach_failed" or "attach_exception" => Event(item.OccurredAt, "explorer_attach_failed",
                    "explorer", "error", "PluginError", "Explorer extension attachment failed"),
                "launcher_failed" or "launcher_exception" => Event(item.OccurredAt, "launcher_failed",
                    "launcher", "error", "LauncherError", "LYwintabs launcher failed"),
                "listen_failed" => Event(item.OccurredAt, "transfer_listen_failed",
                    "transfer", "error", "TransferError", "LAN transfer listener failed to start") with
                    { FailureStep = item.FailureStep, SystemErrorCode = item.SystemErrorCode },
                "operation_failed" => Event(item.OccurredAt, "transfer_operation_failed",
                    "transfer", "error", "TransferError", "LAN transfer operation failed"),
                "service_failed" => Event(item.OccurredAt, "transfer_service_failed",
                    "transfer", "error", "TransferError", "LAN transfer service failed"),
                _ => null
            };
            if (error is not null) items.Add(error);
        }
        foreach (var item in report.WindowsEvents)
        {
            if (item is not { EventId: 1000, ProcessId: > 0, ProcessStartedAt: not null }) continue;
            var error = (item.Application, item.FaultingModule) switch
            {
                ("explorer.exe", "LYwintabs.Explorer.dll") when MatchesExplorerAttachment(report, item) =>
                    Event(item.OccurredAt, ExplorerCrashCode,
                    "explorer", "fatal", "WindowsApplicationError", "File Explorer reported a fault in the LYwintabs extension"),
                ("LYwintabs.Transfer.exe", _) when report.Runtime.FirstOrDefault(record => record.Component == "transfer" &&
                    record.ProcessId == item.ProcessId && record.OccurredAt >= item.ProcessStartedAt &&
                    record.OccurredAt <= item.OccurredAt)?.Version == report.Version =>
                    Event(item.OccurredAt, "transfer_process_crash",
                    "transfer", "fatal", "WindowsApplicationError", "Windows reported a crash in the LAN transfer process"),
                _ => null
            };
            if (error is not null) items.Add(error);
        }
        return items.Where(item => item.OccurredAt >= report.CollectedAt.AddDays(-7) &&
                item.OccurredAt <= report.CollectedAt.AddMinutes(5))
            .OrderByDescending(item => item.OccurredAt).Take(50).ToArray();
    }

    internal static string CreateDeletionKey() => Convert.ToHexStringLower(RandomNumberGenerator.GetBytes(32));

    internal static HttpClient CreateClient() => new(new HttpClientHandler { AllowAutoRedirect = false, UseCookies = false })
    {
        Timeout = TimeSpan.FromSeconds(15),
        MaxResponseContentBufferSize = 16 * 1024
    };

    internal static async Task SendAsync(HttpClient client, DiagnosticEndpoint target, DiagnosticReceipt pending,
        CancellationToken cancellationToken)
    {
        using var request = new HttpRequestMessage(HttpMethod.Post, target.Endpoint);
        request.Headers.Add("X-Report-Deletion-Key", pending.DeletionKey);
        request.Content = new StringContent(pending.Body, Encoding.UTF8, "application/json");
        using var response = await client.SendAsync(request, cancellationToken);
        response.EnsureSuccessStatusCode();
        using var stream = await response.Content.ReadAsStreamAsync(cancellationToken);
        using var receipt = await JsonDocument.ParseAsync(stream, cancellationToken: cancellationToken);
        if (receipt.RootElement.ValueKind != JsonValueKind.Object ||
            !receipt.RootElement.TryGetProperty("eventId", out var id) ||
            id.ValueKind != JsonValueKind.String || !id.TryGetGuid(out var returned) || returned != pending.Report.EventId)
            throw new JsonException("The receipt does not match the report.");
    }
}
