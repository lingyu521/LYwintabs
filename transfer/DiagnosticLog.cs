using System.Globalization;
using System.Reflection;
using System.Security;
using System.Text;
using LYIsland.Transfer;

namespace LYwintabs.Transfer;

internal sealed record RuntimeRecord(DateTimeOffset OccurredAt, string Component, string Version, int ProcessId,
    string Event, string Code, string? FailureStep = null, string? SystemErrorCode = null)
{
    [System.Text.Json.Serialization.JsonIgnore(Condition = System.Text.Json.Serialization.JsonIgnoreCondition.WhenWritingNull)]
    public uint? DurationMs => Component == "explorer" &&
        Event is "bar_attach_ms" or "bar_refresh_ms" or "view_first_paint_ms" &&
        uint.TryParse(Code, NumberStyles.HexNumber, CultureInfo.InvariantCulture, out uint ms) ? ms : null;
}

internal static class DiagnosticLog
{
    private const int Limit = 256 * 1024;
    private static readonly string DirectoryPath = Path.Combine(
        Environment.GetFolderPath(Environment.SpecialFolder.LocalApplicationData), "LYwintabs", "Diagnostics");
    internal static readonly string Version = typeof(DiagnosticLog).Assembly
        .GetCustomAttribute<AssemblyInformationalVersionAttribute>()!.InformationalVersion.Split('+')[0];

    private static readonly (string Component, string[] Events)[] Sources =
    [
        ("explorer", ["attach_begin", "attach_ready", "attach_failed", "attach_exception",
            "bar_attach_ms", "bar_refresh_ms", "view_first_paint_ms",
            "file_view_context_received", "file_view_right_released",
            "native_context_begin", "native_context_returned", "tab_context_begin", "tab_context_returned",
            "bookmark_popup_begin", "bookmark_popup_returned", "bookmark_bar_context_begin", "bookmark_bar_context_returned",
            "bookmark_item_context_begin", "bookmark_item_context_returned", "bookmark_manager_context_begin", "bookmark_manager_context_returned"]),
        ("launcher", ["watcher_start", "watcher_stop", "launcher_failed", "launcher_exception"]),
        ("transfer", ["service_start", "service_stop", "listen_ready", "listen_failed", "operation_failed", "service_failed"])
    ];

    internal static void RecordListenerFailure(Exception error, TransferStartupStep? step) =>
        Record("listen_failed", error, DiagnosticSystemError.StepCode(step), DiagnosticSystemError.FromException(error));

    internal static void Record(string name, Exception? error = null) => Record(name, error, null, null);

    private static void Record(string name, Exception? error, string? step, string? systemErrorCode)
    {
        try
        {
            using var mutex = new Mutex(false, @"Local\LYwintabs.Diagnostics.Transfer");
            try { if (!mutex.WaitOne(0)) return; }
            catch (AbandonedMutexException) { }
            try
            {
                Directory.CreateDirectory(DirectoryPath);
                string path = Path.Combine(DirectoryPath, "transfer.log");
                if (File.Exists(path) && new FileInfo(path).Length >= Limit)
                    File.Move(path, Path.Combine(DirectoryPath, "transfer.previous.log"), overwrite: true);
                string line = FormattableString.Invariant(
                    $"{DateTimeOffset.UtcNow:yyyy-MM-ddTHH:mm:ss.fffZ}\t{Version}\t{Environment.ProcessId}\t{name}\t{error?.HResult ?? 0:X8}");
                if (step is not null || systemErrorCode is not null) line += $"\t{step}\t{systemErrorCode}";
                File.AppendAllText(path, line + "\n", Encoding.ASCII);
            }
            finally { mutex.ReleaseMutex(); }
        }
        catch (Exception ex) when (ex is IOException or UnauthorizedAccessException or SecurityException) { }
    }

    internal static RuntimeRecord[] Read(string? directory = null)
    {
        directory ??= DirectoryPath;
        var records = new List<RuntimeRecord>();
        foreach (var (component, events) in Sources)
        {
            foreach (string suffix in new[] { ".previous.log", ".log" })
            {
                try
                {
                    using var file = new FileStream(Path.Combine(directory, component + suffix), FileMode.Open,
                        FileAccess.Read, FileShare.ReadWrite | FileShare.Delete);
                    int size = (int)Math.Min(file.Length, Limit + 256);
                    var buffer = new byte[size];
                    int read = file.ReadAtLeast(buffer, size, false);
                    foreach (string line in Encoding.ASCII.GetString(buffer, 0, read).Split('\n'))
                    {
                        var fields = line.TrimEnd('\r').Split('\t');
                        if (fields.Length is not (5 or 7) || !events.Contains(fields[3], StringComparer.Ordinal)
                            || !IsVersion(fields[1]) || !int.TryParse(fields[2], NumberStyles.None, CultureInfo.InvariantCulture, out int pid)
                            || !DateTimeOffset.TryParseExact(fields[0], "yyyy-MM-ddTHH:mm:ss.fff'Z'", CultureInfo.InvariantCulture,
                                DateTimeStyles.AssumeUniversal | DateTimeStyles.AdjustToUniversal, out var when)
                            || fields[4].Length != 8 || !fields[4].All(char.IsAsciiHexDigit)) continue;
                        bool hasContext = fields.Length == 7 && component == "transfer" && fields[3] == "listen_failed";
                        records.Add(new(when, component, fields[1], pid, fields[3], fields[4],
                            hasContext ? DiagnosticSystemError.ReadStep(fields[5]) : null,
                            hasContext ? DiagnosticSystemError.ReadCode(fields[6]) : null));
                    }
                }
                catch (Exception ex) when (ex is IOException or UnauthorizedAccessException or SecurityException) { }
            }
        }
        return records.OrderByDescending(item => item.OccurredAt).Take(2000).ToArray();
    }

    private static bool IsVersion(string value) =>
        value.Length is > 0 and <= 40 && char.IsAsciiDigit(value[0]) &&
        value.All(c => char.IsAsciiLetterOrDigit(c) || c is '.' or '-');
}
