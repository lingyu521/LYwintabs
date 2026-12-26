using System.Diagnostics.Eventing.Reader;
using System.Globalization;
using System.IO.Compression;
using System.Reflection.PortableExecutable;
using System.Runtime.InteropServices;
using System.Security;
using System.Text.Json;
using System.Text.Json.Serialization;
using System.Xml.Linq;
using Microsoft.Win32;

namespace LYwintabs.Transfer;

internal sealed record CrashRecord(DateTimeOffset OccurredAt, int EventId, string Application, string? FaultingModule,
    string? ExceptionCode, string? FaultOffset, int? ProcessId, string? ModuleTimestamp, DateTimeOffset? ProcessStartedAt);

internal sealed record DiagnosticReport(string Version, string Build, string Os, string WindowsBuild,
    string Architecture, DateTimeOffset CollectedAt, bool EventScanCompleted, RuntimeRecord[] Runtime, CrashRecord[] WindowsEvents)
{
    internal static readonly JsonSerializerOptions Json = new(JsonSerializerDefaults.Web) { WriteIndented = true };

    [JsonIgnore]
    internal uint? ExplorerImageTimestamp { get; init; }

    internal static uint? ReadExplorerImageTimestamp(string path)
    {
        try
        {
            using var file = File.OpenRead(path);
            using var image = new PEReader(file);
            if (image.PEHeaders is not { IsDll: true } headers) return null;
            uint timestamp = unchecked((uint)headers.CoffHeader.TimeDateStamp);
            return timestamp == 0 ? null : timestamp;
        }
        catch (Exception ex) when (ex is IOException or UnauthorizedAccessException or
            SecurityException or BadImageFormatException)
        {
            return null;
        }
    }

    internal static DiagnosticReport Collect()
    {
        Version kernel = Environment.OSVersion.Version;
        string os = kernel.Build >= 22000 ? "Windows 11" : "Windows 10";
        string build = kernel.ToString(3);
        try
        {
            using var key = Registry.LocalMachine.OpenSubKey(@"SOFTWARE\Microsoft\Windows NT\CurrentVersion");
            if (key?.GetValue("DisplayVersion") is string display && display.Length == 4 &&
                char.IsAsciiDigit(display[0]) && char.IsAsciiDigit(display[1]) && display[2] == 'H' && display[3] is '1' or '2')
                os += " " + display;
            if (key?.GetValue("UBR") is int revision && revision >= 0) build += "." + revision.ToString(CultureInfo.InvariantCulture);
        }
        catch (Exception ex) when (ex is IOException or UnauthorizedAccessException or SecurityException) { }
        string package = Directory.GetParent(Path.TrimEndingDirectorySeparator(AppContext.BaseDirectory))?.Name ?? "";
        // Package directories start with the build date and are named by the installer.
        string releaseBuild = package.Length is > 9 and <= 64 && package[8] == '-' &&
            package.AsSpan(0, 8).IndexOfAnyExceptInRange('0', '9') == -1 &&
            package.All(c => char.IsAsciiLetterOrDigit(c) || c == '-') ? package : "development";
        var events = new List<CrashRecord>();
        bool readEvents = ReadCrashes(events);
        return new(DiagnosticLog.Version, releaseBuild, os, build,
            RuntimeInformation.OSArchitecture.ToString().ToLowerInvariant(), DateTimeOffset.UtcNow,
            readEvents, DiagnosticLog.Read(), events.ToArray())
        {
            ExplorerImageTimestamp = ReadExplorerImageTimestamp(Path.Combine(AppContext.BaseDirectory,
                "..", "LYwintabs.Explorer.dll"))
        };
    }

    internal void Export(string path)
    {
        string staging = path + "." + Guid.NewGuid().ToString("N") + ".tmp";
        try
        {
            using (var file = new FileStream(staging, FileMode.CreateNew))
            using (var zip = new ZipArchive(file, ZipArchiveMode.Create))
            {
                using var entry = zip.CreateEntry("LYwintabs-diagnostics.json").Open();
                JsonSerializer.Serialize(entry, this, Json);
            }
            File.Move(staging, path, overwrite: true);
        }
        finally
        {
            try { File.Delete(staging); } catch (IOException) { } catch (UnauthorizedAccessException) { }
        }
    }

    private static bool ReadCrashes(List<CrashRecord> events)
    {
        const string filter = "*[System[((EventID=1000 and Provider[@Name='Application Error']) or " +
            "(EventID=1001 and Provider[@Name='Windows Error Reporting']) or " +
            "(EventID=1002 and Provider[@Name='Application Hang'])) and TimeCreated[timediff(@SystemTime) <= 604800000]]]";
        try
        {
            using var reader = new EventLogReader(new EventLogQuery("Application", PathType.LogName, filter) { ReverseDirection = true });
            for (int i = 0; i < 1000 && events.Count < 60; i++)
            {
                using var item = reader.ReadEvent();
                if (item is null) break;
                if (item.TimeCreated is DateTime time && ParseEvent(item.Id, time, item.ToXml()) is { } crash)
                    events.Add(crash);
            }
            return true;
        }
        catch (Exception ex) when (ex is EventLogException or UnauthorizedAccessException or
            System.Xml.XmlException or SecurityException)
        {
            return false;
        }
    }

    internal static CrashRecord? ParseEvent(int id, DateTimeOffset time, string xml)
    {
        XNamespace ns = "http://schemas.microsoft.com/win/2004/08/events/event";
        var data = XElement.Parse(xml).Element(ns + "EventData")?.Elements(ns + "Data").ToArray();
        if (data is null) return null;
        string? Field(string name, int position = -1) => data.FirstOrDefault(node => (string?)node.Attribute("Name") == name)?.Value ??
            (position >= 0 && position < data.Length ? data[position].Value : null);
        string? application = (id == 1001 ? Field("P1") : Field("AppName", 0))?.ToLowerInvariant() switch
        {
            "explorer.exe" => "explorer.exe",
            "lywintabs.launcher.exe" => "LYwintabs.Launcher.exe",
            "lywintabs.transfer.exe" => "LYwintabs.Transfer.exe",
            _ => null
        };
        if (application is null) return null;
        if (id != 1000) return new(time.ToUniversalTime(), id, application, null, null, null, null, null, null);
        string? module = Field("ModuleName", 3)?.ToLowerInvariant() switch
        {
            "lywintabs.explorer.dll" => "LYwintabs.Explorer.dll",
            "lywintabs.launcher.exe" => "LYwintabs.Launcher.exe",
            "lywintabs.transfer.exe" => "LYwintabs.Transfer.exe",
            "explorer.exe" => "explorer.exe",
            "kernelbase.dll" => "KERNELBASE.dll",
            "ntdll.dll" => "ntdll.dll",
            "shell32.dll" => "shell32.dll",
            "windows.storage.dll" => "windows.storage.dll",
            "coreclr.dll" => "coreclr.dll",
            _ => null
        };
        string? pidHex = Hex(Field("ProcessId", 8), 8);
        int? pid = int.TryParse(pidHex, NumberStyles.HexNumber, CultureInfo.InvariantCulture, out int number) ? number : null;
        DateTimeOffset? started = null;
        if (long.TryParse(Hex(Field("ProcessCreationTime", 9), 16), NumberStyles.HexNumber, CultureInfo.InvariantCulture, out long fileTime))
        {
            try { started = DateTimeOffset.FromFileTime(fileTime).ToUniversalTime(); }
            catch (ArgumentOutOfRangeException) { }
        }
        return new(time.ToUniversalTime(), id, application, module, Hex(Field("ExceptionCode", 6), 8),
            Hex(Field("FaultingOffset", 7), 16), pid, Hex(Field("ModuleTimeStamp", 5), 8), started);
    }

    private static string? Hex(string? value, int maxLength)
    {
        if (value?.StartsWith("0x", StringComparison.OrdinalIgnoreCase) == true) value = value[2..];
        return value is { Length: > 0 } && value.Length <= maxLength && value.All(char.IsAsciiHexDigit)
            ? value.ToUpperInvariant() : null;
    }
}
