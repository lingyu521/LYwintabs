using System.Text.Json;
using LYIsland.Transfer;

namespace LYwintabs.Transfer;

// Only absence means "first use". Never resolve a disconnected share at startup.
internal sealed class ReceiveDirectoryPreference(string directory)
{
    private readonly string path = Path.Combine(directory, "receive-directory.json");

    internal string? Read(string desktop)
    {
        try
        {
            TransferSafety.EnsureNoReparsePoints(path);
            using var stream = new FileStream(path, FileMode.Open, FileAccess.Read, FileShare.Read | FileShare.Delete);
            if (stream.Length is 0 or > 262144) return null;
            string? value = JsonSerializer.Deserialize<string>(stream);
            return value is not null && Path.IsPathFullyQualified(value) &&
                Path.GetFullPath(value) == value && value.IndexOfAny(['"', '\r', '\n', '\0']) < 0 ? value : null;
        }
        catch (IOException ex) when (ex is FileNotFoundException or DirectoryNotFoundException) { return desktop; }
        catch (Exception ex) when (IsLocationError(ex) || ex is JsonException) { return null; }
    }

    internal static bool IsLocationError(Exception ex) =>
        ex is IOException or UnauthorizedAccessException or System.Security.SecurityException or ArgumentException or NotSupportedException;

    internal static string RequireAvailable(string? selected)
    {
        if (selected is null || !Path.IsPathFullyQualified(selected) || !Directory.Exists(selected))
            throw new DirectoryNotFoundException("接收位置不可用，请重新选择或使用另存为。");
        string full = Path.GetFullPath(selected);
        TransferSafety.EnsureNoReparsePoints(full);
        return full;
    }

    internal string Save(string selected)
    {
        string full = RequireAvailable(selected);
        TransferSafety.EnsureNoReparsePoints(path);
        Directory.CreateDirectory(directory);
        string temporary = path + "." + Guid.NewGuid().ToString("N") + ".tmp";
        try
        {
            using (var stream = new FileStream(temporary, FileMode.CreateNew, FileAccess.Write, FileShare.None))
            {
                JsonSerializer.Serialize(stream, full);
                stream.Flush(flushToDisk: true);
            }
            File.Move(temporary, path, overwrite: true);
        }
        finally { File.Delete(temporary); }
        return full;
    }
}
