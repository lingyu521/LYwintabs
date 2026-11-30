using System.Security.Cryptography;
using System.Text;
using System.Text.Json;
using System.Globalization;

namespace LYwintabs.Transfer;

internal sealed record DiagnosticReceipt(string Endpoint, string Body, string DeletionKey, int RetentionDays,
    DateTimeOffset LastAttemptAt, DateTimeOffset? AcceptedAt)
{
    internal OnlineDiagnostic Report => JsonSerializer.Deserialize<OnlineDiagnostic>(Body, DiagnosticReport.Json)!;
    internal bool Expired(DateTimeOffset now) => (AcceptedAt ?? LastAttemptAt).AddDays(RetentionDays) <= now;

    internal bool CanSend(DiagnosticEndpoint? target, DateTimeOffset now) =>
        AcceptedAt is null && !Expired(now) && target is not null && target.Endpoint.AbsoluteUri == Endpoint &&
        target.Environment == Report.Environment && target.ConsentVersion == Report.ConsentVersion &&
        target.RetentionDays == RetentionDays && DiagnosticReceiptStore.IsReportable(Report, now);
}

internal sealed class DiagnosticReceiptStore
{
    private const int MaxRecords = 200;
    private const int MaxFileBytes = 64 * 1024;
    private static readonly byte[] Entropy = "LYwintabs diagnostic receipt v1"u8.ToArray();
    private readonly string directory;

    internal DiagnosticReceiptStore() : this(Path.Combine(
        Environment.GetFolderPath(Environment.SpecialFolder.LocalApplicationData), "LYwintabs", "Diagnostics", "Receipts")) { }

    internal DiagnosticReceiptStore(string directory) => this.directory = directory;

    internal static bool IsReportable(OnlineDiagnostic report, DateTimeOffset now) =>
        report.OccurredAt >= now.AddDays(-7) && report.OccurredAt <= now.AddMinutes(5);

    internal static string Key(string endpoint, OnlineDiagnostic report)
    {
        // Keep the original v1 identity so receipts saved before failure details were added still reopen.
        string[] fields = [endpoint, report.ConsentVersion, report.ProductId, report.Environment, report.Version,
            report.Build, report.Os, report.Architecture, report.OccurredAt.UtcDateTime.ToString("O", CultureInfo.InvariantCulture),
            report.ErrorCode, report.Module, report.Severity, report.ExceptionType, report.Summary, .. report.StackFrames];
        byte[] content = Encoding.UTF8.GetBytes(string.Join('\u001f', fields));
        return Convert.ToHexStringLower(SHA256.HashData(content));
    }

    internal (Dictionary<string, DiagnosticReceipt> Records, bool Unreadable) Load(DateTimeOffset now)
    {
        using var gate = Acquire();
        return ReadAll(now);
    }

    // Two windows can preview the same fault before either prepares it. Return the earlier receipt
    // unchanged so the other window can show its exact body before requesting fresh consent.
    internal DiagnosticReceipt Prepare(DiagnosticEndpoint target, OnlineDiagnostic report, DateTimeOffset now)
    {
        if (!IsReportable(report, now)) throw new InvalidOperationException();
        using var gate = Acquire();
        string endpoint = target.Endpoint.AbsoluteUri;
        string path = PathFor(Key(endpoint, report));
        if (File.Exists(path))
        {
            var current = Read(path);
            if (!current.Expired(now))
            {
                if (current.AcceptedAt is not null || current.Report.EventId != report.EventId) return current;
                if (!current.CanSend(target, now)) throw new InvalidOperationException();
                var updated = current with { LastAttemptAt = now };
                Write(path, updated);
                return updated;
            }
            File.Delete(path);
        }
        ReadAll(now);
        if (Directory.EnumerateFiles(directory, "*.receipt").Take(MaxRecords).Count() >= MaxRecords)
            throw new InvalidOperationException();
        var receipt = new DiagnosticReceipt(endpoint, JsonSerializer.Serialize(report, DiagnosticReport.Json),
            DiagnosticUpload.CreateDeletionKey(), target.RetentionDays, now, null);
        Write(path, receipt);
        return receipt;
    }

    internal DiagnosticReceipt MarkAccepted(DiagnosticReceipt receipt, DateTimeOffset now)
    {
        using var gate = Acquire();
        string path = PathFor(Key(receipt.Endpoint, receipt.Report));
        var current = Read(path);
        if (current.Body != receipt.Body || current.DeletionKey != receipt.DeletionKey)
            throw new InvalidOperationException();
        if (current.AcceptedAt is not null) return current;
        var updated = current with { AcceptedAt = now };
        Write(path, updated);
        return updated;
    }

    private (Dictionary<string, DiagnosticReceipt> Records, bool Unreadable) ReadAll(DateTimeOffset now)
    {
        Dictionary<string, DiagnosticReceipt> records = [];
        bool unreadable = false;
        foreach (string path in Directory.EnumerateFiles(directory, "*.receipt"))
        {
            try
            {
                var receipt = Read(path);
                if (receipt.Expired(now)) File.Delete(path);
                else records.Add(Path.GetFileNameWithoutExtension(path), receipt);
            }
            catch (Exception ex) when (IsStorageError(ex)) { unreadable = true; }
        }
        foreach (string temporary in Directory.EnumerateFiles(directory, "*.receipt.*.tmp"))
        {
            try { File.Delete(temporary); }
            catch (Exception ex) when (IsStorageError(ex)) { unreadable = true; }
        }
        return (records, unreadable);
    }

    private FileStream Acquire()
    {
        Directory.CreateDirectory(directory);
        string path = Path.Combine(directory, "receipts.lock");
        for (int attempt = 0; ; attempt++)
        {
            try { return new FileStream(path, FileMode.OpenOrCreate, FileAccess.ReadWrite, FileShare.None); }
            catch (IOException ex) when (attempt < 19 && (ex.HResult & 0xffff) is 32 or 33)
            {
                Thread.Sleep(40);
            }
        }
    }

    private string PathFor(string key) => Path.Combine(directory, key + ".receipt");

    private static DiagnosticReceipt Read(string path)
    {
        using var stream = new FileStream(path, FileMode.Open, FileAccess.Read, FileShare.Read);
        if (stream.Length is <= 0 or > MaxFileBytes) throw new InvalidDataException();
        byte[] ciphertext = new byte[(int)stream.Length];
        stream.ReadExactly(ciphertext);
        byte[] clear = ProtectedData.Unprotect(ciphertext, Entropy, DataProtectionScope.CurrentUser);
        try
        {
            var receipt = JsonSerializer.Deserialize<DiagnosticReceipt>(clear, DiagnosticReport.Json);
            if (receipt is not { RetentionDays: >= 1 and <= 365, Body.Length: > 0 and <= 16000, DeletionKey.Length: 64 } ||
                !receipt.DeletionKey.All(char.IsAsciiHexDigit) ||
                !Uri.TryCreate(receipt.Endpoint, UriKind.Absolute, out var uri) || !DiagnosticEndpoint.IsAllowedUri(uri))
                throw new InvalidDataException();
            var report = receipt.Report;
            if (report is not { SchemaVersion: 1, ProductId: "lywintabs", StackFrames: not null } ||
                report.EventId == Guid.Empty ||
                Key(receipt.Endpoint, report) != Path.GetFileNameWithoutExtension(path))
                throw new InvalidDataException();
            return receipt;
        }
        finally { CryptographicOperations.ZeroMemory(clear); }
    }

    private static void Write(string path, DiagnosticReceipt receipt)
    {
        byte[] clear = JsonSerializer.SerializeToUtf8Bytes(receipt, DiagnosticReport.Json);
        byte[] ciphertext;
        try { ciphertext = ProtectedData.Protect(clear, Entropy, DataProtectionScope.CurrentUser); }
        finally { CryptographicOperations.ZeroMemory(clear); }

        string temporary = path + "." + Guid.NewGuid().ToString("N") + ".tmp";
        try
        {
            using (var stream = new FileStream(temporary, FileMode.CreateNew, FileAccess.Write, FileShare.None))
            {
                stream.Write(ciphertext);
                stream.Flush(flushToDisk: true);
            }
            File.Move(temporary, path, overwrite: true);
        }
        finally
        {
            try { File.Delete(temporary); }
            catch (Exception ex) when (IsStorageError(ex)) { }
        }
    }

    internal static bool IsStorageError(Exception ex) => ex is IOException or InvalidDataException or UnauthorizedAccessException or
        System.Security.SecurityException or CryptographicException or JsonException or InvalidOperationException or ArgumentException;
}
