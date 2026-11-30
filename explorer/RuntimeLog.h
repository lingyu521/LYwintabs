#pragma once

#include "ExplorerExtension.h"
#include <cstdio>
#include <cwchar>

enum class DiagnosticSource { Explorer, Launcher };

// Direct Shell callbacks skip the record if another writer owns the log.
inline void RecordDiagnostic(DiagnosticSource source, const char* event, DWORD status = 0,
    const SYSTEMTIME* eventTime = nullptr, DWORD lockTimeout = 0) noexcept
{
    const bool explorer = source == DiagnosticSource::Explorer;
    wchar_t directory[MAX_PATH]{};
    const DWORD length = GetEnvironmentVariableW(L"LOCALAPPDATA", directory, ARRAYSIZE(directory));
    if (!length || length > ARRAYSIZE(directory) - 80 ||
        wcscat_s(directory, L"\\LYwintabs")) return;

    const HANDLE lock = CreateMutexW(nullptr, FALSE,
        explorer ? L"Local\\LYwintabs.Diagnostics.Explorer" : L"Local\\LYwintabs.Diagnostics.Launcher");
    if (!lock) return;
    const DWORD acquired = WaitForSingleObject(lock, lockTimeout);
    if (acquired != WAIT_OBJECT_0 && acquired != WAIT_ABANDONED) {
        CloseHandle(lock);
        return;
    }

    CreateDirectoryW(directory, nullptr);
    if (!wcscat_s(directory, L"\\Diagnostics")) {
        CreateDirectoryW(directory, nullptr);
        wchar_t log[MAX_PATH]{}, previous[MAX_PATH]{};
        const wchar_t* name = explorer ? L"explorer" : L"launcher";
        if (swprintf_s(log, L"%ls\\%ls.log", directory, name) > 0 &&
            swprintf_s(previous, L"%ls\\%ls.previous.log", directory, name) > 0) {
            WIN32_FILE_ATTRIBUTE_DATA info{};
            bool writable = true;
            if (GetFileAttributesExW(log, GetFileExInfoStandard, &info) &&
                (info.nFileSizeHigh || info.nFileSizeLow >= 256 * 1024)) {
                writable = MoveFileExW(log, previous, MOVEFILE_REPLACE_EXISTING) != FALSE;
            }
            if (writable) {
                const HANDLE file = CreateFileW(log, FILE_APPEND_DATA, FILE_SHARE_READ | FILE_SHARE_WRITE |
                    FILE_SHARE_DELETE, nullptr, OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
                if (file != INVALID_HANDLE_VALUE) {
                    SYSTEMTIME t{};
                    if (eventTime) t = *eventTime;
                    else GetSystemTime(&t);
                    char record[256]{};
                    const int count = sprintf_s(record, "%04hu-%02hu-%02huT%02hu:%02hu:%02hu.%03huZ\t%ls\t%lu\t%s\t%08lX\n",
                        t.wYear, t.wMonth, t.wDay, t.wHour, t.wMinute, t.wSecond, t.wMilliseconds,
                        ExplorerVersion, GetCurrentProcessId(), event, status);
                    DWORD written = 0;
                    if (count > 0) WriteFile(file, record, static_cast<DWORD>(count), &written, nullptr);
                    CloseHandle(file);
                }
            }
        }
    }
    ReleaseMutex(lock);
    CloseHandle(lock);
}
