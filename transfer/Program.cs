using System.Security.Cryptography;
using System.Text;
using System.Diagnostics;
using System.Runtime.InteropServices;
using LYIsland.Transfer;
using Microsoft.Win32;
using static LYwintabs.Transfer.TransferLanguage;

namespace LYwintabs.Transfer;

internal static class Program
{
    private const string PluginKey = @"Software\Classes\CLSID\{B5ABC93E-9B6E-4A71-8AAA-2DE01C5A918B}";

    private static bool SharedRegistrationMatches(string pluginPath)
    {
        using var key = Registry.LocalMachine.OpenSubKey(PluginKey);
        using var server = key?.OpenSubKey("InprocServer32");
        return key?.GetValue("UninstallPending") is not 1 &&
            string.Equals(server?.GetValue(null) as string, pluginPath, StringComparison.OrdinalIgnoreCase);
    }

    [STAThread]
    private static int Main(string[] args)
    {
        if (args is ["--diagnostics"])
        {
            if (!Environment.UserInteractive) return 1459;
            ApplicationConfiguration.Initialize();
            using var diagnostics = new DiagnosticsForm();
            Application.Run(diagnostics);
            return 0;
        }
        string installation = Convert.ToHexString(SHA256.HashData(Encoding.UTF8.GetBytes(
            Path.GetFullPath(AppContext.BaseDirectory).ToUpperInvariant())));
        string name = $@"Local\LYwintabs.Transfer.{installation}";
        using var owner = new Mutex(false, name + ".Owner");
        using var show = new EventWaitHandle(false, EventResetMode.AutoReset, name + ".Show");
        using var close = new EventWaitHandle(false, EventResetMode.AutoReset, name + ".Close");
        bool stopping = args is ["--close-if-idle"];
        bool background = args is ["--background"];
        if (args.Length != 0 && !stopping && !background) return 87;
        if (!stopping && !Environment.UserInteractive) return 1459;
        if (!TakeOwnership(owner, 0))
        {
            if (!stopping)
            {
                if (!background) show.Set();
                return 0;
            }
            close.Set();
            if (!TakeOwnership(owner, 7000)) return 170;
        }
        try
        {
            if (stopping) return 0;
            DiagnosticLog.Record("service_start");
            using (var process = Process.GetCurrentProcess())
            {
                try { process.PriorityClass = ProcessPriorityClass.BelowNormal; }
                catch (System.ComponentModel.Win32Exception) { }
            }
            ApplicationConfiguration.Initialize();
            string data = Path.Combine(Environment.GetFolderPath(Environment.SpecialFolder.LocalApplicationData),
                "LYwintabs", "Transfer");
            var preference = new ReceiveDirectoryPreference(data);
            string desktop = DefaultReceiveDirectory();
            string? saved = preference.Read(desktop);
            var node = new LanNode(new LanNodeOptions(data, saved ?? desktop, Environment.MachineName));
            using var panel = new TransferPanel(node, new DeviceNickname(data), show, close,
                history: new TransferHistory(data), preference: preference, invalidDestination: saved is null);
            string pluginPath = Path.GetFullPath(Path.Combine(AppContext.BaseDirectory, "..", "LYwintabs.Explorer.dll"));
            using var installationWatch = new System.Windows.Forms.Timer { Interval = 1000 };
            installationWatch.Tick += (_, _) =>
            {
                if (!SharedRegistrationMatches(pluginPath)) panel.ExitIfIdle();
            };
            if (SharedRegistrationMatches(pluginPath)) installationWatch.Start();
            using var context = new ApplicationContext();
            using var trayMenu = new ContextMenuStrip();
            using var trayIcon = Icon.ExtractAssociatedIcon(Application.ExecutablePath);
            using var tray = new NotifyIcon { Icon = trayIcon ?? SystemIcons.Application, ContextMenuStrip = trayMenu };
            var open = trayMenu.Items.Add("", null, (_, _) => panel.ShowPanel());
            var settings = trayMenu.Items.Add("");
            settings.Click += async (_, _) =>
            {
                settings.Enabled = false;
                try
                {
                    string launcher = Path.GetFullPath(Path.Combine(AppContext.BaseDirectory, "..", "LYwintabs.Launcher.exe"));
                    using var dialog = Process.Start(new ProcessStartInfo(launcher, "--settings") { UseShellExecute = false });
                    if (dialog is null) throw new InvalidOperationException(Translate("无法启动设置窗口。"));
                    _ = AllowSetForegroundWindow(dialog.Id);
                    await dialog.WaitForExitAsync();
                    if (dialog.ExitCode != 0)
                        throw new InvalidOperationException(English
                            ? $"Could not open Settings (error {dialog.ExitCode})."
                            : $"无法打开设置（{dialog.ExitCode}）。");
                }
                catch (Exception ex) when (ex is System.ComponentModel.Win32Exception or InvalidOperationException)
                {
                    MessageBox.Show(ex.Message, "LYwintabs", MessageBoxButtons.OK, MessageBoxIcon.Warning);
                }
                finally
                {
                    settings.Enabled = true;
                    panel.RefreshLanguage();
                }
            };
            var exit = trayMenu.Items.Add("", null, (_, _) => panel.RequestExit());
            void RefreshTrayText()
            {
                tray.Text = Translate("LYwintabs 局域网互传");
                open.Text = Translate("打开互传");
                settings.Text = Translate("设置");
                exit.Text = Translate("退出互传");
            }
            RefreshTrayText();
            panel.InterfaceLanguageChanged += RefreshTrayText;
            trayMenu.Opening += (_, _) => panel.RefreshLanguage();
            tray.DoubleClick += (_, _) => panel.ShowPanel();
            panel.FormClosed += (_, _) => context.ExitThread();
            tray.Visible = true;
            _ = panel.Handle;
            panel.BeginInvoke(async () =>
            {
                if (!background) panel.ShowPanel();
                await panel.StartListeningAsync();
            });
            Application.Run(context);
            DiagnosticLog.Record("service_stop");
            return 0;
        }
        catch (Exception ex)
        {
            DiagnosticLog.Record("service_failed", ex);
            if (background) Debug.WriteLine(ex);
            else MessageBox.Show(Translate("无法打开局域网互传。") + "\n" + Translate(ex.Message),
                "LYwintabs", MessageBoxButtons.OK, MessageBoxIcon.Error);
            return 1;
        }
        finally
        {
            owner.ReleaseMutex();
        }
    }

    [DllImport("user32.dll", ExactSpelling = true)]
    [return: MarshalAs(UnmanagedType.Bool)]
    private static extern bool AllowSetForegroundWindow(int processId);

    private static bool TakeOwnership(Mutex owner, int milliseconds)
    {
        try { return owner.WaitOne(milliseconds); }
        catch (AbandonedMutexException) { return true; }
    }

    internal static string DefaultReceiveDirectory()
    {
        string desktop = Environment.GetFolderPath(Environment.SpecialFolder.DesktopDirectory, Environment.SpecialFolderOption.DoNotVerify);
        return string.IsNullOrEmpty(desktop)
            ? Path.Combine(Environment.GetFolderPath(Environment.SpecialFolder.UserProfile), "Desktop")
            : desktop;
    }
}
