using System.Runtime.InteropServices;

namespace LYwintabs.Transfer;

internal static class DiagnosticClipboard
{
    private const uint UnicodeText = 13;
    private const uint MoveableZeroInit = 0x42;

    internal static void Copy(IntPtr owner, string text)
    {
        uint exclusion = RegisterClipboardFormatW("ExcludeClipboardContentFromMonitorProcessing");
        if (exclusion == 0) throw new ExternalException();

        IntPtr marker = IntPtr.Zero;
        IntPtr content = IntPtr.Zero;
        try
        {
            marker = Allocate(sizeof(int));
            content = Allocate(checked((text.Length + 1) * sizeof(char)));
            IntPtr buffer = GlobalLock(content);
            if (buffer == IntPtr.Zero) throw new ExternalException();
            char[] characters = text.ToCharArray();
            try { Marshal.Copy(characters, 0, buffer, characters.Length); }
            finally
            {
                Array.Clear(characters);
                GlobalUnlock(content);
            }

            for (int attempt = 0; !OpenClipboard(owner); attempt++)
            {
                if (attempt >= 7) throw new ExternalException();
                Thread.Sleep(30);
            }
            try
            {
                if (!EmptyClipboard() || SetClipboardData(exclusion, marker) == IntPtr.Zero)
                    throw new ExternalException();
                marker = IntPtr.Zero; // Windows owns the clipboard allocation once SetClipboardData succeeds.
                if (SetClipboardData(UnicodeText, content) == IntPtr.Zero)
                {
                    EmptyClipboard();
                    throw new ExternalException();
                }
                content = IntPtr.Zero;
            }
            finally { CloseClipboard(); }
        }
        finally
        {
            if (marker != IntPtr.Zero) GlobalFree(marker);
            if (content != IntPtr.Zero) GlobalFree(content);
        }
    }

    private static IntPtr Allocate(int length)
    {
        var memory = GlobalAlloc(MoveableZeroInit, (nuint)length);
        return memory != IntPtr.Zero ? memory : throw new ExternalException();
    }

    [DllImport("user32.dll", CharSet = CharSet.Unicode, ExactSpelling = true)]
    private static extern uint RegisterClipboardFormatW(string name);
    [DllImport("user32.dll")]
    private static extern bool OpenClipboard(IntPtr owner);
    [DllImport("user32.dll")]
    private static extern bool EmptyClipboard();
    [DllImport("user32.dll")]
    private static extern IntPtr SetClipboardData(uint format, IntPtr memory);
    [DllImport("user32.dll")]
    private static extern bool CloseClipboard();
    [DllImport("kernel32.dll")]
    private static extern IntPtr GlobalAlloc(uint flags, nuint length);
    [DllImport("kernel32.dll")]
    private static extern IntPtr GlobalLock(IntPtr memory);
    [DllImport("kernel32.dll")]
    private static extern bool GlobalUnlock(IntPtr memory);
    [DllImport("kernel32.dll")]
    private static extern IntPtr GlobalFree(IntPtr memory);
}
