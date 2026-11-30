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
        using var stream = OpenForAppend();
        stream.Write(line);
    }

    private FileStream OpenForAppend()
    {
        for (int attempt = 0; ; attempt++)
        {
            try { return new FileStream(historyPath, FileMode.Append, FileAccess.Write, FileShare.Read); }
            catch (IOException ex) when (attempt < 7 && (ex.HResult & 0xffff) is 32 or 33)
            {
                Thread.Sleep(25);
            }
        }
    }

    internal CompletedTransferFile[] Read()
    {
        try
        {
            using var stream = new FileStream(historyPath, FileMode.Open, FileAccess.Read, FileShare.ReadWrite);
            using var reader = new StreamReader(stream, Encoding.UTF8);
            var records = new List<CompletedTransferFile>();
            while (reader.ReadLine() is { } line)
            {
                if (string.IsNullOrWhiteSpace(line)) continue;
                try
                {
                    if (JsonSerializer.Deserialize<CompletedTransferFile>(line) is { Size: >= 0 } record &&
                        record.CompletedAt != default && IsLocalFilePath(record.LocalPath))
                        records.Add(record);
                }
                catch (JsonException) { /* Continue after an interrupted or malformed record. */ }
            }
            records.Reverse();
            return records.ToArray();
        }
        catch (Exception ex) when (ex is FileNotFoundException or DirectoryNotFoundException) { return []; }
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
