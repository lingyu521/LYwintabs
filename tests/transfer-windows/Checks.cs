using System.Text;
using System.Text.Json;
using LYIsland.Transfer;
using LYwintabs.Transfer;

// Run the console fixture with a scratch parent argument. Never load a profile,
// instantiate a panel, open a file in Explorer, or start a LAN service.
if (args is not [string parent] || !Path.IsPathFullyQualified(parent))
    throw new ArgumentException("Expected an absolute scratch directory.");
string root = Directory.CreateDirectory(Path.Combine(parent, Guid.NewGuid().ToString("N"))).FullName;
int checks = 0;
void Check(bool ok, string title)
{
    if (!ok) throw new InvalidOperationException(title);
    Console.WriteLine($"PASS {++checks} {title}");
}

string payload = Path.Combine(root, "文件.txt");
File.WriteAllText(payload, "original");
string log = Path.Combine(root, "history.jsonl");
var history = new TransferHistory(root);
CompletedTransferFile Entry(int id, bool sent = false) => new(DateTimeOffset.UnixEpoch, sent, "设备", payload, id);

IEnumerable<long> Pages(bool sent)
{
    TransferHistory.Cursor? cursor = null;
    do
    {
        var page = history.ReadPage(sent, cursor);
        if (page.Items.Length > TransferHistory.PageSize || page.Older?.End >= cursor?.End)
            throw new InvalidOperationException("Pagination did not advance");
        foreach (var item in page.Items) yield return item.Size;
        cursor = page.Older;
    } while (cursor != null);
}

Check(history.ReadPage(false).Items.Length == 0 && !File.Exists(log), "empty history does not create data");
const int total = 20000;
using (var writer = new StreamWriter(log, false, new UTF8Encoding(true)))
    for (int n = 0; n < total; n++) writer.WriteLine(JsonSerializer.Serialize(Entry(n, n % 2 != 0)));
var latest = history.ReadPage(true);
Check(latest.Items.Length == TransferHistory.PageSize && latest.Items[0].Size == total - 1 &&
    latest.Source.Length - latest.Older!.Value.End <= TransferHistory.WindowBytes &&
    latest.Source.Length > 5 * TransferHistory.WindowBytes, $"bounded first page of {total} ({latest.Source.Length} bytes)");
foreach (bool sent in new[]{true, false})
    Check(Pages(sent).SequenceEqual(Enumerable.Range(0, total).Reverse().Where(n => (n % 2 != 0) == sent).Select(n => (long)n)),
        $"all old records reachable in order, sent={sent}");

File.AppendAllText(log, "{\"CompletedAt\":");
history.Append(Entry(total));
Check(history.ReadPage(false).Damaged && history.ReadPage(false).Items[0].Size == total, "interrupted write isolated");
Check(!history.ClearIfUnchanged(latest.Source) && File.Exists(log), "append invalidates clear confirmation");
Check(history.ClearIfUnchanged(history.ReadPage(false).Source) && !File.Exists(log) &&
    File.ReadAllText(payload) == "original", "clear only removes metadata");
history.Append(Entry(1));
File.AppendAllText(log, "\n" + new string('x', TransferHistory.WindowBytes * 2));
history.Append(Entry(2));
Check(Pages(false).SequenceEqual([2L, 1L]), "resume across oversized corrupt record");
using (var writer = new StreamWriter(log, true))
    for (int n = 0; n < 5000; n++) writer.Write("\n" + JsonSerializer.Serialize(Entry(n, true)));
Check(history.ReadPage(false) is { Items.Length: 0, Older: not null } && Pages(false).SequenceEqual([2L, 1L]),
    "sparse direction continues across byte window");
history.ClearIfUnchanged(history.ReadPage(true).Source);
Parallel.For(0, 240, new ParallelOptions { MaxDegreeOfParallelism = 6 }, n =>
{
    var other = new TransferHistory(root);
    other.Append(Entry(n));
    if (n % 8 == 0) other.ReadPage(false);
});
Check(Pages(false).Order().SequenceEqual(Enumerable.Range(0, 240).Select(n => (long)n)), "concurrent reads and appends");
for (int n = 0; n < 30; n++)
{
    var snapshot = history.ReadPage(false).Source;
    Parallel.Invoke(() => history.ClearIfUnchanged(snapshot), () => new TransferHistory(root).Append(Entry(n)));
    if (history.ReadPage(false).Items.FirstOrDefault()?.Size != n) throw new IOException("Lost racing append");
}
Check(File.ReadAllText(payload) == "original", "30 racing clear and append pairs preserve new records and files");

string data = Path.Combine(root, "prefs");
string desktop = Path.Combine(root, "desktop");
string selected = Directory.CreateDirectory(Path.Combine(root, "收件 & Test")).FullName;
string once = Directory.CreateDirectory(Path.Combine(root, "once")).FullName;
string pref = Path.Combine(data, "receive-directory.json");
var store = new ReceiveDirectoryPreference(data);
Check(store.Read(desktop) == desktop && !Directory.Exists(data), "desktop on first use, no implicit write");
store.Save(selected);
Check(new ReceiveDirectoryPreference(data).Read(desktop) == selected, "explicit selection survives restart");
Check(ReceiveDirectoryPreference.RequireAvailable(once) == once && store.Read(desktop) == selected, "Save As isolated");
Directory.Move(selected, selected + ".offline");
Check(store.Read(desktop) == selected, "offline selection remains visible");
try { ReceiveDirectoryPreference.RequireAvailable(selected); throw new InvalidOperationException(); }
catch (DirectoryNotFoundException) { Check(!Directory.Exists(selected), "offline receive blocked without recreation"); }
Directory.Move(selected + ".offline", selected);
Check(ReceiveDirectoryPreference.RequireAvailable(store.Read(desktop)) == selected, "reconnected location usable");
using (var locked = File.Open(pref, FileMode.Open, FileAccess.Read, FileShare.Read))
{
    try { store.Save(once); throw new InvalidOperationException(); }
    catch (Exception ex) when (ReceiveDirectoryPreference.IsLocationError(ex))
    { Check(store.Read(desktop) == selected && !Directory.EnumerateFiles(data,"*.tmp").Any(), "failed replacement preserves prior default"); }
}
File.WriteAllText(pref, "\"broken");
Check(store.Read(desktop) is null, "interrupted preference blocks implicit fallback");
File.WriteAllText(pref, "\"..\"");
Check(store.Read(desktop) is null, "relative preference rejected");
store.Save(once);
Check(store.Read(desktop) == once && File.ReadAllText(payload) == "original", "explicit reselection repairs preference");
Console.WriteLine($"PASS {checks} checks");
