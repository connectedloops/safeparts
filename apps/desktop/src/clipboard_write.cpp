#include "clipboard.h"

#include <QApplication>
#include <QClipboard>
#include <QString>

bool writeClipboardUtf8(QByteArrayView bytes) {
    if (!bytes.isValidUtf8())
        return false;
    QApplication::clipboard()->setText(QString::fromUtf8(bytes), QClipboard::Clipboard);
    return true;
}
