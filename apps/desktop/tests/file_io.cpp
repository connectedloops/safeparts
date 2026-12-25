#include "file_io.h"

#include <QFile>
#include <QProcess>
#include <QTemporaryDir>
#include <QtTest>

#include <algorithm>
#include <atomic>
#include <memory>
#include <utility>

#ifdef Q_OS_WIN
#include <QDir>
#include <QScopeGuard>

#include <cstring>

#include <windows.h>
#include <aclapi.h>
#include <sddl.h>

static QByteArray fileSecurity(const std::wstring &path) {
    constexpr DWORD requested = OWNER_SECURITY_INFORMATION | DACL_SECURITY_INFORMATION;
    DWORD size = 0;
    GetFileSecurityW(path.c_str(), requested, nullptr, 0, &size);
    QByteArray descriptor(size, '\0');
    if (!size || !GetFileSecurityW(path.c_str(), requested, descriptor.data(), size, &size))
        return {};
    return descriptor;
}
#else
#include <sys/stat.h>
#include <unistd.h>

static void exportInChild(const QString &path, mode_t mask, FileIo::Status expected) {
    QProcess child;
    child.setChildProcessModifier([mask] { ::umask(mask); });
    child.start(QCoreApplication::applicationFilePath(), {QStringLiteral("--export"), path});
    QVERIFY(child.waitForFinished(5000));
    QCOMPARE(child.exitStatus(), QProcess::NormalExit);
    QCOMPARE(child.exitCode(), static_cast<int>(expected));
}
#endif

struct ReadTrace final {
    char *allocation = nullptr;
    int calls = 0;
    bool contiguous = true;
};

class ScriptedDevice final : public FileDevice {
public:
    QByteArray source;
    qsizetype position = 0;
    bool openRead = true;
    bool openWrite = true;
    bool flushResult = true;
    bool closeResult = true;
    qint64 forcedWrite = -2;
    qint64 failReadAfter = -1;
    qint64 maximumReadSize = -1;
    std::shared_ptr<ReadTrace> readTrace;
    bool growAfterFirstRead = false;
    bool grew = false;
    QByteArray written;

    bool openReadOnly() override { return openRead; }
    bool openWriteTruncate() override { return openWrite; }
    qint64 read(char *data, qint64 maximum) override {
        if (readTrace) {
            if (readTrace->allocation == nullptr)
                readTrace->allocation = data - position;
            readTrace->contiguous = readTrace->contiguous
                                    && data == readTrace->allocation + position;
            ++readTrace->calls;
        }
        if (failReadAfter >= 0 && position >= failReadAfter)
            return -1;
        const qsizetype permitted = maximumReadSize < 0
                                        ? static_cast<qsizetype>(maximum)
                                        : std::min(static_cast<qsizetype>(maximum),
                                                   static_cast<qsizetype>(maximumReadSize));
        const qsizetype count = std::min(permitted, source.size() - position);
        if (count <= 0)
            return 0;
        std::copy_n(source.constData() + position, count, data);
        position += count;
        if (growAfterFirstRead && !grew) {
            source.append('g');
            grew = true;
        }
        return count;
    }
    qint64 write(const char *data, qint64 size) override {
        if (forcedWrite != -2) {
            if (forcedWrite > 0)
                written.append(data, std::min(forcedWrite, size));
            return forcedWrite;
        }
        written.append(data, size);
        return size;
    }
    bool flush() override { return flushResult; }
    bool close() override { return closeResult; }
};

class WipeReset final {
public:
    ~WipeReset() { SecureByteBuffer::setWipeObserverForTests({}); }
};

class FileIoTest final : public QObject {
    Q_OBJECT

private slots:
    void bounded_actual_reads_cover_empty_at_and_above_limit() {
        for (qsizetype size : {qsizetype(0), qsizetype(4), qsizetype(5)}) {
            auto *script = new ScriptedDevice;
            script->source = QByteArray(size, 'x');
            FileIo io([script](const QString &) { return std::unique_ptr<FileDevice>(script); });
            const auto result = io.readBounded(QStringLiteral("ignored"), 4);
            QCOMPARE(result.status, size > 4 ? FileIo::Status::TooLarge : FileIo::Status::Ok);
            if (size <= 4)
                QCOMPARE(result.bytes.size(), size);
        }
    }

    void dynamic_growth_and_end_of_stream_are_bounded() {
        auto *growing = new ScriptedDevice;
        growing->source = QByteArray("abcd");
        growing->growAfterFirstRead = true;
        FileIo growingIo(
            [growing](const QString &) { return std::unique_ptr<FileDevice>(growing); });
        const auto rejected = growingIo.readBounded(QStringLiteral("growing"), 4);
        QCOMPARE(rejected.status, FileIo::Status::TooLarge);
        QVERIFY(rejected.bytes.isEmpty());

        auto trace = std::make_shared<ReadTrace>();
        auto *shrinking = new ScriptedDevice;
        shrinking->source = QByteArray("abc");
        shrinking->maximumReadSize = 1;
        shrinking->readTrace = trace;
        FileIo shrinkingIo(
            [shrinking](const QString &) { return std::unique_ptr<FileDevice>(shrinking); });
        const auto accepted = shrinkingIo.readBounded(QStringLiteral("shrinking"), 4);
        QCOMPARE(accepted.status, FileIo::Status::Ok);
        QCOMPARE(QByteArray(accepted.bytes.data(), accepted.bytes.size()), QByteArray("abc"));
        QVERIFY(trace->calls > 1);
        QVERIFY(trace->contiguous);
        QCOMPARE(accepted.bytes.data(), trace->allocation);
    }

    void successful_read_owner_wipes_on_final_release() {
        std::atomic<int> wipes{0};
        std::atomic<int> nonzero{0};
        WipeReset reset;
        SecureByteBuffer::setWipeObserverForTests([&](QByteArrayView bytes) {
            if (bytes.size() == 4)
                wipes.fetch_add(1, std::memory_order_release);
            if (std::any_of(bytes.begin(), bytes.end(), [](char byte) { return byte != '\0'; }))
                nonzero.fetch_add(1, std::memory_order_release);
        });
        {
            auto *reader = new ScriptedDevice;
            reader->source = QByteArray("mark");
            FileIo io([reader](const QString &) { return std::unique_ptr<FileDevice>(reader); });
            const auto result = io.readBounded(QStringLiteral("selected"), 4);
            QCOMPARE(result.status, FileIo::Status::Ok);
            QCOMPARE(QByteArray(result.bytes.data(), result.bytes.size()), QByteArray("mark"));
        }
        QCOMPARE(wipes.load(std::memory_order_acquire), 1);
        QCOMPARE(nonzero.load(std::memory_order_acquire), 0);
    }

    void read_and_write_failures_are_typed() {
        auto *reader = new ScriptedDevice;
        reader->source = QByteArray("abcd");
        reader->maximumReadSize = 2;
        reader->failReadAfter = 2;
        FileIo readIo([reader](const QString &) { return std::unique_ptr<FileDevice>(reader); });
        const auto readFailure = readIo.readBounded(QStringLiteral("ignored"), 4);
        QCOMPARE(readFailure.status, FileIo::Status::ReadFailed);
        QVERIFY(readFailure.bytes.isEmpty());

        for (qint64 result : {qint64(0), qint64(2), qint64(-1)}) {
            auto *writer = new ScriptedDevice;
            writer->forcedWrite = result;
            FileIo io([writer](const QString &) { return std::unique_ptr<FileDevice>(writer); });
            QCOMPARE(io.writeDirect(QStringLiteral("selected"),
                                    SecureByteBuffer::take(QByteArray("abcd"))),
                     FileIo::Status::WriteFailed);
        }
        auto *flush = new ScriptedDevice;
        flush->flushResult = false;
        FileIo flushIo([flush](const QString &) { return std::unique_ptr<FileDevice>(flush); });
        QCOMPARE(flushIo.writeDirect(QStringLiteral("selected"), SecureByteBuffer{}),
                 FileIo::Status::FlushFailed);
    }

    void open_and_close_failures_use_one_device_for_the_exact_path() {
        for (const bool read : {true, false}) {
            int factoryCalls = 0;
            QString observedPath;
            auto *device = new ScriptedDevice;
            device->openRead = !read;
            device->openWrite = read;
            FileIo io([&](const QString &path) {
                ++factoryCalls;
                observedPath = path;
                return std::unique_ptr<FileDevice>(device);
            });
            const auto status = read
                                    ? io.readBounded(QStringLiteral("chosen/input"), 4).status
                                    : io.writeDirect(QStringLiteral("chosen/output"), SecureByteBuffer{});
            QCOMPARE(status, FileIo::Status::OpenFailed);
            QCOMPARE(factoryCalls, 1);
            QCOMPARE(observedPath,
                     read ? QStringLiteral("chosen/input") : QStringLiteral("chosen/output"));
        }

        auto *reader = new ScriptedDevice;
        reader->source = QByteArray("abc");
        reader->closeResult = false;
        FileIo readIo([reader](const QString &) { return std::unique_ptr<FileDevice>(reader); });
        const auto closeFailure = readIo.readBounded(QStringLiteral("chosen"), 4);
        QCOMPARE(closeFailure.status, FileIo::Status::ReadFailed);
        QVERIFY(closeFailure.bytes.isEmpty());

        auto *writer = new ScriptedDevice;
        writer->closeResult = false;
        FileIo writeIo([writer](const QString &) { return std::unique_ptr<FileDevice>(writer); });
        QCOMPARE(writeIo.writeDirect(QStringLiteral("chosen"), SecureByteBuffer{}),
                 FileIo::Status::CloseFailed);
    }

#ifdef Q_OS_WIN
    void exports_have_one_protected_user_grant() {
        QTemporaryDir directory;
        QVERIFY(directory.isValid());
        const QString path = directory.filePath(QStringLiteral("export.bin"));
        const auto name = QDir::toNativeSeparators(path).toStdWString();
        FileIo io;
        QCOMPARE(io.writeDirect(path, SecureByteBuffer::take(QByteArray("original"))), FileIo::Status::Ok);
        auto descriptor = fileSecurity(name);
        QVERIFY(!descriptor.isEmpty());
        SE_TOKEN_USER token{};
        DWORD size = 0;
        QVERIFY(GetTokenInformation(GetCurrentProcessToken(), TokenUser, &token, sizeof(token), &size));
        BOOL defaulted = FALSE;
        PSID owner = nullptr;
        QVERIFY(GetSecurityDescriptorOwner(descriptor.data(), &owner, &defaulted));
        QVERIFY(owner && EqualSid(owner, token.User.Sid));
        SECURITY_DESCRIPTOR_CONTROL control = 0;
        DWORD revision = 0;
        QVERIFY(GetSecurityDescriptorControl(descriptor.data(), &control, &revision));
        QVERIFY(control & SE_DACL_PROTECTED);
        BOOL present = FALSE;
        PACL acl = nullptr;
        QVERIFY(GetSecurityDescriptorDacl(descriptor.data(), &present, &acl, &defaulted));
        QVERIFY(present && acl && acl->AceCount == 1);
        void *entry = nullptr;
        QVERIFY(GetAce(acl, 0, &entry));
        auto *allow = static_cast<ACCESS_ALLOWED_ACE *>(entry);
        QVERIFY(allow->Header.AceType == ACCESS_ALLOWED_ACE_TYPE && allow->Header.AceFlags == 0);
        QVERIFY(EqualSid(&allow->SidStart, owner));
        QVERIFY((allow->Mask & FILE_GENERIC_READ) == FILE_GENERIC_READ);
        QVERIFY((allow->Mask & FILE_GENERIC_WRITE) == FILE_GENERIC_WRITE);

        QCOMPARE(io.writeDirect(path, SecureByteBuffer::take(QByteArray("new"))), FileIo::Status::Ok);
        QCOMPARE(fileSecurity(name), descriptor);
        QFile output(path);
        QVERIFY(output.open(QIODevice::ReadOnly));
        QCOMPARE(output.readAll(), QByteArray("new"));
    }

    void exports_reject_unsafe_acl_without_repair_or_truncation_data() {
        QTest::addColumn<bool>("allowInheritance");
        QTest::newRow("protected-world-access") << false;
        QTest::newRow("unprotected-owner-grant") << true;
    }

    void exports_reject_unsafe_acl_without_repair_or_truncation() {
        QFETCH(bool, allowInheritance);
        QTemporaryDir directory;
        QVERIFY(directory.isValid());
        const QString path = directory.filePath(QStringLiteral("existing.bin"));
        auto name = QDir::toNativeSeparators(path).toStdWString();
        FileIo io;
        QCOMPARE(io.writeDirect(path, SecureByteBuffer::take(QByteArray("original"))), FileIo::Status::Ok);
        auto original = fileSecurity(name);
        QVERIFY(!original.isEmpty());
        PSECURITY_DESCRIPTOR world = nullptr;
        QVERIFY(ConvertStringSecurityDescriptorToSecurityDescriptorW(
            L"D:P(A;;FA;;;WD)", SDDL_REVISION_1, &world, nullptr));
        const auto cleanup = qScopeGuard([world] { LocalFree(world); });
        BOOL present = FALSE, defaulted = FALSE;
        PACL acl = nullptr;
        QVERIFY(GetSecurityDescriptorDacl(allowInheritance ? original.data() : world,
                                          &present, &acl, &defaulted));
        QVERIFY(present && acl);
        if (allowInheritance) {
            // Give the temporary parent a non-inheritable grant so only the file's protection changes.
            auto parent = QDir::toNativeSeparators(directory.path()).toStdWString();
            void *entry = nullptr;
            QVERIFY(GetAce(acl, 0, &entry));
            auto *grant = static_cast<ACCESS_ALLOWED_ACE *>(entry);
            const DWORD mask = std::exchange(grant->Mask, FILE_ALL_ACCESS);
            QCOMPARE(SetNamedSecurityInfoW(parent.data(), SE_FILE_OBJECT,
                                           DACL_SECURITY_INFORMATION | PROTECTED_DACL_SECURITY_INFORMATION,
                                           nullptr, nullptr, acl, nullptr), DWORD(ERROR_SUCCESS));
            grant->Mask = mask;
        }
        const DWORD protection = allowInheritance ? UNPROTECTED_DACL_SECURITY_INFORMATION
                                                  : PROTECTED_DACL_SECURITY_INFORMATION;
        QCOMPARE(SetNamedSecurityInfoW(name.data(), SE_FILE_OBJECT, DACL_SECURITY_INFORMATION | protection,
                                       nullptr, nullptr, acl, nullptr), DWORD(ERROR_SUCCESS));
        auto before = fileSecurity(name);
        QVERIFY(!before.isEmpty());
        QVERIFY(before != original);
        if (allowInheritance) {
            SECURITY_DESCRIPTOR_CONTROL control = 0;
            DWORD revision = 0;
            QVERIFY(GetSecurityDescriptorControl(before.data(), &control, &revision));
            QVERIFY(!(control & SE_DACL_PROTECTED));
            PACL actual = nullptr;
            QVERIFY(GetSecurityDescriptorDacl(before.data(), &present, &actual, &defaulted));
            QVERIFY(present && actual && actual->AceCount == 1);
            void *expectedGrant = nullptr, *actualGrant = nullptr;
            QVERIFY(GetAce(acl, 0, &expectedGrant) && GetAce(actual, 0, &actualGrant));
            const auto size = static_cast<ACE_HEADER *>(expectedGrant)->AceSize;
            QCOMPARE(static_cast<ACE_HEADER *>(actualGrant)->AceSize, size);
            QCOMPARE(std::memcmp(expectedGrant, actualGrant, size), 0);
        }
        QCOMPARE(io.writeDirect(path, SecureByteBuffer{}), FileIo::Status::OpenFailed);
        QCOMPARE(fileSecurity(name), before);
        QFile output(path);
        QVERIFY(output.open(QIODevice::ReadOnly));
        QCOMPARE(output.readAll(), QByteArray("original"));
    }

    void exports_reject_hard_links() {
        QTemporaryDir directory;
        QVERIFY(directory.isValid());
        const QString target = directory.filePath(QStringLiteral("target"));
        const QString link = directory.filePath(QStringLiteral("link"));
        FileIo io;
        QCOMPARE(io.writeDirect(target, SecureByteBuffer::take(QByteArray("original"))), FileIo::Status::Ok);
        QVERIFY(CreateHardLinkW(QDir::toNativeSeparators(link).toStdWString().c_str(),
                                QDir::toNativeSeparators(target).toStdWString().c_str(), nullptr));
        QCOMPARE(io.writeDirect(link, SecureByteBuffer{}), FileIo::Status::OpenFailed);
        QCOMPARE(io.writeDirect(target, SecureByteBuffer{}), FileIo::Status::OpenFailed);
        QFile output(target);
        QVERIFY(output.open(QIODevice::ReadOnly));
        QCOMPARE(output.readAll(), QByteArray("original"));
    }

    void files_reject_final_reparse_points() {
        QTemporaryDir directory;
        QVERIFY(directory.isValid());
        const QString target = directory.filePath(QStringLiteral("target"));
        const QString link = directory.filePath(QStringLiteral("link"));
        FileIo io;
        QCOMPARE(io.writeDirect(target, SecureByteBuffer::take(QByteArray("original"))), FileIo::Status::Ok);
        const auto name = QDir::toNativeSeparators(link).toStdWString();
        const auto source = QDir::toNativeSeparators(target).toStdWString();
        if (!CreateSymbolicLinkW(name.c_str(), source.c_str(), SYMBOLIC_LINK_FLAG_ALLOW_UNPRIVILEGED_CREATE)) {
            if (GetLastError() == ERROR_PRIVILEGE_NOT_HELD)
                QSKIP("Creating a test symlink requires Developer Mode or symlink privilege");
            QFAIL("Could not create a file symlink");
        }
        QCOMPARE(io.readBounded(link, 8).status, FileIo::Status::OpenFailed);
        QCOMPARE(io.writeDirect(link, SecureByteBuffer{}), FileIo::Status::OpenFailed);
        QFile output(target);
        QVERIFY(output.open(QIODevice::ReadOnly));
        QCOMPARE(output.readAll(), QByteArray("original"));
    }

    void exports_reject_redirected_directories_before_creation_or_overwrite_data() {
        QTest::addColumn<bool>("junction");
        QTest::newRow("junction") << true;
        QTest::newRow("symbolic-link") << false;
    }

    void exports_reject_redirected_directories_before_creation_or_overwrite() {
        QFETCH(bool, junction);
        QTemporaryDir directory;
        QVERIFY(directory.isValid());
        const QString target = directory.filePath(QStringLiteral("real"));
        const QString link = directory.filePath(QStringLiteral("alias"));
        QVERIFY(QDir().mkpath(target + QStringLiteral("/nested")));
        const QString existing = QStringLiteral("/nested/existing");
        FileIo io;
        QCOMPARE(io.writeDirect(target + existing, SecureByteBuffer::take(QByteArray("original"))),
                 FileIo::Status::Ok);
        const auto name = QDir::toNativeSeparators(link).toStdWString();
        const auto source = QDir::toNativeSeparators(target).toStdWString();
        if (junction) {
            // Exercise redirected exports even without Developer Mode or symlink privilege.
            // Use fixed relative names so the shell never interprets a temporary path.
            wchar_t system[MAX_PATH]{};
            const UINT length = GetSystemDirectoryW(system, MAX_PATH);
            QVERIFY(length && length < MAX_PATH);
            QProcess command;
            command.setWorkingDirectory(directory.path());
            command.start(QString::fromWCharArray(system) + QStringLiteral("/cmd.exe"),
                          {QStringLiteral("/d"), QStringLiteral("/c"), QStringLiteral("mklink"),
                           QStringLiteral("/J"), QStringLiteral("alias"), QStringLiteral("real")});
            QVERIFY(command.waitForFinished(10000));
            QCOMPARE(command.exitStatus(), QProcess::NormalExit);
            QCOMPARE(command.exitCode(), 0);
        } else if (!CreateSymbolicLinkW(name.c_str(), source.c_str(), SYMBOLIC_LINK_FLAG_DIRECTORY
                                                                     | SYMBOLIC_LINK_FLAG_ALLOW_UNPRIVILEGED_CREATE)) {
            if (GetLastError() == ERROR_PRIVILEGE_NOT_HELD)
                QSKIP("Creating a test symlink requires Developer Mode or symlink privilege");
            QFAIL("Could not create a directory symlink");
        }
        const auto removeLink = qScopeGuard([&] { RemoveDirectoryW(name.c_str()); });
        QVERIFY(QFile::exists(link + existing));
        QCOMPARE(io.writeDirect(link + existing, SecureByteBuffer{}), FileIo::Status::OpenFailed);
        for (const auto &suffix : {QStringLiteral("/new"), QStringLiteral("/nested/new")}) {
            QCOMPARE(io.writeDirect(link + suffix, SecureByteBuffer{}), FileIo::Status::OpenFailed);
            QVERIFY(!QFile::exists(target + suffix));
        }
        QFile output(target + existing);
        QVERIFY(output.open(QIODevice::ReadOnly));
        QCOMPARE(output.readAll(), QByteArray("original"));
    }

    void files_reject_streams_devices_and_ambiguous_names() {
        QTemporaryDir directory;
        QVERIFY(directory.isValid());
        const QString path = directory.filePath(QStringLiteral("target"));
        FileIo io;
        QCOMPARE(io.writeDirect(path, SecureByteBuffer::take(QByteArray("original"))), FileIo::Status::Ok);
        const QStringList rejected = {
            path + QStringLiteral(":stream"), path + QStringLiteral("::$DATA"),
            path + QStringLiteral("\0suffix"), path + QStringLiteral("."), path + QStringLiteral(" "),
            QStringLiteral("\\\\.\\") + path, QStringLiteral("\\\\?\\") + path,
            directory.filePath(QStringLiteral("NuL.txt")), directory.filePath(QStringLiteral("LPT\u00b9")),
            directory.path(),
        };
        for (const auto &name : rejected) {
            QCOMPARE(io.writeDirect(name, SecureByteBuffer{}), FileIo::Status::OpenFailed);
            QCOMPARE(io.readBounded(name, 8).status, FileIo::Status::OpenFailed);
        }
        QFile output(path);
        QVERIFY(output.open(QIODevice::ReadOnly));
        QCOMPARE(output.readAll(), QByteArray("original"));
    }
#else
    void exports_are_private_regardless_of_umask_data() {
        QTest::addColumn<int>("mask");
        QTest::newRow("000") << 0000;
        QTest::newRow("022") << 0022;
        QTest::newRow("077") << 0077;
    }

    void exports_are_private_regardless_of_umask() {
        QFETCH(int, mask);
        QTemporaryDir directory;
        QVERIFY(directory.isValid());
        const QString path = directory.filePath(QStringLiteral("export.bin"));
        exportInChild(path, mask, FileIo::Status::Ok);
        struct stat info {};
        QCOMPARE(::stat(QFile::encodeName(path).constData(), &info), 0);
        QCOMPARE(info.st_mode & 07777, 0600);
        QFile output(path);
        QVERIFY(output.open(QIODevice::ReadOnly));
        QCOMPARE(output.readAll(), QByteArray("test"));
    }

    void existing_exports_require_private_permissions_data() {
        exports_are_private_regardless_of_umask_data();
    }

    void existing_exports_require_private_permissions() {
        QFETCH(int, mask);
        QTemporaryDir directory;
        QVERIFY(directory.isValid());
        const QString path = directory.filePath(QStringLiteral("existing.bin"));
        QFile output(path);
        QVERIFY(output.open(QIODevice::ReadWrite));
        QCOMPARE(output.write("original"), 8);
        QVERIFY(output.flush());
        for (int mode : {0666, 0644, 0600}) {
            QCOMPARE(::fchmod(output.handle(), mode), 0);
            const bool allowed = mode == 0600;
            exportInChild(path, mask, allowed ? FileIo::Status::Ok : FileIo::Status::OpenFailed);
            struct stat info {};
            QCOMPARE(::fstat(output.handle(), &info), 0);
            QCOMPARE(info.st_mode & 07777, mode);
            QVERIFY(output.seek(0));
            QCOMPARE(output.readAll(), allowed ? QByteArray("test") : QByteArray("original"));
        }
    }

    void exports_reject_linked_destinations() {
        QTemporaryDir directory;
        QVERIFY(directory.isValid());
        QFile target(directory.filePath(QStringLiteral("target")));
        QVERIFY(target.open(QIODevice::ReadWrite));
        QCOMPARE(::fchmod(target.handle(), 0600), 0);
        QCOMPARE(target.write("original"), 8);
        QVERIFY(target.flush());
        const QByteArray name = QFile::encodeName(target.fileName());
        const QString link = directory.filePath(QStringLiteral("link"));
        const QByteArray alias = QFile::encodeName(link);
        QCOMPARE(::symlink(name.constData(), alias.constData()), 0);
        exportInChild(link, 0, FileIo::Status::OpenFailed);
        QVERIFY(QFile::remove(link));
        QCOMPARE(::link(name.constData(), alias.constData()), 0);
        exportInChild(link, 0, FileIo::Status::OpenFailed);
        QVERIFY(target.seek(0));
        QCOMPARE(target.readAll(), QByteArray("original"));
    }

    void exports_reject_fifo_without_waiting_for_a_reader() {
        QTemporaryDir directory;
        QVERIFY(directory.isValid());
        const QString path = directory.filePath(QStringLiteral("fifo"));
        QCOMPARE(::mkfifo(QFile::encodeName(path).constData(), 0600), 0);
        exportInChild(path, 0, FileIo::Status::OpenFailed);
    }
#endif

    void production_adapter_reads_and_writes_exact_selected_path() {
        QTemporaryDir directory;
        QVERIFY(directory.isValid());
        const QString path = directory.filePath(QStringLiteral("exact-\u2603-\U0001f512.bin"));
        const QByteArray expected("\0\xff\r\n", 4);
        FileIo io;
        QCOMPARE(io.writeDirect(path, SecureByteBuffer::take(QByteArray(expected))), FileIo::Status::Ok);
        const auto overLimit = io.readBounded(path, expected.size() - 1);
        QCOMPARE(overLimit.status, FileIo::Status::TooLarge);
        QVERIFY(overLimit.bytes.isEmpty());
        const auto read = io.readBounded(path, expected.size());
        QCOMPARE(read.status, FileIo::Status::Ok);
        QCOMPARE(QByteArray(read.bytes.data(), read.bytes.size()), expected);
        QCOMPARE(io.writeDirect(path, SecureByteBuffer{}), FileIo::Status::Ok);
        QCOMPARE(QFile(path).size(), 0);
    }
};

int main(int argc, char **argv) {
    QCoreApplication app(argc, argv);
    if (argc == 3 && QByteArrayView(argv[1]) == "--export") {
        const auto status = FileIo().writeDirect(app.arguments().at(2),
                                                 SecureByteBuffer::take(QByteArray("test")));
        return static_cast<int>(status);
    }
    FileIoTest test;
    return QTest::qExec(&test, argc, argv);
}

#include "file_io.moc"
