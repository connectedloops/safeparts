#include "clipboard.h"

#include <QScopeGuard>
#include <qt_windows.h>

#include <algorithm>
#include <cstring>
#include <cwchar>
#include <utility>

namespace {
using Status = ClipboardRead::Status;
constexpr qsizetype kMaximumBytes = 16 * 1'048'576;

// CF_UNICODETEXT ends at the first NUL. Never offer other apps a truncated prefix.
UINT exactFormat() {
    return RegisterClipboardFormatW(L"Safeparts.UTF8.v1");
}

ClipboardRead readExact(const char *data, SIZE_T size, qsizetype maximumBytes) {
    // GlobalSize includes allocator padding. The prefix is a little-endian byte count.
    quint32 length = 0;
    if (size < sizeof(length))
        return {Status::InvalidUtf8, {}};
    std::memcpy(&length, data, sizeof(length));
    if (length > size - sizeof(length))
        return {Status::InvalidUtf8, {}};
    if (length > static_cast<SIZE_T>(maximumBytes))
        return {Status::TooLarge, {}};
    const QByteArrayView bytes(data + sizeof(length), static_cast<qsizetype>(length));
    if (!bytes.isValidUtf8())
        return {Status::InvalidUtf8, {}};
    return {Status::Ok, bytes.toByteArray()};
}

ClipboardRead readUnicode(const wchar_t *text, SIZE_T size, qsizetype maximumBytes) {
    // Every UTF-16 code unit needs at least one UTF-8 byte. Bound even the terminator scan.
    const SIZE_T units = size / sizeof(wchar_t);
    const SIZE_T bound = static_cast<SIZE_T>(maximumBytes) + 1;
    const auto *end = std::wmemchr(text, L'\0', std::min(units, bound));
    if (!end)
        return {units >= bound ? Status::TooLarge : Status::InvalidUtf8, {}};
    if (end == text)
        return {Status::Ok, {}};
    const int length = static_cast<int>(end - text);
    const int count = WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, text, length,
                                         nullptr, 0, nullptr, nullptr);
    if (!count)
        return {Status::InvalidUtf8, {}};
    if (count > maximumBytes)
        return {Status::TooLarge, {}};
    QByteArray bytes(count, Qt::Uninitialized);
    if (WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, text, length, bytes.data(), count,
                            nullptr, nullptr) != count)
        return {Status::InvalidUtf8, {}};
    return {Status::Ok, std::move(bytes)};
}
} // namespace

ClipboardRead readClipboardUtf8(qsizetype maximumBytes) {
    if (maximumBytes < 0 || !OpenClipboard(nullptr))
        return {};
    const auto close = qScopeGuard([] { CloseClipboard(); });
    UINT format = CF_UNICODETEXT;
    if (!IsClipboardFormatAvailable(format)) {
        format = exactFormat();
        if (!format)
            return {};
        if (!IsClipboardFormatAvailable(format))
            return {Status::Empty, {}};
    }
    // Windows may materialize foreign or delayed data before GlobalSize is available.
    // Only our subsequent scan, conversion and Qt allocation are bounded here.
    const auto memory = static_cast<HGLOBAL>(GetClipboardData(format));
    if (!memory)
        return {};
    const SIZE_T size = GlobalSize(memory);
    const void *data = GlobalLock(memory);
    if (!data)
        return {};
    const auto unlock = qScopeGuard([memory] { GlobalUnlock(memory); });
    maximumBytes = std::min(maximumBytes, kMaximumBytes);
    return format == CF_UNICODETEXT
        ? readUnicode(static_cast<const wchar_t *>(data), size, maximumBytes)
        : readExact(static_cast<const char *>(data), size, maximumBytes);
}

bool writeClipboardUtf8(QByteArrayView bytes) {
    if (bytes.size() > kMaximumBytes || !bytes.isValidUtf8())
        return false;
    const bool exact = bytes.contains('\0');
    const UINT format = exact ? exactFormat() : CF_UNICODETEXT;
    if (!format)
        return false;
    const int length = static_cast<int>(bytes.size());
    int units = 0;
    if (!exact && length) {
        units = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, bytes.data(), length, nullptr, 0);
        if (!units)
            return false;
    }
    const SIZE_T size = exact ? sizeof(quint32) + static_cast<SIZE_T>(length)
                              : sizeof(wchar_t) * (static_cast<SIZE_T>(units) + 1);
    HGLOBAL memory = GlobalAlloc(GMEM_MOVEABLE | GMEM_ZEROINIT, size);
    if (!memory)
        return false;
    const auto discard = qScopeGuard([&] {
        if (memory) {
            if (void *data = GlobalLock(memory)) {
                SecureZeroMemory(data, size);
                GlobalUnlock(memory);
            }
            GlobalFree(memory);
        }
    });
    {
        void *data = GlobalLock(memory);
        if (!data)
            return false;
        const auto unlock = qScopeGuard([memory] { GlobalUnlock(memory); });
        if (exact) {
            const auto count = static_cast<quint32>(length);
            std::memcpy(data, &count, sizeof(count));
            std::memcpy(static_cast<char *>(data) + sizeof(count), bytes.data(), count);
        } else if (length && MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, bytes.data(),
                                                 length, static_cast<wchar_t *>(data), units) != units) {
            return false;
        }
    }

    // EmptyClipboard requires an owner, even if the worker finished after focus moved away.
    HWND owner = GetActiveWindow();
    const bool temporary = !owner;
    if (temporary)
        owner = CreateWindowExW(0, L"STATIC", nullptr, 0, 0, 0, 0, 0, HWND_MESSAGE,
                                nullptr, nullptr, nullptr);
    const auto destroy = qScopeGuard([=] {
        if (temporary && owner)
            DestroyWindow(owner);
    });
    if (!owner || !OpenClipboard(owner))
        return false;
    if (EmptyClipboard() && SetClipboardData(format, memory))
        memory = nullptr; // Windows owns it, including after the window closes.
    return CloseClipboard() && !memory;
}
