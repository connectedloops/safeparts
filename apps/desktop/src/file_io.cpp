#include "file_io.h"

#include <algorithm>
#include <utility>

#ifdef Q_OS_WIN
#include <QDir>
#include <QScopeGuard>
#include <QStringTokenizer>

#include <string>

#include <windows.h>
#include <aclapi.h>
#else
#include <QFile>

#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>
#endif

namespace {
#ifdef Q_OS_WIN
// Accept ordinary absolute drive and UNC paths, not alternate streams or device namespaces.
std::wstring nativeFilePath(const QString &path) {
    const QString name = QDir::toNativeSeparators(path);
    const bool unc = name.startsWith(u"\\\\");
    if (!unc && (name.size() < 3 || !name[0].isLetter() || name[0].unicode() > 127
                 || name[1] != u':' || name[2] != u'\\'))
        return {};

    int count = 0;
    for (QStringView part : QStringView(name).sliced(unc ? 2 : 3).tokenize(u'\\')) {
        ++count;
        if (part.isEmpty() || part.endsWith(u'.') || part.endsWith(u' ') || part.contains(u':')
            || part.contains(u'\0') || part.contains(u'?'))
            return {};
        if (unc && count == 2 && (part.compare(u"pipe", Qt::CaseInsensitive) == 0
                                  || part.compare(u"ipc$", Qt::CaseInsensitive) == 0
                                  || part.compare(u"mailslot", Qt::CaseInsensitive) == 0))
            return {};
        // DOS device aliases also match with extensions, spaces before the dot and superscripts.
        const auto dot = part.indexOf(u'.');
        const QStringView stem = part.left(dot).trimmed();
        if (stem.compare(u"con", Qt::CaseInsensitive) == 0
            || stem.compare(u"prn", Qt::CaseInsensitive) == 0
            || stem.compare(u"aux", Qt::CaseInsensitive) == 0
            || stem.compare(u"nul", Qt::CaseInsensitive) == 0
            || stem.compare(u"conin$", Qt::CaseInsensitive) == 0
            || stem.compare(u"conout$", Qt::CaseInsensitive) == 0
            || (stem.size() == 4 && QStringView(u"0123456789\u00b9\u00b2\u00b3").contains(stem.back())
                && (stem.left(3).compare(u"com", Qt::CaseInsensitive) == 0
                    || stem.left(3).compare(u"lpt", Qt::CaseInsensitive) == 0)))
            return {};
    }
    if (unc && count < 3)
        return {};
    return unc ? L"\\\\?\\UNC\\" + name.sliced(2).toStdWString() : L"\\\\?\\" + name.toStdWString();
}

constexpr DWORD kOwnerReadWrite = FILE_GENERIC_READ | FILE_GENERIC_WRITE;

// Expand 8.3 components (common in TEMP) without substituting the handle's resolved destination.
std::wstring longDirectoryName(const std::wstring &path) {
    const DWORD capacity = GetLongPathNameW(path.c_str(), nullptr, 0);
    if (!capacity)
        return {};
    std::wstring name(capacity, L'\0');
    const DWORD size = GetLongPathNameW(path.c_str(), name.data(), capacity);
    if (!size || size >= capacity)
        return {};
    name.resize(size);
    if (name.back() == L'\\')
        name.pop_back();
    return name;
}

bool matchesExportPath(HANDLE handle, const std::wstring &expected) {
    DWORD flags = 0;
    if (!GetVolumeInformationByHandleW(handle, nullptr, 0, nullptr, nullptr, &flags, nullptr, 0)
        || !(flags & FILE_PERSISTENT_ACLS))
        return false;
    // Allow a trailing separator on a drive or UNC share root, but no longer resolved path.
    std::wstring resolved(expected.size() + 2, L'\0');
    const DWORD size = GetFinalPathNameByHandleW(handle, resolved.data(), static_cast<DWORD>(resolved.size()),
                                                 FILE_NAME_NORMALIZED | VOLUME_NAME_DOS);
    if (!size || size >= resolved.size())
        return false;
    resolved.resize(size);
    if (resolved.back() == L'\\')
        resolved.pop_back();
    return CompareStringOrdinal(resolved.c_str(), -1, expected.c_str(), -1, TRUE) == CSTR_EQUAL;
}

bool privateFile(HANDLE file, PSID user) {
    PSID owner = nullptr;
    PACL acl = nullptr;
    PSECURITY_DESCRIPTOR descriptor = nullptr;
    if (GetSecurityInfo(file, SE_FILE_OBJECT, OWNER_SECURITY_INFORMATION | DACL_SECURITY_INFORMATION,
                        &owner, nullptr, &acl, nullptr, &descriptor) != ERROR_SUCCESS)
        return false;
    const auto cleanup = qScopeGuard([descriptor] { LocalFree(descriptor); });
    SECURITY_DESCRIPTOR_CONTROL control = 0;
    DWORD revision = 0;
    void *entry = nullptr;
    if (!owner || !EqualSid(owner, user) || !acl || !IsValidAcl(acl) || acl->AceCount != 1
        || !GetSecurityDescriptorControl(descriptor, &control, &revision)
        || !(control & SE_DACL_PRESENT) || !(control & SE_DACL_PROTECTED) || !GetAce(acl, 0, &entry))
        return false;
    auto *allow = static_cast<ACCESS_ALLOWED_ACE *>(entry);
    return allow->Header.AceType == ACCESS_ALLOWED_ACE_TYPE && allow->Header.AceFlags == 0
           && (allow->Mask & kOwnerReadWrite) == kOwnerReadWrite && EqualSid(&allow->SidStart, user);
}

class DirectFileDevice final : public FileDevice {
public:
    explicit DirectFileDevice(const QString &path) : path_(nativeFilePath(path)) {}
    ~DirectFileDevice() override {
        if (file_ != INVALID_HANDLE_VALUE)
            close();
    }

    bool openReadOnly() override { return open(nullptr); }
    bool openWriteTruncate() override {
        SE_TOKEN_USER token{};
        DWORD size = 0;
        if (!GetTokenInformation(GetCurrentProcessToken(), TokenUser, &token, sizeof(token), &size))
            return false;
        PSID user = token.User.Sid;
        alignas(DWORD) BYTE storage[sizeof(ACL) + sizeof(ACCESS_ALLOWED_ACE) + SECURITY_MAX_SID_SIZE]{};
        auto *acl = reinterpret_cast<ACL *>(storage);
        SECURITY_DESCRIPTOR descriptor{};
        if (!InitializeAcl(acl, sizeof(storage), ACL_REVISION)
            || !AddAccessAllowedAce(acl, ACL_REVISION, kOwnerReadWrite | DELETE, user)
            || !InitializeSecurityDescriptor(&descriptor, SECURITY_DESCRIPTOR_REVISION)
            || !SetSecurityDescriptorOwner(&descriptor, user, FALSE)
            || !SetSecurityDescriptorDacl(&descriptor, TRUE, acl, FALSE)
            || !SetSecurityDescriptorControl(&descriptor, SE_DACL_PROTECTED, SE_DACL_PROTECTED))
            return false;
        // Check the parent before OPEN_ALWAYS can create anything. Keep it open without delete sharing.
        const auto slash = path_.rfind(L'\\');
        if (slash == std::wstring::npos)
            return false;
        const auto directory = path_.substr(0, path_[slash - 1] == L':' ? slash + 1 : slash);
        const HANDLE parent = CreateFileW(directory.c_str(), FILE_READ_ATTRIBUTES,
                                          FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_EXISTING,
                                          FILE_FLAG_BACKUP_SEMANTICS | FILE_FLAG_OPEN_REPARSE_POINT
                                              | SECURITY_SQOS_PRESENT | SECURITY_IDENTIFICATION,
                                          nullptr);
        if (parent == INVALID_HANDLE_VALUE)
            return false;
        const auto closeParent = qScopeGuard([parent] { CloseHandle(parent); });
        BY_HANDLE_FILE_INFORMATION info{};
        if (GetFileType(parent) != FILE_TYPE_DISK || !GetFileInformationByHandle(parent, &info)
            || !(info.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY)
            || (info.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT))
            return false;
        const auto expected = longDirectoryName(directory);
        if (expected.empty() || !matchesExportPath(parent, expected))
            return false;

        // A different ancestor can still change. Verify the actual file before truncating either case.
        SECURITY_ATTRIBUTES attributes{sizeof(SECURITY_ATTRIBUTES), &descriptor, FALSE};
        return open(&attributes) && privateFile(file_, user)
               && matchesExportPath(file_, expected + path_.substr(slash)) && SetEndOfFile(file_);
    }
    qint64 read(char *data, qint64 maximum) override {
        DWORD count = 0;
        if (maximum < 0 || maximum > MAXDWORD
            || !ReadFile(file_, data, static_cast<DWORD>(maximum), &count, nullptr))
            return -1;
        return count;
    }
    qint64 write(const char *data, qint64 size) override {
        if (size == 0)
            return 0;
        DWORD count = 0;
        if (size < 0 || size > MAXDWORD
            || !WriteFile(file_, data, static_cast<DWORD>(size), &count, nullptr))
            return -1;
        return count;
    }
    bool flush() override { return FlushFileBuffers(file_); }
    bool close() override { return CloseHandle(std::exchange(file_, INVALID_HANDLE_VALUE)); }

private:
    bool open(SECURITY_ATTRIBUTES *creation) {
        if (path_.empty())
            return false;
        file_ = CreateFileW(path_.c_str(), creation ? GENERIC_WRITE | FILE_READ_ATTRIBUTES : GENERIC_READ,
                            creation ? 0 : FILE_SHARE_READ, creation, creation ? OPEN_ALWAYS : OPEN_EXISTING,
                            FILE_FLAG_OPEN_REPARSE_POINT | SECURITY_SQOS_PRESENT | SECURITY_IDENTIFICATION,
                            nullptr);
        BY_HANDLE_FILE_INFORMATION info{};
        return file_ != INVALID_HANDLE_VALUE && GetFileType(file_) == FILE_TYPE_DISK
               && GetFileInformationByHandle(file_, &info)
               && !(info.dwFileAttributes & (FILE_ATTRIBUTE_DIRECTORY | FILE_ATTRIBUTE_DEVICE
                                             | FILE_ATTRIBUTE_REPARSE_POINT))
               && (!creation || info.nNumberOfLinks == 1);
    }

    const std::wstring path_;
    HANDLE file_ = INVALID_HANDLE_VALUE;
};
#else
class DirectFileDevice final : public FileDevice {
public:
    explicit DirectFileDevice(QString path) : file_(std::move(path)) {}
    bool openReadOnly() override { return file_.open(QIODevice::ReadOnly); }
    bool openWriteTruncate() override {
        const QByteArray path = QFile::encodeName(file_.fileName());
        if (path.contains('\0'))
            return false;
        // Creation mode does not protect an existing file. Check the same descriptor we truncate.
        constexpr int flags = O_WRONLY | O_CREAT | O_CLOEXEC | O_NOFOLLOW | O_NONBLOCK | O_NOCTTY;
        const int fd = ::open(path.constData(), flags, 0600);
        if (fd < 0)
            return false;
        struct stat info {};
        if (::fstat(fd, &info) != 0 || !S_ISREG(info.st_mode) || info.st_nlink != 1
            || info.st_uid != ::geteuid() || (info.st_mode & 07777) != 0600
            || !file_.open(fd, QIODevice::WriteOnly, QFileDevice::AutoCloseHandle)) {
            ::close(fd);
            return false;
        }
        return ::ftruncate(fd, 0) == 0;
    }
    qint64 read(char *data, qint64 maximum) override { return file_.read(data, maximum); }
    qint64 write(const char *data, qint64 size) override { return file_.write(data, size); }
    bool flush() override { return file_.flush(); }
    bool close() override {
        file_.close();
        return file_.error() == QFileDevice::NoError;
    }

private:
    QFile file_;
};
#endif

constexpr qsizetype kChunkBytes = 64 * 1024;
} // namespace

FileIo::FileIo(DeviceFactory factory) : factory_(std::move(factory)) {
    if (!factory_)
        factory_ = [](const QString &path) { return std::make_unique<DirectFileDevice>(path); };
}

FileIo::ReadResult FileIo::readBounded(const QString &path, qsizetype inclusiveMaximum) const {
    auto device = factory_(path);
    if (!device || !device->openReadOnly())
        return {Status::OpenFailed, {}};

    const qsizetype observedMaximum = inclusiveMaximum + 1;
    QByteArray bytes(observedMaximum, Qt::Uninitialized);
    qsizetype observedBytes = 0;
    while (observedBytes < observedMaximum) {
        const qsizetype request = std::min(kChunkBytes, observedMaximum - observedBytes);
        const qint64 count = device->read(bytes.data() + observedBytes, request);
        if (count < 0 || count > request) {
            bytes.fill(0);
            device->close();
            return {Status::ReadFailed, {}};
        }
        if (count == 0)
            break;
        observedBytes += static_cast<qsizetype>(count);
    }
    const bool closed = device->close();
    if (!closed) {
        bytes.fill(0);
        return {Status::ReadFailed, {}};
    }
    if (observedBytes > inclusiveMaximum) {
        bytes.fill(0);
        return {Status::TooLarge, {}};
    }
    bytes.resize(observedBytes);
    return {Status::Ok, SecureByteBuffer::take(std::move(bytes))};
}

FileIo::Status FileIo::writeDirect(const QString &path, const SecureByteBuffer &bytes) const {
    auto device = factory_(path);
    if (!device || !device->openWriteTruncate())
        return Status::OpenFailed;
    const qint64 count = device->write(bytes.data(), bytes.size());
    if (count != bytes.size()) {
        device->close();
        return Status::WriteFailed;
    }
    if (!device->flush()) {
        device->close();
        return Status::FlushFailed;
    }
    if (!device->close())
        return Status::CloseFailed;
    return Status::Ok;
}
