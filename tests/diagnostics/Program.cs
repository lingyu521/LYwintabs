using System.Text.Json;
using LYwintabs.Transfer;

const string version = "0.1.0-preview.55";
const uint imageTimestamp = 0xA1B2C3D4;
var now = new DateTimeOffset(2026, 12, 27, 1, 0, 0, TimeSpan.Zero);
var crashTime = now.AddSeconds(-1);
var start = now.AddMinutes(-5);
var endpoint = new DiagnosticEndpoint(new Uri("https://example.invalid/api/v1/diagnostics/events"), "test", "v1", 30);
var crash = DiagnosticReport.ParseEvent(1000, crashTime, $"""
    <Event xmlns="http://schemas.microsoft.com/win/2004/08/events/event"><EventData>
      <Data Name="AppName">explorer.exe</Data><Data Name="ModuleName">LYwintabs.Explorer.dll</Data>
      <Data Name="ProcessId">0x2a</Data><Data Name="ProcessCreationTime">0x{start.ToFileTime():X}</Data>
      <Data Name="ModuleTimeStamp">0x{imageTimestamp:x}</Data><Data Name="ExceptionCode">c0000005</Data>
    </EventData></Event>
    """) ?? throw new InvalidOperationException("Fixture event did not parse.");
var report = new DiagnosticReport(version, "20261227-preview55-explorer-stability", "Windows 11",
    "10.0.26100", "x64", now, true, [], [crash]) { ExplorerImageTimestamp = imageTimestamp };
var menu = Trace("bookmark_manager_context_begin");
var ready = Trace("attach_ready") with { OccurredAt = now.AddSeconds(-4) };

Expect("menu-only", 0, report with { Runtime = [menu] });
Expect("other-version attachment and current menu", 0, report with
    { Runtime = [menu, ready with { Version = "0.1.0-preview.54" }] });
Expect("mixed version despite current attachment", 0, report with
    { Runtime = [ready, menu with { Version = "0.1.0-preview.54" }] });
Expect("attachment plus newer menu", 1, report with { Runtime = [ready, menu] });
Expect("crash while attaching", 1, report with { Runtime = [Trace("attach_begin")] });
Expect("attachment from previous lifetime", 0, report with { Runtime = [ready with { OccurredAt = start.AddMilliseconds(-1) }, menu] });
Expect("attachment after crash", 0, report with { Runtime = [ready with { OccurredAt = now }] });
Expect("attachment from another PID", 0, report with { Runtime = [ready with { ProcessId = 43 }, menu] });
Expect("system module", 0, report with { Runtime = [ready], WindowsEvents = [crash with { FaultingModule = "ntdll.dll" }] });
Expect("module from another build", 0, report with { Runtime = [ready], WindowsEvents = [crash with { ModuleTimestamp = "DEADBEEF" }] });
Expect("missing Windows module timestamp", 0, report with { Runtime = [ready], WindowsEvents = [crash with { ModuleTimestamp = null }] });
Expect("missing installed binary identity", 0, report with { Runtime = [ready], ExplorerImageTimestamp = null });
Expect("missing process start", 0, report with { Runtime = [ready], WindowsEvents = [crash with { ProcessStartedAt = null }] });
var attachFailure = report with { Runtime = [Trace("attach_exception")] };
Expect("attachment exception alone is not a Windows crash", 0, attachFailure);
Check("direct attachment exception remains eligible",
    DiagnosticUpload.ChooseEvents(attachFailure, endpoint).Single().ErrorCode == "explorer_attach_failed");
var transferCrash = report with
{
    Runtime = [Trace("service_start") with { Component = "transfer" }],
    WindowsEvents = [crash with { Application = "LYwintabs.Transfer.exe", FaultingModule = "coreclr.dll" }]
};
Check("transfer crash attribution unchanged",
    DiagnosticUpload.ChooseEvents(transferCrash, endpoint).Single().ErrorCode == "transfer_process_crash");

var temp = Directory.CreateTempSubdirectory("lywintabs-diagnostics-");
try
{
    string fixture = Path.Combine(temp.FullName, "explorer.log");
    File.WriteAllLines(fixture, new[] { menu, ready }.Select(record => FormattableString.Invariant(
        $"{record.OccurredAt:yyyy-MM-ddTHH:mm:ss.fff'Z'}\t{record.Version}\t42\t{record.Event}\t00000000")));
    var historical = report with { Runtime = DiagnosticLog.Read(temp.FullName) };
    Expect("historical five-column log", 1, historical);
    string json = JsonSerializer.Serialize(historical, DiagnosticReport.Json);
    Check("menu remains in local export", json.Contains(menu.Event, StringComparison.Ordinal));
    Check("internal image identity omitted from export", !json.Contains("explorerImageTimestamp", StringComparison.OrdinalIgnoreCase));
    Check("non-PE fixture is rejected", DiagnosticReport.ReadExplorerImageTimestamp(fixture) is null);
    var timings = new[] { "bar_attach_ms", "bar_refresh_ms", "view_first_paint_ms" };
    File.WriteAllLines(fixture, timings.Append("unknown_ms").Select(name => FormattableString.Invariant(
        $"{now:yyyy-MM-ddTHH:mm:ss.fff'Z'}\t{version}\t42\t{name}\t000001F4")));
    var samples = DiagnosticLog.Read(temp.FullName);
    Check("local timings use the event allowlist and decode ms", samples.Length == 3 &&
        samples.All(e => e.DurationMs == 500) && menu.DurationMs is null);
    var timingsOnly = report with { Runtime = samples };
    Check("local timings include readable durations", JsonSerializer.Serialize(timingsOnly, DiagnosticReport.Json)
        .Contains("\"durationMs\": 500", StringComparison.Ordinal));
    Check("timing alone cannot be uploaded", DiagnosticUpload.ChooseEvents(timingsOnly, endpoint).Length == 0);
}
finally { temp.Delete(recursive: true); }

RuntimeRecord Trace(string name) => new(now.AddSeconds(-3), "explorer", version, 42, name, "00000000");

void Expect(string label, int count, DiagnosticReport sample) => Check(label,
    DiagnosticUpload.ChooseEvents(sample, endpoint).Count(item => item.ErrorCode == DiagnosticUpload.ExplorerCrashCode) == count);

static void Check(string label, bool passed)
{
    if (!passed) throw new InvalidOperationException(label);
    Console.WriteLine($"PASS {label}");
}
