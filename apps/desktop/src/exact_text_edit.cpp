#include "exact_text_edit.h"

#include "clipboard.h"

#include <QAction>
#include <QContextMenuEvent>
#include <QInputMethodEvent>
#include <QKeyEvent>
#include <QMenu>
#include <QMimeData>
#include <QSignalBlocker>
#include <QStringDecoder>
#include <QStringView>
#include <QTextCursor>

#include <algorithm>
#include <optional>

namespace {
constexpr qsizetype kMaximumPasteBytes = 16 * 1'048'576;

QString withLfLineEndings(QString text) {
    text.replace(QStringLiteral("\r\n"), QStringLiteral("\n"));
    text.replace(u'\r', u'\n');
    return text;
}

std::optional<qsizetype> utf8Length(QStringView text, qsizetype maximumBytes) {
    qsizetype bytes = 0;
    for (qsizetype index = 0; index < text.size(); ++index) {
        const char16_t value = text.at(index).unicode();
        qsizetype encoded = 0;
        if (QChar::isHighSurrogate(value)) {
            if (index + 1 >= text.size() || !QChar::isLowSurrogate(text.at(index + 1).unicode()))
                return std::nullopt;
            ++index;
            encoded = 4;
        } else if (QChar::isLowSurrogate(value)) {
            return std::nullopt;
        } else if (value < 0x80) {
            encoded = 1;
        } else if (value < 0x800) {
            encoded = 2;
        } else {
            encoded = 3;
        }
        if (bytes > maximumBytes - encoded)
            return maximumBytes + 1;
        bytes += encoded;
    }
    return bytes;
}
} // namespace

ExactTextEdit::ExactTextEdit(QWidget *parent, qsizetype maximumUtf8Bytes, bool masked,
                             bool normalizeLineEndings)
    : QPlainTextEdit(parent), maximumUtf8Bytes_(maximumUtf8Bytes), masked_(masked),
      normalizeLineEndings_(normalizeLineEndings) {
    Q_ASSERT(maximumUtf8Bytes_ > 0);
    setUndoRedoEnabled(false);
    setAcceptDrops(false);
    setTabChangesFocus(true);
}

ExactTextEdit::~ExactTextEdit() {
    exact_.fill(u'\0');
}

QByteArray ExactTextEdit::exactUtf8() const {
    return exact_.toUtf8();
}

qsizetype ExactTextEdit::exactUtf8Size() const {
    return exactUtf8Size_;
}

void ExactTextEdit::setSoftWrapLimit(qsizetype maximumUtf8Bytes) {
    softWrapLimit_ = maximumUtf8Bytes;
    setLineWrapMode(softWrapLimit_ > 0 && exactUtf8Size_ <= softWrapLimit_ ? WidgetWidth : NoWrap);
}

bool ExactTextEdit::setExactUtf8(QByteArrayView bytes, bool preserveLineEndings) {
    if (bytes.size() > maximumUtf8Bytes_)
        return false;
    QStringDecoder decoder(QStringDecoder::Utf8);
    QString text = decoder.decode(bytes);
    if (decoder.hasError())
        return false;
    if (normalizeLineEndings_ && !preserveLineEndings)
        text = withLfLineEndings(std::move(text));
    exact_.fill(u'\0');
    exact_ = std::move(text);
    exactUtf8Size_ = bytes.size();
    renderAt(exact_.size());
    emit exactTextChanged(Change::Replacement);
    return true;
}

void ExactTextEdit::clearExact() {
    if (exact_.isEmpty()) {
        QPlainTextEdit::clear();
        return;
    }
    exact_.fill(u'\0');
    exact_.clear();
    exactUtf8Size_ = 0;
    renderAt(0);
    emit exactTextChanged(Change::Replacement);
}

void ExactTextEdit::keyPressEvent(QKeyEvent *event) {
    if (event->matches(QKeySequence::Paste)) {
        pasteFromClipboard();
        event->accept();
        return;
    }
    if (event->matches(QKeySequence::Copy)) {
        if (!masked_)
            copySelection();
        event->accept();
        return;
    }
    if (event->matches(QKeySequence::Cut)) {
        if (!masked_ && textCursor().hasSelection()) {
            copySelection();
            removeSelectionOrCharacter(false);
        }
        event->accept();
        return;
    }
    if (event->matches(QKeySequence::Undo) || event->matches(QKeySequence::Redo)) {
        event->accept();
        return;
    }
    if (event->matches(QKeySequence::SelectAll)) {
        selectAll();
        event->accept();
        return;
    }
    if (event->key() == Qt::Key_Backspace) {
        removeSelectionOrCharacter(true);
        event->accept();
        return;
    }
    if (event->key() == Qt::Key_Delete) {
        removeSelectionOrCharacter(false);
        event->accept();
        return;
    }
    if (event->key() == Qt::Key_Return || event->key() == Qt::Key_Enter) {
        // An unavailable primary command must not edit or invalidate the current operation.
        if (event->modifiers() != Qt::ControlModifier)
            insertExact(QStringLiteral("\n"), Change::Typing);
        event->accept();
        return;
    }
    const QString eventText = event->text();
    if (!eventText.isEmpty()) {
        const bool containsPrintable =
            std::any_of(eventText.cbegin(), eventText.cend(), [](QChar character) {
                return character.isPrint();
            });
        const Qt::KeyboardModifiers commandModifiers =
            Qt::ControlModifier | Qt::AltModifier | Qt::MetaModifier;
        if (containsPrintable || !(event->modifiers() & commandModifiers))
            insertExact(eventText, Change::Typing);
        event->accept();
        return;
    }
    QPlainTextEdit::keyPressEvent(event);
}

void ExactTextEdit::inputMethodEvent(QInputMethodEvent *event) {
    if (!event->commitString().isEmpty() || event->replacementLength() != 0) {
        QTextCursor cursor = textCursor();
        if (event->replacementStart() != 0 || event->replacementLength() != 0) {
            const int start = cursor.position() + event->replacementStart();
            const int end = start + event->replacementLength();
            if (start < 0 || end < start || end > exact_.size()) {
                emit inputRejected(static_cast<int>(ClipboardRead::Status::InvalidUtf8));
                event->accept();
                return;
            }
            cursor.setPosition(start);
            cursor.setPosition(end, QTextCursor::KeepAnchor);
            setTextCursor(cursor);
        }
        insertExact(event->commitString(), Change::Typing);
    }
    event->accept();
}

void ExactTextEdit::insertFromMimeData(const QMimeData *) {
    pasteFromClipboard();
}

void ExactTextEdit::contextMenuEvent(QContextMenuEvent *event) {
    if (masked_) {
        event->accept();
        return;
    }
    QMenu menu(this);
    QAction *cut = menu.addAction(tr("Cut"), this, [this] {
        copySelection();
        removeSelectionOrCharacter(false);
    });
    cut->setObjectName(QStringLiteral("exactCutAction"));
    cut->setEnabled(textCursor().hasSelection());
    QAction *copy = menu.addAction(tr("Copy"), this, [this] { copySelection(); });
    copy->setEnabled(textCursor().hasSelection());
    QAction *paste = menu.addAction(tr("Paste"), this, [this] { pasteFromClipboard(); });
    paste->setObjectName(QStringLiteral("exactPasteAction"));
    QAction *remove = menu.addAction(tr("Delete"), this, [this] {
        removeSelectionOrCharacter(false);
    });
    remove->setEnabled(textCursor().hasSelection());
    menu.addSeparator();
    menu.addAction(tr("Select All"), this, [this] { selectAll(); });
    menu.exec(event->globalPos());
    event->accept();
}

void ExactTextEdit::paste() {
    pasteFromClipboard();
}

void ExactTextEdit::pasteFromClipboard() {
    if (isReadOnly() || !isEnabled())
        return;
    const ClipboardRead paste = readClipboardUtf8(kMaximumPasteBytes);
    if (paste.status != ClipboardRead::Status::Ok) {
        emit inputRejected(static_cast<int>(paste.status));
        return;
    }
    insertExact(QString::fromUtf8(paste.bytes.constData(), paste.bytes.size()), Change::Replacement);
}

bool ExactTextEdit::insertExact(const QString &text, Change change) {
    const QString admitted = normalizeLineEndings_ ? withLfLineEndings(text) : text;
    const QTextCursor cursor = textCursor();
    const int start = cursor.selectionStart();
    const int end = cursor.selectionEnd();
    const auto insertedBytes = utf8Length(QStringView(admitted), maximumUtf8Bytes_);
    const auto removedBytes = utf8Length(QStringView(exact_).mid(start, end - start), maximumUtf8Bytes_);
    if (!insertedBytes || !removedBytes) {
        emit inputRejected(static_cast<int>(ClipboardRead::Status::InvalidUtf8));
        return false;
    }
    if (*removedBytes > exactUtf8Size_) {
        emit inputRejected(static_cast<int>(ClipboardRead::Status::InvalidUtf8));
        return false;
    }
    const qsizetype retainedBytes = exactUtf8Size_ - *removedBytes;
    if (*insertedBytes > maximumUtf8Bytes_
        || retainedBytes > maximumUtf8Bytes_ - *insertedBytes) {
        emit inputRejected(static_cast<int>(ClipboardRead::Status::TooLarge));
        return false;
    }

    exactUtf8Size_ = retainedBytes + *insertedBytes;
    applyEdit(cursor, admitted, change);
    return true;
}

void ExactTextEdit::removeSelectionOrCharacter(bool backwards) {
    QTextCursor cursor = textCursor();
    const auto direction = backwards ? QTextCursor::PreviousCharacter : QTextCursor::NextCharacter;
    if (!cursor.hasSelection() && !cursor.movePosition(direction, QTextCursor::KeepAnchor))
        return;
    const int start = cursor.selectionStart();
    const int length = cursor.selectionEnd() - start;
    const auto removedBytes = utf8Length(QStringView(exact_).mid(start, length), maximumUtf8Bytes_);
    if (!removedBytes)
        return;
    exactUtf8Size_ -= *removedBytes;
    applyEdit(cursor, {}, Change::Typing);
}

void ExactTextEdit::applyEdit(QTextCursor cursor, const QString &admitted, Change change) {
    const int start = cursor.selectionStart();
    // Qt collapses CRLF in imported files, so their display offsets can differ from exact_.
    const bool editInPlace = change == Change::Typing && !masked_ && normalizeLineEndings_
                             && document()->characterCount() == exact_.size() + 1
                             && (start == 0 || exact_.at(start - 1) != u'\r');
    exact_.replace(start, cursor.selectionEnd() - start, admitted);
    renderAt(start + admitted.size(), editInPlace ? cursor : QTextCursor(), admitted);
    emit exactTextChanged(change);
}

void ExactTextEdit::renderAt(int position, QTextCursor cursor, const QString &admitted) {
    const QSignalBlocker blocker(this);
    // Disable wrapping before inserting large text; restore it only after removing the old text.
    const auto mode = exactUtf8Size_ <= softWrapLimit_ ? WidgetWidth : NoWrap;
    const bool changeMode = softWrapLimit_ > 0 && lineWrapMode() != mode;
    if (changeMode && mode == NoWrap)
        setLineWrapMode(NoWrap);
    if (cursor.isNull()) {
        QPlainTextEdit::setPlainText(masked_ ? QString(exact_.size(), QChar(0x2022)) : exact_);
        cursor = textCursor();
        cursor.setPosition(qBound(0, position, document()->characterCount() - 1));
    } else {
        cursor.insertText(admitted);
    }
    if (changeMode && mode == WidgetWidth)
        setLineWrapMode(WidgetWidth);
    setTextCursor(cursor);
}

void ExactTextEdit::copySelection() const {
    if (masked_)
        return;
    const QTextCursor cursor = textCursor();
    if (!cursor.hasSelection())
        return;
    writeClipboardUtf8(exact_.mid(cursor.selectionStart(), cursor.selectionEnd() - cursor.selectionStart()).toUtf8());
}
