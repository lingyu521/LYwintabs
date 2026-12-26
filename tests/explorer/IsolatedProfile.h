#pragma once

#include <shlobj.h>
#include <filesystem>
#include <string>

inline bool HasIsolatedQaRoot()
{
    const auto read = [](const wchar_t* name) {
        std::wstring value(32768, L'\0');
        const DWORD length = GetEnvironmentVariableW(name, value.data(), static_cast<DWORD>(value.size()));
        value.resize(length < value.size() ? length : 0);
        return value;
    };
    const auto local = read(L"LOCALAPPDATA");
    if (local.empty() || local != read(L"LYWINTABS_QA_ROOT")) return false;

    namespace fs = std::filesystem;
    const fs::path root(local);
    const auto drive = root.root_name().native();
    if (!root.is_absolute() || drive.size() != 2 || drive.back() != L':' ||
        root == root.root_path() || root != root.lexically_normal() ||
        GetDriveTypeW(root.root_path().c_str()) != DRIVE_FIXED) return false;

    for (auto path = root; path != path.root_path(); path = path.parent_path()) {
        const DWORD attributes = GetFileAttributesW(path.c_str());
        if (attributes == INVALID_FILE_ATTRIBUTES || !(attributes & FILE_ATTRIBUTE_DIRECTORY) ||
            (attributes & FILE_ATTRIBUTE_REPARSE_POINT)) return false;
    }

    PWSTR profile = nullptr;
    const HRESULT found = SHGetKnownFolderPath(FOLDERID_LocalAppData, KF_FLAG_DONT_VERIFY, nullptr, &profile);
    const bool isolated = SUCCEEDED(found) && profile &&
        CompareStringOrdinal(local.c_str(), -1, profile, -1, TRUE) != CSTR_EQUAL;
    CoTaskMemFree(profile);
    std::error_code error;
    return isolated && fs::is_empty(root, error) && !error;
}
