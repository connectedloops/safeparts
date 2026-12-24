#include "clipboard.h"
#include "exact_text_edit.h"

#include <QApplication>
#include <QClipboard>
#include <QContextMenuEvent>
#include <QKeyEvent>
#include <QMenu>
#include <QMimeData>
#include <QScopeGuard>
#include <QScrollBar>
#include <QSignalSpy>
#include <QTest>
#include <QTimer>

namespace {
QByteArray clipboardBytes;
QByteArray copiedBytes;
bool failCopy = false;
ClipboardRead::Status clipboardStatus = ClipboardRead::Status::Ok;
int clipboardReads = 0;
qsizetype requestedMaximum = 0;

void setClipboard(QByteArray bytes, ClipboardRead::Status status = ClipboardRead::Status::Ok) {
    clipboardBytes = std::move(bytes);
    clipboardStatus = status;
    clipboardReads = 0;
    requestedMaximum = 0;
}

class PasteAdmissionTest final : public QObject {
    Q_OBJECT

private slots:
    void initTestCase() {
        QCOMPARE(QGuiApplication::platformName(), QStringLiteral("offscreen"));
    }

    void keyboardAndPublicSlotUseNativeAdapter() {
        ExactTextEdit editor(nullptr, 32, false, false);
        QVERIFY(editor.setExactUtf8("old"));

        setClipboard("keyboard");
        QKeyEvent key(QEvent::KeyPress, Qt::Key_V, Qt::ControlModifier, QStringLiteral("v"));
        QApplication::sendEvent(&editor, &key);
        QCOMPARE(editor.exactUtf8(), QByteArray("oldkeyboard"));
        QCOMPARE(clipboardReads, 1);

        editor.selectAll();
        setClipboard("public");
        editor.paste();
        QCOMPARE(editor.exactUtf8(), QByteArray("public"));
        QCOMPARE(clipboardReads, 1);

        editor.selectAll();
        QApplication::clipboard()->setText(QStringLiteral("offscreen trigger"));
        setClipboard("inherited");
        static_cast<QPlainTextEdit *>(&editor)->paste();
        QCOMPARE(editor.exactUtf8(), QByteArray("inherited"));
        QCOMPARE(clipboardReads, 1);
        QCOMPARE(requestedMaximum, qsizetype(16 * 1'048'576));
    }

    void contextMenuUsesNativeAdapter() {
        ExactTextEdit editor(nullptr, 32, false, false);
        editor.show();
        setClipboard("menu");
        bool triggered = false;
        QTimer::singleShot(0, &editor, [&] {
            if (auto *menu = editor.findChild<QMenu *>()) {
                if (auto *paste = menu->findChild<QAction *>(QStringLiteral("exactPasteAction"))) {
                    paste->trigger();
                    triggered = true;
                }
                menu->close();
            }
        });
        QContextMenuEvent event(QContextMenuEvent::Keyboard, QPoint(1, 1), editor.mapToGlobal(QPoint(1, 1)));
        QApplication::sendEvent(&editor, &event);
        QVERIFY(triggered);
        QCOMPARE(editor.exactUtf8(), QByteArray("menu"));
        QCOMPARE(clipboardReads, 1);
    }

    void rejectionPreservesTextAndSelection() {
        ExactTextEdit editor(nullptr, 5, false, false);
        QVERIFY(editor.setExactUtf8("abcde"));
        QTextCursor cursor = editor.textCursor();
        cursor.setPosition(1);
        cursor.setPosition(3, QTextCursor::KeepAnchor);
        editor.setTextCursor(cursor);

        setClipboard(QByteArray(17 * 1'048'576, 'x'));
        editor.paste();
        QCOMPARE(editor.exactUtf8(), QByteArray("abcde"));
        QCOMPARE(editor.textCursor().selectionStart(), 1);
        QCOMPARE(editor.textCursor().selectionEnd(), 3);

        setClipboard(QByteArray("\xc3\x28", 2), ClipboardRead::Status::InvalidUtf8);
        editor.paste();
        QCOMPARE(editor.exactUtf8(), QByteArray("abcde"));
        QCOMPARE(editor.textCursor().selectionStart(), 1);
        QCOMPARE(editor.textCursor().selectionEnd(), 3);

        setClipboard("12");
        editor.paste();
        QCOMPARE(editor.exactUtf8(), QByteArray("a12de"));
    }

    void replacementChecksRetainedSizeBeforeChangingText() {
        ExactTextEdit editor(nullptr, 8);
        editor.setSizeAdmission([](qsizetype bytes) { return bytes <= 4; });
        QVERIFY(editor.setExactUtf8("a\r\nb"));
        QTextCursor cursor = editor.textCursor();
        cursor.setPosition(1, QTextCursor::KeepAnchor);
        editor.setTextCursor(cursor);
        QSignalSpy edits(&editor, &ExactTextEdit::exactTextChanged);
        QSignalSpy changes(editor.document(), &QTextDocument::contentsChange);

        setClipboard(QStringLiteral("😀").toUtf8());
        editor.paste();
        QVERIFY(!editor.setExactUtf8("abcde"));
        QVERIFY(changes.isEmpty() && edits.isEmpty());
        QCOMPARE(editor.exactUtf8(), QByteArray("a\nb"));
        QCOMPARE(editor.textCursor().position(), 1);
        QCOMPARE(editor.textCursor().anchor(), 3);

        setClipboard(QStringLiteral("é\r\n").toUtf8());
        editor.paste();
        QCOMPARE(edits.size(), 1);
        QCOMPARE(editor.exactUtf8(), QStringLiteral("aé\n").toUtf8());
        QVERIFY(editor.setExactUtf8(QStringLiteral("a\r\né").toUtf8()));
        QCOMPARE(editor.exactUtf8Size(), qsizetype(4));
    }

    void pastePreservesLeadingBom_data() {
        QTest::addColumn<bool>("masked");
        QTest::newRow("secret") << false;
        QTest::newRow("passphrase") << true;
    }

    void pastePreservesLeadingBom() {
        QFETCH(bool, masked);
        ExactTextEdit editor(nullptr, 4, masked, !masked);
        setClipboard(QStringLiteral("\ufeffx").toUtf8());
        editor.paste();
        QCOMPARE(editor.exactUtf8(), clipboardBytes);
        QCOMPARE(editor.exactUtf8Size(), qsizetype(4));
        QTest::keyClick(&editor, Qt::Key_Y);
        QCOMPARE(editor.exactUtf8(), clipboardBytes);
    }

    void importedTextPreservesLeadingBom() {
        ExactTextEdit editor;
        const QByteArray bytes = QStringLiteral("\ufeffx\r\n").toUtf8();
        QVERIFY(editor.setExactUtf8(bytes, true));
        QCOMPARE(editor.exactUtf8(), bytes);
        QCOMPARE(editor.exactUtf8Size(), bytes.size());
    }

    void incompleteUtf8DoesNotReplaceText() {
        ExactTextEdit editor;
        QVERIFY(editor.setExactUtf8("old"));
        QVERIFY(!editor.setExactUtf8("x\xe2\x82"));
        QCOMPARE(editor.exactUtf8(), QByteArray("old"));
    }

    void normalizedSizeCountsStoredBytes() {
        ExactTextEdit editor(nullptr, 4);
        QVERIFY(editor.setExactUtf8("a\r\nb"));
        QCOMPARE(editor.exactUtf8Size(), qsizetype(3));
        QTest::keyClick(&editor, Qt::Key_X);
        QCOMPARE(editor.exactUtf8(), QByteArray("a\nbx"));
    }

    void copyPreservesImportedLineEndings() {
        ExactTextEdit editor;
        QVERIFY(editor.setExactUtf8("one\r\ntwo", true));
        editor.moveCursor(QTextCursor::StartOfBlock, QTextCursor::KeepAnchor);
        QTest::keySequence(&editor, QKeySequence::Copy);
        QCOMPARE(copiedBytes, QByteArray("two"));
        editor.selectAll();
        QTest::keySequence(&editor, QKeySequence::Copy);
        QCOMPARE(copiedBytes, QByteArray("one\r\ntwo"));
    }

    void readOnlyRecoveryCopiesThroughEmbeddedNul() {
        ExactTextEdit editor(nullptr, 1024, false, false);
        editor.setReadOnly(true);
        const QByteArray bytes("head\r\nNUL\0tail", 14);
        QVERIFY(editor.setExactUtf8(bytes, true));
        QCOMPARE(editor.textCursor().position(), 0);
        editor.moveCursor(QTextCursor::NextBlock);
        editor.moveCursor(QTextCursor::EndOfBlock, QTextCursor::KeepAnchor);
        QTest::keySequence(&editor, QKeySequence::Copy);
        QCOMPARE(copiedBytes, QByteArray("NUL\0tail", 8));
        QTest::keySequence(&editor, QKeySequence::Cut);
        QTest::keyClick(&editor, Qt::Key_Delete);
        QCOMPARE(editor.exactUtf8(), bytes);
        editor.selectAll();
        QTest::keySequence(&editor, QKeySequence::Copy);
        QCOMPARE(copiedBytes, bytes);
    }

    void failedCutKeepsSelectionForRetry() {
        ExactTextEdit editor;
        editor.show();
        QVERIFY(editor.setExactUtf8("abcde"));
        QTextCursor cursor = editor.textCursor();
        cursor.setPosition(1);
        cursor.setPosition(3, QTextCursor::KeepAnchor);
        editor.setTextCursor(cursor);
        QSignalSpy rejected(&editor, &ExactTextEdit::inputRejected);
        QSignalSpy changed(&editor, &ExactTextEdit::exactTextChanged);
        const auto reset = qScopeGuard([] { failCopy = false; });
        failCopy = true;
        QTest::keySequence(&editor, QKeySequence::Cut);
        bool triggered = false;
        QTimer::singleShot(0, &editor, [&] {
            if (auto *menu = editor.findChild<QMenu *>()) {
                if (auto *cut = menu->findChild<QAction *>(QStringLiteral("exactCutAction"))) {
                    cut->trigger();
                    triggered = true;
                }
                menu->close();
            }
        });
        QContextMenuEvent event(QContextMenuEvent::Keyboard, QPoint(), editor.mapToGlobal(QPoint()));
        QApplication::sendEvent(&editor, &event);
        QVERIFY(triggered);
        QCOMPARE(rejected.size(), 2);
        for (const auto &arguments : rejected)
            QCOMPARE(arguments.first().toInt(), static_cast<int>(ClipboardRead::Status::Unavailable));
        QVERIFY(changed.isEmpty());
        QCOMPARE(editor.exactUtf8(), QByteArray("abcde"));
        QCOMPARE(editor.textCursor().anchor(), 1);
        QCOMPARE(editor.textCursor().position(), 3);
        failCopy = false;
        QTest::keySequence(&editor, QKeySequence::Cut);
        QCOMPARE(copiedBytes, QByteArray("bc"));
        QCOMPARE(editor.exactUtf8(), QByteArray("ade"));
    }

    void copyCannotSplitSurrogatePair() {
        ExactTextEdit editor;
        QVERIFY(editor.setExactUtf8(QStringLiteral("a\r\n😀").toUtf8(), true));
        QTextCursor cursor = editor.textCursor();
        cursor.setPosition(3, QTextCursor::KeepAnchor);
        editor.setTextCursor(cursor);
        copiedBytes = "sentinel";
        QTest::keySequence(&editor, QKeySequence::Copy);
        QCOMPARE(copiedBytes, QByteArray("sentinel"));
    }

    void replaceAfterImportedCrlf() {
        ExactTextEdit editor(nullptr, 8);
        QVERIFY(editor.setExactUtf8("one\r\ntwo", true));
        editor.moveCursor(QTextCursor::StartOfBlock, QTextCursor::KeepAnchor);
        QTest::keyClick(&editor, Qt::Key_X);
        QCOMPARE(editor.exactUtf8(), QByteArray("one\r\nx"));
        QCOMPARE(editor.exactUtf8Size(), qsizetype(6));
        QCOMPARE(editor.textCursor().position(), 5);
        QTest::keyClick(&editor, Qt::Key_Backspace);
        QTest::keyClick(&editor, Qt::Key_Backspace);
        QCOMPARE(editor.exactUtf8(), QByteArray("one"));
        QCOMPARE(editor.exactUtf8Size(), qsizetype(3));
    }

    void imeUsesDisplayedOffsetsAfterImportedCrlf() {
        ExactTextEdit editor(nullptr, 9);
        QVERIFY(editor.setExactUtf8("a\r\nb\r\ncd", true));
        editor.moveCursor(QTextCursor::PreviousCharacter);
        QInputMethodEvent ime;
        ime.setCommitString(QStringLiteral("é"), -1, 1);
        QApplication::sendEvent(&editor, &ime);
        QCOMPARE(editor.exactUtf8(), QStringLiteral("a\r\nb\r\néd").toUtf8());
        QCOMPARE(editor.exactUtf8Size(), qsizetype(9));
        QCOMPARE(editor.textCursor().position(), 5);
    }

    void maskedDeletionRemovesWholeCharacter_data() {
        QTest::addColumn<Qt::Key>("key");
        QTest::newRow("backspace") << Qt::Key_Backspace;
        QTest::newRow("delete") << Qt::Key_Delete;
    }

    void maskedDeletionRemovesWholeCharacter() {
        QFETCH(Qt::Key, key);
        ExactTextEdit editor(nullptr, 6, true, false);
        QVERIFY(editor.setExactUtf8(QStringLiteral("a😀b").toUtf8()));
        if (key == Qt::Key_Backspace) {
            editor.moveCursor(QTextCursor::PreviousCharacter);
        } else {
            editor.moveCursor(QTextCursor::Start);
            editor.moveCursor(QTextCursor::NextCharacter);
        }
        QTest::keyClick(&editor, key);
        QCOMPARE(editor.exactUtf8(), QByteArray("ab"));
        QCOMPARE(editor.exactUtf8Size(), qsizetype(2));
        QCOMPARE(editor.textCursor().position(), 1);
        QCOMPARE(editor.toPlainText(), QString(2, QChar(0x2022)));
        editor.selectAll();
        copiedBytes = "sentinel";
        QTest::keySequence(&editor, QKeySequence::Copy);
        QCOMPARE(copiedBytes, QByteArray("sentinel"));
    }

    void imeCannotSplitSurrogatePair() {
        ExactTextEdit editor(nullptr, 8, true, false);
        const QByteArray bytes = QStringLiteral("a😀b").toUtf8();
        QVERIFY(editor.setExactUtf8(bytes));
        QInputMethodEvent ime;
        ime.setCommitString(QStringLiteral("x"), -2, 0);
        QApplication::sendEvent(&editor, &ime);
        QCOMPARE(editor.exactUtf8(), bytes);
        QCOMPARE(editor.exactUtf8Size(), bytes.size());
    }

    void editorPoliciesRemainExact() {
        ExactTextEdit secret(nullptr, 1'048'576, false, true);
        setClipboard(QByteArray(1'048'574, 's') + "\r\n");
        secret.paste();
        QCOMPARE(secret.exactUtf8Size(), qsizetype(1'048'575));
        QVERIFY(secret.exactUtf8().endsWith('\n'));

        ExactTextEdit passphrase(nullptr, 1'048'576, true, false);
        setClipboard("a\r\nb");
        passphrase.paste();
        QCOMPARE(passphrase.exactUtf8(), QByteArray("a\r\nb"));
        QTest::keyClick(&passphrase, Qt::Key_X);
        QCOMPARE(passphrase.exactUtf8(), QByteArray("a\r\nbx"));
        QCOMPARE(passphrase.toPlainText(), QString(5, QChar(0x2022)));

        ExactTextEdit imported;
        QVERIFY(imported.setExactUtf8("one\r\ntwo\rthree", true));
        imported.moveCursor(QTextCursor::Start);
        QTest::keyClick(&imported, Qt::Key_X);
        QCOMPARE(imported.exactUtf8(), QByteArray("xone\r\ntwo\rthree"));
        QCOMPARE(imported.toPlainText(), QStringLiteral("xone\ntwo\nthree"));

        ExactTextEdit recovery(nullptr, 16 * 1'048'576);
        setClipboard("one\r\ntwo\rthree");
        recovery.paste();
        QCOMPARE(recovery.exactUtf8(), QByteArray("one\ntwo\nthree"));
        recovery.selectAll();
        setClipboard(QByteArray(16 * 1'048'576, 'r'));
        recovery.paste();
        QCOMPARE(recovery.exactUtf8Size(), qsizetype(16 * 1'048'576));
    }

    void readonlyAndDisabledDoNotRead() {
        ExactTextEdit editor;
        editor.setReadOnly(true);
        setClipboard("blocked");
        editor.paste();
        QCOMPARE(clipboardReads, 0);
        editor.setReadOnly(false);
        editor.setEnabled(false);
        editor.paste();
        QCOMPARE(clipboardReads, 0);
    }

    void typingUpdatesOnlyTheEditedRange() {
        ExactTextEdit editor;
        editor.show();
        const QString prefix = QStringLiteral("line\n").repeated(100);
        const QString suffix = QStringLiteral("\u2028\u2029\ufeff😀\nend\n") + prefix;
        QVERIFY(editor.setExactUtf8((prefix + "abc" + suffix).toUtf8()));
        QTextCursor cursor = editor.textCursor();
        cursor.setPosition(prefix.size() + 2);
        cursor.setPosition(prefix.size() + 1, QTextCursor::KeepAnchor);
        editor.setTextCursor(cursor);
        editor.centerCursor();
        const int scroll = editor.verticalScrollBar()->value();
        QVERIFY(scroll > 0);
        QSignalSpy edits(editor.document(), &QTextDocument::contentsChange);
        QTest::keyClick(&editor, Qt::Key_X);
        QCOMPARE(editor.verticalScrollBar()->value(), scroll);
        QCOMPARE(edits.size(), 1);
        QCOMPARE(edits.first().at(0).toInt(), prefix.size() + 1);
        QCOMPARE(edits.first().at(1).toInt(), 1);
        QCOMPARE(edits.first().at(2).toInt(), 1);
        QCOMPARE(editor.textCursor().position(), prefix.size() + 2);
        QVERIFY(!editor.textCursor().hasSelection());
        QCOMPARE(editor.exactUtf8(), (prefix + "axc" + suffix).toUtf8());

        QInputMethodEvent ime;
        ime.setCommitString(QStringLiteral("😀\r\n\u2028\u2029\ufeff"), -1, 1);
        QApplication::sendEvent(&editor, &ime);
        QTest::keyClick(&editor, Qt::Key_Delete);
        QTest::keyClick(&editor, Qt::Key_Backspace);
        const QString expected = prefix + QStringLiteral("a😀\n\u2028\u2029") + suffix;
        QCOMPARE(editor.exactUtf8(), expected.toUtf8());
        QCOMPARE(editor.exactUtf8Size(), expected.toUtf8().size());
        QPlainTextEdit reference;
        reference.setPlainText(expected);
        QCOMPARE(editor.document()->toRawText(), reference.document()->toRawText());
        QVERIFY(!editor.document()->isUndoAvailable());
        QVERIFY(!editor.isUndoRedoEnabled());
    }

    void typingAndImeDoNotReadClipboard() {
        ExactTextEdit editor(nullptr, 32, false, false);
        setClipboard("unused");
        QTest::keyClicks(&editor, QStringLiteral("typed"));
        QInputMethodEvent ime;
        ime.setCommitString(QStringLiteral("é"));
        QApplication::sendEvent(&editor, &ime);
        QCOMPARE(editor.exactUtf8(), QStringLiteral("typedé").toUtf8());
        QCOMPARE(clipboardReads, 0);
    }
};
} // namespace

ClipboardRead readClipboardUtf8(qsizetype maximumBytes) {
    ++clipboardReads;
    requestedMaximum = maximumBytes;
    if (clipboardStatus != ClipboardRead::Status::Ok)
        return {clipboardStatus, {}};
    if (clipboardBytes.size() > maximumBytes)
        return {ClipboardRead::Status::TooLarge, {}};
    return {ClipboardRead::Status::Ok, clipboardBytes};
}

bool writeClipboardUtf8(QByteArrayView bytes) {
    if (failCopy)
        return false;
    copiedBytes = bytes.toByteArray();
    return true;
}

QTEST_MAIN(PasteAdmissionTest)
#include "exact_text_edit_paste.moc"
