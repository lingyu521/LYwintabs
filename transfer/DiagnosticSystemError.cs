using System.ComponentModel;
using System.Globalization;
using System.Net.Sockets;
using System.Runtime.InteropServices;
using System.Security.Cryptography;
using LYIsland.Transfer;

namespace LYwintabs.Transfer;

internal static class DiagnosticSystemError
{
    internal static string? StepCode(TransferStartupStep? step) => step switch
    {
        TransferStartupStep.UpdateAlias => "update_alias",
        TransferStartupStep.PrepareTransferIdentity => "prepare_transfer_identity",
        TransferStartupStep.StartListener => "start_listener",
        _ => null
    };

    internal static string? ReadStep(string value) =>
        value is "update_alias" or "prepare_transfer_identity" or "start_listener" ? value : null;

    internal static string? FromException(Exception error)
    {
        // Socket bind failures can be wrapped by Kestrel and by the listener retry loop.
        // Managed wrappers supply neither a step nor a fallback code.
        for (Exception? current = error; current is not null; current = current.InnerException)
        {
            if (current is SocketException { NativeErrorCode: > 0 and <= ushort.MaxValue } socket)
                return FormattableString.Invariant($"winsock:{socket.NativeErrorCode}");
            if (current is Win32Exception { NativeErrorCode: > 0 and <= ushort.MaxValue } win32)
                return FormattableString.Invariant($"win32:{win32.NativeErrorCode}");
            if (current.InnerException is not null) continue;
            uint code = unchecked((uint)current.HResult);
            bool win32HResult = (code & 0xFFFF0000) == 0x80070000 && (code & 0xFFFF) != 0;
            bool cryptoHResult = (code & 0xFFFF0000) == 0x80090000;
            if ((current is (IOException or COMException) && win32HResult) ||
                (current is CryptographicException && (win32HResult || cryptoHResult)))
                return FormattableString.Invariant($"hresult:0x{code:X8}");
        }
        return null;
    }

    internal static string? ReadCode(string value)
    {
        const string hresult = "hresult:0x";
        if (value.Length == hresult.Length + 8 && value.StartsWith(hresult, StringComparison.Ordinal) &&
            value.AsSpan(hresult.Length).IndexOfAnyExcept("0123456789ABCDEF") < 0 &&
            uint.TryParse(value.AsSpan(hresult.Length), NumberStyles.AllowHexSpecifier, CultureInfo.InvariantCulture, out uint bits) &&
            bits >= 0x80000000) return value;
        int separator = value.IndexOf(':');
        if (separator < 0 || value[..separator] is not ("win32" or "winsock")) return null;
        var digits = value.AsSpan(separator + 1);
        return digits.Length is > 0 and <= 5 && digits[0] != '0' && digits.IndexOfAnyExceptInRange('0', '9') < 0 &&
            ushort.TryParse(digits, NumberStyles.None, CultureInfo.InvariantCulture, out _) ? value : null;
    }
}
