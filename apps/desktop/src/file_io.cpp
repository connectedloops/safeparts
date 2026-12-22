#include "file_io.h"

#include <QFile>

#include <algorithm>
#include <utility>

#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>

namespace {
class DirectQFileDevice final : public FileDevice {
public:
    explicit DirectQFileDevice(QString path) : file_(std::move(path)) {}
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

constexpr qsizetype kChunkBytes = 64 * 1024;
} // namespace

FileIo::FileIo(DeviceFactory factory) : factory_(std::move(factory)) {
    if (!factory_)
        factory_ = [](const QString &path) { return std::make_unique<DirectQFileDevice>(path); };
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
