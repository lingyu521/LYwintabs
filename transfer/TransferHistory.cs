using System.Diagnostics;
using System.Runtime.InteropServices;
using System.Security;
using System.Text;
using System.Text.Json;
using LYIsland.Transfer;

namespace LYwintabs.Transfer;

internal enum HistoryLocation { SelectedFile, OpenedFolder, Missing }

internal sealed class TransferHistory(string directory)
{
    private readonly string historyPath = Path.Combine(directory, "history.jsonl");

    internal void Append(CompletedTransferFile record)
    {
        Directory.CreateDirectory(directory);
        // Begin each record on a fresh line, including when the last process was interrupted mid-write.
        byte[] line = Encoding.UTF8.GetBytes("\n" + JsonSerializer.Serialize(record));
        using var stream = Open(FileMode.Append, FileAccess.Write, FileShare.Read);
        stream.Write(line);
    }

    private FileStream Open(FileMode mode, FileAccess access, FileShare share)
    {
        for (int attempt = 0; ; attempt++)
        {
            try { return new FileStream(historyPath, mode, access, share); }
            catch (IOException ex) when (attempt < 40 && (ex.HResult & 0xffff) is 32 or 33)
            {
                Thread.Sleep(10);
            }
            catch (UnauthorizedAccessException) when (attempt < 5)
            {
                // Windows can report ACCESS_DENIED between File.Delete and the
                // closing of the last handle. Bound retries for real ACL errors.
                Thread.Sleep(10);
            }
        }
    }

    internal const int PageSize = 80;
    internal const int WindowBytes = 512 * 1024;
    internal readonly record struct Snapshot(long Length, DateTime Modified);
    internal readonly record struct Cursor(long End, bool SkipFragment = false);
    internal sealed record Page(Snapshot Source, CompletedTransferFile[] Items, Cursor? Older, bool Damaged);

    private static Snapshot Inspect(FileStream stream) =>
        new(stream.Length, File.GetLastWriteTimeUtc(stream.SafeFileHandle));

    // Read only a bounded suffix, even for a sparse direction or a corrupt file.
    // Close the handle before parsing so writers only wait for the actual read.
    internal Page ReadPage(bool sent, Cursor? before = null)
    {
        Snapshot source;
        byte[] bytes;
        long start;
        try
        {
            using var stream = Open(FileMode.Open, FileAccess.Read, FileShare.Read);
            source = Inspect(stream);
            long end = before?.End ?? source.Length;
            if (end < 0 || end > source.Length) throw new IOException();
            bytes = new byte[Math.Min(WindowBytes, end)];
            stream.Position = start = end - bytes.Length;
            stream.ReadExactly(bytes);
        }
        catch (IOException ex) when (ex is FileNotFoundException or DirectoryNotFoundException)
        {
            return new(default, [], null, false);
        }

        var items = new List<CompletedTransferFile>(PageSize);
        int stop = bytes.Length;
        bool skip = before?.SkipFragment == true;
        bool damaged = skip;
        while (stop > 0)
        {
            int newline = bytes.AsSpan(0, stop).LastIndexOf((byte)'\n');
            if (newline < 0 && start > 0)
            {
                // Re-read the split line in full on the next page. An oversized
                // damaged line must still make progress and never become a record.
                bool oversized = skip || stop == WindowBytes;
                return new(source, items.ToArray(), new(oversized ? start : start + stop, oversized), damaged || oversized);
            }
            var line = bytes.AsSpan(newline + 1, stop - newline - 1);
            if (start == 0 && newline < 0 && line.StartsWith(Encoding.UTF8.Preamble))
                line = line[Encoding.UTF8.Preamble.Length..];
            stop = Math.Max(newline, 0);
            if (skip) { skip = false; continue; }
            if (line.Trim((byte)'\r').IsEmpty) continue;
            try
            {
                var record = JsonSerializer.Deserialize<CompletedTransferFile>(line);
                if (record is not { Size: >= 0 } || record.CompletedAt == default || !IsLocalFilePath(record.LocalPath))
                    damaged = true;
                else if (record.Sent == sent)
                    items.Add(record);
            }
            catch (JsonException) { damaged = true; }
            if (items.Count == PageSize) break;
        }
        long remaining = start + stop;
        return new(source, items.ToArray(), remaining > 0 ? new Cursor(remaining) : null, damaged);
    }

    // Keep writers out between the version check and removal. Never follow a
    // LocalPath from the log. Unlink the log rather than truncating a possible
    // hard link. Windows releases the name when the handle is closed.
    internal bool ClearIfUnchanged(Snapshot expected)
    {
        if (expected.Length <= 0) return false;
        using var stream = Open(FileMode.Open, FileAccess.Read, FileShare.Delete);
        if (Inspect(stream) != expected) return false;
        File.Delete(historyPath);
        return true;
    }

    internal static bool IsStorageError(Exception error) => error is IOException or UnauthorizedAccessException or SecurityException;

    private static bool IsLocalFilePath(string? value) => !string.IsNullOrWhiteSpace(value) &&
        Path.IsPathFullyQualified(value) && value.IndexOfAny(['"', '\0', '\r', '\n']) < 0 &&
        !string.IsNullOrEmpty(Path.GetFileName(value));

    internal static Task<HistoryLocation> RevealAsync(string path)
    {
        // Shell resolution can block on a network drive. Keep the STA call off the panel's UI thread.
        var completion = new TaskCompletionSource<HistoryLocation>(TaskCreationOptions.RunContinuationsAsynchronously);
        var thread = new Thread(() =>
        {
            try { completion.SetResult(Reveal(path)); }
            catch (Exception ex) { completion.SetException(ex); }
        }) { IsBackground = true };
        thread.SetApartmentState(ApartmentState.STA);
        thread.Start();
        return completion.Task;
    }

    private static HistoryLocation Reveal(string path)
    {
        if (!IsLocalFilePath(path)) return HistoryLocation.Missing;
        bool fileExists = File.Exists(path);
        string? folder = Path.GetDirectoryName(path);
        if (!fileExists && !Directory.Exists(folder)) return HistoryLocation.Missing;

        if (!fileExists && folder is not null)
        {
            using var launched = Process.Start(new ProcessStartInfo(folder) { UseShellExecute = true });
            return HistoryLocation.OpenedFolder;
        }

        const uint apartmentThreaded = 0x2;
        Marshal.ThrowExceptionForHR(CoInitializeEx(IntPtr.Zero, apartmentThreaded));
        IntPtr item = IntPtr.Zero;
        try
        {
            Marshal.ThrowExceptionForHR(SHParseDisplayName(path, IntPtr.Zero, out item, 0, IntPtr.Zero));
            Marshal.ThrowExceptionForHR(SHOpenFolderAndSelectItems(item, 0, IntPtr.Zero, 0));
            return HistoryLocation.SelectedFile;
        }
        finally
        {
            Marshal.FreeCoTaskMem(item);
            CoUninitialize();
        }
    }

    [DllImport("ole32.dll", ExactSpelling = true)]
    private static extern int CoInitializeEx(IntPtr reserved, uint mode);
    [DllImport("ole32.dll", ExactSpelling = true)]
    private static extern void CoUninitialize();
    [DllImport("shell32.dll", CharSet = CharSet.Unicode, ExactSpelling = true)]
    private static extern int SHParseDisplayName(string name, IntPtr bindContext, out IntPtr item, uint attributeMask, IntPtr attributes);
    [DllImport("shell32.dll", ExactSpelling = true)]
    private static extern int SHOpenFolderAndSelectItems(IntPtr item, uint count, IntPtr children, uint flags);
}
