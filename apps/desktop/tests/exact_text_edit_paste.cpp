#include "clipboard.h"
#include "exact_text_edit.h"

#include <QApplication>
#include <QClipboard>
#include <QContextMenuEvent>
#include <QKeyEvent>
#include <QMenu>
#include <QMimeData>
#include <QSignalSpy>
#include <QTest>
#include <QTimer>

namespace {
QByteArray clipboardBytes;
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

bool writeClipboardUtf8(QByteArrayView) {
    return true;
}

QTEST_MAIN(PasteAdmissionTest)
#include "exact_text_edit_paste.moc"
