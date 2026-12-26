#ifndef UNICODE
#define UNICODE
#endif
#define _UNICODE
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <shlobj.h>

#include <array>
#include <string>

#ifdef __MINGW64__
// MinGW's CRT has no load configuration. LLD needs one to apply
// --dependent-load-flag before any launcher code runs.
constexpr IMAGE_LOAD_CONFIG_DIRECTORY64 launcherLoadConfig() {
    IMAGE_LOAD_CONFIG_DIRECTORY64 config{};
    config.Size = sizeof config;
    return config;
}
extern "C" const IMAGE_LOAD_CONFIG_DIRECTORY64 _load_config_used = launcherLoadConfig();
#endif

// Local Windows portable launcher. Only the runtime is unpacked. User data stays with the Qt process.
namespace {
struct Item { int id; const wchar_t *name; };
constexpr Item payload[] = {
#include <portable_files.inc>
};

struct TemporaryFile {
    std::wstring path;
    BY_HANDLE_FILE_INFORMATION created{};
    bool recorded = false;
    const BYTE *payloadBytes = nullptr;
    DWORD written = 0;

    bool unchanged(HANDLE source) const {
        if (written != created.nFileSizeLow || created.nFileSizeHigh != 0) return false;
        BYTE buffer[65536];
        for (DWORD pos = 0; pos < written;) {
            DWORD count = written - pos > sizeof buffer ? sizeof buffer : written - pos;
            DWORD read = 0;
            if (!ReadFile(source, buffer, count, &read, nullptr)
                || read != count || memcmp(payloadBytes + pos, buffer, count)) return false;
            pos += count;
        }
        return true;
    }

    bool unpack(const std::wstring &base, Item item) {
        path = base + L"\\" + item.name;
        auto resource = FindResourceW(nullptr, MAKEINTRESOURCEW(item.id), RT_RCDATA);
        if (!resource) return false;
        DWORD size = SizeofResource(nullptr, resource);
        const void *bytes = LockResource(LoadResource(nullptr, resource));
        if (!bytes || !size) return false;
        HANDLE file = CreateFileW(path.c_str(), GENERIC_WRITE | FILE_READ_ATTRIBUTES | DELETE, 0,
                                  nullptr, CREATE_NEW, FILE_ATTRIBUTE_NORMAL, nullptr);
        if (file == INVALID_HANDLE_VALUE) return false;
        payloadBytes = static_cast<const BYTE *>(bytes);
        const bool ok = WriteFile(file, bytes, size, &written, nullptr) && written == size;
        recorded = GetFileInformationByHandle(file, &created) != 0;
        if (!recorded) {
            FILE_DISPOSITION_INFO disposition{TRUE};
            SetFileInformationByHandle(file, FileDispositionInfo, &disposition, sizeof disposition);
            CloseHandle(file);
            return false;
        }
        return CloseHandle(file) && ok;
    }

    void clean() const {
        if (!recorded) return;
        // Never recursively remove a directory, or delete a replacement export.
        for (int retry = 0; retry != 6; ++retry) {
            HANDLE file = CreateFileW(path.c_str(), DELETE | GENERIC_READ, 0, nullptr,
                                      OPEN_EXISTING, FILE_FLAG_OPEN_REPARSE_POINT, nullptr);
            if (file == INVALID_HANDLE_VALUE) {
                if (GetLastError() != ERROR_SHARING_VIOLATION) return;
            } else {
                BY_HANDLE_FILE_INFORMATION now{};
                bool match = GetFileInformationByHandle(file, &now)
                    && !(now.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT)
                    && now.nNumberOfLinks == 1
                    && now.dwVolumeSerialNumber == created.dwVolumeSerialNumber
                    && now.nFileIndexHigh == created.nFileIndexHigh
                    && now.nFileIndexLow == created.nFileIndexLow
                    && now.nFileSizeHigh == created.nFileSizeHigh
                    && now.nFileSizeLow == created.nFileSizeLow
                    && CompareFileTime(&created.ftCreationTime, &now.ftCreationTime) == 0
                    && unchanged(file);
                FILE_DISPOSITION_INFO disposition{TRUE};
                bool done = !match || SetFileInformationByHandle(file, FileDispositionInfo,
                                                                  &disposition, sizeof disposition);
                CloseHandle(file);
                if (done) return;
            }
            Sleep(80);
        }
    }
};

struct Session {
    std::wstring root, platforms, styles;
    bool ownRoot = false, ownPlatforms = false, ownStyles = false;
    std::array<TemporaryFile, std::size(payload)> files{};

    bool prepare() {
        PWSTR local = nullptr;
        if (FAILED(SHGetKnownFolderPath(FOLDERID_LocalAppData, 0, nullptr, &local))) return false;
        std::wstring temp = std::wstring(local) + L"\\Temp";
        CoTaskMemFree(local);
        if (temp.size() < 3 || temp[1] != L':' || temp[2] != L'\\'
            || GetDriveTypeW(temp.substr(0, 3).c_str()) != DRIVE_FIXED) return false;
        DWORD attributes = GetFileAttributesW(temp.c_str());
        if (attributes == INVALID_FILE_ATTRIBUTES || !(attributes & FILE_ATTRIBUTE_DIRECTORY)
            || (attributes & FILE_ATTRIBUTE_REPARSE_POINT)) return false;
        DWORD flags = 0;
        wchar_t volume[MAX_PATH]{};
        if (!GetVolumePathNameW(temp.c_str(), volume, MAX_PATH)
            || !GetVolumeInformationW(volume, nullptr, 0, nullptr, nullptr, &flags, nullptr, 0)
            || !(flags & FILE_PERSISTENT_ACLS)) return false;
        GUID id{};
        wchar_t guid[40]{};
        if (FAILED(CoCreateGuid(&id)) || !StringFromGUID2(id, guid, 40)) return false;
        root = temp + L"\\Safeparts-" + guid;
        SE_TOKEN_USER token{};
        DWORD bytes = 0;
        if (!GetTokenInformation(GetCurrentProcessToken(), TokenUser, &token, sizeof token, &bytes))
            return false;
        alignas(DWORD) BYTE storage[sizeof(ACL) + sizeof(ACCESS_ALLOWED_ACE) + SECURITY_MAX_SID_SIZE]{};
        PACL acl = reinterpret_cast<PACL>(storage);
        SECURITY_DESCRIPTOR sd{};
        if (!InitializeAcl(acl, sizeof storage, ACL_REVISION)
            || !AddAccessAllowedAceEx(acl, ACL_REVISION, OBJECT_INHERIT_ACE | CONTAINER_INHERIT_ACE,
                                      FILE_ALL_ACCESS, token.User.Sid)
            || !InitializeSecurityDescriptor(&sd, SECURITY_DESCRIPTOR_REVISION)
            || !SetSecurityDescriptorOwner(&sd, token.User.Sid, FALSE)
            || !SetSecurityDescriptorDacl(&sd, TRUE, acl, FALSE)
            || !SetSecurityDescriptorControl(&sd, SE_DACL_PROTECTED, SE_DACL_PROTECTED))
            return false;
        SECURITY_ATTRIBUTES sa{sizeof sa, &sd, FALSE};
        ownRoot = CreateDirectoryW(root.c_str(), &sa) != 0;
        if (!ownRoot) return false;
        platforms = root + L"\\platforms";
        styles = root + L"\\styles";
        ownPlatforms = CreateDirectoryW(platforms.c_str(), &sa) != 0;
        ownStyles = CreateDirectoryW(styles.c_str(), &sa) != 0;
        if (!ownPlatforms || !ownStyles) return false;
        for (size_t i = 0; i < files.size(); ++i)
            if (!files[i].unpack(root, payload[i])) return false;
        return true;
    }

    ~Session() {
        for (auto &file : files) file.clean();
        if (ownStyles) RemoveDirectoryW(styles.c_str());
        if (ownPlatforms) RemoveDirectoryW(platforms.c_str());
        if (ownRoot) RemoveDirectoryW(root.c_str());
    }
};

DWORD run() {
    if (!SetDefaultDllDirectories(LOAD_LIBRARY_SEARCH_SYSTEM32) || !SetDllDirectoryW(L"")) return 1;
    wchar_t self[32768]{}, system[32768]{};
    DWORD n = GetModuleFileNameW(nullptr, self, 32768);
    DWORD m = GetSystemDirectoryW(system, 32768);
    if (!n || n >= 32768 || !m || m >= 32768 || !SetEnvironmentVariableW(L"PATH", system)) return 1;
    wchar_t *name = wcsrchr(self, L'\\');
    if (!name) return 1;
    name[1] = 0;
    Session session;
    if (!session.prepare()) return 1;
    std::wstring exe = session.root + L"\\Safeparts.exe";
    STARTUPINFOW startup{};
    startup.cb = sizeof startup;
    PROCESS_INFORMATION process{};
    if (!CreateProcessW(exe.c_str(), nullptr, nullptr, nullptr, FALSE, 0, nullptr, self, &startup, &process))
        return 1;
    CloseHandle(process.hThread);
    DWORD code = 1;
    if (WaitForSingleObject(process.hProcess, INFINITE) == WAIT_OBJECT_0)
        GetExitCodeProcess(process.hProcess, &code);
    CloseHandle(process.hProcess);
    return code;
}
}

int WINAPI wWinMain(HINSTANCE, HINSTANCE, PWSTR, int) {
    DWORD status = 1;
    try { status = run(); } catch (...) {}
    if (status)
        MessageBoxW(nullptr, L"Safeparts could not start or closed unexpectedly. Check that your local Temp folder is writable and has enough free space, then try again.",
                    L"Safeparts Portable", MB_OK | MB_ICONERROR);
    return static_cast<int>(status);
}
