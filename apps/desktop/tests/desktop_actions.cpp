#include "clipboard.h"
#include "desktop_style.h"
#include "desktop_window.h"
#include "exact_text_edit.h"
#include "file_io.h"
#include "rust_worker.h"
#include "secure_byte_buffer.h"
#include "segmented_share_view.h"

#include <QAccessible>
#include <QApplication>
#include <QCheckBox>
#include <QClipboard>
#include <QStyle>
#include <QWheelEvent>
#include <QContextMenuEvent>
#include <QCryptographicHash>
#include <QElapsedTimer>
#include <QFile>
#include <QFileInfo>
#include <QFrame>
#include <QInputMethodEvent>
#include <QKeyEvent>
#include <QLabel>
#include <QListView>
#include <QMenu>
#include <QMenuBar>
#include <QMessageBox>
#include <QMimeData>
#include <QPixmap>
#include <QPlainTextEdit>
#include <QPointer>
#include <QPushButton>
#include <QRegularExpression>
#include <QScopeGuard>
#include <QScreen>
#include <QScrollBar>
#include <QScrollArea>
#include <QStyleHints>
#include <QDir>
#include <QSignalSpy>
#include <QSignalBlocker>
#include <QSpinBox>
#include <QTabBar>
#include <QTemporaryDir>
#include <QTest>
#include <QTextBlock>
#include <QTimer>

#include <algorithm>
#include <atomic>
#include <memory>
#include <optional>

#ifdef Q_OS_WIN
#include <qt_windows.h>
#include <cstring>
#else
#include <sys/stat.h>
#endif

#ifdef Q_OS_MACOS
bool writeRawClipboard(const QByteArray &bytes);
#endif

namespace {
#ifdef Q_OS_WIN
bool writeRawWindowsClipboard(QWidget &owner, UINT format, QByteArrayView bytes) {
    HGLOBAL memory = GlobalAlloc(GMEM_MOVEABLE | GMEM_ZEROINIT, static_cast<SIZE_T>(bytes.size()));
    if (!memory)
        return false;
    const auto discard = qScopeGuard([&] { if (memory) GlobalFree(memory); });
    void *data = GlobalLock(memory);
    if (!data)
        return false;
    std::memcpy(data, bytes.data(), static_cast<SIZE_T>(bytes.size()));
    GlobalUnlock(memory);
    if (!OpenClipboard(reinterpret_cast<HWND>(owner.winId())))
        return false;
    if (EmptyClipboard() && SetClipboardData(format, memory))
        memory = nullptr;
    return CloseClipboard() && !memory;
}
#endif

bool setTestClipboard(const QString &text) {
#ifdef Q_OS_WIN
    // Qt's Windows text handoff rewrites newlines and cannot carry embedded NUL.
    return writeClipboardUtf8(text.toUtf8());
#else
    QApplication::clipboard()->setText(text);
    return true;
#endif
}

QByteArray exactBytes() {
    constexpr char kExact[] = "\0 leading\nline\xC2\xA0space\xE2\x80\xA8separator\xE2\x80\xA9paragraph\ne\xCC\x81 \xF0\x9F\x98\x80\ntrailing \n";
    return {kExact, static_cast<qsizetype>(sizeof(kExact) - 1)};
}

QString exactText() {
    const QByteArray bytes = exactBytes();
    return QString::fromUtf8(bytes.constData(), bytes.size());
}

QString fixtureText(const QString &relativePath) {
    QFile file(QStringLiteral(SAFEPARTS_REPO_ROOT "/") + relativePath);
    if (!file.open(QIODevice::ReadOnly | QIODevice::Text))
        return {};
    return QString::fromUtf8(file.readAll());
}

QString mutateBase64Packet(const QString &share, qsizetype offset, const QByteArray &replacement) {
    QByteArray packet = QByteArray::fromBase64(share.trimmed().toLatin1(),
                                               QByteArray::Base64UrlEncoding);
    if (offset < 0 || offset + replacement.size() > packet.size())
        return {};
    std::copy(replacement.cbegin(), replacement.cend(), packet.begin() + offset);
    return QString::fromLatin1(
        packet.toBase64(QByteArray::Base64UrlEncoding | QByteArray::OmitTrailingEquals));
}

template <typename T>
T *required(QObject *root, const char *name) {
    T *value = root->findChild<T *>(QString::fromLatin1(name));
    if (value == nullptr)
        qFatal("required test control is missing: %s", name);
    return value;
}

void activateForShortcuts(DesktopWindow &window) {
    // Route synthetic shortcuts within Qt even when macOS keeps the test process in the background.
    QT_WARNING_PUSH
    QT_WARNING_DISABLE_DEPRECATED
    QApplication::setActiveWindow(&window);
    QT_WARNING_POP
}

QScrollArea *pageFor(QWidget *child) {
    while (child && !qobject_cast<QScrollArea *>(child))
        child = child->parentWidget();
    return qobject_cast<QScrollArea *>(child);
}

bool fullyVisible(QWidget *child) {
    auto *viewport = pageFor(child)->viewport();
    return child->isVisible() && viewport->rect().contains(QRect(child->mapTo(viewport, QPoint()), child->size()));
}

void recordResize(DesktopWindow &window, QWidget *widget) {
    const QString evidence = qEnvironmentVariable("DESKTOP_POLISH_SCREENSHOTS");
    if (evidence.isEmpty())
        return;
    qInfo() << widget->objectName() << "window/widget/page scroll range:"
            << window.size() << widget->size() << pageFor(widget)->verticalScrollBar()->maximum();
    QDir().mkpath(evidence);
    QVERIFY(window.grab().save(evidence + '/' + widget->objectName()
                              + QStringLiteral("-%1.png").arg(window.width())));
}

void selectEncoding(DesktopWindow &window, const char *name, int encoding) {
    auto *button = required<QPushButton>(&window, name);
    QVERIFY(button->menu());
    for (auto *action : button->menu()->actions()) {
        if (action->data().toInt() != encoding)
            continue;
        action->trigger();
        QVERIFY(action->isChecked());
        QCOMPARE(button->text(), action->text());
        QCOMPARE(button->accessibleName(), QStringLiteral("Share format: %1").arg(action->text()));
        return;
    }
    QFAIL("Missing encoding action");
}

void triggerContextAction(ExactTextEdit *editor, const QString &objectName) {
    bool triggered = false;
    QTimer menuTimer;
    menuTimer.setInterval(5);
    QObject::connect(&menuTimer, &QTimer::timeout, [&] {
        auto *menu = qobject_cast<QMenu *>(QApplication::activePopupWidget());
        if (menu == nullptr)
            return;
        QAction *action = menu->findChild<QAction *>(objectName);
        if (action != nullptr) {
            triggered = true;
            action->trigger();
            menu->close();
        } else {
            menu->close();
        }
    });
    menuTimer.start();
    QContextMenuEvent event(QContextMenuEvent::Keyboard, QPoint(0, 0), editor->mapToGlobal(QPoint(0, 0)));
    QApplication::sendEvent(editor, &event);
    menuTimer.stop();
    QVERIFY2(triggered, qPrintable(QStringLiteral("missing context action %1").arg(objectName)));
}

void replaceExact(ExactTextEdit *editor, const QString &text) {
    editor->clearExact();
    QVERIFY(setTestClipboard(text));
    editor->setFocus();
    QTest::keySequence(editor, QKeySequence::Paste);
}

void pasteIntoCreate(DesktopWindow &window, const QString &text) {
    QTRY_VERIFY_WITH_TIMEOUT(required<QAction>(&window, "openAction")->isEnabled(), 10'000);
    QVERIFY(setTestClipboard(text));
    const ClipboardRead observed = readClipboardUtf8(16 * 1'048'576);
    QCOMPARE(static_cast<int>(observed.status), static_cast<int>(ClipboardRead::Status::Ok));
    auto *editor = required<ExactTextEdit>(&window, "secretInput");
    editor->setFocus();
    QTest::keySequence(editor, QKeySequence::Paste);
}

QString createAndCopy(DesktopWindow &window, int index) {
    if (!required<QWidget>(&window, "createdShares")->isVisible())
        QTest::mouseClick(required<QPushButton>(&window, "createButton"), Qt::LeftButton);
    if (!QTest::qWaitFor(
            [&window] { return required<QWidget>(&window, "createdShares")->isVisible(); },
            10'000))
        return {};
    auto *copy = required<QPushButton>(&window, qPrintable(QStringLiteral("copyShare%1").arg(index)));
    if (!QTest::qWaitFor([copy] { return copy->isEnabled(); }, 10'000))
        return {};
    const QString expected = required<QPlainTextEdit>(
                                 &window, qPrintable(QStringLiteral("generatedShare%1").arg(index)))
                                 ->toPlainText();
    QApplication::clipboard()->clear();
    QTest::mouseClick(copy, Qt::LeftButton);
    if (!QTest::qWaitFor([&expected] { return QApplication::clipboard()->text() == expected; },
                         10'000))
        return {};
    return QApplication::clipboard()->text();
}

void chooseRecover(DesktopWindow &window) {
    auto *tabs = required<QTabBar>(&window, "modeSelector");
    QTest::mouseClick(tabs, Qt::LeftButton, Qt::NoModifier, tabs->tabRect(1).center());
    QTRY_COMPARE(tabs->currentIndex(), 1);
}

QList<ExactTextEdit *> recoveryEditors(DesktopWindow &window) {
    QList<ExactTextEdit *> editors = required<QWidget>(&window, "recoveryFields")->findChildren<ExactTextEdit *>();
    std::sort(editors.begin(), editors.end(), [](const ExactTextEdit *left, const ExactTextEdit *right) {
        return left->objectName() < right->objectName();
    });
    return editors;
}

void setRecoveryField(DesktopWindow &window, int fieldNumber, const QString &share) {
    auto *editor = required<ExactTextEdit>(&window,
                                           qPrintable(QStringLiteral("recoveryShare%1").arg(fieldNumber)));
    editor->clearExact();
    QVERIFY(setTestClipboard(share));
    editor->setFocus();
    QTest::keySequence(editor, QKeySequence::Paste);
    QTRY_VERIFY_WITH_TIMEOUT(!required<QTimer>(&window, "recoverySyncTimer")->isActive()
                             && required<QPushButton>(&window, "addRecoveryShareButton")->isEnabled(), 10'000);
}

void pasteRecovery(DesktopWindow &window, const QString &share) {
    QList<ExactTextEdit *> editors = recoveryEditors(window);
    auto found = std::find_if(editors.begin(), editors.end(), [](const ExactTextEdit *editor) {
        return editor->exactUtf8Size() == 0;
    });
    if (found == editors.end()) {
        QTest::mouseClick(required<QPushButton>(&window, "addRecoveryShareButton"), Qt::LeftButton);
        editors = recoveryEditors(window);
        found = std::prev(editors.end());
    }
    setRecoveryField(window, editors.indexOf(*found) + 1, share);
}

constexpr qsizetype kQueuedCreatePassphraseSize = 37;
constexpr qsizetype kQueuedRecoveryPassphraseSize = 47;
static_assert(kQueuedCreatePassphraseSize != sizeof("queued protected create input") - 1);
static_assert(kQueuedRecoveryPassphraseSize
              != sizeof("synthetic protected desktop interoperability") - 1);

struct WipeObservation final {
    std::atomic<int> count{0};
    std::atomic<int> nonzero{0};
    std::atomic<int> queuedCreatePassphrases{0};
    std::atomic<int> queuedRecoveryPassphrases{0};
};

class WipeObserverReset final {
public:
    ~WipeObserverReset() { SecureByteBuffer::setWipeObserverForTests({}); }
};

struct AccessibilityTextRecord final {
    QAccessible::Event type;
    int position;
    int length;
    int observedCharacterCount;
    QByteArray sha256;
};
struct AccessibilityObservations final {
    QList<AccessibilityTextRecord> text;
    std::atomic<int> cursor{0};
    std::atomic<int> selection{0};
};
AccessibilityObservations accessibilityObservations;
void observeAccessibility(QAccessibleEvent *event) {
    if (event->object() == nullptr || !event->object()->inherits("SegmentedShareView"))
        return;
    switch (event->type()) {
    case QAccessible::TextInserted: {
        const auto *inserted = static_cast<QAccessibleTextInsertEvent *>(event);
        const QByteArray bytes = inserted->textInserted().toLatin1();
        QAccessibleInterface *accessible = event->accessibleInterface();
        accessibilityObservations.text.push_back(
            {event->type(), inserted->changePosition(), static_cast<int>(bytes.size()),
             accessible != nullptr && accessible->textInterface() != nullptr
                 ? accessible->textInterface()->characterCount()
                 : -1,
             QCryptographicHash::hash(bytes, QCryptographicHash::Sha256)});
        break;
    }
    case QAccessible::TextRemoved: {
        const auto *removed = static_cast<QAccessibleTextRemoveEvent *>(event);
        const QByteArray bytes = removed->textRemoved().toLatin1();
        QAccessibleInterface *accessible = event->accessibleInterface();
        accessibilityObservations.text.push_back(
            {event->type(), removed->changePosition(), static_cast<int>(bytes.size()),
             accessible != nullptr && accessible->textInterface() != nullptr
                 ? accessible->textInterface()->characterCount()
                 : -1,
             QCryptographicHash::hash(bytes, QCryptographicHash::Sha256)});
        break;
    }
    case QAccessible::TextCaretMoved:
        accessibilityObservations.cursor.fetch_add(1, std::memory_order_relaxed);
        break;
    case QAccessible::TextSelectionChanged:
        accessibilityObservations.selection.fetch_add(1, std::memory_order_relaxed);
        break;
    default:
        break;
    }
}

class OneShotAllocationPolicy final : public DesktopAllocationPolicy {
public:
    void failNext(DesktopAllocationBoundary boundary) { next_ = boundary; }
    bool allow(DesktopAllocationBoundary boundary) override {
        if (next_.has_value() && *next_ == boundary) {
            next_.reset();
            return false;
        }
        return true;
    }

private:
    std::optional<DesktopAllocationBoundary> next_;
};

class AccessibilityObserverReset final {
public:
    AccessibilityObserverReset()
        : previous_(QAccessible::installUpdateHandler(observeAccessibility)) {}
    ~AccessibilityObserverReset() { QAccessible::installUpdateHandler(previous_); }

private:
    QAccessible::UpdateHandler previous_;
};

class FailingWriteDevice final : public FileDevice {
public:
    enum class Failure { Open, Zero, Short, Error, Flush, Close };
    explicit FailingWriteDevice(Failure failure) : failure_(failure) {}
    bool openReadOnly() override { return false; }
    bool openWriteTruncate() override { return failure_ != Failure::Open; }
    qint64 read(char *, qint64) override { return -1; }
    qint64 write(const char *, qint64 size) override {
        if (failure_ == Failure::Zero)
            return 0;
        if (failure_ == Failure::Short)
            return std::max<qint64>(0, size - 1);
        if (failure_ == Failure::Error)
            return -1;
        return size;
    }
    bool flush() override { return failure_ != Failure::Flush; }
    bool close() override { return failure_ != Failure::Close; }

private:
    Failure failure_;
};
} // namespace

class DesktopActions final : public QObject {
    Q_OBJECT

private slots:
#ifdef Q_OS_WIN
    void windowsClipboardBoundsAndFidelity() {
        using Status = ClipboardRead::Status;
        QWidget owner;
        owner.show();
        const auto publish = [&](const QString &text) {
            return writeRawWindowsClipboard(owner, CF_UNICODETEXT,
                QByteArrayView(reinterpret_cast<const char *>(text.utf16()),
                               (text.size() + 1) * sizeof(char16_t)));
        };
        const auto text = QStringLiteral("\ufeffé\r\n😀");
        const auto bytes = text.toUtf8();
        QVERIFY(publish(text));
        QCOMPARE(readClipboardUtf8(bytes.size() - 1).status, Status::TooLarge);
        QCOMPARE(readClipboardUtf8(bytes.size()).bytes, bytes);
        QVERIFY(writeClipboardUtf8(bytes));
        QVERIFY(IsClipboardFormatAvailable(CF_UNICODETEXT));
        QCOMPARE(readClipboardUtf8(bytes.size()).bytes, bytes);
        const QByteArray exact = bytes + QByteArray("\0tail\0", 6);
        QVERIFY(writeClipboardUtf8(exact));
        QVERIFY(!IsClipboardFormatAvailable(CF_UNICODETEXT));
        QCOMPARE(readClipboardUtf8(exact.size() - 1).status, Status::TooLarge);
        QCOMPARE(readClipboardUtf8(exact.size()).bytes, exact);
        QVERIFY(writeClipboardUtf8({}));
        QCOMPARE(readClipboardUtf8(0).status, Status::Ok);

        constexpr int limit = 16 * 1'048'576;
        QVERIFY(publish(QString(limit, u'a')));
        QCOMPARE(readClipboardUtf8(limit).bytes.size(), limit);
        QVERIFY(publish(QString(limit + 1, u'a')));
        QCOMPARE(readClipboardUtf8(limit).status, Status::TooLarge);
        QVERIFY(publish(QString(limit / 3 + 1, QChar(0x20ac))));
        QCOMPARE(readClipboardUtf8(limit).status, Status::TooLarge);
        const UINT format = RegisterClipboardFormatW(L"Safeparts.UTF8.v1");
        QVERIFY(format);
        for (const auto *hex : {"ffffff7f", "02000000c328", "02000000e282", "02000000c0af"}) {
            QVERIFY(writeRawWindowsClipboard(owner, format, QByteArray::fromHex(hex)));
            QCOMPARE(readClipboardUtf8(limit).status, Status::InvalidUtf8);
        }
    }
#endif

    void malformedClipboardPreservesSelection_data() {
        QTest::addColumn<QByteArray>("bytes");
#ifdef Q_OS_WIN
        QTest::newRow("unpaired-high") << QByteArray::fromHex("00d80000");
        QTest::newRow("unpaired-low") << QByteArray::fromHex("00dc0000");
#else
        QTest::newRow("malformed") << QByteArray::fromHex("c328");
        QTest::newRow("truncated") << QByteArray::fromHex("e282");
        QTest::newRow("overlong") << QByteArray::fromHex("c0af");
#endif
    }

    void malformedClipboardPreservesSelection() {
        QFETCH(QByteArray, bytes);
#ifdef Q_OS_MACOS
        QVERIFY(writeRawClipboard(bytes));
#elif defined(Q_OS_WIN)
        QWidget owner;
        QVERIFY(writeRawWindowsClipboard(owner, CF_UNICODETEXT, bytes));
#else
        auto *mime = new QMimeData;
        mime->setData(QStringLiteral("text/plain"), bytes);
        QApplication::clipboard()->setMimeData(mime);
#endif
        ExactTextEdit editor;
        QVERIFY(editor.setExactUtf8("abcde"));
        QTextCursor cursor = editor.textCursor();
        cursor.setPosition(1);
        cursor.setPosition(3, QTextCursor::KeepAnchor);
        editor.setTextCursor(cursor);
        QSignalSpy rejected(&editor, &ExactTextEdit::inputRejected);
        QSignalSpy changed(&editor, &ExactTextEdit::exactTextChanged);
        editor.paste();
        QCOMPARE(rejected.size(), 1);
        QCOMPARE(rejected.first().first().toInt(), static_cast<int>(ClipboardRead::Status::InvalidUtf8));
        QVERIFY(changed.isEmpty());
        QCOMPARE(editor.exactUtf8(), QByteArray("abcde"));
        QCOMPARE(editor.textCursor().anchor(), 1);
        QCOMPARE(editor.textCursor().position(), 3);
    }

    void copyGlyphTracksPaletteAndDevicePixelRatio() {
        DesktopWindow window;
        window.show();
        auto *secret = required<ExactTextEdit>(&window, "secretInput");
        QVERIFY(secret->setExactUtf8("synthetic icon check"));
        QTRY_VERIFY(required<QPushButton>(&window, "createButton")->isEnabled());
        required<QPushButton>(&window, "createButton")->click();
        QTRY_VERIFY(window.findChild<QPushButton *>(QStringLiteral("copyShare1")));
        for (const char *name : {"copyShare1", "copyRecoveredButton"}) {
            auto *button = required<QPushButton>(&window, name);
            QVERIFY(!button->accessibleName().isEmpty());
            QCOMPARE(button->text(), QStringLiteral("Copy"));
            for (const QColor color : {QColor(Qt::black), QColor(Qt::white)}) {
                QPalette palette = button->palette();
                palette.setColor(QPalette::ButtonText, color);
                button->setPalette(palette);
                for (qreal dpr : {1.0, 2.0}) {
                    const QPixmap pixmap = button->icon().pixmap(QSize(20, 20), dpr);
                    QCOMPARE(pixmap.size(), QSize(qRound(20 * dpr), qRound(20 * dpr)));
                    QCOMPARE(pixmap.devicePixelRatio(), dpr);
                    const QImage image = pixmap.toImage();
                    int solidPixels = 0;
                    for (int y = 0; y < image.height(); ++y)
                        for (int x = 0; x < image.width(); ++x) {
                            const QColor pixel = image.pixelColor(x, y);
                            if (pixel.alpha() > 240) {
                                QCOMPARE(pixel.red(), color.red());
                                ++solidPixels;
                            }
                        }
                    QVERIFY(solidPixels > 10);
                }
            }
        }
    }
    void copyFeedbackFollowsSuccessfulHandoff() {
        auto policy = std::make_shared<OneShotAllocationPolicy>();
        DesktopWindow window(policy);
        QTemporaryDir directory;
        QVERIFY(directory.isValid());
        const auto path = directory.filePath(QStringLiteral("selected-share.txt"));
        window.setFileServicesForTests(std::make_shared<FileIo>(), {}, {}, [&] { return path; });
        window.show();
        activateForShortcuts(window);
        pasteIntoCreate(window, QStringLiteral("synthetic copy feedback"));
        required<QPushButton>(&window, "createButton")->click();
        QTRY_VERIFY(required<QWidget>(&window, "createdShares")->isVisible());
        auto *first = required<QPushButton>(&window, "copyShare1");
        auto *second = required<QPushButton>(&window, "copyShare2");
        QTRY_VERIFY(first->isEnabled());
        const auto glyph = [](QPushButton *button) { return button->icon().pixmap(20).toImage(); };
        const QImage initial = glyph(first);
        const QString share1 = createAndCopy(window, 1);
        QVERIFY(!share1.isEmpty());
        const QImage checked = glyph(first);
        QVERIFY(checked != initial);
        QCOMPARE(glyph(second), initial);
        QTest::qWait(950);
        QCOMPARE(createAndCopy(window, 1), share1);
        QTest::qWait(750);
        QCOMPARE(glyph(first), checked);
        QTRY_COMPARE(glyph(first), initial);
        first->setFocus();
        QCOMPARE(createAndCopy(window, 1), share1);
        QCOMPARE(window.focusWidget(), first);
        auto *save = required<QAction>(&window, "saveAction");
        QSignalSpy exports(&window, &DesktopWindow::requestEncodeShare);
        for (int attempt = 1; attempt <= 2; ++attempt) {
            QTest::keySequence(window.focusWidget(), QKeySequence::Save);
            QCOMPARE(exports.size(), attempt);
            QCOMPARE(exports.last().at(1).toUInt(), 0u);
            QTRY_VERIFY(save->isEnabled());
            QCOMPARE(save->text(), QStringLiteral("Save Share 1…"));
        }
        QFile saved(path);
        QVERIFY(saved.open(QIODevice::ReadOnly));
        QVERIFY(saved.readAll() == share1.toUtf8());
        policy->failNext(DesktopAllocationBoundary::ClipboardHandoff);
        first->click();
        QTRY_VERIFY(first->isEnabled());
        QCOMPARE(glyph(first), initial);
        const QString share2 = createAndCopy(window, 2);
        chooseRecover(window);
        QCOMPARE(glyph(second), initial);
        pasteRecovery(window, share1);
        pasteRecovery(window, share2);
        required<QPushButton>(&window, "recoverButton")->click();
        auto *copy = required<QPushButton>(&window, "copyRecoveredButton");
        QTRY_VERIFY(copy->isVisible());
        copy->click();
        QTRY_COMPARE(glyph(copy), checked);
        required<ExactTextEdit>(&window, "recoveryShare1")->clearExact();
        QCOMPARE(glyph(copy), initial);
    }
    void localHelpAndAboutUseNativeMenuRoles() {
        DesktopWindow window;
        window.show();
        QAction *help = nullptr;
        QAction *about = nullptr;
        for (auto *action : window.findChildren<QAction *>()) {
            if (action->text() == QStringLiteral("Safeparts help"))
                help = action;
            if (action->menuRole() == QAction::AboutRole)
                about = action;
        }
        QVERIFY(help && about);
        QCOMPARE(help->menuRole(), QAction::NoRole);
#ifdef Q_OS_WIN
        QCOMPARE(help->shortcut(), QKeySequence(QKeySequence::HelpContents));
        // The synthetic dismiss handler needs a Qt dialog, not the Windows message box.
        const bool previous = QCoreApplication::testAttribute(Qt::AA_DontUseNativeDialogs);
        const auto restore = qScopeGuard([previous] {
            QCoreApplication::setAttribute(Qt::AA_DontUseNativeDialogs, previous);
        });
        QCoreApplication::setAttribute(Qt::AA_DontUseNativeDialogs);
#endif
        QString dialogText;
        const auto dismissDialog = [&] {
            for (QWidget *widget : QApplication::topLevelWidgets()) {
                auto *dialog = qobject_cast<QDialog *>(widget);
                if (!dialog || !dialog->isVisible())
                    continue;
                if (auto *message = qobject_cast<QMessageBox *>(dialog))
                    dialogText = message->text();
                dialog->accept();
            }
        };
        QTimer::singleShot(0, &window, dismissDialog);
        help->trigger();
        QVERIFY(dialogText.contains(QStringLiteral("threshold of 2")));
        QVERIFY(dialogText.contains(QStringLiteral("forensic erasure")));
        dialogText.clear();
        QTimer::singleShot(0, &window, dismissDialog);
        about->trigger();
        QTRY_VERIFY(dialogText.startsWith(QStringLiteral("Safeparts Desktop " SAFEPARTS_DESKTOP_VERSION "\n")));
    }
    void checkedFormatMenuSupportsKeyboardAndReset() {
        DesktopWindow window;
        window.show();
        QVERIFY(QTest::qWaitForWindowExposed(&window));
        auto *button = required<QPushButton>(&window, "createEncoding");
        QCOMPARE(button->text(), QStringLiteral("Words"));
        auto *menu = button->menu();
        QCOMPARE(menu->actions().size(), 4);
        bool opened = false;
        const auto openAndChoose = [&](Qt::Key key) {
            button->setFocus();
            opened = false;
            QTimer::singleShot(0, menu, [&, key] {
                opened = menu->isVisible();
#ifdef Q_OS_WIN
                QTest::keyClick(menu, Qt::Key_End);
                const bool reachedEnd = menu->activeAction() == menu->actions().last();
#endif
                QTest::keyClick(menu, Qt::Key_Home);
#ifdef Q_OS_WIN
                const bool reachedHome = menu->activeAction() == menu->actions().first();
#endif
                QTest::keyClick(menu, key);
                menu->close();
#ifdef Q_OS_WIN
                QVERIFY(reachedEnd);
                QVERIFY(reachedHome);
#endif
            });
            QTest::keyClick(button, Qt::Key_Space);
            QTRY_VERIFY(opened);
        };
        openAndChoose(Qt::Key_Escape);
        QCOMPARE(button->text(), QStringLiteral("Words"));
        openAndChoose(Qt::Key_Return);
        QCOMPARE(button->text(), QStringLiteral("Base64url"));
        required<QAction>(&window, "startOverAction")->trigger();
        QCOMPARE(button->text(), QStringLiteral("Words"));
        chooseRecover(window);
        auto *recovery = required<QPushButton>(&window, "recoveryEncoding");
        QCOMPARE(recovery->menu()->actions().size(), 5);
        selectEncoding(window, "recoveryEncoding", 4);
        required<QAction>(&window, "startOverAction")->trigger();
        QCOMPARE(recovery->text(), QStringLiteral("Auto"));
    }
    void secondaryClicksPreserveCurrentModeAndInput() {
        DesktopWindow window;
        window.show();
        QVERIFY(QTest::qWaitForWindowExposed(&window));
        auto *tabs = required<QTabBar>(&window, "modeSelector");
        auto *secret = required<ExactTextEdit>(&window, "secretInput");
        QTest::keyClicks(secret, "synthetic");
        const auto combine = tabs->tabRect(1).center();
        for (auto button : {Qt::RightButton, Qt::MiddleButton}) {
            QTest::mousePress(tabs, button, Qt::NoModifier, combine);
            QCOMPARE(tabs->currentIndex(), 0);
            QTest::mouseRelease(tabs, button, Qt::NoModifier, combine);
            QCOMPARE(tabs->currentIndex(), 0);
            QVERIFY(secret->exactUtf8() == "synthetic");
        }
#ifdef Q_OS_MACOS
        QTest::mouseClick(tabs, Qt::LeftButton, Qt::MetaModifier, combine);
        QCOMPARE(tabs->currentIndex(), 0);
        QVERIFY(secret->exactUtf8() == "synthetic");
#endif
        QTest::mouseClick(tabs, Qt::LeftButton, Qt::NoModifier, combine);
        QCOMPARE(tabs->currentIndex(), 1);
        QVERIFY(secret->exactUtf8().isEmpty());
        QTest::keyClick(tabs, Qt::Key_Left);
        QCOMPARE(tabs->currentIndex(), 0);
    }
    void fileCommandsUseOnlyTheCurrentOperation() {
        QTemporaryDir directory;
        QVERIFY(directory.isValid());
        const auto path = directory.filePath(QStringLiteral("secret.txt"));
        QFile input(path);
        QVERIFY(input.open(QIODevice::WriteOnly));
        const QByteArray secret("file command test");
        QCOMPARE(input.write(secret), secret.size());
        input.close();
        QString selected;
        QString destination;
        QStringList files;
        int saves = 0;
        DesktopWindow window;
        window.setFileServicesForTests(std::make_shared<FileIo>(), [&] { return selected; },
            [&] { return files; }, [&] { ++saves; return destination; });
        window.show();
        QVERIFY(QTest::qWaitForWindowExposed(&window));
        activateForShortcuts(window);
        auto *open = required<QAction>(&window, "openAction");
        auto *save = required<QAction>(&window, "saveAction");
        auto *primary = required<QAction>(&window, "primaryAction");
        auto *source = required<ExactTextEdit>(&window, "secretInput");
        auto *split = required<QAction>(&window, "splitModeAction");
        auto *combine = required<QAction>(&window, "combineModeAction");
        QTRY_VERIFY(open->isEnabled());
        QVERIFY(split->isChecked() && !combine->isChecked());
        QVERIFY(!save->isEnabled());
        QCOMPARE(open->shortcut(), QKeySequence(QKeySequence::Open));
        QCOMPARE(save->shortcut(), QKeySequence(QKeySequence::Save));
        QSignalSpy creates(&window, &DesktopWindow::requestCreate);
        source->setFocus();
        QTest::keyClick(source, Qt::Key_Return);
        QCOMPARE(source->exactUtf8(), QByteArray("\n"));
        QTest::keyClick(required<QPushButton>(&window, "createButton"), Qt::Key_Return);
        QCOMPARE(creates.size(), 0);
        QTest::keySequence(source, QKeySequence::Open);
        QCOMPARE(source->exactUtf8(), QByteArray("\n"));
        selected = path;
        QTest::keySequence(source, QKeySequence::Open);
        QCOMPARE(open->text(), QStringLiteral("Replace Secret File…"));
        selected.clear();
        open->trigger();
        QVERIFY(required<QLabel>(&window, "secretFileMetadata")->isVisible());
        QTest::keyClick(&window, Qt::Key_Return, Qt::ControlModifier);
        QCOMPARE(creates.size(), 1);
        QVERIFY(!primary->isEnabled() && !open->isEnabled());
        QTRY_VERIFY(open->isEnabled());
        QVERIFY(!save->isEnabled() && !primary->isEnabled());
        QTest::keyClick(&window, Qt::Key_Return, Qt::ControlModifier);
        QTest::keySequence(&window, QKeySequence::Save);
        QCOMPARE(creates.size(), 1);
        QCOMPARE(saves, 0);
        auto *inputs = required<QPushButton>(&window, "createdInputsButton");
        QTRY_VERIFY(fullyVisible(inputs));
        inputs->click();
        QCOMPARE(window.focusWidget(), required<QPushButton>(&window, "chooseSecretFileButton"));
        QCOMPARE(pageFor(inputs)->verticalScrollBar()->value(), 0);
        QVERIFY(required<QLabel>(&window, "secretFileMetadata")->isVisible());
        for (int index : {2, 1}) {
            auto *row = required<QPlainTextEdit>(&window, qPrintable(QStringLiteral("generatedShare%1").arg(index)));
            row->setFocus();
            QVERIFY(save->isEnabled());
            QCOMPARE(save->text(), QStringLiteral("Save Share %1…").arg(index));
            destination = directory.filePath(QStringLiteral("share%1.txt").arg(index));
            QTest::keySequence(row, QKeySequence::Save);
            QVERIFY(!save->isEnabled());
            QTRY_VERIFY(QFileInfo::exists(destination));
            QFile output(destination);
            QVERIFY(output.open(QIODevice::ReadOnly));
            QCOMPARE(output.readAll(), row->toPlainText().toUtf8());
            files.append(destination);
        }
        required<QSpinBox>(&window, "thresholdInput")->setFocus();
        QVERIFY(!save->isEnabled());
        combine->trigger();
        QVERIFY(!split->isChecked() && combine->isChecked());
        QTRY_VERIFY(open->isEnabled());
        QCOMPARE(open->text(), QStringLiteral("Load Recovery Share Files…"));
        QVERIFY(!primary->isEnabled());
        auto *field = required<ExactTextEdit>(&window, "recoveryShare1");
        field->setFocus();
        QTest::keyClick(field, Qt::Key_Return, Qt::ControlModifier);
        QVERIFY(field->exactUtf8().isEmpty());
        QTest::keySequence(field, QKeySequence::Open);
        QTRY_VERIFY(primary->isEnabled());
        QTest::keyClick(field, Qt::Key_Return, Qt::ControlModifier);
        QTRY_VERIFY(save->isEnabled());
        QVERIFY(!primary->isEnabled());
        QCOMPARE(save->text(), QStringLiteral("Save Recovered Secret…"));
        destination.clear();
        QTest::keySequence(field, QKeySequence::Save);
        QCOMPARE(saves, 3);
        QVERIFY(save->isEnabled());
        destination = directory.filePath(QStringLiteral("recovered.txt"));
        QTest::keySequence(field, QKeySequence::Save);
        QTRY_VERIFY(QFileInfo::exists(destination));
        QFile output(destination);
        QVERIFY(output.open(QIODevice::ReadOnly));
        QCOMPARE(output.readAll(), secret);
        field->clearExact();
        QVERIFY(!save->isEnabled() && !primary->isEnabled());
        save->trigger();
        QCOMPARE(saves, 4);
        required<QAction>(&window, "startOverAction")->trigger();
        QTRY_VERIFY(open->isEnabled());
        QVERIFY(!save->isEnabled() && !primary->isEnabled());
        required<QAction>(&window, "closeAction")->trigger();
        QVERIFY(!window.isVisible());
    }
    void keyboardResultsLeaveSensitiveEditors() {
        DesktopWindow window;
        window.resize(window.minimumSize());
        window.show();
        QVERIFY(QTest::qWaitForWindowExposed(&window));
        activateForShortcuts(window);
        auto *save = required<QAction>(&window, "saveAction");
        const auto submit = [&](ExactTextEdit *editor, QWidget *result, const QString &title) {
            const auto before = editor->exactUtf8();
            editor->setFocus();
            QTest::keySequence(editor, QKeySequence::SelectAll);
            QVERIFY(editor->textCursor().hasSelection());
            const auto sentinel = QStringLiteral("synthetic clipboard sentinel");
            QApplication::clipboard()->setText(sentinel);
            QTest::keyClick(editor, Qt::Key_Return, Qt::ControlModifier);
            QTRY_VERIFY(result->isVisible() && pageFor(result)->verticalScrollBar()->value() > 0);
            auto *focus = window.focusWidget();
            QVERIFY(focus);
            QTest::keySequence(focus, QKeySequence::Copy);
            QVERIFY(QApplication::clipboard()->text() == sentinel);
            QTest::keyClick(focus, Qt::Key_X);
            QVERIFY(editor->exactUtf8() == before);
            QVERIFY(result->isVisible());
            QVERIFY(result->isAncestorOf(focus) && fullyVisible(focus));
            auto *accessible = QAccessible::queryAccessibleInterface(focus);
            QVERIFY(accessible && accessible->state().focusable);
            QCOMPARE(accessible->text(QAccessible::Name), title);
        };
        pasteIntoCreate(window, QStringLiteral("synthetic selected source"));
        submit(required<ExactTextEdit>(&window, "secretInput"), required<QWidget>(&window, "createdResult"),
               QStringLiteral("Recovery shares"));
        QTRY_VERIFY(required<QPushButton>(&window, "copyShare2")->isEnabled());
        QVERIFY(!save->isEnabled());
        auto *second = required<QPlainTextEdit>(&window, "generatedShare2");
        second->setFocus();
        QVERIFY(save->isEnabled());
        QCOMPARE(save->text(), QStringLiteral("Save Share 2…"));
        const auto share1 = required<QPlainTextEdit>(&window, "generatedShare1")->toPlainText();
        const auto share2 = second->toPlainText();
        chooseRecover(window);
        pasteRecovery(window, share1);
        pasteRecovery(window, share2);
        submit(required<ExactTextEdit>(&window, "recoveryShare1"), required<QWidget>(&window, "recoveryResult"),
               QStringLiteral("Recovered secret"));
        QVERIFY(save->isEnabled());
        QVERIFY(fullyVisible(required<QPushButton>(&window, "saveRecoveredButton")));
    }
    void largeSetRevealsOnlyTheStartAndResetsToTheForm() {
        DesktopWindow window;
        window.show();
        pasteIntoCreate(window, QStringLiteral("synthetic larger set"));
        required<QSpinBox>(&window, "shareCountInput")->setValue(255);
        required<QPushButton>(&window, "createButton")->click();
        auto *results = required<QWidget>(&window, "createdResult");
        auto *page = pageFor(results);
        QTRY_VERIFY(results->isVisible());
        QTRY_COMPARE(results->mapTo(page->viewport(), QPoint()).y(), 0);
        QVERIFY(fullyVisible(required<QPlainTextEdit>(&window, "generatedShare2")));
        QVERIFY(!fullyVisible(required<QPlainTextEdit>(&window, "generatedShare255")));
        required<QAction>(&window, "startOverAction")->trigger();
        QTRY_COMPARE(page->verticalScrollBar()->maximum(), 0);
        QCOMPARE(page->verticalScrollBar()->value(), 0);
        QVERIFY(fullyVisible(required<QWidget>(&window, "createSurface")));
    }
    void resizingKeepsTheVisibleGeneratedShareAndSaveTarget() {
        DesktopWindow window;
        const QSize large(900, 800);
        window.resize(large);
        window.show();
        QVERIFY(QTest::qWaitForWindowExposed(&window));
        activateForShortcuts(window);
        QTRY_VERIFY(required<QAction>(&window, "openAction")->isEnabled());
        auto *secret = required<ExactTextEdit>(&window, "secretInput");
        QTest::keyClick(secret, Qt::Key_X);
        required<QSpinBox>(&window, "shareCountInput")->setValue(255);
        auto *split = required<QPushButton>(&window, "createButton");
        QTRY_VERIFY(split->isEnabled());
        split->click();
        auto *result = required<QWidget>(&window, "createdResult");
        auto *page = pageFor(result);
        auto *viewport = page->viewport();
        QTRY_VERIFY(result->isVisible() && result->mapTo(viewport, QPoint()).y() == 0);
        auto *share = required<QPlainTextEdit>(&window, "generatedShare200");
        auto *card = share->parentWidget();
        auto *save = required<QAction>(&window, "saveAction");
        QTRY_VERIFY_WITH_TIMEOUT(required<QPushButton>(&window, "saveShare200")->isEnabled(), 10'000);
        window.resize(window.minimumSize());
        QCoreApplication::processEvents();
        QCOMPARE(result->mapTo(viewport, QPoint()).y(), 0);
        QCOMPARE(window.focusWidget(), result->focusProxy());
        window.resize(large);
        QTRY_COMPARE(result->mapTo(viewport, QPoint()).y(), 0);
        auto *first = required<QPlainTextEdit>(&window, "generatedShare1");
        first->setFocus();
        page->verticalScrollBar()->setValue(result->y() - 24);
        QCOMPARE(result->mapTo(viewport, QPoint()).y(), 24);
        QVERIFY(fullyVisible(first->parentWidget()));
        window.resize(window.minimumSize());
        QCoreApplication::processEvents();
        QVERIFY(fullyVisible(first->parentWidget()));
        QCOMPARE(window.focusWidget(), first);
        QCOMPARE(save->text(), QStringLiteral("Save Share 1…"));
        window.resize(large);
        share->setFocus();
        page->ensureWidgetVisible(card);
        QVERIFY(fullyVisible(card));
        for (const auto &size : {window.minimumSize(), large}) {
            window.resize(size);
            QCoreApplication::processEvents();
            QVERIFY(fullyVisible(card));
            QCOMPARE(window.focusWidget(), share);
            QVERIFY(save->isEnabled());
            QCOMPARE(save->text(), QStringLiteral("Save Share 200…"));
        }
        // Scrolling away leaves Save on the focused row, but resize should follow the viewport.
        auto *later = required<QWidget>(&window, "shareCard235");
        page->verticalScrollBar()->setValue(later->mapTo(page->widget(), QPoint()).y() - 24);
        QVERIFY(fullyVisible(later) && !fullyVisible(card));
        window.resize(window.minimumSize());
        QCoreApplication::processEvents();
        QVERIFY(fullyVisible(later));
        QCOMPARE(window.focusWidget(), share);
        QCOMPARE(save->text(), QStringLiteral("Save Share 200…"));
        required<QPushButton>(&window, "createdInputsButton")->click();
        window.resize(large);
        QTRY_COMPARE(page->verticalScrollBar()->value(), 0);
        QCOMPARE(window.focusWidget(), secret);
        QVERIFY(!save->isEnabled() && result->isVisible());
    }
    void protectionSwitchUsesOnlyItsTrackAndKeepsKeyboardFocus() {
        DesktopWindow window;
        window.show();
        QVERIFY(QTest::qWaitForWindowExposed(&window));
        activateForShortcuts(window);
        auto *toggle = required<QCheckBox>(&window, "protectWithPassphrase");
        auto *accessible = QAccessible::queryAccessibleInterface(toggle);
        QVERIFY(accessible);
        QCOMPARE(accessible->role(), QAccessible::CheckBox);
        QCOMPARE(accessible->text(QAccessible::Name), QStringLiteral("Protect with passphrase"));
        auto *editor = required<ExactTextEdit>(&window, "secretInput");
        editor->setFocus();
        QTRY_VERIFY(editor->hasFocus());
        const auto click = [&](QPoint pos) {
            QTest::mouseClick(window.windowHandle(), Qt::LeftButton, Qt::NoModifier, toggle->mapTo(&window, pos));
        };
        const int y = toggle->height() / 2;
        const int x = toggle->width() - 36;
        for (const auto &point : {QPoint(27, y), QPoint(60, y), toggle->rect().center(),
                                  QPoint(x, 2), QPoint(x + 22, y), QPoint(x - 17, y - 10)}) {
            click(point);
            QVERIFY(!toggle->isChecked());
            QCOMPARE(window.focusWidget(), editor);
        }
        click(QPoint(x, y));
        QVERIFY(accessible->state().checked);
        QTRY_VERIFY(toggle->hasFocus());
        QVERIFY(toggle->focusPolicy() & Qt::TabFocus);
        QVERIFY(!toggle->testAttribute(Qt::WA_MacShowFocusRect));
        const auto focused = toggle->grab().toImage();
        const auto scale = focused.devicePixelRatio();
        QCOMPARE(focused.pixelColor(int(x * scale), int((y - 14) * scale)), DesktopStyle::accent());
        click(QPoint(60, y));
        QVERIFY(toggle->isChecked());
        QCOMPARE(window.focusWidget(), toggle);
        QTest::keyClick(toggle, Qt::Key_Space);
        QVERIFY(!toggle->isChecked());
    }
    void protectionFieldsExpandDownAndRestoreOnlyAutomaticHeight() {
        DesktopWindow window;
        window.move(window.screen()->availableGeometry().topLeft());
        window.show();
        QVERIFY(QTest::qWaitForWindowExposed(&window));
        auto *toggle = required<QCheckBox>(&window, "protectWithPassphrase");
        auto *editor = required<ExactTextEdit>(&window, "secretInput");
        auto *settings = required<QFrame>(&window, "settings");
        auto *field = required<ExactTextEdit>(&window, "createPassphrase");
        auto *split = required<QPushButton>(&window, "createButton");
        // Offscreen Qt puts its menu inside the default window, leaving the form in compact mode.
        for (const QSize size : {window.size(), window.size() + QSize(0, 24), window.minimumSize()}) {
            window.resize(size);
            QCoreApplication::processEvents();
            const int room = window.screen()->availableGeometry().bottom() - window.frameGeometry().bottom();
            if (room < field->parentWidget()->heightForWidth(toggle->width())) {
                if (size == window.minimumSize())
                    return QTest::qSkip("Screen cannot fit the expanded minimum window", __FILE__, __LINE__);
                continue;
            }
            const auto top = window.frameGeometry().topLeft();
            const auto source = editor->geometry();
            const auto settingsTop = settings->pos();
            const auto track = toggle->mapTo(&window, QPoint());
            const int actionY = split->mapTo(&window, QPoint()).y();
            toggle->setChecked(true);
            QCoreApplication::processEvents();
            const int growth = window.height() - size.height();
            QVERIFY(growth > 0);
            QCOMPARE(growth, field->parentWidget()->height());
            QCOMPARE(window.frameGeometry().topLeft(), top);
            QCOMPARE(editor->geometry(), source);
            QCOMPARE(settings->pos(), settingsTop);
            QCOMPARE(toggle->mapTo(&window, QPoint()), track);
            QCOMPARE(split->mapTo(&window, QPoint()).y(), actionY + growth);
            QVERIFY(fullyVisible(field) && fullyVisible(split));
            QCOMPARE(pageFor(field)->verticalScrollBar()->maximum(), 0);
            toggle->setChecked(false);
            QTRY_COMPARE(window.size(), size);
            QVERIFY(!field->isVisible());
        }
        toggle->setChecked(true);
        const auto manual = window.minimumSize() + QSize(10, 10);
        window.resize(manual);
        toggle->setChecked(false);
        QCOMPARE(window.size(), manual);
        for (const auto *action : {"startOverAction", "combineModeAction"}) {
            toggle->setChecked(true);
            QVERIFY(window.height() > manual.height());
            required<QAction>(&window, action)->trigger();
            QTRY_COMPARE(window.size(), manual);
            QVERIFY(!toggle->isChecked());
        }
    }
    void protectionFieldsUseSpareSpaceAndRespectScreenBounds() {
        DesktopWindow window;
        window.setFileServicesForTests(std::make_shared<FileIo>(), [] {
            return QStringLiteral(SAFEPARTS_REPO_ROOT
                "/crates/safeparts_core/tests/fixtures/share_compatibility/v2-unprotected/base64url.txt");
        }, {}, {});
        window.show();
        QVERIFY(QTest::qWaitForWindowExposed(&window));
        auto *toggle = required<QCheckBox>(&window, "protectWithPassphrase");
        auto *open = required<QAction>(&window, "openAction");
        QTRY_VERIFY(open->isEnabled());
        open->trigger();
        QTRY_VERIFY(fullyVisible(required<QLabel>(&window, "secretFileMetadata")));
        const auto initial = window.size();
        toggle->setChecked(true);
        QCoreApplication::processEvents();
        QCOMPARE(window.size(), initial);
        auto *split = required<QPushButton>(&window, "createButton");
        QVERIFY(fullyVisible(split));
        toggle->setChecked(false);
        required<QPushButton>(&window, "useTextSecretButton")->click();
        window.resize(window.minimumSize());
        const auto screen = window.screen()->availableGeometry();
        window.move(screen.left(), screen.bottom() - window.frameGeometry().height() + 1);
        QCoreApplication::processEvents();
        const int bottomLimit = std::max(screen.bottom(), window.frameGeometry().bottom());
        toggle->setChecked(true);
        QCoreApplication::processEvents();
        QTRY_VERIFY(fullyVisible(split));
        QVERIFY(window.frameGeometry().bottom() <= bottomLimit);
        toggle->setChecked(false);
        QCOMPARE(window.size(), window.minimumSize());

        // Avoid moving a native desktop session into fullscreen during the action suite.
        if (QGuiApplication::platformName() == QStringLiteral("offscreen")) {
            for (const auto state : {Qt::WindowMaximized, Qt::WindowFullScreen}) {
                window.setWindowState(state);
                QCoreApplication::processEvents();
                const auto managed = window.geometry();
                toggle->setChecked(true);
                QCoreApplication::processEvents();
                QCOMPARE(window.geometry(), managed);
                toggle->setChecked(false);
                QVERIFY(window.windowState().testFlag(state));
                QCOMPARE(window.geometry(), managed);
            }
        }
    }
    void resultsAndNewFieldsScrollIntoView() {
        const QString evidence = qEnvironmentVariable("DESKTOP_POLISH_SCREENSHOTS");
        auto *hints = QGuiApplication::styleHints();
        const auto restoreScheme = qScopeGuard([hints] { hints->unsetColorScheme(); });
        for (bool dark : {false, true}) {
            hints->setColorScheme(dark ? Qt::ColorScheme::Dark : Qt::ColorScheme::Light);
            DesktopWindow window;
            window.show();
            QVERIFY(QTest::qWaitForWindowExposed(&window));
            activateForShortcuts(window);
            const auto capture = [&](const QString &state) {
                if (evidence.isEmpty())
                    return;
                QDir().mkpath(evidence);
                QTest::qWait(600);
                QVERIFY(window.grab().save(evidence + '/' + state + (dark ? "-dark.png" : "-light.png")));
            };
            pasteIntoCreate(window, QStringLiteral("Example: garden journals, volume 3"));
            auto *protect = required<QCheckBox>(&window, "protectWithPassphrase");
            protect->setChecked(true);
            auto *split = required<QPushButton>(&window, "createButton");
            QTRY_VERIFY(fullyVisible(split));
            for (const auto *name : {"createPassphrase", "confirmPassphrase"}) {
                auto *field = required<ExactTextEdit>(&window, name);
                QCOMPARE(field->lineWrapMode(), QPlainTextEdit::NoWrap);
                QTRY_COMPARE(field->verticalScrollBar()->maximum(), 0);
            }
            capture(QStringLiteral("split-expanded"));
            protect->setChecked(false);
            const auto first = createAndCopy(window, 1);
            QVERIFY(!first.isEmpty());
            auto *share = required<QPlainTextEdit>(&window, "generatedShare1");
            QTRY_VERIFY(fullyVisible(share->parentWidget()));
            QVERIFY(fullyVisible(required<QPushButton>(&window, "saveShare1")));
            auto *bar = pageFor(share)->verticalScrollBar();
            auto *results = required<QWidget>(&window, "createdResult");
            auto *viewport = pageFor(share)->viewport();
            QTRY_VERIFY(results->mapTo(viewport, QPoint()).y() >= 0);
            QVERIFY(results->mapTo(viewport, QPoint()).y() < 40);
            QVERIFY(fullyVisible(required<QPlainTextEdit>(&window, "generatedShare2")));
            QVERIFY(fullyVisible(required<QPlainTextEdit>(&window, "generatedShare3")));
            capture(QStringLiteral("split-revealed"));
            bar->setValue(bar->maximum() - 18);
            const int position = bar->value();
            QCOMPARE(createAndCopy(window, 1), first);
            QCOMPARE(bar->value(), position);
            capture(QStringLiteral("split-results"));
            const auto second = createAndCopy(window, 2);
            chooseRecover(window);
            QCOMPARE(bar->value(), 0);
            pasteRecovery(window, first);
            pasteRecovery(window, second);
            auto *combine = required<QPushButton>(&window, "recoverButton");
            QVERIFY(combine->isEnabled());
            capture(QStringLiteral("combine-ready"));
            window.resize(window.minimumSize());
            combine->click();
            QTRY_VERIFY(fullyVisible(required<QWidget>(&window, "recoveryResult")));
            QVERIFY(fullyVisible(required<QPushButton>(&window, "saveRecoveredButton")));
            capture(QStringLiteral("combine-result"));
            auto *add = required<QPushButton>(&window, "addRecoveryShareButton");
            add->click();
            auto *third = required<ExactTextEdit>(&window, "recoveryShare3");
            QTRY_VERIFY(fullyVisible(third));
            QCOMPARE(window.focusWidget(), third);
            capture(QStringLiteral("combine-scroll"));
        }
    }
    void shareEditorsReflowWithoutChangingBytes_data() {
        QTest::addColumn<int>("encoding");
        QTest::newRow("Words") << 3;
        QTest::newRow("Base64url") << 1;
    }
    void shareEditorsReflowWithoutChangingBytes() {
        QFETCH(int, encoding);
        DesktopWindow window;
        window.show();
        QVERIFY(QTest::qWaitForWindowExposed(&window));
        selectEncoding(window, "createEncoding", encoding);
        const QString secret = QStringLiteral("Example: garden journals, volume 3. ").repeated(6);
        pasteIntoCreate(window, secret);
        QCOMPARE(required<ExactTextEdit>(&window, "secretInput")->lineWrapMode(), QPlainTextEdit::NoWrap);
        const QString first = createAndCopy(window, 1);
        const QString second = createAndCopy(window, 2);
        QVERIFY(!first.isEmpty() && !second.isEmpty());
        const auto checkReflow = [&](QPlainTextEdit *editor) {
            QCOMPARE(editor->blockCount(), 1);
            const auto lines = [editor] { return editor->document()->firstBlock().layout()->lineCount(); };
            QTRY_VERIFY(lines() > 1);
            const int compactLines = lines();
            QCOMPARE(editor->horizontalScrollBar()->maximum(), 0);
            const int split = editor->document()->firstBlock().layout()->lineAt(1).textStart();
            QVERIFY(split >= 5 && split + 5 <= first.size());
            if (encoding == 3)
                QVERIFY(first.at(split - 1).isSpace());
            const auto initial = window.size();
            window.resize(1200, 850);
            QTRY_VERIFY(lines() > 1 && lines() < compactLines);
            QCOMPARE(editor->horizontalScrollBar()->maximum(), 0);
            window.resize(initial);
            QTRY_COMPARE(lines(), compactLines);
            QVERIFY(editor->toPlainText() == first);
            QTextCursor selection = editor->textCursor();
            selection.setPosition(split - 5);
            selection.setPosition(split + 5, QTextCursor::KeepAnchor);
            editor->setTextCursor(selection);
            QApplication::clipboard()->clear();
            QTest::keySequence(editor, QKeySequence::Copy);
            QVERIFY(QApplication::clipboard()->text() == first.mid(split - 5, 10));
        };
        auto *display = required<QPlainTextEdit>(&window, "generatedShare1");
        QCOMPARE(display->verticalScrollBar()->value(), 0);
        QVERIFY(display->verticalScrollBar()->maximum() > 0);
        checkReflow(display);
        chooseRecover(window);
        pasteRecovery(window, first);
        auto *input = required<ExactTextEdit>(&window, "recoveryShare1");
        QCOMPARE(input->textCursor().position(), first.size());
        checkReflow(input);
        QVERIFY(input->exactUtf8() == first.toUtf8());
        pasteRecovery(window, second);
        auto *combine = required<QPushButton>(&window, "recoverButton");
        QTRY_VERIFY(combine->isEnabled());
        combine->click();
        auto *recovered = required<QPlainTextEdit>(&window, "recoveredText");
        QTRY_VERIFY(recovered->isVisible());
        QCOMPARE(recovered->lineWrapMode(), QPlainTextEdit::NoWrap);
        QVERIFY(recovered->toPlainText() == secret);
    }
    void shareWrappingIsBoundedBeforeLayout() {
        DesktopWindow window;
        window.show();
        selectEncoding(window, "createEncoding", 1);
        constexpr int limit = 8 * 1024;
        pasteIntoCreate(window, QString(limit, QLatin1Char('x')));
        const QString large = createAndCopy(window, 1);
        QVERIFY(large.size() > limit);
        auto *display = required<QPlainTextEdit>(&window, "generatedShare1");
        QCOMPARE(display->lineWrapMode(), QPlainTextEdit::NoWrap);
        QVERIFY(display->horizontalScrollBar()->maximum() > 0);

        chooseRecover(window);
        auto *input = required<ExactTextEdit>(&window, "recoveryShare1");
        connect(input->document(), &QTextDocument::contentsChange, input, [input](int, int removed, int) {
            if (removed > limit || input->exactUtf8Size() > limit)
                QCOMPARE(input->lineWrapMode(), QPlainTextEdit::NoWrap);
        });
        const QByteArray boundary = QByteArray(limit - 2, 'x') + "\xc3\xa9";
        QVERIFY(input->setExactUtf8(boundary, true));
        QCOMPARE(input->lineWrapMode(), QPlainTextEdit::WidgetWidth);
        QTest::keyClick(input, Qt::Key_X);
        QCOMPARE(input->lineWrapMode(), QPlainTextEdit::NoWrap);
        QTest::keyClick(input, Qt::Key_Backspace);
        QCOMPARE(input->lineWrapMode(), QPlainTextEdit::WidgetWidth);
        QVERIFY(input->exactUtf8() == boundary);
        QCOMPARE(input->horizontalScrollBar()->maximum(), 0);

        input->selectAll();
        QApplication::clipboard()->setText(large);
        input->paste();
        QCOMPARE(input->lineWrapMode(), QPlainTextEdit::NoWrap);
        QVERIFY(input->exactUtf8() == large.toUtf8());
        input->selectAll();
        QTest::keyClick(input, Qt::Key_X);
        QCOMPARE(input->lineWrapMode(), QPlainTextEdit::WidgetWidth);
        QCOMPARE(input->horizontalScrollBar()->maximum(), 0);
        QVERIFY(input->setExactUtf8(large.toUtf8(), true));
        QCOMPARE(input->lineWrapMode(), QPlainTextEdit::NoWrap);
        input->clearExact();
        QCOMPARE(input->lineWrapMode(), QPlainTextEdit::WidgetWidth);
    }
    void editorsUseWindowSpaceAndShrinkWithoutLosingWork() {
        DesktopWindow window;
        window.resize(window.minimumSize());
        window.show();
        QVERIFY(QTest::qWaitForWindowExposed(&window));
        activateForShortcuts(window);
        const auto checkResize = [&](QPlainTextEdit *editor, QPushButton *action) {
            auto *page = pageFor(editor);
            auto *bar = page->verticalScrollBar();
            if (editor->isReadOnly())
                QTRY_VERIFY(bar->value() > 0 && fullyVisible(editor));
            else
                QTRY_COMPARE(bar->maximum(), 0);
            const auto compact = editor->size();
            const auto compactWindow = window.size();
            const auto buttonSize = action->size();
            const auto text = editor->toPlainText();
            editor->setFocus();
            QCOMPARE(window.focusWidget(), editor);
            recordResize(window, editor);
            window.resize(1200, 850);
            if (editor->isReadOnly()) {
                // The form and result each fill one viewport at this size.
                QTRY_COMPARE(bar->maximum(), page->viewport()->height());
                QTRY_COMPARE(bar->value(), bar->maximum());
            } else {
                QTRY_COMPARE(bar->maximum(), 0);
            }
            recordResize(window, editor);
            const auto gain = window.size() - compactWindow;
            QVERIFY(editor->width() - compact.width() >= gain.width());
            QVERIFY(editor->height() > compact.height());
            // Leave room for the larger panel gaps and padding outside compact mode.
            if (!editor->isReadOnly())
                QVERIFY(editor->height() - compact.height() >= (gain.height() - 48) / 2);
            QVERIFY(fullyVisible(editor) && fullyVisible(action));
            QCOMPARE(action->size(), buttonSize);
            QCOMPARE(window.focusWidget(), editor);
            window.resize(compactWindow);
            QTRY_COMPARE(editor->size(), compact);
            QCOMPARE(window.focusWidget(), editor);
            if (editor->isReadOnly())
                QTRY_COMPARE(bar->value(), bar->maximum());
            else
                QTRY_COMPARE(bar->maximum(), 0);
            QVERIFY(fullyVisible(action));
            QVERIFY(editor->toPlainText() == text);
        };
        auto *secret = required<ExactTextEdit>(&window, "secretInput");
        const QByteArray example("Example: garden journals, volume 3\nSpring planting notes");
        QVERIFY(secret->setExactUtf8(example));
        auto *split = required<QPushButton>(&window, "createButton");
        QTRY_VERIFY(split->isEnabled());
        checkResize(secret, split);
        split->click();
        QTRY_VERIFY(required<QWidget>(&window, "createdResult")->isVisible());
        auto *save = required<QPushButton>(&window, "saveShare1");
        QTRY_VERIFY(save->isEnabled());
        auto *first = required<QPlainTextEdit>(&window, "generatedShare1");
        checkResize(first, save);
        QVERIFY(secret->exactUtf8() == example);
        const auto share1 = first->toPlainText().toUtf8();
        const auto share2 = required<QPlainTextEdit>(&window, "generatedShare2")->toPlainText().toUtf8();
        chooseRecover(window);
        auto *field = required<ExactTextEdit>(&window, "recoveryShare1");
        QVERIFY(field->setExactUtf8(share1));
        QVERIFY(required<ExactTextEdit>(&window, "recoveryShare2")->setExactUtf8(share2));
        auto *combine = required<QPushButton>(&window, "recoverButton");
        QTRY_VERIFY(combine->isEnabled());
        checkResize(field, combine);
        combine->click();
        auto *saveRecovered = required<QPushButton>(&window, "saveRecoveredButton");
        QTRY_VERIFY(saveRecovered->isVisible());
        auto *recovered = required<QPlainTextEdit>(&window, "recoveredText");
        checkResize(recovered, saveRecovered);
        QVERIFY(recovered->toPlainText().toUtf8() == example);
    }
    void rejectedShareCountsBlockSplitUntilCorrected() {
        DesktopWindow window;
        window.show();
        QVERIFY(QTest::qWaitForWindowExposed(&window));
        activateForShortcuts(window);
        auto *secret = required<ExactTextEdit>(&window, "secretInput");
        auto *split = required<QPushButton>(&window, "createButton");
        auto *primary = required<QAction>(&window, "primaryAction");
        auto *status = required<QLabel>(&window, "createStatus");
        auto *needed = required<QSpinBox>(&window, "thresholdInput");
        auto *count = required<QSpinBox>(&window, "shareCountInput");
        QSignalSpy creates(&window, &DesktopWindow::requestCreate);
        const auto replace = [](QSpinBox *input, const char *text) {
            input->setFocus();
            input->selectAll();
            QTest::keyClicks(input, text);
        };
        const auto checkBlocked = [&](const QString &field) {
            QVERIFY(!split->isEnabled() && !primary->isEnabled());
            QVERIFY(status->isVisible() && status->text().contains(field));
            QTest::keyClick(window.focusWidget(), Qt::Key_Return, Qt::ControlModifier);
            split->click();
            QVERIFY(QMetaObject::invokeMethod(&window, "createShares", Qt::DirectConnection));
            QVERIFY(creates.isEmpty());
        };
        QTest::keyClick(secret, Qt::Key_X);
        QTRY_VERIFY(split->isEnabled());
        replace(needed, "42"); // Qt can restore the original selection after rejecting the 4.
        checkBlocked(QStringLiteral("Needed to recover"));
        QTest::keySequence(needed, QKeySequence::SelectAll);
        QTest::keyClick(needed, Qt::Key_2);
        QVERIFY(split->isEnabled() && primary->isEnabled());
        replace(needed, "10"); // Qt accepts the 1 and rejects the 0 at the initial maximum of 3.
        QCOMPARE(count->value(), 3);
        checkBlocked(QStringLiteral("Needed to recover"));
        replace(count, "20");
        QCOMPARE(count->value(), 20);
        QCOMPARE(needed->value(), 1);
        QVERIFY(!required<QPushButton>(&window, "thresholdInputMinus")->isEnabled());
        checkBlocked(QStringLiteral("Needed to recover"));
        secret->setFocus();
        checkBlocked(QStringLiteral("Needed to recover"));
        replace(needed, "10");
        QCOMPARE(needed->value(), 10);
        QCOMPARE(count->value(), 20);
        QVERIFY(split->isEnabled() && primary->isEnabled());

        replace(count, "15");
        replace(needed, "190"); // Qt rejects the 9 but accepts the trailing 0.
        QCOMPARE(needed->value(), 10);
        checkBlocked(QStringLiteral("Needed to recover"));
        replace(count, "200");
        QCOMPARE(count->value(), 200);
        checkBlocked(QStringLiteral("Needed to recover"));
        replace(needed, "10");
        QVERIFY(split->isEnabled() && primary->isEnabled());

        replace(count, "2590"); // 259 is rejected but 250 is valid.
        QCOMPARE(count->value(), 250);
        checkBlocked(QStringLiteral("Shares to create"));
        count->setFocus();
        QTest::keyClick(count, Qt::Key_End);
        QTest::keyClick(count, Qt::Key_Backspace);
        QCOMPARE(count->value(), 25);
        QVERIFY(split->isEnabled() && primary->isEnabled());

        replace(count, "256");
        QCOMPARE(count->value(), 25);
        QCOMPARE(needed->value(), 10);
        checkBlocked(QStringLiteral("Shares to create"));
        replace(needed, "25");
        QVERIFY(!required<QPushButton>(&window, "thresholdInputPlus")->isEnabled());
        QVERIFY(!required<QPushButton>(&window, "shareCountInputMinus")->isEnabled());
        checkBlocked(QStringLiteral("Shares to create"));
        required<QPushButton>(&window, "shareCountInputPlus")->click();
        QCOMPARE(count->value(), 26);
        QVERIFY(split->isEnabled() && primary->isEnabled());

        replace(needed, "2");
        replace(count, "3");
        replace(needed, "20");
        replace(count, "3x");
        checkBlocked(QStringLiteral("Needed to recover"));
        replace(needed, "2");
        checkBlocked(QStringLiteral("Shares to create"));
        required<QAction>(&window, "startOverAction")->trigger();
        QCOMPARE(needed->value(), 2);
        QCOMPARE(count->value(), 3);
        QTRY_VERIFY(required<QAction>(&window, "openAction")->isEnabled());
        QTest::keyClick(secret, Qt::Key_X);
        QTRY_VERIFY(split->isEnabled() && primary->isEnabled());
        QVERIFY(creates.isEmpty());
    }
    void splitRequirementsFollowKeyboardEdits() {
        DesktopWindow window;
        window.show();
        QVERIFY(QTest::qWaitForWindowExposed(&window));
        activateForShortcuts(window);
        QTRY_VERIFY(required<QAction>(&window, "openAction")->isEnabled());
        auto *secret = required<ExactTextEdit>(&window, "secretInput");
        auto *split = required<QPushButton>(&window, "createButton");
        auto *primary = required<QAction>(&window, "primaryAction");
        auto *summary = required<QLabel>(&window, "createSummary");
        auto *status = required<QLabel>(&window, "createStatus");
        auto *needed = required<QSpinBox>(&window, "thresholdInput");
        auto *count = required<QSpinBox>(&window, "shareCountInput");
        QSignalSpy creates(&window, &DesktopWindow::requestCreate);
        QCOMPARE(needed->value(), 2);
        QCOMPARE(count->value(), 3);
        QVERIFY(needed->mapTo(&window, QPoint()).x() < count->mapTo(&window, QPoint()).x());
        QCOMPARE(summary->text(), QStringLiteral("Recover with 2 of 3 shares."));
        QVERIFY(!split->isEnabled() && !primary->isEnabled());
        QTest::keyClick(secret, Qt::Key_Space);
        QVERIFY(split->isEnabled() && primary->isEnabled());
        for (auto *input : {needed, count}) {
            input->setFocus();
            input->selectAll();
            QTest::keyClick(input, Qt::Key_Backspace);
            QVERIFY(!input->hasAcceptableInput());
            QCOMPARE(status->text(), input == needed ? QStringLiteral("Needed to recover: 1–3.")
                                                     : QStringLiteral("Shares to create: 2–255."));
            QVERIFY(!split->isEnabled() && !primary->isEnabled());
            QTest::keyClick(input, Qt::Key_Return, Qt::ControlModifier);
            QVERIFY(creates.isEmpty());
            secret->setFocus();
            QVERIFY(input->hasAcceptableInput() && split->isEnabled() && primary->isEnabled());
        }
        const auto step = [&](const char *name) {
            auto *button = required<QPushButton>(&window, name);
            QVERIFY(!button->accessibleName().isEmpty() && !button->icon().isNull());
            QVERIFY(button->focusPolicy() & Qt::TabFocus);
            button->setFocus();
            QTest::keyClick(button, Qt::Key_Space);
        };
        // The inset focus highlight must leave the edges of both buttons clickable.
        QTest::mouseClick(required<QPushButton>(&window, "thresholdInputPlus"),
                          Qt::LeftButton, Qt::NoModifier, QPoint(0, 14));
        QCOMPARE(needed->value(), 3);
        auto *minus = required<QPushButton>(&window, "thresholdInputMinus");
        QTest::mouseClick(minus, Qt::LeftButton, Qt::NoModifier, QPoint(minus->width() - 1, 14));
        QCOMPARE(needed->value(), 2);
        step("thresholdInputPlus");
        QCOMPARE(needed->value(), 3);
        auto *neededPlus = required<QPushButton>(&window, "thresholdInputPlus");
        auto *countMinus = required<QPushButton>(&window, "shareCountInputMinus");
        auto *countPlus = required<QPushButton>(&window, "shareCountInputPlus");
        QCOMPARE(needed->maximum(), 3);
        QCOMPARE(count->minimum(), 3);
        QVERIFY(!neededPlus->isEnabled() && !countMinus->isEnabled());
        QTest::keyClick(needed, Qt::Key_Up);
        QTest::keyClick(count, Qt::Key_Down);
        for (auto *input : {needed, count}) {
            auto *accessible = QAccessible::queryAccessibleInterface(input);
            QVERIFY(accessible && accessible->valueInterface());
            accessible->valueInterface()->setCurrentValue(input == needed ? 4 : 2);
        }
        QCOMPARE(needed->value(), 3);
        QCOMPARE(count->value(), 3);
        needed->setFocus();
        needed->selectAll();
        QTest::keyClick(needed, Qt::Key_4);
        QCOMPARE(needed->value(), 3);
        QVERIFY(!split->isEnabled() && !primary->isEnabled());
        QTest::keyClick(needed, Qt::Key_Return);
        QVERIFY(!split->isEnabled() && !primary->isEnabled());
        needed->selectAll();
        QTest::keyClick(needed, Qt::Key_3);
        QVERIFY(split->isEnabled() && primary->isEnabled());
        count->setFocus();
        count->selectAll();
        QTest::keyClick(count, Qt::Key_2);
        QVERIFY(!count->hasAcceptableInput() && !split->isEnabled() && !primary->isEnabled());
        QCOMPARE(status->text(), QStringLiteral("Shares to create: 3–255."));
        secret->setFocus();
        QCOMPARE(count->value(), 3);
        QCOMPARE(summary->text(), QStringLiteral("Recover with 3 of 3 shares."));
        QVERIFY(summary->isVisible() && split->isEnabled() && primary->isEnabled());
        count->setFocus();
        count->selectAll();
        QTest::keyClicks(count, "25");
        QCOMPARE(count->value(), 25);
        QVERIFY(neededPlus->isEnabled() && countMinus->isEnabled());
        needed->setFocus();
        needed->selectAll();
        QTest::keyClicks(needed, "25");
        QCOMPARE(summary->text(), QStringLiteral("Recover with 25 of 25 shares."));
        step("thresholdInputMinus");
        step("shareCountInputMinus");
        QCOMPARE(summary->text(), QStringLiteral("Recover with 24 of 24 shares."));
        step("shareCountInputPlus");
        QVERIFY(neededPlus->isEnabled() && countMinus->isEnabled());
        for (int bound : {1, 255}) {
            if (bound == 1)
                needed->setValue(1);
            count->setValue(bound);
            needed->setValue(bound);
            QCOMPARE(needed->value(), bound);
            QCOMPARE(count->value(), bound);
            QVERIFY(!neededPlus->isEnabled() && !countMinus->isEnabled());
            QCOMPARE(minus->isEnabled(), bound != 1);
            QCOMPARE(countPlus->isEnabled(), bound != 255);
            if (bound == 1)
                QCOMPARE(summary->text(), QStringLiteral("Recover with one share."));
            required<QPushButton>(&window, "startOverButton")->click();
            QTRY_VERIFY(required<QAction>(&window, "openAction")->isEnabled());
            QCOMPARE(needed->value(), 2);
            QCOMPARE(count->value(), 3);
            QCOMPARE(needed->maximum(), 3);
            QCOMPARE(count->minimum(), 2);
            QVERIFY(minus->isEnabled() && neededPlus->isEnabled());
            QVERIFY(countMinus->isEnabled() && countPlus->isEnabled());
        }
        count->setValue(255);
        constexpr int limit = 16 * 1'048'576 / 255;
        QVERIFY(secret->setExactUtf8(QByteArray(limit, 'a')));
        QVERIFY(split->isEnabled() && primary->isEnabled());
        QTest::keyClick(secret, Qt::Key_X);
        QVERIFY(!split->isEnabled() && !primary->isEnabled());
        QVERIFY(status->text().contains(QStringLiteral("16 MiB")));
        QVERIFY(creates.isEmpty());
    }
    void darkAppearanceIgnoresLightPalette() {
        const auto original = QApplication::palette();
        const auto restore = qScopeGuard([original] {
            QApplication::styleHints()->unsetColorScheme();
            QApplication::setPalette(original);
        });
        QPalette light(Qt::white);
        light.setColor(QPalette::Window, Qt::white);
        light.setColor(QPalette::Text, Qt::black);
        QApplication::styleHints()->setColorScheme(Qt::ColorScheme::Light);
        QApplication::setPalette(light);
        DesktopStyle::configureApplication();
        QCOMPARE(QApplication::palette().color(QPalette::Window), QColor(0x0b1b2b));
        QCOMPARE(QApplication::palette().color(QPalette::Highlight), QColor(0x82dfca));

        DesktopWindow window;
        window.show();
        QVERIFY(QTest::qWaitForWindowExposed(&window));
        auto *secret = required<ExactTextEdit>(&window, "secretInput");
        const auto checkColors = [&] {
            QCOMPARE(window.palette().color(QPalette::Window), QColor(0x0b1b2b));
            QCOMPARE(secret->palette().color(QPalette::Text), QColor(0xf1f6fa));
            QCOMPARE(secret->palette().color(QPalette::PlaceholderText), QColor(0xb4c5d4));
            const auto image = secret->grab().toImage();
            QCOMPARE(image.pixelColor(image.rect().center()), QColor(0x102c48));
        };
        checkColors();
        QApplication::setPalette(light);
        QCoreApplication::processEvents();
        checkColors();
    }
    void productPolishLayoutAndMenus() {
        DesktopWindow window;
        window.show();
        QVERIFY(QTest::qWaitForWindowExposed(&window));
        activateForShortcuts(window);
        auto *secret = window.findChild<ExactTextEdit *>(QStringLiteral("secretInput"));
        QVERIFY(secret);
        QVERIFY(secret->exactUtf8().isEmpty());
        QTRY_VERIFY(required<QAction>(&window, "openAction")->isEnabled());
        QVERIFY(!required<QPushButton>(&window, "createButton")->isEnabled());
        QVERIFY(!required<QAction>(&window, "primaryAction")->isEnabled());
        QTest::keyClick(secret, Qt::Key_Return, Qt::ControlModifier);
        QVERIFY(!required<QWidget>(&window, "createdResult")->isVisible());
        auto *split = window.findChild<QAction *>(QStringLiteral("splitModeAction"));
        auto *combine = window.findChild<QAction *>(QStringLiteral("combineModeAction"));
        auto *reset = window.findChild<QAction *>(QStringLiteral("startOverAction"));
        QVERIFY(split && combine && reset);
        QVERIFY(secret->setExactUtf8("synthetic layout check"));
        split->trigger();
        QCOMPARE(secret->exactUtf8(), QByteArray("synthetic layout check"));
        const auto modeKey = combine->shortcut()[0];
        QTest::keyClick(&window, modeKey.key(), modeKey.keyboardModifiers());
        QVERIFY(secret->exactUtf8().isEmpty());
        auto *field = required<ExactTextEdit>(&window, "recoveryShare1");
        QVERIFY(field->setExactUtf8("synthetic active-mode input"));
        combine->trigger();
        QCOMPARE(field->exactUtf8(), QByteArray("synthetic active-mode input"));
        field->clearExact();
        auto *button = window.findChild<QPushButton *>(QStringLiteral("recoverButton"));
        auto *area = pageFor(button);
        QVERIFY(area);
        QCoreApplication::processEvents();
        qInfo() << "Combine content/viewport/default:" << area->widget()->minimumSizeHint() << area->viewport()->size() << window.size();
        QCOMPARE(area->verticalScrollBar()->maximum(), 0);
        reset->trigger();
        QTRY_VERIFY(required<QPushButton>(&window, "addRecoveryShareButton")->isEnabled());
        QVERIFY(required<QLabel>(&window, "recoveryStatus")->text().isEmpty());
        auto *hints = QGuiApplication::styleHints();
        const auto restoreScheme = qScopeGuard([hints] { hints->unsetColorScheme(); });
        const bool cocoa = QGuiApplication::platformName() == QStringLiteral("cocoa");
        const QString evidence = qEnvironmentVariable("DESKTOP_POLISH_SCREENSHOTS");
        const QSize initialSize = window.size();
        int menuHeight = 0;
#ifdef Q_OS_WIN
        menuHeight = window.menuBar()->sizeHint().height();
#endif
        QCOMPARE(initialSize, QSize(700, 560 + menuHeight));
        QCOMPARE(window.minimumSize(), QSize(600, 480 + menuHeight));
        auto *toolbar = required<QFrame>(&window, "toolbar");
        auto *selector = required<QTabBar>(&window, "modeSelector");
        QCOMPARE(toolbar->height(), 60);
        QCOMPARE(selector->parentWidget(), toolbar);
        QCOMPARE(required<QPushButton>(toolbar, "helpButton")->accessibleName(), QStringLiteral("Help"));
        for (bool dark : {false, true}) {
            const auto scheme = dark ? Qt::ColorScheme::Dark : Qt::ColorScheme::Light;
            hints->setColorScheme(scheme);
            QCoreApplication::processEvents();
            if (cocoa)
                QCOMPARE(hints->colorScheme(), scheme);
            const auto *secondary = required<QLabel>(&window, "recoveryStatus");
            QCOMPARE(secondary->palette().color(secondary->foregroundRole()), DesktopStyle::muted());
            for (QAction *mode : {split, combine}) {
                mode->trigger();
                for (bool minimum : {false, true}) {
                    window.resize(minimum ? window.minimumSize() : initialSize);
                    QTRY_VERIFY(required<QPushButton>(&window, "addRecoveryShareButton")->isEnabled());
                    QCoreApplication::processEvents();
                    auto *surface = required<QWidget>(&window, mode == split ? "createSurface" : "recoverSurface");
                    auto *page = pageFor(surface);
                    QCOMPARE(page->verticalScrollBarPolicy(), Qt::ScrollBarAsNeeded);
                    QTRY_COMPARE(page->verticalScrollBar()->maximum(), 0);
                    QVERIFY(qAbs(selector->geometry().center().x() - toolbar->rect().center().x()) <= 1);
                    QCOMPARE(page->mapTo(window.centralWidget(), QPoint()).y(), toolbar->geometry().bottom() + 1);
                    QCOMPARE(surface->mapTo(page->viewport(), QPoint()), QPoint(26, 0));
                    QTRY_COMPARE(surface->width(), page->viewport()->width() - 52);
                    QVERIFY(fullyVisible(surface));
                    if (!evidence.isEmpty())
                        QTest::qWait(600);
                    const QImage rendered = window.grab().toImage();
                    auto *editor = mode == split ? secret : required<ExactTextEdit>(&window, "recoveryShare1");
                    QCOMPARE(editor->palette().color(QPalette::Text), QColor(0xf1f6fa));
                    // Both system appearances must render the same dark editor and surrounding padding.
                    const QPoint center = editor->rect().center();
                    const auto checkPixel = [&](QPoint point, QColor expected) {
                        const QPoint pixel = editor->mapTo(&window, point) * rendered.devicePixelRatio();
                        QVERIFY(rendered.rect().contains(pixel));
                        QCOMPARE(rendered.pixelColor(pixel), expected);
                    };
                    if (!editor->hasFocus()) {
                        // Fractional DPI blends the one-pixel outline into its dark background.
                        const auto edge = editor->mapTo(&window, QPoint(0, center.y())) * rendered.devicePixelRatio();
                        QVERIFY(rendered.rect().contains(edge));
                        QVERIFY(rendered.pixelColor(edge).lightness() <= DesktopStyle::outline().lightness());
                    }
                    checkPixel(center, QColor(0x102c48));
                    checkPixel({-8, center.y()}, mode == split ? QColor(0x0b1b2b) : QColor(0x102c48));
                    if (!evidence.isEmpty()) {
                        QDir().mkpath(evidence);
                        QVERIFY(rendered.save(evidence + (mode == split ? "/split" : "/combine")
                            + (dark ? "-dark" : "-light") + (minimum ? "-minimum.png" : "-default.png")));
                    }
                }
            }
        }
        auto *bar = area->verticalScrollBar();
        required<QPushButton>(&window, "addRecoveryShareButton")->click();
        QTRY_VERIFY(bar->maximum() > 0);
        auto *third = required<ExactTextEdit>(&window, "recoveryShare3");
        QTRY_VERIFY(third->hasFocus());
        QTRY_VERIFY(fullyVisible(third));
        QCOMPARE(area->mapTo(&window, area->rect().bottomRight()), window.rect().bottomRight());
        qInfo() << "Page scroll style/transient/overlap/range" << bar->style()->metaObject()->className()
                << bar->style()->styleHint(QStyle::SH_ScrollBar_Transient, nullptr, bar)
                << bar->style()->pixelMetric(QStyle::PM_ScrollView_ScrollBarOverlap, nullptr, bar)
                << bar->maximum();
        area->ensureWidgetVisible(button);
        QTRY_VERIFY(fullyVisible(button));
        reset->trigger();
        QCOMPARE(bar->value(), 0);
        split->trigger();
        QVERIFY(secret->setExactUtf8("reset check"));
        const auto resetKey = reset->shortcut()[0];
        QTest::keyClick(secret, resetKey.key(), resetKey.keyboardModifiers());
        QVERIFY(secret->exactUtf8().isEmpty());
        window.findChild<QAction *>(QStringLiteral("closeAction"))->trigger();
        QVERIFY(!window.isVisible());
    }

    void create_copy_recover_preserves_exact_utf8_through_user_actions();
    void binary_file_create_share_save_load_and_exact_recovery_save();
    void file_dialog_cancellation_and_rejected_imports_preserve_state();
    void exact_file_byte_forms_and_empty_recovery_save();
    void share_save_feedback_tracks_only_the_latest_confirmed_export();
    void file_export_failures_preserve_share_identity();
    void stale_file_export_never_writes_after_edit();
    void file_workflow_storage_trace();
    void text_entry_preserves_content_and_bounds_typing_and_input_methods();
    void masked_passphrase_admission_and_disclosure_are_bounded();
    void protected_create_and_recovery_require_exact_confirmed_passphrase();
    void passphrase_edits_invalidate_outputs_and_lifecycle_clears_controls();
    void recoveryEditsRespectRetainedLimit() {
        const QStringList shares = fixtureText(QStringLiteral(
            "crates/safeparts_core/tests/fixtures/protected_surface_interoperability/desktop/base64url.txt"))
                                       .split(u'\n', Qt::SkipEmptyParts);
        QVERIFY(shares.size() >= 2);
        const QByteArray a = shares.at(0).toUtf8();
        const QByteArray b = shares.at(1).toUtf8();
        DesktopWindow window(defaultDesktopAllocationPolicy(), nullptr, a.size() + b.size());
        window.show();
        chooseRecover(window);
        QTRY_VERIFY(required<QPushButton>(&window, "addRecoveryShareButton")->isEnabled());
        auto *first = required<ExactTextEdit>(&window, "recoveryShare1");
        auto *second = required<ExactTextEdit>(&window, "recoveryShare2");
        auto *passphrase = required<ExactTextEdit>(&window, "recoveryPassphrase");
        auto *combine = required<QPushButton>(&window, "recoverButton");
        auto *display = required<QPlainTextEdit>(&window, "recoveredText");
        QVERIFY(first->setExactUtf8(a));
        QVERIFY(second->setExactUtf8(b));
        QTRY_VERIFY(passphrase->isVisible());
        QVERIFY(passphrase->setExactUtf8("issue-142 synthetic interoperability passphrase"));
        QTRY_VERIFY(combine->isEnabled());
        combine->click();
        QTRY_VERIFY(display->isVisible());

        int replacements = 0;
        connect(&window, &DesktopWindow::requestReplaceRecovery, &window, [&] { ++replacements; });
        QSignalSpy resets(&window, &DesktopWindow::requestReset);
        QSignalSpy refreshes(&window, &DesktopWindow::requestRefreshProtectedInspection);
        QSignalSpy firstEdits(first, &ExactTextEdit::exactTextChanged);
        QSignalSpy secondEdits(second, &ExactTextEdit::exactTextChanged);
        QTest::keyClick(first, Qt::Key_X);
        QVERIFY(first->exactUtf8() == a);
        auto *status = required<QLabel>(&window, "recoveryStatus");
        QVERIFY(status->text().contains(QStringLiteral("160 MiB")));

        second->moveCursor(QTextCursor::PreviousCharacter, QTextCursor::KeepAnchor);
        QInputMethodEvent ime;
        ime.setCommitString(QStringLiteral("é"));
        QApplication::sendEvent(second, &ime);
        QVERIFY(!second->setExactUtf8(b + 'x'));
        QVERIFY(second->exactUtf8() == b);
        QCOMPARE(second->textCursor().position(), b.size() - 1);
        QCOMPARE(second->textCursor().anchor(), b.size());
        QVERIFY(firstEdits.isEmpty() && secondEdits.isEmpty());
        QVERIFY(!combine->isEnabled() && display->isVisible());
        QVERIFY(!required<QAction>(&window, "primaryAction")->isEnabled());
        QVERIFY(required<QPushButton>(&window, "copyRecoveredButton")->isEnabled());
        QVERIFY(display->toPlainText() == QStringLiteral("synthetic protected desktop interoperability"));
        QVERIFY(required<QAction>(&window, "saveAction")->isEnabled());
        QVERIFY(refreshes.isEmpty() && resets.isEmpty());
        QCOMPARE(replacements, 0);

        passphrase->clearExact();
        QTRY_VERIFY(status->text().startsWith(QStringLiteral("Enter the passphrase")));
        QCOMPARE(refreshes.size(), 1);
        QCOMPARE(replacements, 0);
        QVERIFY(resets.isEmpty());

        // Deleting one byte in the earlier field now lets the two-byte replacement fit exactly.
        QTest::keyClick(first, Qt::Key_Backspace);
        QApplication::sendEvent(second, &ime);
        QVERIFY(first->exactUtf8() == a.chopped(1));
        QVERIFY(second->exactUtf8() == b.chopped(1) + QStringLiteral("é").toUtf8());
        QTRY_COMPARE(replacements, 1);
    }

    void recoveryFilesRespectRetainedLimit() {
        const QString path = QStringLiteral(SAFEPARTS_REPO_ROOT
            "/crates/safeparts_core/tests/fixtures/surface_interoperability/cli/base64url.txt");
        const qsizetype bytes = QFileInfo(path).size();
        QVERIFY(bytes > 0);
        DesktopWindow window(defaultDesktopAllocationPolicy(), nullptr, 2 * bytes);
        window.setFileServicesForTests(std::make_shared<FileIo>(), {},
                                       [&] { return QStringList{path, path}; }, {});
        window.show();
        chooseRecover(window);
        QTRY_VERIFY(required<QPushButton>(&window, "addRecoveryShareButton")->isEnabled());
        auto *first = required<ExactTextEdit>(&window, "recoveryShare1");
        auto *second = required<ExactTextEdit>(&window, "recoveryShare2");
        auto *load = required<QPushButton>(&window, "loadRecoveryFilesButton");
        auto *status = required<QLabel>(&window, "recoveryStatus");
        QList<qsizetype> batches;
        connect(&window, &DesktopWindow::requestReplaceRecovery, &window,
                [&](quint64, const QList<SecureByteBuffer> &inputs) { batches.append(inputs.size()); });
        QVERIFY(first->setExactUtf8("x"));
        load->click();
        QVERIFY(batches.isEmpty());
        QVERIFY(status->text().contains(QStringLiteral("160 MiB")));
        QVERIFY(first->exactUtf8() == "x" && second->exactUtf8Size() == 0);
        QCOMPARE(recoveryEditors(window).size(), 2);

        first->clearExact();
        load->click();
        QCOMPARE(first->exactUtf8Size(), bytes);
        QCOMPARE(second->exactUtf8Size(), bytes);
        QCOMPARE(batches, QList<qsizetype>{2});
        QTRY_VERIFY(required<QPushButton>(&window, "addRecoveryShareButton")->isEnabled());
        QVERIFY(!required<QPushButton>(&window, "recoverButton")->isEnabled());
    }

    void passphraseEditsReuseAcceptedShares() {
        DesktopWindow window;
        window.show();
        chooseRecover(window);
        QTRY_VERIFY(required<QPushButton>(&window, "addRecoveryShareButton")->isEnabled());
        const QStringList shares = fixtureText(QStringLiteral(
            "crates/safeparts_core/tests/fixtures/protected_surface_interoperability/desktop/base64url.txt"))
                                       .split(u'\n', Qt::SkipEmptyParts);
        QVERIFY(shares.size() >= 2);
        auto *second = required<ExactTextEdit>(&window, "recoveryShare2");
        auto *passphrase = required<ExactTextEdit>(&window, "recoveryPassphrase");
        auto *combine = required<QPushButton>(&window, "recoverButton");
        auto *status = required<QLabel>(&window, "recoveryStatus");
        auto *display = required<QPlainTextEdit>(&window, "recoveredText");
        auto *copy = required<QPushButton>(&window, "copyRecoveredButton");
        auto *save = required<QPushButton>(&window, "saveRecoveredButton");
        const QByteArray correct = "issue-142 synthetic interoperability passphrase";
        int inspections = 0;
        connect(&window, &DesktopWindow::requestReplaceRecovery, &window, [&] { ++inspections; });
        QSignalSpy refreshes(&window, &DesktopWindow::requestRefreshProtectedInspection);
        QVERIFY(required<ExactTextEdit>(&window, "recoveryShare1")->setExactUtf8(shares.at(0).toUtf8()));
        QVERIFY(second->setExactUtf8(shares.at(1).toUtf8()));
        QTRY_VERIFY(passphrase->isVisible());
        QVERIFY(!combine->isEnabled());
        QCOMPARE(inspections, 1);

        QVERIFY(passphrase->setExactUtf8("wrong"));
        QVERIFY(!combine->isEnabled());
        QTRY_VERIFY(combine->isEnabled());
        QCOMPARE(refreshes.size(), 1);
        QCOMPARE(inspections, 1);
        combine->click();
        QTRY_VERIFY(status->text().contains(QStringLiteral("may be incorrect")));
        QVERIFY(!display->isVisible());
        passphrase->clearExact();
        QVERIFY(!combine->isEnabled());
        QVERIFY(passphrase->setExactUtf8(correct));
        QTRY_VERIFY(combine->isEnabled());
        QCOMPARE(refreshes.size(), 2);
        QCOMPARE(inspections, 1);
        combine->click();
        QTRY_VERIFY(display->isVisible());
        QCOMPARE(display->toPlainText(), QStringLiteral("synthetic protected desktop interoperability"));
        QCOMPARE(inspections, 1);

        QVERIFY(copy->isVisible() && save->isVisible());
        passphrase->clearExact();
        QVERIFY(!display->isVisible() && display->document()->isEmpty());
        QVERIFY(!copy->isVisible() && !save->isVisible() && !combine->isEnabled());
        QVERIFY(!required<QAction>(&window, "saveAction")->isEnabled());
        QTRY_VERIFY(status->text().startsWith(QStringLiteral("Enter the passphrase")));
        QCOMPARE(inspections, 1);

        // Invalidate a successful recovery before the event loop can deliver its result.
        QVERIFY(passphrase->setExactUtf8(correct));
        QVERIFY(!combine->isEnabled());
        QTRY_VERIFY(combine->isEnabled());
        combine->click();
        QSignalSpy changes(display, &QPlainTextEdit::textChanged);
        passphrase->clearExact();
        QTRY_VERIFY(status->text().startsWith(QStringLiteral("Enter the passphrase")));
        QVERIFY(changes.isEmpty());
        QVERIFY(!copy->isVisible() && !save->isVisible() && !combine->isEnabled());
        QCOMPARE(refreshes.size(), 5);
        QCOMPARE(inspections, 1);

        selectEncoding(window, "recoveryEncoding", 1);
        QVERIFY(passphrase->setExactUtf8("retry"));
        QVERIFY(!combine->isEnabled());
        QTRY_VERIFY(combine->isEnabled());
        QCOMPARE(inspections, 2);
        QVERIFY(second->setExactUtf8(shares.at(0).toUtf8()));
        QVERIFY(passphrase->setExactUtf8("changed"));
        QVERIFY(!combine->isEnabled());
        QTRY_VERIFY(status->text().contains(QStringLiteral("duplicate")));
        QCOMPARE(inspections, 3);
        QVERIFY(second->setExactUtf8("!"));
        QTRY_VERIFY(status->text().contains(QStringLiteral("could not be decoded")));
        QVERIFY(passphrase->setExactUtf8(correct));
        QTRY_VERIFY(status->text().contains(QStringLiteral("could not be decoded")));
        QCOMPARE(inspections, 5);
        QCOMPARE(refreshes.size(), 5);
        QVERIFY(!combine->isEnabled());
    }

    void protectedCombineResetDoesNotRestartInspection_data() {
        QTest::addColumn<QString>("action");
        QTest::newRow("split") << QStringLiteral("splitModeAction");
        QTest::newRow("start-over") << QStringLiteral("startOverAction");
        QTest::newRow("close") << QStringLiteral("closeAction");
    }

    void protectedCombineResetDoesNotRestartInspection() {
        QFETCH(QString, action);
        DesktopWindow window;
        window.show();
        chooseRecover(window);
        const QString path = QStringLiteral(
            "crates/safeparts_core/tests/fixtures/protected_surface_interoperability/desktop/base64url.txt");
        const QStringList shares = fixtureText(path).split(u'\n', Qt::SkipEmptyParts);
        QVERIFY(shares.size() >= 2);
        QTRY_VERIFY(required<QPushButton>(&window, "addRecoveryShareButton")->isEnabled());
        QVERIFY(required<ExactTextEdit>(&window, "recoveryShare1")->setExactUtf8(shares.at(0).toUtf8()));
        QVERIFY(required<ExactTextEdit>(&window, "recoveryShare2")->setExactUtf8(shares.at(1).toUtf8()));
        auto *passphrase = required<ExactTextEdit>(&window, "recoveryPassphrase");
        QTRY_VERIFY(passphrase->isVisible());
        QVERIFY(passphrase->setExactUtf8("synthetic"));
        QTRY_VERIFY(required<QPushButton>(&window, "recoverButton")->isEnabled());

        // Leave a worker reply outstanding and a newer edit queued at reset.
        const QString file = QStringLiteral(SAFEPARTS_REPO_ROOT "/") + path;
        window.setFileServicesForTests(std::make_shared<FileIo>(), {},
                                       [&] { return QStringList{file}; }, {});
        QSignalSpy inspections(&window, &DesktopWindow::requestReplaceRecovery);
        required<QPushButton>(&window, "loadRecoveryFilesButton")->click();
        QCOMPARE(inspections.size(), 1);
        inspections.clear();
        QVERIFY(passphrase->setExactUtf8("replacement"));
        required<QAction>(&window, qPrintable(action))->trigger();
        QVERIFY(passphrase->exactUtf8().isEmpty());
        const bool split = action == QStringLiteral("splitModeAction");
        if (split) {
            QTRY_VERIFY(required<QAction>(&window, "openAction")->isEnabled());
            QVERIFY(!required<QPushButton>(&window, "createButton")->isEnabled());
            QVERIFY(required<ExactTextEdit>(&window, "secretInput")->setExactUtf8("next operation"));
            required<QPushButton>(&window, "createButton")->click();
        }
        // Observe two recovery debounce intervals, including while the next Split runs.
        QVERIFY(!inspections.wait(500));
        QVERIFY(inspections.isEmpty());
        if (split)
            QTRY_VERIFY(required<QWidget>(&window, "createdShares")->isVisible());
    }

    void in_flight_passphrase_edits_reject_stale_protected_results();
    void duplicate_blocks_and_correctable_input_is_preserved();
    void malformed_and_mixed_inputs_block_without_filtering();
    void maximum_valid_workload_remains_bounded_and_resettable();
    void web_terms_icons_and_selector_keyboard_match();
    void discreteRecoveryEditsSkipTypingDelay() {
        DesktopWindow window;
        window.show();
        chooseRecover(window);
        QTRY_VERIFY(required<QPushButton>(&window, "addRecoveryShareButton")->isEnabled());
        auto *timer = required<QTimer>(&window, "recoverySyncTimer");
        const QStringList shares = fixtureText(QStringLiteral(
            "crates/safeparts_core/tests/fixtures/surface_interoperability/cli/base64url.txt"))
                                       .split(u'\n', Qt::SkipEmptyParts);
        QVERIFY(shares.size() >= 2);
        auto *first = required<ExactTextEdit>(&window, "recoveryShare1");
        auto *second = required<ExactTextEdit>(&window, "recoveryShare2");
        auto *combine = required<QPushButton>(&window, "recoverButton");
        QSignalSpy inspections(&window, &DesktopWindow::requestReplaceRecovery);
        replaceExact(first, shares.at(0));
        replaceExact(second, shares.at(1));
        QVERIFY(timer->isActive());
        QCOMPARE(timer->interval(), 0);
        QVERIFY(inspections.isEmpty());
        QTRY_VERIFY(combine->isEnabled());
        QCOMPARE(inspections.size(), 1);

        QTest::keyClick(second, Qt::Key_X);
        QVERIFY(!combine->isEnabled());
        QVERIFY(timer->isActive() && timer->interval() > 0);
        QInputMethodEvent ime;
        ime.setCommitString({}, -1, 1);
        QApplication::sendEvent(second, &ime);
        QVERIFY(timer->isActive() && timer->interval() > 0);
        selectEncoding(window, "recoveryEncoding", 1);
        QCOMPARE(timer->interval(), 0);
        QTRY_VERIFY(combine->isEnabled());
        QCOMPARE(inspections.size(), 2);
    }

    void recoveryLoadsWaitForOutstandingInspection() {
        DesktopWindow window;
        window.show();
        chooseRecover(window);
        QTRY_VERIFY(required<QPushButton>(&window, "addRecoveryShareButton")->isEnabled());
        const QString path = QStringLiteral(SAFEPARTS_REPO_ROOT
            "/crates/safeparts_core/tests/fixtures/surface_interoperability/cli/base64url.txt");
        window.setFileServicesForTests(std::make_shared<FileIo>(), {},
                                       [&] { return QStringList{path}; }, {});
        QList<qsizetype> batches;
        connect(&window, &DesktopWindow::requestReplaceRecovery, &window,
                [&](quint64, const QList<SecureByteBuffer> &inputs) { batches.append(inputs.size()); });
        auto *load = required<QPushButton>(&window, "loadRecoveryFilesButton");
        load->click();
        load->click();
        load->click();
        QCOMPARE(batches, QList<qsizetype>{1});
        QTRY_COMPARE(batches, (QList<qsizetype>{1, 3}));
        QTRY_VERIFY(required<QPushButton>(&window, "addRecoveryShareButton")->isEnabled());
        QVERIFY(!required<QPushButton>(&window, "recoverButton")->isEnabled());
    }

    void recovery_fields_add_remove_renumber_and_invalidate();
    void recovery_worker_replaces_the_complete_visible_set_transactionally();
    void all_share_formats_round_trip_with_auto_and_manual_selection();
    void auto_detection_expands_to_the_required_threshold();
    void readiness_uses_distinct_shares_not_empty_placeholders();
    void released_v1_v2_fixtures_inspect_through_qt_auto();
    void protected_fixtures_are_safe_and_interoperate_through_qt();
    void protected_inspection_errors_preserve_passphrase_until_valid_unprotected_replacement();
    void unsupported_version_and_kdf_are_distinct_from_corruption();
    void distinct_share_progress_survives_encoding_changes();
    void created_shares_keep_source_and_use_compact_native_layout();
    void generated_shares_show_authoritative_text_and_clear_stale_previews();
    void maximum_words_split_keeps_every_share_exportable();
    void injected_allocation_failures_are_transactional_and_retryable();
    void maximum_policy_recovery_rejects_stale_lifecycle_results();
    void segmented_share_view_is_exact_selectable_accessible_and_bounded();
    void maximum_accessibility_handoff_remains_bounded_and_responsive();
    void secure_queued_buffers_wipe_on_final_release();
    void ordinary_create_edits_reject_stale_success_and_error_results();
    void start_over_rejects_stale_success_and_error_results();
    void close_does_not_restore_sensitive_state();
};

void DesktopActions::create_copy_recover_preserves_exact_utf8_through_user_actions() {
    DesktopWindow window;
    window.show();
    pasteIntoCreate(window, exactText());
    QCOMPARE(required<ExactTextEdit>(&window, "secretInput")->exactUtf8(), exactBytes());

    const QString first = createAndCopy(window, 1);
    const QString second = createAndCopy(window, 2);
    QVERIFY(first != second);

    chooseRecover(window);
    pasteRecovery(window, first);
    QCOMPARE(required<ExactTextEdit>(&window, "recoveryShare1")->exactUtf8(), first.toUtf8());
    QVERIFY(!required<QPushButton>(&window, "recoverButton")->isEnabled());
    QCOMPARE(required<QLabel>(&window, "recoveryStatus")->text(),
             QStringLiteral("1 of 2 shares. Add 1 more."));
    pasteRecovery(window, second);
    QVERIFY2(required<QPushButton>(&window, "recoverButton")->isEnabled(),
             qPrintable(required<QLabel>(&window, "recoveryStatus")->text()));
    QVERIFY(!required<QWidget>(&window, "recoveryResult")->isVisible());

    QTest::mouseClick(required<QPushButton>(&window, "recoverButton"), Qt::LeftButton);
    QTRY_VERIFY_WITH_TIMEOUT(required<QWidget>(&window, "recoveryResult")->isVisible(), 10'000);
    QApplication::clipboard()->clear();
    QTest::mouseClick(required<QPushButton>(&window, "copyRecoveredButton"), Qt::LeftButton);
#ifdef Q_OS_WIN
    QTRY_COMPARE_WITH_TIMEOUT(readClipboardUtf8(1'048'576).bytes, exactBytes(), 10'000);
    QVERIFY(required<QLabel>(&window, "recoveryStatus")->text().contains(QStringLiteral("NUL")));
#else
    QTRY_COMPARE_WITH_TIMEOUT(QApplication::clipboard()->text(), exactText(), 10'000);
#endif
}

void DesktopActions::binary_file_create_share_save_load_and_exact_recovery_save() {
    QTemporaryDir directory;
    QVERIFY(directory.isValid());
    const QByteArray secret("\0\xff" "binary\r\n", 10);
    const QString source = directory.filePath(QStringLiteral("source.bin"));
    QFile sourceFile(source);
    QVERIFY(sourceFile.open(QIODevice::WriteOnly));
    QCOMPARE(sourceFile.write(secret), secret.size());
    sourceFile.close();

    QString openPath = source;
    QStringList openPaths;
    QString savePath;
    int saveDialogCalls = 0;
    DesktopWindow window;
    window.setFileServicesForTests(std::make_shared<FileIo>(), [&] { return openPath; },
                                   [&] { return openPaths; }, [&] {
                                       ++saveDialogCalls;
                                       return savePath;
                                   });
    window.show();
    pasteIntoCreate(window, QStringLiteral("inactive text must clear"));
    QVERIFY(window.findChild<QPushButton *>(QStringLiteral("chooseSecretFileButton")) != nullptr);
    QVERIFY(window.findChild<QLabel *>(QStringLiteral("secretFileMetadata")) != nullptr);
    QTest::mouseClick(required<QPushButton>(&window, "chooseSecretFileButton"), Qt::LeftButton);
    QVERIFY(required<QLabel>(&window, "secretFileMetadata")->text().contains(QStringLiteral("10 bytes")));
    QCOMPARE(required<ExactTextEdit>(&window, "secretInput")->exactUtf8(), QByteArray());
    auto *metadata = required<QLabel>(&window, "secretFileMetadata");
    auto *sourceCard = metadata->parentWidget();
    QTRY_VERIFY(fullyVisible(sourceCard) && sourceCard->height() < 100);
    const int fileHeight = sourceCard->height();
    window.resize(1200, 850);
    QTRY_COMPARE(required<QWidget>(&window, "createSurface")->height(), pageFor(metadata)->viewport()->height());
    QCOMPARE(sourceCard->height(), fileHeight);
    recordResize(window, metadata);
    required<QCheckBox>(&window, "protectWithPassphrase")->setChecked(true);
    auto *passphrase = required<ExactTextEdit>(&window, "createPassphrase");
    QTRY_VERIFY(fullyVisible(passphrase));
    recordResize(window, passphrase);
    replaceExact(passphrase, QStringLiteral("synthetic file passphrase"));
    replaceExact(required<ExactTextEdit>(&window, "confirmPassphrase"),
                 QStringLiteral("synthetic file passphrase"));
    QTRY_VERIFY_WITH_TIMEOUT(required<QPushButton>(&window, "createButton")->isEnabled(), 10'000);
    QTest::mouseClick(required<QPushButton>(&window, "createButton"), Qt::LeftButton);
    QTRY_VERIFY_WITH_TIMEOUT(window.findChild<QPushButton *>(QStringLiteral("saveShare1")) != nullptr, 10'000);
    QTRY_VERIFY_WITH_TIMEOUT(required<QPushButton>(&window, "saveShare1")->isEnabled(), 10'000);

    const QString first = directory.filePath(QStringLiteral("share-1.txt"));
    const QString second = directory.filePath(QStringLiteral("share-2.txt"));
    savePath.clear();
    QTest::mouseClick(required<QPushButton>(&window, "saveShare1"), Qt::LeftButton);
    QCOMPARE(saveDialogCalls, 1);
    QCOMPARE(required<QLabel>(&window, "shareExportStatus1")->text(), QStringLiteral("Save canceled."));
    QVERIFY(required<QWidget>(&window, "createdResult")->isVisible());

    savePath = first;
    QTest::mouseClick(required<QPushButton>(&window, "saveShare1"), Qt::LeftButton);
    QTRY_VERIFY_WITH_TIMEOUT(QFileInfo::exists(first), 10'000);
    QCOMPARE(required<QLabel>(&window, "shareExportStatus1")->text(), QStringLiteral("Saved."));
    QFile firstFile(first);
    QVERIFY(firstFile.open(QIODevice::ReadOnly));
    const QByteArray firstBytes = firstFile.readAll();
    QCOMPARE(firstBytes, required<QPlainTextEdit>(&window, "generatedShare1")->toPlainText().toUtf8());
    firstFile.close();
    savePath = second;
    QVERIFY(window.findChild<QPushButton *>(QStringLiteral("saveShare2")) != nullptr);
    QTest::mouseClick(required<QPushButton>(&window, "saveShare2"), Qt::LeftButton);
    QTRY_VERIFY_WITH_TIMEOUT(QFileInfo::exists(second), 10'000);

    chooseRecover(window);
    openPath.clear();
    openPaths = {first, second};
    QTRY_VERIFY(required<QPushButton>(&window, "loadRecoveryFilesButton")->isEnabled());
    QTest::mouseClick(required<QPushButton>(&window, "loadRecoveryFilesButton"), Qt::LeftButton);
    QTRY_VERIFY_WITH_TIMEOUT(required<QWidget>(&window, "recoveryPassphrasePanel")->isVisible(), 10'000);
    replaceExact(required<ExactTextEdit>(&window, "recoveryPassphrase"),
                 QStringLiteral("wrong file passphrase"));
    QTRY_VERIFY_WITH_TIMEOUT(required<QPushButton>(&window, "recoverButton")->isEnabled(), 10'000);
    QTest::mouseClick(required<QPushButton>(&window, "recoverButton"), Qt::LeftButton);
    QTRY_VERIFY_WITH_TIMEOUT(required<QLabel>(&window, "recoveryStatus")
                                 ->text()
                                 .contains(QStringLiteral("may be incorrect")),
                             10'000);
    window.resize(window.minimumSize());
    for (auto *editor : recoveryEditors(window))
        QTRY_VERIFY(editor->parentWidget()->rect().contains(editor->geometry()));
    window.resize(1200, 850);
    replaceExact(required<ExactTextEdit>(&window, "recoveryPassphrase"),
                 QStringLiteral("synthetic file passphrase"));
    QTRY_VERIFY_WITH_TIMEOUT(required<QPushButton>(&window, "recoverButton")->isEnabled(), 10'000);
    QTest::mouseClick(required<QPushButton>(&window, "recoverButton"), Qt::LeftButton);
    QTRY_VERIFY_WITH_TIMEOUT(required<QWidget>(&window, "recoveryResult")->isVisible(), 10'000);
    QVERIFY(!required<QPlainTextEdit>(&window, "recoveredText")->isVisible());
    QVERIFY(!required<QPushButton>(&window, "copyRecoveredButton")->isVisible());

    auto *binaryResult = required<QWidget>(&window, "recoveryResult");
    QTRY_COMPARE(binaryResult->height(), pageFor(binaryResult)->viewport()->height());
    QTRY_VERIFY(fullyVisible(binaryResult));
    QCOMPARE(required<QLabel>(binaryResult, "recoveredKind")->text(), QStringLiteral("Binary file"));
    recordResize(window, binaryResult);
    const QString recovered = directory.filePath(QStringLiteral("recovered.bin"));
    savePath = recovered;
    const int beforeRecoveredSave = saveDialogCalls;
    QTest::mouseClick(required<QPushButton>(&window, "saveRecoveredButton"), Qt::LeftButton);
    QTest::mouseClick(required<QPushButton>(&window, "saveRecoveredButton"), Qt::LeftButton);
    QCOMPARE(saveDialogCalls, beforeRecoveredSave + 1);
    QTRY_VERIFY_WITH_TIMEOUT(QFileInfo::exists(recovered), 10'000);
    for (const QString &path : {first, second, recovered}) {
#ifdef Q_OS_WIN
        QVERIFY(QFileInfo(path).isFile());
#else
        struct stat info {};
        QCOMPARE(::stat(QFile::encodeName(path).constData(), &info), 0);
        QCOMPARE(info.st_mode & 07777, 0600);
#endif
    }
    QFile recoveredFile(recovered);
    QVERIFY(recoveredFile.open(QIODevice::ReadOnly));
    QCOMPARE(recoveredFile.readAll(), secret);
}

void DesktopActions::file_dialog_cancellation_and_rejected_imports_preserve_state() {
    QTemporaryDir directory;
    QVERIFY(directory.isValid());
    const QString source = directory.filePath(QStringLiteral("source.bin"));
    QFile sourceFile(source);
    QVERIFY(sourceFile.open(QIODevice::WriteOnly));
    QCOMPARE(sourceFile.write("file", 4), qint64(4));
    sourceFile.close();

    QString openPath;
    QStringList openPaths;
    QString savePath;
    DesktopWindow window;
    window.setFileServicesForTests(std::make_shared<FileIo>(), [&] { return openPath; },
                                   [&] { return openPaths; }, [&] { return savePath; });
    window.show();
    pasteIntoCreate(window, QStringLiteral("preserved text"));
    QTest::mouseClick(required<QPushButton>(&window, "chooseSecretFileButton"), Qt::LeftButton);
    QCOMPARE(required<ExactTextEdit>(&window, "secretInput")->exactUtf8(),
             QByteArray("preserved text"));

    const QString first = createAndCopy(window, 1);
    QVERIFY(!first.isEmpty());
    savePath.clear();
    QTest::mouseClick(required<QPushButton>(&window, "saveShare1"), Qt::LeftButton);
    QVERIFY(required<QWidget>(&window, "createdResult")->isVisible());

    const QString emptySecret = directory.filePath(QStringLiteral("empty-secret.bin"));
    QFile emptySecretFile(emptySecret);
    QVERIFY(emptySecretFile.open(QIODevice::WriteOnly));
    emptySecretFile.close();
    openPath = emptySecret;
    QTest::mouseClick(required<QPushButton>(&window, "chooseSecretFileButton"), Qt::LeftButton);
    QVERIFY(required<QLabel>(&window, "createStatus")->text().contains(QStringLiteral("cannot be empty")));
    QVERIFY(required<QWidget>(&window, "createdResult")->isVisible());

    const QString oversized = directory.filePath(QStringLiteral("oversized-secret.bin"));
    QFile oversizedFile(oversized);
    QVERIFY(oversizedFile.open(QIODevice::WriteOnly));
    QCOMPARE(oversizedFile.write(QByteArray(1'048'577, 'x')), qint64(1'048'577));
    oversizedFile.close();
    openPath = oversized;
    QTest::mouseClick(required<QPushButton>(&window, "chooseSecretFileButton"), Qt::LeftButton);
    QVERIFY(required<QLabel>(&window, "createStatus")->text().contains(QStringLiteral("exceeds")));
    QVERIFY(required<QWidget>(&window, "createdResult")->isVisible());

    chooseRecover(window);
    setRecoveryField(window, 1, first);
    const QByteArray retained = required<ExactTextEdit>(&window, "recoveryShare1")->exactUtf8();
    openPaths.clear();
    QTest::mouseClick(required<QPushButton>(&window, "loadRecoveryFilesButton"), Qt::LeftButton);
    QCOMPARE(required<ExactTextEdit>(&window, "recoveryShare1")->exactUtf8(), retained);

    const QString empty = directory.filePath(QStringLiteral("empty.txt"));
    QFile emptyFile(empty);
    QVERIFY(emptyFile.open(QIODevice::WriteOnly));
    emptyFile.close();
    openPaths = {empty};
    QTest::mouseClick(required<QPushButton>(&window, "loadRecoveryFilesButton"), Qt::LeftButton);
    QCOMPARE(required<ExactTextEdit>(&window, "recoveryShare1")->exactUtf8(), retained);
    QVERIFY(required<QLabel>(&window, "recoveryStatus")->text().contains(QStringLiteral("cannot be empty")));

    const QString invalid = directory.filePath(QStringLiteral("invalid.txt"));
    QFile invalidFile(invalid);
    QVERIFY(invalidFile.open(QIODevice::WriteOnly));
    QCOMPARE(invalidFile.write("\xff", 1), qint64(1));
    invalidFile.close();
    openPaths = {invalid};
    QTest::mouseClick(required<QPushButton>(&window, "loadRecoveryFilesButton"), Qt::LeftButton);
    QCOMPARE(required<ExactTextEdit>(&window, "recoveryShare1")->exactUtf8(), retained);
    QVERIFY2(required<QLabel>(&window, "recoveryStatus")->text().contains(QStringLiteral("valid UTF-8")),
             qPrintable(required<QLabel>(&window, "recoveryStatus")->text()));

    openPaths = {directory.filePath(QStringLiteral("missing.txt"))};
    QTest::mouseClick(required<QPushButton>(&window, "loadRecoveryFilesButton"), Qt::LeftButton);
    QCOMPARE(required<ExactTextEdit>(&window, "recoveryShare1")->exactUtf8(), retained);
    QVERIFY(required<QLabel>(&window, "recoveryStatus")->text().contains(QStringLiteral("could not be read")));

    const QString malformed = directory.filePath(QStringLiteral("malformed.txt"));
    QFile malformedFile(malformed);
    QVERIFY(malformedFile.open(QIODevice::WriteOnly));
    QCOMPARE(malformedFile.write("complete but malformed share"), qint64(28));
    malformedFile.close();
    openPaths = {malformed};
    QTest::mouseClick(required<QPushButton>(&window, "loadRecoveryFilesButton"), Qt::LeftButton);
    QTRY_VERIFY_WITH_TIMEOUT(required<QLabel>(&window, "recoveryStatus")
                                 ->text()
                                 .contains(QStringLiteral("could not be decoded")),
                             10'000);
    QCOMPARE(required<ExactTextEdit>(&window, "recoveryShare1")->exactUtf8(), retained);
    QCOMPARE(required<ExactTextEdit>(&window, "recoveryShare2")->exactUtf8(),
             QByteArray("complete but malformed share"));
}

void DesktopActions::exact_file_byte_forms_and_empty_recovery_save() {
    const QList<QByteArray> forms = {
        QByteArray("\xef\xbb\xbf" "BOM\r\nNUL\0tail\n", 17),
        QByteArray("prefix\xe2\x82"),
        QStringLiteral(" leading NFC é / NFD e\u0301\r\ntrailing \n").toUtf8(),
    };
    for (qsizetype formIndex = 0; formIndex < forms.size(); ++formIndex) {
        QTemporaryDir directory;
        QVERIFY(directory.isValid());
        const QString source = directory.filePath(QStringLiteral("source.bin"));
        QFile sourceFile(source);
        QVERIFY(sourceFile.open(QIODevice::WriteOnly));
        QCOMPARE(sourceFile.write(forms.at(formIndex)), forms.at(formIndex).size());
        sourceFile.close();
        QString openPath = source;
        QStringList openPaths;
        QString savePath;
        DesktopWindow window;
        window.setFileServicesForTests(std::make_shared<FileIo>(), [&] { return openPath; },
                                       [&] { return openPaths; }, [&] { return savePath; });
        window.show();
        QTRY_VERIFY(required<QPushButton>(&window, "chooseSecretFileButton")->isEnabled());
        QTest::mouseClick(required<QPushButton>(&window, "chooseSecretFileButton"), Qt::LeftButton);
        QTRY_VERIFY_WITH_TIMEOUT(required<QPushButton>(&window, "createButton")->isEnabled(), 10'000);
        QTest::mouseClick(required<QPushButton>(&window, "createButton"), Qt::LeftButton);
        QTRY_VERIFY_WITH_TIMEOUT(required<QWidget>(&window, "createdResult")->isVisible(), 10'000);
        QTRY_VERIFY_WITH_TIMEOUT(required<QPushButton>(&window, "saveShare1")->isEnabled(), 10'000);
        const QString first = directory.filePath(QStringLiteral("first.txt"));
        const QString second = directory.filePath(QStringLiteral("second.txt"));
        savePath = first;
        QTest::mouseClick(required<QPushButton>(&window, "saveShare1"), Qt::LeftButton);
        QTRY_VERIFY_WITH_TIMEOUT(QFileInfo::exists(first), 10'000);
        QTRY_VERIFY_WITH_TIMEOUT(required<QPushButton>(&window, "saveShare2")->isEnabled(), 10'000);
        savePath = second;
        QTest::mouseClick(required<QPushButton>(&window, "saveShare2"), Qt::LeftButton);
        QTRY_VERIFY_WITH_TIMEOUT(QFileInfo::exists(second), 10'000);
        chooseRecover(window);
        openPath.clear();
        openPaths = {first, second};
        QTRY_VERIFY(required<QPushButton>(&window, "loadRecoveryFilesButton")->isEnabled());
        QTest::mouseClick(required<QPushButton>(&window, "loadRecoveryFilesButton"), Qt::LeftButton);
        QTRY_VERIFY_WITH_TIMEOUT(required<QPushButton>(&window, "recoverButton")->isEnabled(), 10'000);
        QTest::mouseClick(required<QPushButton>(&window, "recoverButton"), Qt::LeftButton);
        QTRY_VERIFY_WITH_TIMEOUT(required<QWidget>(&window, "recoveryResult")->isVisible(), 10'000);
        const bool isText = forms.at(formIndex).isValidUtf8();
        QCOMPARE(required<QPlainTextEdit>(&window, "recoveredText")->isVisible(), isText);
        QCOMPARE(required<QPushButton>(&window, "copyRecoveredButton")->isVisible(), isText);
        const QString recovered = directory.filePath(QStringLiteral("recovered.bin"));
        savePath = recovered;
        QVERIFY(required<QAction>(&window, "saveAction")->isEnabled());
        required<QAction>(&window, "saveAction")->trigger();
        QTRY_VERIFY_WITH_TIMEOUT(QFileInfo::exists(recovered), 10'000);
        QFile recoveredFile(recovered);
        QVERIFY(recoveredFile.open(QIODevice::ReadOnly));
        QCOMPARE(recoveredFile.readAll(), forms.at(formIndex));
        if (!isText) {
            QApplication::clipboard()->setText(QStringLiteral("unchanged"));
            QVERIFY(!writeClipboardUtf8(forms.at(formIndex)));
            QCOMPARE(QApplication::clipboard()->text(), QStringLiteral("unchanged"));
            continue;
        }
        QTRY_VERIFY_WITH_TIMEOUT(required<QPushButton>(&window, "copyRecoveredButton")->isEnabled(), 10'000);
        QTest::mouseClick(required<QPushButton>(&window, "copyRecoveredButton"), Qt::LeftButton);
#ifdef Q_OS_WIN
        QTRY_COMPARE_WITH_TIMEOUT(readClipboardUtf8(1'048'576).bytes, forms.at(formIndex), 10'000);
        if (forms.at(formIndex).contains('\0')) {
            auto *display = required<ExactTextEdit>(&window, "recoveredText");
            QVERIFY(display->isReadOnly());
            display->setFocus();
            display->selectAll();
            QTest::keyClick(display, Qt::Key_Delete);
            QCOMPARE(display->exactUtf8(), forms.at(formIndex));
            display->selectAll();
            QVERIFY(writeClipboardUtf8("sentinel"));
            QTest::keySequence(display, QKeySequence::Copy);
            QCOMPARE(readClipboardUtf8(1'048'576).bytes, forms.at(formIndex));
            QVERIFY(!IsClipboardFormatAvailable(CF_UNICODETEXT));

            display->moveCursor(QTextCursor::Start);
            display->moveCursor(QTextCursor::NextBlock);
            display->moveCursor(QTextCursor::EndOfBlock, QTextCursor::KeepAnchor);
            triggerContextAction(display, QStringLiteral("exactCopyAction"));
            QCOMPARE(readClipboardUtf8(1'048'576).bytes, QByteArray("NUL\0tail", 8));
            QVERIFY(!IsClipboardFormatAvailable(CF_UNICODETEXT));
            required<QPushButton>(&window, "startOverButton")->click();
            QVERIFY(display->exactUtf8().isEmpty());
        }
#else
        const QByteArray expectedClipboard = formIndex == 0 ? forms.at(formIndex).mid(3)
                                                            : forms.at(formIndex);
        QTRY_COMPARE_WITH_TIMEOUT(QApplication::clipboard()->text().toUtf8(), expectedClipboard,
                                  10'000);
#endif
    }

    QTemporaryDir directory;
    QVERIFY(directory.isValid());
    const QString emptyShare = directory.filePath(QStringLiteral("empty-share.txt"));
    QFile shareFile(emptyShare);
    QVERIFY(shareFile.open(QIODevice::WriteOnly));
    const QByteArray encoded(
        "U01OMQIAAQEBFH3mxqWB2Xj8LRQg38V3fwAAACCvE0m59fmhpqBATeo23MlJm8slya3BErfMmpPK5B8yYg");
    QCOMPARE(shareFile.write(encoded), encoded.size());
    shareFile.close();
    QStringList openPaths{emptyShare};
    QString savePath;
    DesktopWindow window;
    window.setFileServicesForTests(std::make_shared<FileIo>(), [] { return QString(); },
                                   [&] { return openPaths; }, [&] { return savePath; });
    window.show();
    chooseRecover(window);
    QTRY_VERIFY(required<QPushButton>(&window, "loadRecoveryFilesButton")->isEnabled());
    QTest::mouseClick(required<QPushButton>(&window, "loadRecoveryFilesButton"), Qt::LeftButton);
    QTRY_VERIFY_WITH_TIMEOUT(required<QPushButton>(&window, "recoverButton")->isEnabled(), 10'000);
    QTest::mouseClick(required<QPushButton>(&window, "recoverButton"), Qt::LeftButton);
    QTRY_VERIFY_WITH_TIMEOUT(required<QWidget>(&window, "recoveryResult")->isVisible(), 10'000);
    QCOMPARE(required<QLabel>(&window, "recoveredKind")->text(), QStringLiteral("Empty secret"));
    QVERIFY(required<QPushButton>(&window, "copyRecoveredButton")->isEnabled());
    const QString emptyOutput = directory.filePath(QStringLiteral("empty-output.bin"));
    savePath = emptyOutput;
    QVERIFY(required<QAction>(&window, "saveAction")->isEnabled());
    required<QAction>(&window, "saveAction")->trigger();
    QTRY_VERIFY_WITH_TIMEOUT(QFileInfo::exists(emptyOutput), 10'000);
    QCOMPARE(QFileInfo(emptyOutput).size(), qint64(0));
}

void DesktopActions::share_save_feedback_tracks_only_the_latest_confirmed_export() {
    QTemporaryDir directory;
    QVERIFY(directory.isValid());
    const auto path = directory.filePath(QStringLiteral("same-destination.txt"));
    const auto chooseDestination = [&] { return path; };
    DesktopWindow window;
    window.setFileServicesForTests(std::make_shared<FileIo>(), {}, {}, chooseDestination);
    window.show();
    pasteIntoCreate(window, QStringLiteral("synthetic overwrite"));
    required<QPushButton>(&window, "createButton")->click();
    QTRY_VERIFY(required<QWidget>(&window, "createdResult")->isVisible());
    auto *save1 = required<QPushButton>(&window, "saveShare1");
    auto *save2 = required<QPushButton>(&window, "saveShare2");
    auto *status1 = required<QLabel>(&window, "shareExportStatus1");
    auto *status2 = required<QLabel>(&window, "shareExportStatus2");
    QTRY_VERIFY(save1->isEnabled());
    const auto first = required<QPlainTextEdit>(&window, "generatedShare1")->toPlainText().toUtf8();
    const auto second = required<QPlainTextEdit>(&window, "generatedShare2")->toPlainText().toUtf8();
    QVERIFY(!first.isEmpty() && !second.isEmpty() && first != second);
    const auto checkFile = [&](const QByteArray &expected) {
        QFile file(path);
        QVERIFY(file.open(QIODevice::ReadOnly));
        QVERIFY(file.readAll() == expected);
    };
    save1->click();
    QTRY_COMPARE(status1->text(), QStringLiteral("Saved."));
    checkFile(first);
    window.setFileServicesForTests(std::make_shared<FileIo>(), {}, {}, [] { return QString(); });
    save2->click();
    QCOMPARE(status1->text(), QStringLiteral("Saved."));
    QCOMPARE(status2->text(), QStringLiteral("Save canceled."));
    checkFile(first);
    window.setFileServicesForTests(std::make_shared<FileIo>(), {}, {}, chooseDestination);
    save2->click();
    QVERIFY(status1->text().isEmpty());
    QTRY_COMPARE(status2->text(), QStringLiteral("Saved."));
    checkFile(second);

    class ShortOverwrite final : public FileDevice {
    public:
        explicit ShortOverwrite(const QString &path) : file_(path) {}
        bool openReadOnly() override { return false; }
        bool openWriteTruncate() override { return file_.open(QIODevice::WriteOnly | QIODevice::Truncate); }
        qint64 read(char *, qint64) override { return -1; }
        qint64 write(const char *data, qint64 size) override { return file_.write(data, size / 2); }
        bool flush() override { return file_.flush(); }
        bool close() override { file_.close(); return file_.error() == QFileDevice::NoError; }
    private:
        QFile file_;
    };
    auto shortWrite = std::make_shared<FileIo>([](const QString &destination) {
        return std::make_unique<ShortOverwrite>(destination);
    });
    window.setFileServicesForTests(shortWrite, {}, {}, chooseDestination);
    save1->click();
    QVERIFY(status2->text().isEmpty());
    QTRY_VERIFY(status1->text().contains(QStringLiteral("incomplete")));
    checkFile(first.left(first.size() / 2));
    window.setFileServicesForTests(std::make_shared<FileIo>(), {}, {}, chooseDestination);
    save2->click();
    QTRY_COMPARE(status2->text(), QStringLiteral("Saved."));
    QVERIFY(status1->text().contains(QStringLiteral("incomplete")));
    checkFile(second);
}

void DesktopActions::file_export_failures_preserve_share_identity() {
    QTemporaryDir directory;
    QVERIFY(directory.isValid());
    QString savePath = directory.filePath(QStringLiteral("selected-share.txt"));
    DesktopWindow window;
    window.setFileServicesForTests(std::make_shared<FileIo>(), [] { return QString(); },
                                   [] { return QStringList(); }, [&] { return savePath; });
    window.show();
    pasteIntoCreate(window, QStringLiteral("stable export identity"));
    const QString expected = createAndCopy(window, 1);
    QVERIFY(!expected.isEmpty());

    for (const FailingWriteDevice::Failure failure : {
             FailingWriteDevice::Failure::Open, FailingWriteDevice::Failure::Zero,
             FailingWriteDevice::Failure::Short, FailingWriteDevice::Failure::Error,
             FailingWriteDevice::Failure::Flush, FailingWriteDevice::Failure::Close}) {
        auto io = std::make_shared<FileIo>([failure](const QString &) {
            return std::make_unique<FailingWriteDevice>(failure);
        });
        window.setFileServicesForTests(io, [] { return QString(); }, [] { return QStringList(); },
                                       [&] { return savePath; });
        QTest::mouseClick(required<QPushButton>(&window, "saveShare1"), Qt::LeftButton);
        QTRY_VERIFY_WITH_TIMEOUT(required<QLabel>(&window, "shareExportStatus1")
                                     ->text()
                                     .contains(QStringLiteral("could not be saved")),
                                 10'000);
#ifdef Q_OS_WIN
        if (failure == FailingWriteDevice::Failure::Open)
            QVERIFY(required<QLabel>(&window, "shareExportStatus1")->text().contains(QStringLiteral("NTFS")));
#endif
        QVERIFY(required<QWidget>(&window, "createdResult")->isVisible());
        QTRY_VERIFY_WITH_TIMEOUT(required<QPushButton>(&window, "copyShare1")->isEnabled(), 10'000);
        QCOMPARE(createAndCopy(window, 1), expected);
    }

    window.setFileServicesForTests(std::make_shared<FileIo>(), [] { return QString(); },
                                   [] { return QStringList(); }, [&] { return savePath; });
    QTest::mouseClick(required<QPushButton>(&window, "saveShare1"), Qt::LeftButton);
    QTRY_VERIFY_WITH_TIMEOUT(QFileInfo::exists(savePath), 10'000);
    QFile saved(savePath);
    QVERIFY(saved.open(QIODevice::ReadOnly));
    QCOMPARE(saved.readAll(), expected.toUtf8());
}

void DesktopActions::stale_file_export_never_writes_after_edit() {
    QTemporaryDir directory;
    QVERIFY(directory.isValid());
    QString savePath = directory.filePath(QStringLiteral("must-not-exist.txt"));
    DesktopWindow window;
    window.setFileServicesForTests(std::make_shared<FileIo>(), [] { return QString(); },
                                   [] { return QStringList(); }, [&] { return savePath; });
    window.show();
    pasteIntoCreate(window, QStringLiteral("stale file export"));
    QTest::mouseClick(required<QPushButton>(&window, "createButton"), Qt::LeftButton);
    QTRY_VERIFY_WITH_TIMEOUT(required<QWidget>(&window, "createdResult")->isVisible(), 10'000);
    QTRY_VERIFY_WITH_TIMEOUT(required<QPushButton>(&window, "saveShare1")->isEnabled(), 10'000);
    QTest::mouseClick(required<QPushButton>(&window, "saveShare1"), Qt::LeftButton);
    auto *secret = required<ExactTextEdit>(&window, "secretInput");
    secret->moveCursor(QTextCursor::End);
    QTest::keyClicks(secret, QStringLiteral("!"));
    QTest::qWait(500);
    QVERIFY(!QFileInfo::exists(savePath));
    QVERIFY(!required<QWidget>(&window, "createdResult")->isVisible());
}

void DesktopActions::file_workflow_storage_trace() {
    QTemporaryDir directory;
    QVERIFY(directory.isValid());
    const QByteArray secret("trace\0binary", 12);
    const QString source = directory.filePath(QStringLiteral("selected-source.bin"));
    QFile sourceFile(source);
    QVERIFY(sourceFile.open(QIODevice::WriteOnly));
    QCOMPARE(sourceFile.write(secret), secret.size());
    sourceFile.close();

    QString openPath = source;
    QStringList openPaths;
    QString savePath;
    DesktopWindow window;
    window.setFileServicesForTests(std::make_shared<FileIo>(), [&] { return openPath; },
                                   [&] { return openPaths; }, [&] { return savePath; });
    window.show();
    QTRY_VERIFY(required<QPushButton>(&window, "chooseSecretFileButton")->isEnabled());
    QTest::mouseClick(required<QPushButton>(&window, "chooseSecretFileButton"), Qt::LeftButton);
    QTRY_VERIFY_WITH_TIMEOUT(required<QPushButton>(&window, "createButton")->isEnabled(), 10'000);
    QTest::mouseClick(required<QPushButton>(&window, "createButton"), Qt::LeftButton);
    QTRY_VERIFY_WITH_TIMEOUT(required<QWidget>(&window, "createdResult")->isVisible(), 10'000);
    QTRY_VERIFY_WITH_TIMEOUT(required<QPushButton>(&window, "saveShare1")->isEnabled(), 10'000);

    savePath.clear();
    QTest::mouseClick(required<QPushButton>(&window, "saveShare1"), Qt::LeftButton);
    QVERIFY(required<QWidget>(&window, "createdResult")->isVisible());

    savePath = directory.path();
    QTest::mouseClick(required<QPushButton>(&window, "saveShare1"), Qt::LeftButton);
    QTRY_VERIFY_WITH_TIMEOUT(required<QLabel>(&window, "shareExportStatus1")
                                 ->text()
                                 .contains(QStringLiteral("could not be saved")),
                             10'000);
    QVERIFY(required<QWidget>(&window, "createdResult")->isVisible());

    const QString first = directory.filePath(QStringLiteral("selected-share-1.txt"));
    const QString second = directory.filePath(QStringLiteral("selected-share-2.txt"));
    savePath = first;
    QTest::mouseClick(required<QPushButton>(&window, "saveShare1"), Qt::LeftButton);
    QTRY_VERIFY_WITH_TIMEOUT(QFileInfo::exists(first), 10'000);
    QTRY_VERIFY_WITH_TIMEOUT(required<QPushButton>(&window, "saveShare2")->isEnabled(), 10'000);
    savePath = second;
    QTest::mouseClick(required<QPushButton>(&window, "saveShare2"), Qt::LeftButton);
    QTRY_VERIFY_WITH_TIMEOUT(QFileInfo::exists(second), 10'000);

    chooseRecover(window);
    openPath.clear();
    openPaths = {first, second};
    QTRY_VERIFY(required<QPushButton>(&window, "loadRecoveryFilesButton")->isEnabled());
    QTest::mouseClick(required<QPushButton>(&window, "loadRecoveryFilesButton"), Qt::LeftButton);
    QTRY_VERIFY_WITH_TIMEOUT(required<QPushButton>(&window, "recoverButton")->isEnabled(), 10'000);
    QTest::mouseClick(required<QPushButton>(&window, "recoverButton"), Qt::LeftButton);
    QTRY_VERIFY_WITH_TIMEOUT(required<QWidget>(&window, "recoveryResult")->isVisible(), 10'000);
    const QString recovered = directory.filePath(QStringLiteral("selected-recovered.bin"));
    savePath = recovered;
    QTest::mouseClick(required<QPushButton>(&window, "saveRecoveredButton"), Qt::LeftButton);
    QTRY_VERIFY_WITH_TIMEOUT(QFileInfo::exists(recovered), 10'000);
    QFile recoveredFile(recovered);
    QVERIFY(recoveredFile.open(QIODevice::ReadOnly));
    QCOMPARE(recoveredFile.readAll(), secret);
}

void DesktopActions::masked_passphrase_admission_and_disclosure_are_bounded() {
    ExactTextEdit editor(nullptr, 1'048'576, true, false);
    editor.show();
    const QString maximum = QStringLiteral(" \r\ne\u0301\r")
                                + QString(1'048'569, QLatin1Char('p'));
    QCOMPARE(maximum.toUtf8().size(), 1'048'576);
    replaceExact(&editor, maximum);
    QCOMPARE(editor.exactUtf8(), maximum.toUtf8());
    QCOMPARE(editor.toPlainText(), QString(maximum.size(), QChar(0x2022)));
    QVERIFY(!editor.toPlainText().contains(QStringLiteral("e")));
    QVERIFY(!editor.isUndoRedoEnabled());

    QSignalSpy rejection(&editor, &ExactTextEdit::inputRejected);
    QTextCursor replacement = editor.textCursor();
    replacement.setPosition(maximum.size() - 1);
    replacement.setPosition(maximum.size(), QTextCursor::KeepAnchor);
    editor.setTextCursor(replacement);
    QApplication::clipboard()->setText(QStringLiteral("xx"));
    QTest::keySequence(&editor, QKeySequence::Paste);
    QCOMPARE(editor.exactUtf8(), maximum.toUtf8());
    QCOMPARE(rejection.count(), 1);
    QCOMPARE(rejection.takeFirst().at(0).toInt(),
             static_cast<int>(ClipboardRead::Status::TooLarge));

    editor.moveCursor(QTextCursor::End);
    QTest::keyClicks(&editor, QStringLiteral("x"));
    QCOMPARE(editor.exactUtf8(), maximum.toUtf8());
    QInputMethodEvent inputMethod;
    inputMethod.setCommitString(QStringLiteral("😀"));
    QApplication::sendEvent(&editor, &inputMethod);
    QCOMPARE(editor.exactUtf8(), maximum.toUtf8());
    QApplication::clipboard()->setText(QStringLiteral("clipboard sentinel"));
    editor.selectAll();
    QTest::keySequence(&editor, QKeySequence::Copy);
    QTest::keySequence(&editor, QKeySequence::Cut);
    QCOMPARE(QApplication::clipboard()->text(), QStringLiteral("clipboard sentinel"));
    QCOMPARE(editor.exactUtf8(), maximum.toUtf8());
    QTest::keySequence(&editor, QKeySequence::Undo);
    QCOMPARE(editor.exactUtf8(), maximum.toUtf8());

    QContextMenuEvent context(QContextMenuEvent::Keyboard, QPoint(), editor.mapToGlobal(QPoint()));
    QApplication::sendEvent(&editor, &context);
    QVERIFY(QApplication::activePopupWidget() == nullptr);
}

void DesktopActions::protected_create_and_recovery_require_exact_confirmed_passphrase() {
    DesktopWindow window;
    window.show();
    pasteIntoCreate(window, QStringLiteral("synthetic protected Qt secret"));
    auto *protect = required<QCheckBox>(&window, "protectWithPassphrase");
    auto *split = required<QPushButton>(&window, "createButton");
    auto *primary = required<QAction>(&window, "primaryAction");
    QVERIFY(!protect->isChecked() && split->isEnabled());
    QTest::keyClick(protect, Qt::Key_Space);
    QVERIFY(!split->isEnabled() && !primary->isEnabled());
    replaceExact(required<ExactTextEdit>(&window, "createPassphrase"),
                 QStringLiteral("  cafe\u0301 🔐  "));
    replaceExact(required<ExactTextEdit>(&window, "confirmPassphrase"),
                 QStringLiteral("  café 🔐  "));
    QVERIFY(!split->isEnabled() && !primary->isEnabled());
    QCOMPARE(required<QLabel>(&window, "createStatus")->text(),
             QStringLiteral("Enter and confirm the same nonempty passphrase."));

    replaceExact(required<ExactTextEdit>(&window, "confirmPassphrase"),
                 QStringLiteral("  cafe\u0301 🔐  "));
    QVERIFY(split->isEnabled() && primary->isEnabled());
    QCOMPARE(required<QLabel>(&window, "createSummary")->text(),
             QStringLiteral("Recover with 2 of 3 shares and the passphrase."));
    const QString first = createAndCopy(window, 1);
    const QString second = createAndCopy(window, 2);
    QVERIFY(!first.isEmpty());
    QVERIFY(!second.isEmpty());

    chooseRecover(window);
    pasteRecovery(window, first);
    pasteRecovery(window, second);
    QVERIFY(required<QWidget>(&window, "recoveryPassphrasePanel")->isVisible());
    QVERIFY(!required<QPushButton>(&window, "recoverButton")->isEnabled());
    replaceExact(required<ExactTextEdit>(&window, "recoveryPassphrase"),
                 QStringLiteral("wrong"));
    QTRY_VERIFY_WITH_TIMEOUT(required<QPushButton>(&window, "recoverButton")->isEnabled(), 10'000);
    QTest::mouseClick(required<QPushButton>(&window, "recoverButton"), Qt::LeftButton);
    QTRY_VERIFY_WITH_TIMEOUT(required<QLabel>(&window, "recoveryStatus")
                                 ->text()
                                 .contains(QStringLiteral("may be incorrect")),
                             10'000);
    QVERIFY(!required<QWidget>(&window, "recoveryResult")->isVisible());
    QCOMPARE(required<ExactTextEdit>(&window, "recoveryShare1")->exactUtf8(), first.toUtf8());

    replaceExact(required<ExactTextEdit>(&window, "recoveryPassphrase"),
                 QStringLiteral("  cafe\u0301 🔐  "));
    QTRY_VERIFY_WITH_TIMEOUT(required<QPushButton>(&window, "recoverButton")->isEnabled(), 10'000);
    QTest::mouseClick(required<QPushButton>(&window, "recoverButton"), Qt::LeftButton);
    QTRY_VERIFY_WITH_TIMEOUT(required<QWidget>(&window, "recoveryResult")->isVisible(), 10'000);
    QCOMPARE(required<QPlainTextEdit>(&window, "recoveredText")->toPlainText(),
             QStringLiteral("synthetic protected Qt secret"));
}

void DesktopActions::passphrase_edits_invalidate_outputs_and_lifecycle_clears_controls() {
    DesktopWindow window;
    window.show();
    pasteIntoCreate(window, QStringLiteral("passphrase output lifecycle"));
    required<QCheckBox>(&window, "protectWithPassphrase")->setChecked(true);
    replaceExact(required<ExactTextEdit>(&window, "createPassphrase"), QStringLiteral("first"));
    replaceExact(required<ExactTextEdit>(&window, "confirmPassphrase"), QStringLiteral("first"));
    QVERIFY(!createAndCopy(window, 1).isEmpty());
    QTest::keyClicks(required<ExactTextEdit>(&window, "createPassphrase"), QStringLiteral("!"));
    QVERIFY(!required<QWidget>(&window, "createdResult")->isVisible());

    chooseRecover(window);
    const QStringList shares = fixtureText(QStringLiteral(
        "crates/safeparts_core/tests/fixtures/protected_surface_interoperability/desktop/base64url.txt"))
                                   .split(QRegularExpression(QStringLiteral("[\\r\\n]+")),
                                          Qt::SkipEmptyParts);
    setRecoveryField(window, 1, shares.at(0));
    setRecoveryField(window, 2, shares.at(1));
    replaceExact(required<ExactTextEdit>(&window, "recoveryPassphrase"),
                 QStringLiteral("issue-142 synthetic interoperability passphrase"));
    QTRY_VERIFY_WITH_TIMEOUT(required<QPushButton>(&window, "recoverButton")->isEnabled(), 10'000);
    QTest::mouseClick(required<QPushButton>(&window, "recoverButton"), Qt::LeftButton);
    QTRY_VERIFY_WITH_TIMEOUT(required<QWidget>(&window, "recoveryResult")->isVisible(), 10'000);
    QTest::keyClicks(required<ExactTextEdit>(&window, "recoveryPassphrase"), QStringLiteral("!"));
    QVERIFY(!required<QWidget>(&window, "recoveryResult")->isVisible());

    QTest::mouseClick(required<QPushButton>(&window, "startOverButton"), Qt::LeftButton);
    QCOMPARE(required<ExactTextEdit>(&window, "recoveryPassphrase")->exactUtf8(), QByteArray());
    auto *tabs = required<QTabBar>(&window, "modeSelector");
    QTest::mouseClick(tabs, Qt::LeftButton, Qt::NoModifier, tabs->tabRect(0).center());
    QCOMPARE(required<ExactTextEdit>(&window, "createPassphrase")->exactUtf8(), QByteArray());
    QCOMPARE(required<ExactTextEdit>(&window, "confirmPassphrase")->exactUtf8(), QByteArray());
    replaceExact(required<ExactTextEdit>(&window, "createPassphrase"), QStringLiteral("close"));
    window.close();
    QCOMPARE(required<ExactTextEdit>(&window, "createPassphrase")->exactUtf8(), QByteArray());
}

void DesktopActions::in_flight_passphrase_edits_reject_stale_protected_results() {
    DesktopWindow createWindow;
    createWindow.show();
    pasteIntoCreate(createWindow, QString(500'000, QLatin1Char('k')));
    required<QCheckBox>(&createWindow, "protectWithPassphrase")->setChecked(true);
    replaceExact(required<ExactTextEdit>(&createWindow, "createPassphrase"), QStringLiteral("argon first"));
    replaceExact(required<ExactTextEdit>(&createWindow, "confirmPassphrase"), QStringLiteral("argon first"));
    QTest::mouseClick(required<QPushButton>(&createWindow, "createButton"), Qt::LeftButton);
    QTest::keyClicks(required<ExactTextEdit>(&createWindow, "createPassphrase"), QStringLiteral("!"));
    QTest::qWait(1'000);
    QVERIFY(!required<QWidget>(&createWindow, "createdResult")->isVisible());
    replaceExact(required<ExactTextEdit>(&createWindow, "confirmPassphrase"),
                 QStringLiteral("argon first!"));
    QTRY_VERIFY_WITH_TIMEOUT(required<QPushButton>(&createWindow, "createButton")->isEnabled(),
                             30'000);
    QTest::mouseClick(required<QPushButton>(&createWindow, "createButton"), Qt::LeftButton);
    QTRY_VERIFY_WITH_TIMEOUT(required<QWidget>(&createWindow, "createdResult")->isVisible(), 30'000);

    DesktopWindow recoverWindow;
    recoverWindow.show();
    chooseRecover(recoverWindow);
    const QStringList shares = fixtureText(QStringLiteral(
        "crates/safeparts_core/tests/fixtures/protected_surface_interoperability/desktop/base64url.txt"))
                                   .split(QRegularExpression(QStringLiteral("[\\r\\n]+")),
                                          Qt::SkipEmptyParts);
    setRecoveryField(recoverWindow, 1, shares.at(0));
    setRecoveryField(recoverWindow, 2, shares.at(1));
    auto *passphrase = required<ExactTextEdit>(&recoverWindow, "recoveryPassphrase");
    replaceExact(passphrase, QStringLiteral("wrong passphrase"));
    QTRY_VERIFY_WITH_TIMEOUT(required<QPushButton>(&recoverWindow, "recoverButton")->isEnabled(), 10'000);
    QTest::mouseClick(required<QPushButton>(&recoverWindow, "recoverButton"), Qt::LeftButton);
    QTest::keyClicks(passphrase, QStringLiteral("!"));
    QTest::qWait(1'000);
    QVERIFY(!required<QWidget>(&recoverWindow, "recoveryResult")->isVisible());
    QVERIFY(!required<QLabel>(&recoverWindow, "recoveryStatus")->text().contains(
        QStringLiteral("may be incorrect")));
    replaceExact(passphrase, QStringLiteral("issue-142 synthetic interoperability passphrase"));
    QTRY_VERIFY_WITH_TIMEOUT(required<QPushButton>(&recoverWindow, "recoverButton")->isEnabled(), 10'000);
    QTest::mouseClick(required<QPushButton>(&recoverWindow, "recoverButton"), Qt::LeftButton);
    QTRY_VERIFY_WITH_TIMEOUT(required<QWidget>(&recoverWindow, "recoveryResult")->isVisible(), 10'000);
}

void DesktopActions::text_entry_preserves_content_and_bounds_typing_and_input_methods() {
    DesktopWindow window;
    window.show();
    const QString admitted = QStringLiteral("first\r\nsecond\rthird 😀");
    const QString normalized = QStringLiteral("first\nsecond\nthird 😀");
    pasteIntoCreate(window, admitted);
    auto *editor = required<ExactTextEdit>(&window, "secretInput");
    QCOMPARE(editor->exactUtf8(), normalized.toUtf8());
    QCOMPARE(editor->toPlainText(), normalized);

    QTest::keyClick(editor, Qt::Key_Backspace);
    QCOMPARE(editor->exactUtf8(), QStringLiteral("first\nsecond\nthird ").toUtf8());
    QCOMPARE(editor->toPlainText(), QStringLiteral("first\nsecond\nthird "));

    QKeyEvent modifiedText(QEvent::KeyPress, Qt::Key_2, Qt::AltModifier, QStringLiteral("@"));
    QApplication::sendEvent(editor, &modifiedText);
    QCOMPARE(editor->exactUtf8(), QStringLiteral("first\nsecond\nthird @").toUtf8());
    QCOMPARE(editor->toPlainText(), QStringLiteral("first\nsecond\nthird @"));

    QTextCursor replacementCursor = editor->textCursor();
    replacementCursor.setPosition(editor->toPlainText().size());
    editor->setTextCursor(replacementCursor);
    QInputMethodEvent replacementOnly;
    replacementOnly.setCommitString(QString(), -1, 1);
    QApplication::sendEvent(editor, &replacementOnly);
    QCOMPARE(editor->exactUtf8(), QStringLiteral("first\nsecond\nthird ").toUtf8());
    QCOMPARE(editor->toPlainText(), QStringLiteral("first\nsecond\nthird "));

    replacementCursor = editor->textCursor();
    replacementCursor.setPosition(0);
    replacementCursor.setPosition(5, QTextCursor::KeepAnchor);
    editor->setTextCursor(replacementCursor);
    QVERIFY(setTestClipboard(QStringLiteral("menu\r\npaste")));
    editor->paste();
    QCOMPARE(editor->exactUtf8(), QStringLiteral("menu\npaste\nsecond\nthird ").toUtf8());
    QCOMPARE(editor->toPlainText(), QStringLiteral("menu\npaste\nsecond\nthird "));

    replacementCursor = editor->textCursor();
    replacementCursor.setPosition(0);
    replacementCursor.setPosition(4, QTextCursor::KeepAnchor);
    editor->setTextCursor(replacementCursor);
    triggerContextAction(editor, QStringLiteral("exactCutAction"));
    QCOMPARE(editor->exactUtf8(), QStringLiteral("\npaste\nsecond\nthird ").toUtf8());
    QCOMPARE(editor->toPlainText(), QStringLiteral("\npaste\nsecond\nthird "));
    QCOMPARE(QApplication::clipboard()->text(), QStringLiteral("menu"));

    required<QPushButton>(&window, "startOverButton")->click();
    pasteIntoCreate(window, QStringLiteral("\r\n").repeated(1'048'576));
    QCOMPARE(editor->exactUtf8(), QByteArray(1'048'576, '\n'));
    QCOMPARE(editor->toPlainText(), QString(1'048'576, u'\n'));

    required<QPushButton>(&window, "startOverButton")->click();
    const QString maximum(1'048'576, QLatin1Char('x'));
    pasteIntoCreate(window, maximum);
    QCOMPARE(editor->exactUtf8().size(), 1'048'576);
    QTest::keyClicks(editor, QStringLiteral("y"));
    QCOMPARE(editor->exactUtf8(), maximum.toUtf8());
    QVERIFY(required<QLabel>(&window, "createStatus")->text().contains(QStringLiteral("1 MiB")));

    QInputMethodEvent inputMethod;
    inputMethod.setCommitString(QStringLiteral("😀"));
    QApplication::sendEvent(editor, &inputMethod);
    QCOMPARE(editor->exactUtf8(), maximum.toUtf8());
}

void DesktopActions::duplicate_blocks_and_correctable_input_is_preserved() {
    DesktopWindow window;
    window.show();
    pasteIntoCreate(window, QStringLiteral("synthetic duplicate action"));
    const QString first = createAndCopy(window, 1);
    const QString second = createAndCopy(window, 2);
    chooseRecover(window);

    pasteRecovery(window, first);
    pasteRecovery(window, first);
    QVERIFY(!required<QPushButton>(&window, "recoverButton")->isEnabled());
    QVERIFY(required<QLabel>(&window, "recoveryStatus")->text().contains(QStringLiteral("duplicate")));
    QCOMPARE(required<ExactTextEdit>(&window, "recoveryShare2")->exactUtf8(), first.toUtf8());

    setRecoveryField(window, 2, second);
    QTRY_VERIFY_WITH_TIMEOUT(required<QPushButton>(&window, "recoverButton")->isEnabled(), 10'000);
}

void DesktopActions::malformed_and_mixed_inputs_block_without_filtering() {
    DesktopWindow window;
    window.show();
    pasteIntoCreate(window, QStringLiteral("synthetic first UI set"));
    const QString first = createAndCopy(window, 1);

    QTest::mouseClick(required<QPushButton>(&window, "startOverButton"), Qt::LeftButton);
    pasteIntoCreate(window, QStringLiteral("synthetic second UI set"));
    const QString second = createAndCopy(window, 1);
    QVERIFY(first != second);

    chooseRecover(window);
    setRecoveryField(window, 1, first + QStringLiteral(" abandon"));
    QVERIFY(required<QLabel>(&window, "recoveryStatus")->text().contains(QStringLiteral("could not be decoded")));

    setRecoveryField(window, 1, first);
    setRecoveryField(window, 2, second);
    QVERIFY(required<QLabel>(&window, "recoveryStatus")->text().contains(QStringLiteral("compatible set")));
    QVERIFY(!required<QPushButton>(&window, "recoverButton")->isEnabled());

    const QString fixtureRoot = QStringLiteral(
        "crates/safeparts_core/tests/fixtures/share_compatibility/v2-unprotected/");
    const QString words = fixtureText(fixtureRoot + QStringLiteral("mnemo-words.txt"))
                              .split(QRegularExpression(QStringLiteral("[\\r\\n]+")),
                                     Qt::SkipEmptyParts)
                              .first();
    const QString base64 = fixtureText(fixtureRoot + QStringLiteral("base64url.txt"))
                               .split(QRegularExpression(QStringLiteral("[\\r\\n]+")),
                                      Qt::SkipEmptyParts)
                               .first();
    const QString sameFieldMixed = words + QStringLiteral("\n\n") + base64;
    setRecoveryField(window, 1, sameFieldMixed);
    setRecoveryField(window, 2, QString());
    QTRY_COMPARE_WITH_TIMEOUT(required<QLabel>(&window, "recoveryStatus")->text(),
                              QStringLiteral("Use one Share format for every Recovery share."),
                              10'000);
    QCOMPARE(required<ExactTextEdit>(&window, "recoveryShare1")->exactUtf8(),
             sameFieldMixed.toUtf8());
    QVERIFY(!required<QPushButton>(&window, "recoverButton")->isEnabled());
}

void DesktopActions::maximum_valid_workload_remains_bounded_and_resettable() {
    DesktopWindow window;
    window.show();
    required<QSpinBox>(&window, "shareCountInput")->setValue(16);
    pasteIntoCreate(window, QString(1'048'576, QLatin1Char('m')));
    QTest::mouseClick(required<QPushButton>(&window, "createButton"), Qt::LeftButton);
    QTRY_VERIFY_WITH_TIMEOUT(required<QWidget>(&window, "createdShares")->isVisible(), 30'000);

    chooseRecover(window);
    auto *editor = required<ExactTextEdit>(&window, "recoveryShare1");
    const QString largeVisibleShare(1'048'576, QLatin1Char('x'));
    QApplication::clipboard()->setText(largeVisibleShare);
    editor->setFocus();
    QTest::keySequence(editor, QKeySequence::Paste);
    QCOMPARE(editor->exactUtf8Size(), 1'048'576);

    ExactTextEdit boundedEditor(nullptr, 4);
    boundedEditor.show();
    QApplication::clipboard()->setText(QStringLiteral("four"));
    boundedEditor.setFocus();
    QTest::keySequence(&boundedEditor, QKeySequence::Paste);
    QCOMPARE(boundedEditor.exactUtf8(), QByteArray("four"));
    QTest::keyClicks(&boundedEditor, QStringLiteral("x"));
    QCOMPARE(boundedEditor.exactUtf8(), QByteArray("four"));

    QTest::mouseClick(required<QPushButton>(&window, "startOverButton"), Qt::LeftButton);
    QTRY_COMPARE_WITH_TIMEOUT(recoveryEditors(window).size(), 2, 10'000);
    QVERIFY(required<QLabel>(&window, "recoveryStatus")->text().isEmpty());
    QCOMPARE(required<ExactTextEdit>(&window, "recoveryShare1")->exactUtf8(), QByteArray());
}

void DesktopActions::web_terms_icons_and_selector_keyboard_match() {
    DesktopWindow window;
    window.show();
    auto *selector = required<QTabBar>(&window, "modeSelector");
    QCOMPARE(selector->tabText(0), QStringLiteral("Split"));
    QCOMPARE(selector->tabText(1), QStringLiteral("Combine"));
    QCOMPARE(selector->accessibleName(), QStringLiteral("Choose Split or Combine"));
    selector->setFocus();
    QTest::keyClick(selector, Qt::Key_Right);
    QTRY_COMPARE(selector->currentIndex(), 1);
    QTest::keyClick(selector, Qt::Key_Left);
    QTRY_COMPARE(selector->currentIndex(), 0);

    QCOMPARE(required<QPushButton>(&window, "createButton")->text(), QStringLiteral("Split"));
    QCOMPARE(required<ExactTextEdit>(&window, "secretInput")->accessibleName(), QStringLiteral("Secret"));
    auto *threshold = required<QSpinBox>(&window, "thresholdInput");
    auto *shareCount = required<QSpinBox>(&window, "shareCountInput");
    QCOMPARE(threshold->accessibleName(), QStringLiteral("Minimum shares to recover"));
    QCOMPARE(shareCount->accessibleName(), QStringLiteral("Shares to create"));
    QCOMPARE(threshold->size(), shareCount->size());
    QCOMPARE(threshold->geometry().top(), shareCount->geometry().top());
    for (auto *stepper : {threshold, shareCount}) {
        const int value = stepper->value();
        QWheelEvent wheel(QPointF(), QPointF(), QPoint(), QPoint(0, 120), Qt::NoButton,
                          Qt::NoModifier, Qt::ScrollUpdate, false);
        QApplication::sendEvent(stepper, &wheel);
        QVERIFY(!wheel.isAccepted());
        QCOMPARE(stepper->value(), value);
        QTest::keyClick(stepper, Qt::Key_Up);
        QCOMPARE(stepper->value(), value + 1);
        stepper->setValue(value);
    }

    const auto labels = window.findChildren<QLabel *>();
    const auto hasLabel = [&labels](const QString &text) {
        return std::any_of(labels.begin(), labels.end(), [&text](const QLabel *item) {
            return item->text() == text;
        });
    };
    QVERIFY(hasLabel(QStringLiteral("Secret")));
    QVERIFY(hasLabel(QStringLiteral("Share format")));
    QVERIFY(!hasLabel(QStringLiteral("Enter text exactly as you want to recover it.")));
    QVERIFY(!hasLabel(QStringLiteral("Copy each complete share and store them separately.")));
    QVERIFY(!hasLabel(QStringLiteral("Paste complete, distinct Words shares. Recovery starts only when you choose Recover.")));

    pasteIntoCreate(window, QStringLiteral("icon test"));
    const QString copied = createAndCopy(window, 1);
    QVERIFY(!copied.isEmpty());
    auto *copyShare = required<QPushButton>(&window, "copyShare1");
    QCOMPARE(copyShare->text(), QStringLiteral("Copy"));
    QVERIFY(!copyShare->icon().isNull());
    QCOMPARE(copyShare->accessibleName(), QStringLiteral("Copy Recovery share 1"));

    chooseRecover(window);
    QCOMPARE(required<QPushButton>(&window, "recoverButton")->text(), QStringLiteral("Combine"));
    auto *copyRecovered = required<QPushButton>(&window, "copyRecoveredButton");
    QCOMPARE(copyRecovered->text(), QStringLiteral("Copy"));
    QVERIFY(!copyRecovered->icon().isNull());
    QCOMPARE(copyRecovered->accessibleName(), QStringLiteral("Copy recovered Secret"));
}

void DesktopActions::recovery_fields_add_remove_renumber_and_invalidate() {
    DesktopWindow window;
    window.show();
    pasteIntoCreate(window, QStringLiteral("editable recovery fields"));
    const QString first = createAndCopy(window, 1);
    const QString second = createAndCopy(window, 2);
    chooseRecover(window);

    QCOMPARE(recoveryEditors(window).size(), 2);
    QVERIFY(!required<QPushButton>(&window, "removeRecoveryShare1")->isEnabled());
    QVERIFY(!required<QPushButton>(&window, "removeRecoveryShare2")->isEnabled());
    QTRY_VERIFY_WITH_TIMEOUT(required<QPushButton>(&window, "addRecoveryShareButton")->isEnabled(), 10'000);
    QTest::mouseClick(required<QPushButton>(&window, "addRecoveryShareButton"), Qt::LeftButton);
    QCOMPARE(recoveryEditors(window).size(), 3);
    QVERIFY(required<QPushButton>(&window, "removeRecoveryShare1")->isEnabled());
    QCOMPARE(required<QLabel>(&window, "recoveryShareLabel3")->text(),
             QStringLiteral("Share 3"));

    setRecoveryField(window, 3, QStringLiteral("third field marker\r\nline"));
    QCOMPARE(required<ExactTextEdit>(&window, "recoveryShare3")->exactUtf8(),
             QStringLiteral("third field marker\nline").toUtf8());
    QTest::mouseClick(required<QPushButton>(&window, "removeRecoveryShare2"), Qt::LeftButton);
    QCOMPARE(recoveryEditors(window).size(), 2);
    QCOMPARE(required<ExactTextEdit>(&window, "recoveryShare2")->exactUtf8(),
             QStringLiteral("third field marker\nline").toUtf8());
    QVERIFY(!required<QPushButton>(&window, "removeRecoveryShare1")->isEnabled());

    setRecoveryField(window, 1, first);
    setRecoveryField(window, 2, second);
    QTRY_VERIFY_WITH_TIMEOUT(required<QPushButton>(&window, "recoverButton")->isEnabled(), 10'000);
    QTest::mouseClick(required<QPushButton>(&window, "recoverButton"), Qt::LeftButton);
    QTRY_VERIFY_WITH_TIMEOUT(required<QWidget>(&window, "recoveryResult")->isVisible(), 10'000);

    auto *firstEditor = required<ExactTextEdit>(&window, "recoveryShare1");
    firstEditor->moveCursor(QTextCursor::End);
    firstEditor->setFocus();
    QTest::keyClick(firstEditor, Qt::Key_Space);
    auto *recovered = required<QPlainTextEdit>(&window, "recoveredText");
    QVERIFY(recovered->document()->isEmpty());
    QSignalSpy changes(recovered->document(), &QTextDocument::contentsChange);
    QTest::keyClicks(firstEditor, QStringLiteral("abandon"));
    QVERIFY(changes.isEmpty());
    QVERIFY(!required<QWidget>(&window, "recoveryResult")->isVisible());
    QVERIFY(!required<QPushButton>(&window, "recoverButton")->isEnabled());
    QTRY_VERIFY_WITH_TIMEOUT(required<QLabel>(&window, "recoveryStatus")
                                 ->text()
                                 .contains(QStringLiteral("could not be decoded")),
                             10'000);

    QTest::mouseClick(required<QPushButton>(&window, "startOverButton"), Qt::LeftButton);
    QTRY_COMPARE_WITH_TIMEOUT(recoveryEditors(window).size(), 2, 10'000);
    QCOMPARE(required<ExactTextEdit>(&window, "recoveryShare1")->exactUtf8(), QByteArray());
    QCOMPARE(required<ExactTextEdit>(&window, "recoveryShare2")->exactUtf8(), QByteArray());
}

void DesktopActions::recovery_worker_replaces_the_complete_visible_set_transactionally() {
    DesktopWindow window;
    window.show();
    pasteIntoCreate(window, QStringLiteral("complete visible set worker boundary"));
    const QString first = createAndCopy(window, 1);
    const QString second = createAndCopy(window, 2);
    QVERIFY(!first.isEmpty());
    QVERIFY(!second.isEmpty());

    const auto wipeObservation = std::make_shared<WipeObservation>();
    WipeObserverReset resetObserver;
    SecureByteBuffer::setWipeObserverForTests([wipeObservation](QByteArrayView bytes) {
        if (std::any_of(bytes.begin(), bytes.end(), [](char byte) { return byte != '\0'; }))
            wipeObservation->nonzero.fetch_add(1, std::memory_order_relaxed);
        wipeObservation->count.fetch_add(1, std::memory_order_release);
    });

    RustWorker worker;
    QSignalSpy operationSpy(&worker, &RustWorker::operationFinished);

    QList<SecureByteBuffer> emptyInput;
    emptyInput.append(SecureByteBuffer{});
    worker.replaceRecovery(76, std::move(emptyInput), 3);
    QCOMPARE(operationSpy.count(), 1);
    const QList<QVariant> emptyResult = operationSpy.takeFirst();
    QCOMPARE(emptyResult.at(0).toULongLong(), 76ULL);
    QCOMPARE(emptyResult.at(1).toInt(),
             static_cast<int>(static_cast<std::uint8_t>(Status::MalformedInput)));
    QCOMPARE(emptyResult.at(5).toUInt(), 0U);

    QList<SecureByteBuffer> inputs;
    inputs.append(SecureByteBuffer::take(first.toUtf8()));
    inputs.append(SecureByteBuffer::take(QByteArray("invalid middle Recovery share")));
    inputs.append(SecureByteBuffer::take(second.toUtf8()));

    worker.replaceRecovery(77, std::move(inputs), 3);

    QCOMPARE(operationSpy.count(), 1);
    const QList<QVariant> result = operationSpy.takeFirst();
    QCOMPARE(result.at(0).toULongLong(), 77ULL);
    QCOMPARE(result.at(1).toInt(), static_cast<int>(static_cast<std::uint8_t>(Status::MalformedInput)));
    QCOMPARE(result.at(5).toUInt(), 0U);
    QVERIFY(!result.at(6).toBool());

    QList<SecureByteBuffer> corrected;
    corrected.append(SecureByteBuffer::take(first.toUtf8()));
    corrected.append(SecureByteBuffer::take(second.toUtf8()));
    worker.replaceRecovery(78, std::move(corrected), 3);
    QCOMPARE(operationSpy.count(), 1);
    const QList<QVariant> accepted = operationSpy.takeFirst();
    QCOMPARE(accepted.at(0).toULongLong(), 78ULL);
    QCOMPARE(accepted.at(1).toInt(), static_cast<int>(static_cast<std::uint8_t>(Status::Ok)));
    QCOMPARE(accepted.at(5).toUInt(), 2U);
    QVERIFY(accepted.at(6).toBool());
    QVERIFY(wipeObservation->count.load(std::memory_order_acquire) >= 5);
    QCOMPARE(wipeObservation->nonzero.load(std::memory_order_acquire), 0);
}

void DesktopActions::all_share_formats_round_trip_with_auto_and_manual_selection() {
    const QList<QPair<int, QString>> formats = {
        {1, QStringLiteral("Base64url")},
        {2, QStringLiteral("Base58check")},
        {3, QStringLiteral("Words")},
        {4, QStringLiteral("BIP-39")},
    };
    for (const auto &[encoding, name] : formats) {
        QTemporaryDir directory;
        QVERIFY(directory.isValid());
        QString savePath;
        const QString secret = QStringLiteral("synthetic %1 desktop round trip").arg(name);
        const QString sourcePath = directory.filePath(QStringLiteral("source.bin"));
        QFile source(sourcePath);
        QVERIFY(source.open(QIODevice::WriteOnly));
        QCOMPARE(source.write(secret.toUtf8()), secret.toUtf8().size());
        source.close();
        DesktopWindow window;
        window.setFileServicesForTests(std::make_shared<FileIo>(), [&] { return sourcePath; },
                                       [] { return QStringList(); }, [&] { return savePath; });
        window.show();
        selectEncoding(window, "createEncoding", encoding);
        QTRY_VERIFY(required<QPushButton>(&window, "chooseSecretFileButton")->isEnabled());
        QTest::mouseClick(required<QPushButton>(&window, "chooseSecretFileButton"), Qt::LeftButton);
        QTRY_VERIFY_WITH_TIMEOUT(required<QPushButton>(&window, "createButton")->isEnabled(), 10'000);
        const QString first = createAndCopy(window, 1);
        const QString second = createAndCopy(window, 2);
        QVERIFY(!first.isEmpty());
        QVERIFY(!second.isEmpty());
        QVERIFY(first != second);

        const QString savedFirst = directory.filePath(QStringLiteral("first.txt"));
        const QString repeatedFirst = directory.filePath(QStringLiteral("first-again.txt"));
        savePath = savedFirst;
        QTest::mouseClick(required<QPushButton>(&window, "saveShare1"), Qt::LeftButton);
        QTRY_VERIFY_WITH_TIMEOUT(QFileInfo::exists(savedFirst), 10'000);
        QTRY_VERIFY_WITH_TIMEOUT(required<QPushButton>(&window, "saveShare1")->isEnabled(), 10'000);
        savePath = repeatedFirst;
        QTest::mouseClick(required<QPushButton>(&window, "saveShare1"), Qt::LeftButton);
        QTRY_VERIFY_WITH_TIMEOUT(QFileInfo::exists(repeatedFirst), 10'000);
        QFile saved(savedFirst);
        QFile repeated(repeatedFirst);
        QVERIFY(saved.open(QIODevice::ReadOnly));
        QVERIFY(repeated.open(QIODevice::ReadOnly));
        QCOMPARE(saved.readAll(), first.toUtf8());
        QCOMPARE(repeated.readAll(), first.toUtf8());
        QCOMPARE(createAndCopy(window, 1), first);

        chooseRecover(window);
        setRecoveryField(window, 1, first);
        QTRY_COMPARE_WITH_TIMEOUT(required<QLabel>(&window, "detectedRecoveryEncoding")->text(),
                                  QStringLiteral("Detected: %1").arg(name), 10'000);
        selectEncoding(window, "recoveryEncoding", encoding);
        QVERIFY(required<QLabel>(&window, "detectedRecoveryEncoding")->text().isEmpty());
        QTRY_COMPARE(required<QLabel>(&window, "recoveryStatus")->text(), QStringLiteral("1 of 2 shares. Add 1 more."));
        setRecoveryField(window, 2, second);
        QTRY_VERIFY_WITH_TIMEOUT(required<QPushButton>(&window, "recoverButton")->isEnabled(),
                                 10'000);
        QTest::mouseClick(required<QPushButton>(&window, "recoverButton"), Qt::LeftButton);
        QTRY_VERIFY_WITH_TIMEOUT(required<QWidget>(&window, "recoveryResult")->isVisible(), 10'000);
        QCOMPARE(required<QPlainTextEdit>(&window, "recoveredText")->toPlainText(), secret);
    }
}

void DesktopActions::auto_detection_expands_to_the_required_threshold() {
    DesktopWindow window;
    window.show();
    required<QSpinBox>(&window, "thresholdInput")->setValue(3);
    pasteIntoCreate(window, QStringLiteral("synthetic threshold detection"));
    const QString first = createAndCopy(window, 1);
    chooseRecover(window);
    QSignalSpy inspections(&window, &DesktopWindow::requestReplaceRecovery);
    setRecoveryField(window, 1, first);
    QTRY_COMPARE_WITH_TIMEOUT(recoveryEditors(window).size(), 3, 10'000);
    QCOMPARE(inspections.size(), 1);
    QCOMPARE(window.focusWidget(), required<ExactTextEdit>(&window, "recoveryShare1"));
    QCOMPARE(required<QLabel>(&window, "detectedRecoveryEncoding")->text(),
             QStringLiteral("Detected: Words"));
    QCOMPARE(required<QLabel>(&window, "recoveryStatus")->text(), QStringLiteral("1 of 3 shares. Add 2 more."));
}

void DesktopActions::readiness_uses_distinct_shares_not_empty_placeholders() {
    const auto waitUntilReady = [](DesktopWindow &window) {
        return QTest::qWaitFor(
            [&window] { return required<QPushButton>(&window, "recoverButton")->isEnabled(); },
            10'000);
    };

    {
        DesktopWindow window;
        window.show();
        required<QSpinBox>(&window, "thresholdInput")->setValue(1);
        pasteIntoCreate(window, QStringLiteral("one of three readiness"));
        const QString share = createAndCopy(window, 2);
        chooseRecover(window);
        setRecoveryField(window, 1, share);
        QVERIFY2(waitUntilReady(window),
                 qPrintable(required<QLabel>(&window, "recoveryStatus")->text()));
        QCOMPARE(required<ExactTextEdit>(&window, "recoveryShare2")->exactUtf8(), QByteArray());
        QTest::mouseClick(required<QPushButton>(&window, "recoverButton"), Qt::LeftButton);
        QTRY_VERIFY_WITH_TIMEOUT(required<QWidget>(&window, "recoveryResult")->isVisible(),
                                 10'000);
    }

    {
        DesktopWindow window;
        window.show();
        required<QSpinBox>(&window, "shareCountInput")->setValue(5);
        pasteIntoCreate(window, QStringLiteral("reordered non-leading subset"));
        QString third = createAndCopy(window, 3);
        QString fifth = createAndCopy(window, 5);
        const qsizetype thirdWrap = third.indexOf(QLatin1Char(' '), third.size() / 2);
        const qsizetype fifthWrap = fifth.indexOf(QLatin1Char(' '), fifth.size() / 2);
        QVERIFY(thirdWrap > 0);
        QVERIFY(fifthWrap > 0);
        third.replace(thirdWrap, 1, QStringLiteral("\r\n"));
        fifth.replace(fifthWrap, 1, QStringLiteral("\r\n"));
        chooseRecover(window);
        setRecoveryField(window, 1, fifth + QStringLiteral("\r\n\r\n") + third);
        QVERIFY2(waitUntilReady(window),
                 qPrintable(required<QLabel>(&window, "recoveryStatus")->text()));
        QCOMPARE(required<ExactTextEdit>(&window, "recoveryShare2")->exactUtf8(), QByteArray());
        QTest::mouseClick(required<QPushButton>(&window, "recoverButton"), Qt::LeftButton);
        QTRY_VERIFY_WITH_TIMEOUT(required<QWidget>(&window, "recoveryResult")->isVisible(),
                                 10'000);
        QCOMPARE(required<QPlainTextEdit>(&window, "recoveredText")->toPlainText(),
                 QStringLiteral("reordered non-leading subset"));
    }
}

void DesktopActions::released_v1_v2_fixtures_inspect_through_qt_auto() {
    const QList<QPair<QString, QString>> fixtures = {
        {QStringLiteral("v1-unprotected/base64url.txt"), QStringLiteral("Base64url")},
        {QStringLiteral("v1-unprotected/base58check.txt"), QStringLiteral("Base58check")},
        {QStringLiteral("v1-unprotected/mnemo-words.txt"), QStringLiteral("Words")},
        {QStringLiteral("v1-unprotected/mnemo-bip39.txt"), QStringLiteral("BIP-39")},
        {QStringLiteral("v2-unprotected/base64url.txt"), QStringLiteral("Base64url")},
        {QStringLiteral("v2-unprotected/base58check.txt"), QStringLiteral("Base58check")},
        {QStringLiteral("v2-unprotected/mnemo-words.txt"), QStringLiteral("Words")},
        {QStringLiteral("v2-unprotected/mnemo-bip39.txt"), QStringLiteral("BIP-39")},
    };
    const QString fixtureRoot = QStringLiteral(
        "crates/safeparts_core/tests/fixtures/share_compatibility/");
    for (const auto &[relativePath, format] : fixtures) {
        const QStringList shares = fixtureText(fixtureRoot + relativePath)
                                       .split(QRegularExpression(QStringLiteral("[\\r\\n]+")),
                                              Qt::SkipEmptyParts);
        QCOMPARE(shares.size(), 3);
        DesktopWindow window;
        window.show();
        chooseRecover(window);
        setRecoveryField(window, 1, shares.at(0));
        setRecoveryField(window, 2, shares.at(1));
        QTRY_COMPARE_WITH_TIMEOUT(required<QLabel>(&window, "detectedRecoveryEncoding")->text(),
                                  QStringLiteral("Detected: %1").arg(format), 10'000);
        QTRY_VERIFY_WITH_TIMEOUT(required<QPushButton>(&window, "recoverButton")->isEnabled(),
                                 10'000);
        QTest::mouseClick(required<QPushButton>(&window, "recoverButton"), Qt::LeftButton);
        QTRY_VERIFY_WITH_TIMEOUT(required<QLabel>(&window, "recoveryStatus")
                                     ->text()
                                     .contains(QStringLiteral("binary Secret")),
                                 10'000);
        QVERIFY(required<QWidget>(&window, "recoveryResult")->isVisible());
        QVERIFY(!required<QPlainTextEdit>(&window, "recoveredText")->isVisible());
        QVERIFY(required<QPushButton>(&window, "saveRecoveredButton")->isVisible());
    }
}

void DesktopActions::protected_fixtures_are_safe_and_interoperate_through_qt() {
    struct FixtureCase { QString file; int encoding; QString expected; };
    const QList<FixtureCase> released = {
        {QStringLiteral("base64url.txt"), 1, {}}, {QStringLiteral("base58check.txt"), 2, {}},
        {QStringLiteral("mnemo-words.txt"), 3, {}}, {QStringLiteral("mnemo-bip39.txt"), 4, {}}};
    for (const auto &item : released) {
        for (const int requested : {0, item.encoding}) {
            DesktopWindow window; window.show(); chooseRecover(window);
            selectEncoding(window, "recoveryEncoding", requested);
            const QStringList shares = fixtureText(QStringLiteral("crates/safeparts_core/tests/fixtures/share_compatibility/v2-passphrase-protected/") + item.file)
                                           .split(QRegularExpression(QStringLiteral("[\\r\\n]+")), Qt::SkipEmptyParts);
            setRecoveryField(window, 1, shares.at(0)); setRecoveryField(window, 2, shares.at(1));
            QTRY_VERIFY_WITH_TIMEOUT(required<QWidget>(&window, "recoveryPassphrasePanel")->isVisible(), 10'000);
            replaceExact(required<ExactTextEdit>(&window, "recoveryPassphrase"), QStringLiteral("issue-60 synthetic fixture passphrase"));
            QApplication::clipboard()->setText(QStringLiteral("sentinel"));
            QTRY_VERIFY_WITH_TIMEOUT(required<QPushButton>(&window, "recoverButton")->isEnabled(), 10'000);
            QTest::mouseClick(required<QPushButton>(&window, "recoverButton"), Qt::LeftButton);
            QTRY_VERIFY_WITH_TIMEOUT(required<QLabel>(&window, "recoveryStatus")->text().contains(QStringLiteral("binary Secret")), 10'000);
            QVERIFY(required<QWidget>(&window, "recoveryResult")->isVisible());
            QVERIFY(!required<QPlainTextEdit>(&window, "recoveredText")->isVisible());
            QVERIFY(required<QPushButton>(&window, "saveRecoveredButton")->isVisible());
            QCOMPARE(QApplication::clipboard()->text(), QStringLiteral("sentinel"));
            QCOMPARE(required<ExactTextEdit>(&window, "recoveryShare1")->exactUtf8(), shares.at(0).toUtf8());
            QCOMPARE(required<ExactTextEdit>(&window, "recoveryPassphrase")->exactUtf8(), QByteArray("issue-60 synthetic fixture passphrase"));
        }
    }

    const QList<FixtureCase> desktop = {
        {QStringLiteral("base64url.txt"), 1, QStringLiteral("synthetic protected desktop interoperability")},
        {QStringLiteral("base58check.txt"), 2, QStringLiteral("synthetic protected desktop interoperability")},
        {QStringLiteral("mnemo-words.txt"), 3, QStringLiteral("synthetic protected desktop interoperability")},
        {QStringLiteral("mnemo-bip39.txt"), 4, QStringLiteral("synthetic protected desktop interoperability")}};
    for (const auto &item : desktop) {
        for (const int requested : {0, item.encoding}) {
            DesktopWindow window; window.show(); chooseRecover(window);
            selectEncoding(window, "recoveryEncoding", requested);
            const QStringList shares = fixtureText(QStringLiteral("crates/safeparts_core/tests/fixtures/protected_surface_interoperability/desktop/") + item.file)
                                           .split(QRegularExpression(QStringLiteral("[\\r\\n]+")), Qt::SkipEmptyParts);
            setRecoveryField(window, 1, shares.at(0)); setRecoveryField(window, 2, shares.at(1));
            replaceExact(required<ExactTextEdit>(&window, "recoveryPassphrase"), QStringLiteral("issue-142 synthetic interoperability passphrase"));
            QTRY_VERIFY_WITH_TIMEOUT(required<QPushButton>(&window, "recoverButton")->isEnabled(), 10'000);
            QTest::mouseClick(required<QPushButton>(&window, "recoverButton"), Qt::LeftButton);
            QTRY_VERIFY_WITH_TIMEOUT(required<QWidget>(&window, "recoveryResult")->isVisible(), 10'000);
            QCOMPARE(required<QPlainTextEdit>(&window, "recoveredText")->toPlainText(), item.expected);
        }
    }
}

void DesktopActions::protected_inspection_errors_preserve_passphrase_until_valid_unprotected_replacement() {
    const QString protectedText = fixtureText(QStringLiteral(
        "crates/safeparts_core/tests/fixtures/protected_surface_interoperability/desktop/base64url.txt"));
    const QStringList protectedShares = protectedText.split(
        QRegularExpression(QStringLiteral("[\\r\\n]+")), Qt::SkipEmptyParts);
    QCOMPARE(protectedShares.size(), 3);

    DesktopWindow window;
    window.show();
    chooseRecover(window);
    setRecoveryField(window, 1, protectedShares.at(0));
    setRecoveryField(window, 2, protectedShares.at(1));
    auto *passphrase = required<ExactTextEdit>(&window, "recoveryPassphrase");
    replaceExact(passphrase, QStringLiteral("issue-142 synthetic interoperability passphrase"));
    const QByteArray expectedPassphrase = passphrase->exactUtf8();

    const QString malformed = protectedShares.at(0) + QStringLiteral("!");
    setRecoveryField(window, 1, malformed);
    QVERIFY(required<QWidget>(&window, "recoveryPassphrasePanel")->isVisible());
    QCOMPARE(passphrase->exactUtf8(), expectedPassphrase);
    QCOMPARE(required<ExactTextEdit>(&window, "recoveryShare1")->exactUtf8(), malformed.toUtf8());
    QCOMPARE(required<ExactTextEdit>(&window, "recoveryShare2")->exactUtf8(),
             protectedShares.at(1).toUtf8());

    setRecoveryField(window, 1, protectedShares.at(0));
    QTRY_VERIFY_WITH_TIMEOUT(required<QPushButton>(&window, "recoverButton")->isEnabled(), 10'000);
    QTest::mouseClick(required<QPushButton>(&window, "recoverButton"), Qt::LeftButton);
    QTRY_VERIFY_WITH_TIMEOUT(required<QWidget>(&window, "recoveryResult")->isVisible(), 10'000);

    const QString unprotectedText = fixtureText(QStringLiteral(
        "crates/safeparts_core/tests/fixtures/surface_interoperability/cli/base64url.txt"));
    const QStringList unprotectedShares = unprotectedText.split(
        QRegularExpression(QStringLiteral("[\\r\\n]+")), Qt::SkipEmptyParts);
    setRecoveryField(window, 1, unprotectedShares.at(0));
    setRecoveryField(window, 2, unprotectedShares.at(1));
    QTRY_VERIFY_WITH_TIMEOUT(!required<QWidget>(&window, "recoveryPassphrasePanel")->isVisible(),
                             10'000);
    QCOMPARE(passphrase->exactUtf8(), QByteArray());
}

void DesktopActions::unsupported_version_and_kdf_are_distinct_from_corruption() {
    const QString fixtureRoot = QStringLiteral(
        "crates/safeparts_core/tests/fixtures/share_compatibility/");
    const QString versionSource = fixtureText(fixtureRoot
        + QStringLiteral("v2-unprotected/base64url.txt"))
                                      .split(QRegularExpression(QStringLiteral("[\\r\\n]+")),
                                             Qt::SkipEmptyParts)
                                      .first();
    const QString unsupportedVersion = mutateBase64Packet(versionSource, 4, QByteArray(1, char(99)));
    QVERIFY(!unsupportedVersion.isEmpty());

    DesktopWindow versionWindow;
    versionWindow.show();
    chooseRecover(versionWindow);
    setRecoveryField(versionWindow, 1, unsupportedVersion);
    QTRY_COMPARE_WITH_TIMEOUT(required<QLabel>(&versionWindow, "recoveryStatus")->text(),
                              QStringLiteral("This Recovery share packet version is not supported."),
                              10'000);
    QCOMPARE(required<ExactTextEdit>(&versionWindow, "recoveryShare1")->exactUtf8(),
             unsupportedVersion.toUtf8());
    QVERIFY(!required<QPushButton>(&versionWindow, "recoverButton")->isEnabled());

    const QString protectedSource = fixtureText(fixtureRoot
        + QStringLiteral("v2-passphrase-protected/base64url.txt"))
                                        .split(QRegularExpression(QStringLiteral("[\\r\\n]+")),
                                               Qt::SkipEmptyParts)
                                        .first();
    const QString unsupportedKdf = mutateBase64Packet(
        protectedSource, 53, QByteArray::fromHex("ffffffff"));
    QVERIFY(!unsupportedKdf.isEmpty());

    DesktopWindow kdfWindow;
    kdfWindow.show();
    chooseRecover(kdfWindow);
    setRecoveryField(kdfWindow, 1, unsupportedKdf);
    QTRY_COMPARE_WITH_TIMEOUT(
        required<QLabel>(&kdfWindow, "recoveryStatus")->text(),
        QStringLiteral("These Recovery shares use unsupported protection parameters."), 10'000);
    QCOMPARE(required<ExactTextEdit>(&kdfWindow, "recoveryShare1")->exactUtf8(),
             unsupportedKdf.toUtf8());
    QVERIFY(!required<QPushButton>(&kdfWindow, "recoverButton")->isEnabled());

    const QString protectedShares = fixtureText(
        fixtureRoot + QStringLiteral("v2-passphrase-protected/base64url.txt"));
    DesktopWindow protectedWindow;
    protectedWindow.show();
    chooseRecover(protectedWindow);
    setRecoveryField(protectedWindow, 1, protectedShares);
    QTRY_COMPARE_WITH_TIMEOUT(
        required<QLabel>(&protectedWindow, "recoveryStatus")->text(),
        QStringLiteral("Enter the passphrase required by these Recovery shares."),
        10'000);
    QCOMPARE(required<QLabel>(&protectedWindow, "detectedRecoveryEncoding")->text(),
             QStringLiteral("Detected: Base64url"));
    QVERIFY(!required<QPushButton>(&protectedWindow, "recoverButton")->isEnabled());
}

void DesktopActions::distinct_share_progress_survives_encoding_changes() {
    DesktopWindow window;
    window.show();
    pasteIntoCreate(window, QStringLiteral("empty-field inspection precedence"));
    const QString share = createAndCopy(window, 1);
    QVERIFY(!share.isEmpty());

    chooseRecover(window);
    setRecoveryField(window, 1, share);
    QTRY_COMPARE_WITH_TIMEOUT(required<QLabel>(&window, "recoveryStatus")->text(),
                              QStringLiteral("1 of 2 shares. Add 1 more."), 10'000);
    QCOMPARE(required<QLabel>(&window, "detectedRecoveryEncoding")->text(),
             QStringLiteral("Detected: Words"));

    selectEncoding(window, "recoveryEncoding", 1);
    QTRY_VERIFY_WITH_TIMEOUT(required<QLabel>(&window, "recoveryStatus")
                                 ->text()
                                 .contains(QStringLiteral("could not be decoded")),
                             10'000);

    selectEncoding(window, "recoveryEncoding", 0);
    QTRY_COMPARE_WITH_TIMEOUT(required<QLabel>(&window, "recoveryStatus")->text(),
                              QStringLiteral("1 of 2 shares. Add 1 more."), 10'000);

    setRecoveryField(window, 1, share + QStringLiteral(" abandon"));
    QVERIFY(required<QLabel>(&window, "recoveryStatus")
                ->text()
                .contains(QStringLiteral("could not be decoded")));

    setRecoveryField(window, 1, share);
    QTRY_COMPARE_WITH_TIMEOUT(required<QLabel>(&window, "recoveryStatus")->text(),
                              QStringLiteral("1 of 2 shares. Add 1 more."), 10'000);
}

void DesktopActions::created_shares_keep_source_and_use_compact_native_layout() {
    DesktopWindow window;
    window.resize(window.minimumSize());
    window.show();
    QVERIFY(QTest::qWaitForWindowExposed(&window));
    activateForShortcuts(window);
    auto *createButton = required<QPushButton>(&window, "createButton");
    auto *recoverButton = required<QPushButton>(&window, "recoverButton");
    auto *primary = required<QAction>(&window, "primaryAction");
    QCOMPARE(createButton->height(), 38);
    QCOMPARE(recoverButton->height(), 38);
    QVERIFY(window.styleSheet().isEmpty() && !window.centralWidget()->styleSheet().isEmpty());

    auto *editor = required<ExactTextEdit>(&window, "secretInput");
    const QByteArray source("keep this visible");
    QVERIFY(editor->setExactUtf8(source));
    QTRY_VERIFY(createButton->isEnabled());
    QSignalSpy creates(&window, &DesktopWindow::requestCreate);
    editor->setFocus();
    QTest::keyClick(editor, Qt::Key_Return, Qt::ControlModifier);
    QVERIFY(!createButton->isEnabled() && !primary->isEnabled());
    auto *rows = required<QWidget>(&window, "createdShares");
    QTRY_VERIFY(rows->isVisible());
    QTRY_VERIFY(required<QPushButton>(rows, "copyShare1")->isEnabled());
    const auto cards = rows->findChildren<QFrame *>(Qt::FindDirectChildrenOnly);
    QCOMPARE(cards.size(), 3);
    for (int i = 1; i <= 3; ++i) {
        auto *card = required<QFrame>(rows, qPrintable(QStringLiteral("shareCard%1").arg(i)));
        QVERIFY(card->isVisible() && card->property("paper").toBool());
        QVERIFY(required<QPlainTextEdit>(card, qPrintable(QStringLiteral("generatedShare%1").arg(i)))->isReadOnly());
        QVERIFY(required<QPushButton>(card, qPrintable(QStringLiteral("copyShare%1").arg(i)))->isEnabled());
        QVERIFY(required<QPushButton>(card, qPrintable(QStringLiteral("saveShare%1").arg(i)))->isEnabled());
    }
    auto *inputs = required<QPushButton>(&window, "createdInputsButton");
    QTRY_VERIFY(fullyVisible(inputs));
    auto *first = required<QPlainTextEdit>(rows, "generatedShare1");
    const auto share1 = first->toPlainText().toUtf8();
    const auto share2 = required<QPlainTextEdit>(rows, "generatedShare2")->toPlainText().toUtf8();
    QVERIFY(!share1.isEmpty() && !share2.isEmpty());
    inputs->setFocus();
    QTest::keyClick(inputs, Qt::Key_Space);
    QCOMPARE(window.focusWidget(), editor);
    QCOMPARE(pageFor(editor)->verticalScrollBar()->value(), 0);
    QVERIFY(fullyVisible(editor));
    QVERIFY(!createButton->isEnabled() && !primary->isEnabled());
    QTest::keyClick(editor, Qt::Key_Return, Qt::ControlModifier);
    QCOMPARE(creates.size(), 1);
    QCOMPARE(editor->exactUtf8(), source);
    QVERIFY(rows->isVisible() && first->toPlainText().toUtf8() == share1);
    editor->moveCursor(QTextCursor::End);
    QTest::keyClicks(editor, QStringLiteral("!"));
    QCOMPARE(editor->exactUtf8(), source + '!');
    QTRY_VERIFY_WITH_TIMEOUT(!required<QWidget>(&window, "createdShares")->isVisible(), 10'000);
    QVERIFY(first->document()->isEmpty());
    QTRY_VERIFY_WITH_TIMEOUT(createButton->isEnabled(), 10'000);

    chooseRecover(window);
    auto *field = required<ExactTextEdit>(&window, "recoveryShare1");
    auto *display = required<QPlainTextEdit>(&window, "recoveredText");
    QSignalSpy recoveries(&window, &DesktopWindow::requestRecover);
    QVERIFY(field->setExactUtf8(share1));
    QVERIFY(required<ExactTextEdit>(&window, "recoveryShare2")->setExactUtf8(share2));
    QTRY_VERIFY(recoverButton->isEnabled() && primary->isEnabled());
    QVERIFY(recoveries.isEmpty() && !display->isVisible());
    field->setFocus();
    QTest::keyClick(field, Qt::Key_Return, Qt::ControlModifier);
    inputs = required<QPushButton>(&window, "recoveryInputsButton");
    QTRY_VERIFY(fullyVisible(inputs));
    inputs->setFocus();
    QTest::keyClick(inputs, Qt::Key_Space);
    QCOMPARE(window.focusWidget(), field);
    QCOMPARE(pageFor(field)->verticalScrollBar()->value(), 0);
    QVERIFY(fullyVisible(field) && field->exactUtf8() == share1);
    QVERIFY(!recoverButton->isEnabled() && !primary->isEnabled());
    QTest::keyClick(field, Qt::Key_Return, Qt::ControlModifier);
    QCOMPARE(recoveries.size(), 1);
    QVERIFY(display->isVisible() && display->toPlainText().toUtf8() == source);
    QVERIFY(required<QAction>(&window, "saveAction")->isEnabled());
    QTest::keyClick(field, Qt::Key_Space);
    QVERIFY(!display->isVisible() && display->document()->isEmpty());
    QVERIFY(!required<QAction>(&window, "saveAction")->isEnabled());
    QTRY_VERIFY(recoverButton->isEnabled());
    QCOMPARE(recoveries.size(), 1);

    // A previously focused result heading can regain focus before the next reveal.
    recoverButton->click();
    QTRY_VERIFY(fullyVisible(inputs));
    required<QAction>(&window, "splitModeAction")->trigger();
    required<QAction>(&window, "combineModeAction")->trigger();
    QTRY_VERIFY(required<QAction>(&window, "openAction")->isEnabled());
    QVERIFY(field->setExactUtf8(share1));
    QVERIFY(required<ExactTextEdit>(&window, "recoveryShare2")->setExactUtf8(share2));
    QTRY_VERIFY(recoverButton->isEnabled());
    recoverButton->click();
    QTRY_VERIFY(fullyVisible(inputs) && fullyVisible(display));
}

void DesktopActions::generated_shares_show_authoritative_text_and_clear_stale_previews() {
    DesktopWindow window;
    window.show();
    pasteIntoCreate(window, QStringLiteral("visible generated shares"));
    QTest::mouseClick(required<QPushButton>(&window, "createButton"), Qt::LeftButton);
    QTRY_VERIFY_WITH_TIMEOUT(required<QWidget>(&window, "createdShares")->isVisible(), 10'000);

    QStringList displayed;
    for (int index = 1; index <= 3; ++index) {
        auto *share = required<QPlainTextEdit>(
            &window, qPrintable(QStringLiteral("generatedShare%1").arg(index)));
        QTRY_VERIFY_WITH_TIMEOUT(!share->toPlainText().isEmpty(), 10'000);
        QVERIFY(share->isReadOnly());
        QVERIFY(share->textInteractionFlags().testFlag(Qt::TextSelectableByMouse));
        displayed.append(share->toPlainText());
    }
    QCOMPARE(displayed.size(), 3);
    QTRY_VERIFY_WITH_TIMEOUT(required<QPushButton>(&window, "copyShare1")->isEnabled(), 10'000);
    for (int index = 1; index <= 3; ++index) {
        QApplication::clipboard()->clear();
        auto *copy = required<QPushButton>(
            &window, qPrintable(QStringLiteral("copyShare%1").arg(index)));
        QVERIFY(copy->isEnabled());
        QTest::mouseClick(copy, Qt::LeftButton);
        QTRY_COMPARE_WITH_TIMEOUT(QApplication::clipboard()->text(), displayed.at(index - 1), 10'000);
    }
    QVERIFY(displayed.at(0) != displayed.at(1));
    QVERIFY(displayed.at(1) != displayed.at(2));

    const auto labels = required<QWidget>(&window, "createdShares")->findChildren<QLabel *>();
    QVERIFY(std::none_of(labels.cbegin(), labels.cend(), [](const QLabel *candidate) {
        return candidate->text().startsWith(QStringLiteral("Recovery share "));
    }));

    auto *secret = required<ExactTextEdit>(&window, "secretInput");
    required<QSpinBox>(&window, "thresholdInput")->setValue(1);
    QTRY_VERIFY_WITH_TIMEOUT(!required<QWidget>(&window, "createdShares")->isVisible(), 10'000);
    for (int index = 1; index <= 3; ++index) {
        auto *share = window.findChild<QPlainTextEdit *>(
            QStringLiteral("generatedShare%1").arg(index));
        QVERIFY(share == nullptr || share->toPlainText().isEmpty());
    }

    QTRY_VERIFY_WITH_TIMEOUT(required<QPushButton>(&window, "createButton")->isEnabled(), 10'000);
    QTest::mouseClick(required<QPushButton>(&window, "createButton"), Qt::LeftButton);
    QTRY_VERIFY_WITH_TIMEOUT(required<QWidget>(&window, "createdShares")->isVisible(), 10'000);
    QTRY_VERIFY_WITH_TIMEOUT(!required<QPlainTextEdit>(&window, "generatedShare3")
                                  ->toPlainText()
                                  .isEmpty(),
                              10'000);
    secret->moveCursor(QTextCursor::End);
    QTest::keyClicks(secret, QStringLiteral("!"));
    QTRY_VERIFY_WITH_TIMEOUT(!required<QWidget>(&window, "createdShares")->isVisible(), 10'000);
    QTest::qWait(500);
    auto *cleared = required<QPlainTextEdit>(&window, "generatedShare1");
    QSignalSpy changes(cleared->document(), &QTextDocument::contentsChange);
    QTest::keyClicks(secret, QStringLiteral("next"));
    QVERIFY(changes.isEmpty());
    for (QPlainTextEdit *share : window.findChildren<QPlainTextEdit *>(QRegularExpression(
             QStringLiteral("generatedShare\\d+"))))
        QVERIFY(share->toPlainText().isEmpty());

    QTest::mouseClick(required<QPushButton>(&window, "startOverButton"), Qt::LeftButton);
    for (QPlainTextEdit *share : window.findChildren<QPlainTextEdit *>(QRegularExpression(
             QStringLiteral("generatedShare\\d+"))))
        QVERIFY(share->toPlainText().isEmpty());
    QVERIFY(!required<QPushButton>(&window, "createButton")->isEnabled());
    required<QSpinBox>(&window, "shareCountInput")->setValue(16);
    pasteIntoCreate(window, QString(500'000, QLatin1Char('p')));
    QTest::mouseClick(required<QPushButton>(&window, "createButton"), Qt::LeftButton);
    QTRY_VERIFY_WITH_TIMEOUT(required<QWidget>(&window, "createdShares")->isVisible(), 30'000);
    secret = required<ExactTextEdit>(&window, "secretInput");
    secret->moveCursor(QTextCursor::End);
    QTest::keyClicks(secret, QStringLiteral("!"));
    QTRY_VERIFY_WITH_TIMEOUT(!required<QWidget>(&window, "createdShares")->isVisible(), 10'000);
    QTest::qWait(1'000);
    for (QPlainTextEdit *share : window.findChildren<QPlainTextEdit *>(QRegularExpression(
             QStringLiteral("generatedShare\\d+"))))
        QVERIFY(share->toPlainText().isEmpty());
}

void DesktopActions::maximum_words_split_keeps_every_share_exportable() {
    DesktopWindow window;
    window.show();
    required<QSpinBox>(&window, "shareCountInput")->setValue(16);
    const QString maximumSecret(1'048'576, QLatin1Char('b'));
    pasteIntoCreate(window, maximumSecret);

    QElapsedTimer heartbeatClock;
    heartbeatClock.start();
    qint64 lastHeartbeat = heartbeatClock.elapsed();
    qint64 maximumHeartbeatGap = 0;
    int heartbeatCount = 0;
    QTimer heartbeat;
    heartbeat.setInterval(15);
    connect(&heartbeat, &QTimer::timeout, &window, [&] {
        const qint64 now = heartbeatClock.elapsed();
        maximumHeartbeatGap = std::max(maximumHeartbeatGap, now - lastHeartbeat);
        lastHeartbeat = now;
        ++heartbeatCount;
    });
    heartbeat.start();
    QTest::mouseClick(required<QPushButton>(&window, "createButton"), Qt::LeftButton);
    QTRY_VERIFY_WITH_TIMEOUT(required<QWidget>(&window, "createdShares")->isVisible(), 30'000);
    QTRY_VERIFY_WITH_TIMEOUT(
        required<QLabel>(&window, "createStatus")->text().contains(
            QStringLiteral("Copy any share")),
        30'000);
    QCOMPARE(required<ExactTextEdit>(&window, "secretInput")->exactUtf8(),
             maximumSecret.toUtf8());

    for (int index = 1; index <= 16; ++index)
        QVERIFY(required<QPushButton>(
                    &window, qPrintable(QStringLiteral("copyShare%1").arg(index)))
                    ->isEnabled());

    QByteArray firstHash;
    QByteArray repeatedFirstHash;
    QByteArray lastHash;
    qint64 maximumCopyLatency = 0;
    qint64 maximumNativeClipboardLatency = 0;
    QSignalSpy clipboardLatency(&window, &DesktopWindow::clipboardWriteObserved);
    for (const int index : {1, 16, 1}) {
        auto *copy = required<QPushButton>(
            &window, qPrintable(QStringLiteral("copyShare%1").arg(index)));
        QApplication::clipboard()->clear();
        QElapsedTimer copyClock;
        copyClock.start();
        QTest::mouseClick(copy, Qt::LeftButton);
        QTRY_VERIFY_WITH_TIMEOUT(!clipboardLatency.isEmpty(), 30'000);
        maximumNativeClipboardLatency =
            std::max(maximumNativeClipboardLatency, clipboardLatency.takeFirst().at(0).toLongLong());
        maximumCopyLatency = std::max(maximumCopyLatency, copyClock.elapsed());
        const QByteArray copied = QApplication::clipboard()->text().toUtf8();
        QVERIFY(!copied.isEmpty());
        const QByteArray hash = QCryptographicHash::hash(copied, QCryptographicHash::Sha256);
        auto *revealed = required<SegmentedShareView>(
            &window, qPrintable(QStringLiteral("generatedShare%1").arg(index)));
        QCOMPARE(revealed->byteSize(), copied.size());
        QCOMPARE(QCryptographicHash::hash(revealed->textRange(0, revealed->byteSize()).toLatin1(),
                                          QCryptographicHash::Sha256),
                 hash);
        for (int displayedIndex = 1; displayedIndex <= 16; ++displayedIndex) {
            if (displayedIndex == index)
                continue;
            auto *display = window.findChild<QPlainTextEdit *>(
                QStringLiteral("generatedShare%1").arg(displayedIndex));
            QVERIFY(display != nullptr);
            QVERIFY(display->toPlainText().isEmpty());
        }
        if (index == 1 && firstHash.isEmpty())
            firstHash = hash;
        else if (index == 1)
            repeatedFirstHash = hash;
        else
            lastHash = hash;
    }
    QVERIFY(firstHash != lastHash);
    QCOMPARE(repeatedFirstHash, firstHash);
    QVERIFY(required<QWidget>(&window, "createdShares")->isVisible());
    heartbeat.stop();
    maximumHeartbeatGap = std::max(maximumHeartbeatGap, heartbeatClock.elapsed() - lastHeartbeat);
    QVERIFY2(heartbeatCount > 0, "the Qt event loop did not service the 15 ms heartbeat");
    QVERIFY2(maximumHeartbeatGap < 500,
             qPrintable(QStringLiteral("maximum Qt heartbeat gap was %1 ms")
                            .arg(maximumHeartbeatGap)));
    qInfo().noquote() << QStringLiteral("CAPACITY maximum-copy-latency-ms=%1")
                             .arg(maximumCopyLatency)
                      << QStringLiteral("maximum-heartbeat-gap-ms=%1")
                             .arg(maximumHeartbeatGap)
                      << QStringLiteral("maximum-native-clipboard-ms=%1")
                             .arg(maximumNativeClipboardLatency);
    QPointer<SegmentedShareView> revealedBeforeReset = window.findChild<SegmentedShareView *>();
    QVERIFY(!revealedBeforeReset.isNull());
    QTest::mouseClick(required<QPushButton>(&window, "startOverButton"), Qt::LeftButton);
    QCOMPARE(revealedBeforeReset->byteSize(), qsizetype(0));
    QVERIFY(!required<QWidget>(&window, "createdShares")->isVisible());
    QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
    QVERIFY(revealedBeforeReset.isNull());
}

void DesktopActions::injected_allocation_failures_are_transactional_and_retryable() {
    auto policy = std::make_shared<OneShotAllocationPolicy>();
    DesktopWindow window(policy);
    window.show();
    pasteIntoCreate(window, QStringLiteral("allocation retry secret"));
    required<QSpinBox>(&window, "thresholdInput")->setValue(1);
    QTRY_VERIFY_WITH_TIMEOUT(required<QPushButton>(&window, "createButton")->isEnabled(), 10'000);
    policy->failNext(DesktopAllocationBoundary::EditorUtf8);
    QTest::mouseClick(required<QPushButton>(&window, "createButton"), Qt::LeftButton);
    QCOMPARE(required<QLabel>(&window, "createStatus")->text(), QStringLiteral("Operation could not reserve memory."));
    policy->failNext(DesktopAllocationBoundary::GeneratedPresentation);
    QTest::mouseClick(required<QPushButton>(&window, "createButton"), Qt::LeftButton);
    QTRY_COMPARE_WITH_TIMEOUT(required<QLabel>(&window, "createStatus")->text(),
                              QStringLiteral("Operation could not reserve memory."), 10'000);
    QVERIFY(!required<QWidget>(&window, "createdShares")->isVisible());
    QTRY_VERIFY_WITH_TIMEOUT(required<QPushButton>(&window, "createButton")->isEnabled(), 10'000);
    QTest::mouseClick(required<QPushButton>(&window, "createButton"), Qt::LeftButton);
    QTRY_VERIFY_WITH_TIMEOUT(required<QWidget>(&window, "createdShares")->isVisible(), 10'000);
    QTRY_VERIFY_WITH_TIMEOUT(required<QPushButton>(&window, "copyShare1")->isEnabled(), 10'000);
    policy->failNext(DesktopAllocationBoundary::ClipboardHandoff);
    QApplication::clipboard()->clear();
    QTest::mouseClick(required<QPushButton>(&window, "copyShare1"), Qt::LeftButton);
    QTRY_COMPARE_WITH_TIMEOUT(required<QLabel>(&window, "shareExportStatus1")->text(), QStringLiteral("Operation could not reserve memory."), 10'000);
    QVERIFY(QApplication::clipboard()->text().isEmpty());
    const QString first = createAndCopy(window, 1);
    QTemporaryDir recoveryDirectory;
    QVERIFY(recoveryDirectory.isValid());
    const QString recoveryPath = recoveryDirectory.filePath(QStringLiteral("share.txt"));
    QFile recoveryFile(recoveryPath);
    QVERIFY(recoveryFile.open(QIODevice::WriteOnly));
    QCOMPARE(recoveryFile.write(first.toUtf8()), first.toUtf8().size());
    recoveryFile.close();
    chooseRecover(window);
    window.setFileServicesForTests(std::make_shared<FileIo>(), [] { return QString(); },
                                   [&] { return QStringList{recoveryPath}; },
                                   [] { return QString(); });
    QTRY_VERIFY(required<QPushButton>(&window, "loadRecoveryFilesButton")->isEnabled());
    policy->failNext(DesktopAllocationBoundary::FileAcquisition);
    QTest::mouseClick(required<QPushButton>(&window, "loadRecoveryFilesButton"), Qt::LeftButton);
    QCOMPARE(required<QLabel>(&window, "recoveryStatus")->text(),
             QStringLiteral("Operation could not reserve memory."));
    QCOMPARE(required<ExactTextEdit>(&window, "recoveryShare1")->exactUtf8(), QByteArray());
    QTest::mouseClick(required<QPushButton>(&window, "loadRecoveryFilesButton"), Qt::LeftButton);
    QTRY_VERIFY_WITH_TIMEOUT(required<QPushButton>(&window, "recoverButton")->isEnabled(), 10'000);
    policy->failNext(DesktopAllocationBoundary::RecoveryTransport);
    setRecoveryField(window, 1, first + QStringLiteral(" "));
    QTRY_COMPARE_WITH_TIMEOUT(required<QLabel>(&window, "recoveryStatus")->text(), QStringLiteral("Operation could not reserve memory."), 10'000);
    setRecoveryField(window, 1, first + QStringLiteral("  "));
    QTRY_VERIFY_WITH_TIMEOUT(required<QPushButton>(&window, "recoverButton")->isEnabled(), 10'000);
    const QByteArray recoveryPassphrase =
        required<ExactTextEdit>(&window, "recoveryPassphrase")->exactUtf8();
    policy->failNext(DesktopAllocationBoundary::EditorUtf8);
    QTest::mouseClick(required<QPushButton>(&window, "recoverButton"), Qt::LeftButton);
    QCOMPARE(required<QLabel>(&window, "recoveryStatus")->text(),
             QStringLiteral("Operation could not reserve memory."));
    QCOMPARE(required<ExactTextEdit>(&window, "recoveryPassphrase")->exactUtf8(),
             recoveryPassphrase);
    QVERIFY(required<QPushButton>(&window, "recoverButton")->isEnabled());
    policy->failNext(DesktopAllocationBoundary::RecoveredPresentation);
    QTest::mouseClick(required<QPushButton>(&window, "recoverButton"), Qt::LeftButton);
    QTRY_COMPARE_WITH_TIMEOUT(required<QLabel>(&window, "recoveryStatus")->text(), QStringLiteral("Operation could not reserve memory."), 10'000);
    QTest::mouseClick(required<QPushButton>(&window, "recoverButton"), Qt::LeftButton);
    QTRY_VERIFY_WITH_TIMEOUT(required<QWidget>(&window, "recoveryResult")->isVisible(), 10'000);
    policy->failNext(DesktopAllocationBoundary::ClipboardHandoff);
    QApplication::clipboard()->clear();
    QTest::mouseClick(required<QPushButton>(&window, "copyRecoveredButton"), Qt::LeftButton);
    QTRY_COMPARE_WITH_TIMEOUT(required<QLabel>(&window, "recoveryStatus")->text(), QStringLiteral("Operation could not reserve memory."), 10'000);
    QVERIFY(QApplication::clipboard()->text().isEmpty());

    QTemporaryDir directory;
    QVERIFY(directory.isValid());
    const QString path = directory.filePath(QStringLiteral("secret.bin"));
    QFile source(path);
    QVERIFY(source.open(QIODevice::WriteOnly));
    QCOMPARE(source.write("retry-file", 10), qint64(10));
    source.close();
    required<QTabBar>(&window, "modeSelector")->setCurrentIndex(0);
    window.setFileServicesForTests(std::make_shared<FileIo>(), [&] { return path; }, [] { return QStringList(); }, [] { return QString(); });
    QTRY_VERIFY(required<QPushButton>(&window, "chooseSecretFileButton")->isEnabled());
    policy->failNext(DesktopAllocationBoundary::FileAcquisition);
    QTest::mouseClick(required<QPushButton>(&window, "chooseSecretFileButton"), Qt::LeftButton);
    QCOMPARE(required<QLabel>(&window, "createStatus")->text(), QStringLiteral("Operation could not reserve memory."));
    QTest::mouseClick(required<QPushButton>(&window, "chooseSecretFileButton"), Qt::LeftButton);
    QVERIFY(required<QLabel>(&window, "secretFileMetadata")->isVisible());
    QTest::mouseClick(required<QPushButton>(&window, "startOverButton"), Qt::LeftButton);
    QVERIFY(!required<QLabel>(&window, "secretFileMetadata")->isVisible());
    QCOMPARE(required<ExactTextEdit>(&window, "recoveryPassphrase")->exactUtf8(), QByteArray());
}

void DesktopActions::maximum_policy_recovery_rejects_stale_lifecycle_results() {
    const QString packet = QStringLiteral("U01OMQIBAQEBKg-DHAgPdfNRFsshslnE4jPad-ssRtOXwf8Y1-S3N60T-zhAFOw6-ak5yh4ABAAAAAAACgAAAAQAAABPvZb5vVVCremTHFeQSndDO0tDF-uJ-gBBF9GqPlAi15vaDm0QUdCfY1WvLHt5_KSDvZjaKU89RzfOaT4bHFh32ZNj4bbcUEsTpNEcXfYxEQ");
    const QString correct = QStringLiteral("synthetic maximum-policy passphrase");
    const QString wrong = QStringLiteral("synthetic maximum-policy wrong pass");
    QTemporaryDir directory;
    QVERIFY(directory.isValid());
    const QString forbiddenDestination = directory.filePath(QStringLiteral("must-not-exist"));
    int saveDialogCalls = 0;
    const auto wiped = std::make_shared<std::atomic<int>>(0);
    WipeObserverReset wipeReset;
    SecureByteBuffer::setWipeObserverForTests([wiped](QByteArrayView bytes) {
        if (!bytes.isEmpty())
            wiped->fetch_add(1, std::memory_order_release);
    });

    DesktopWindow window;
    window.setFileServicesForTests(std::make_shared<FileIo>(), [] { return QString(); },
                                   [] { return QStringList(); }, [&] {
                                       ++saveDialogCalls;
                                       return forbiddenDestination;
                                   });
    window.show();
    qint64 maximumGap = 0;
    QElapsedTimer heartbeatClock;
    heartbeatClock.start();
    qint64 prior = heartbeatClock.elapsed();
    QTimer heartbeat;
    heartbeat.setInterval(15);
    connect(&heartbeat, &QTimer::timeout, &window, [&] {
        const qint64 now = heartbeatClock.elapsed();
        maximumGap = std::max(maximumGap, now - prior);
        prior = now;
    });
    heartbeat.start();

    const auto prepare = [&](const QString &passphrase) {
        chooseRecover(window);
        setRecoveryField(window, 1, packet);
        replaceExact(required<ExactTextEdit>(&window, "recoveryPassphrase"), passphrase);
        QTRY_VERIFY_WITH_TIMEOUT(required<QPushButton>(&window, "recoverButton")->isEnabled(), 10'000);
        QApplication::clipboard()->setText(QStringLiteral("lifecycle-sentinel"));
    };
    const auto begin = [&] {
        QTest::mouseClick(required<QPushButton>(&window, "recoverButton"), Qt::LeftButton);
        QTRY_VERIFY_WITH_TIMEOUT(!required<QPushButton>(&window, "recoverButton")->isEnabled(), 2'000);
    };
    const auto assertNoEffects = [&] {
        QVERIFY(!required<QWidget>(&window, "recoveryResult")->isVisible());
        QCOMPARE(QApplication::clipboard()->text(), QStringLiteral("lifecycle-sentinel"));
        QVERIFY(!QFileInfo::exists(forbiddenDestination));
        QCOMPARE(saveDialogCalls, 0);
    };

    prepare(wrong);
    begin();
    QTest::keyClicks(required<ExactTextEdit>(&window, "recoveryPassphrase"), QStringLiteral("!"));
    assertNoEffects();
    QTest::qWait(4'500);
    assertNoEffects();
    QTRY_VERIFY_WITH_TIMEOUT(required<QPushButton>(&window, "recoverButton")->isEnabled(), 10'000);
    const int afterEditWipes = wiped->load(std::memory_order_acquire);
    QVERIFY(afterEditWipes > 0);

    QTest::mouseClick(required<QPushButton>(&window, "startOverButton"), Qt::LeftButton);
    prepare(correct);
    begin();
    QTest::mouseClick(required<QPushButton>(&window, "startOverButton"), Qt::LeftButton);
    assertNoEffects();
    QCOMPARE(required<ExactTextEdit>(&window, "recoveryPassphrase")->exactUtf8(), QByteArray());
    QTest::qWait(4'500);
    assertNoEffects();
    QVERIFY(required<QPushButton>(&window, "addRecoveryShareButton")->isEnabled());
    QVERIFY(wiped->load(std::memory_order_acquire) > afterEditWipes);

    prepare(correct);
    begin();
    auto *tabs = required<QTabBar>(&window, "modeSelector");
    QTest::mouseClick(tabs, Qt::LeftButton, Qt::NoModifier, tabs->tabRect(0).center());
    assertNoEffects();
    QTest::qWait(4'500);
    assertNoEffects();
    QVERIFY(required<QPushButton>(&window, "chooseSecretFileButton")->isEnabled());
    QCOMPARE(required<ExactTextEdit>(&window, "recoveryPassphrase")->exactUtf8(), QByteArray());

    prepare(correct);
    begin();
    QTRY_VERIFY_WITH_TIMEOUT(required<QWidget>(&window, "recoveryResult")->isVisible(), 10'000);
    QCOMPARE(required<QPlainTextEdit>(&window, "recoveredText")->toPlainText(),
             QStringLiteral("synthetic maximum-policy secret"));
    QCOMPARE(QApplication::clipboard()->text(), QStringLiteral("lifecycle-sentinel"));
    QVERIFY(!QFileInfo::exists(forbiddenDestination));
    QCOMPARE(saveDialogCalls, 0);
    QVERIFY(maximumGap < 500);

    auto *closing = new DesktopWindow;
    std::atomic<bool> closeRecoveryStarted{false};
    std::atomic<bool> closeRecoveryFinished{false};
    connect(closing, &DesktopWindow::recoveryExecutionStarted, closing,
            [&](quint64) { closeRecoveryStarted.store(true, std::memory_order_release); },
            Qt::DirectConnection);
    connect(closing, &DesktopWindow::recoveryExecutionFinished, closing,
            [&](quint64) { closeRecoveryFinished.store(true, std::memory_order_release); },
            Qt::DirectConnection);
    closing->setFileServicesForTests(std::make_shared<FileIo>(), [] { return QString(); },
                                     [] { return QStringList(); }, [&] {
                                         ++saveDialogCalls;
                                         return forbiddenDestination;
                                     });
    closing->show();
    chooseRecover(*closing);
    setRecoveryField(*closing, 1, packet);
    replaceExact(required<ExactTextEdit>(closing, "recoveryPassphrase"), correct);
    QTRY_VERIFY_WITH_TIMEOUT(required<QPushButton>(closing, "recoverButton")->isEnabled(), 10'000);
    QApplication::clipboard()->setText(QStringLiteral("lifecycle-sentinel"));
    QTest::mouseClick(required<QPushButton>(closing, "recoverButton"), Qt::LeftButton);
    QTRY_VERIFY_WITH_TIMEOUT(closeRecoveryStarted.load(std::memory_order_acquire), 2'000);
    QVERIFY(!closeRecoveryFinished.load(std::memory_order_acquire));
    const int wipesBeforeClose = wiped->load(std::memory_order_acquire);
    QElapsedTimer closeClock;
    closeClock.start();
    closing->close();
    const qint64 closeMilliseconds = closeClock.elapsed();
    QVERIFY(closeMilliseconds < 500);
    QVERIFY(!closeRecoveryFinished.load(std::memory_order_acquire));
    QCOMPARE(required<ExactTextEdit>(closing, "recoveryPassphrase")->exactUtf8(), QByteArray());
    QCOMPARE(QApplication::clipboard()->text(), QStringLiteral("lifecycle-sentinel"));
    QVERIFY(!QFileInfo::exists(forbiddenDestination));
    QCOMPARE(saveDialogCalls, 0);
    QElapsedTimer destructionClock;
    destructionClock.start();
    delete closing;
    const qint64 destructionMilliseconds = destructionClock.elapsed();
    QVERIFY(destructionMilliseconds < 10'000);
    QVERIFY(closeRecoveryFinished.load(std::memory_order_acquire));
    QVERIFY(wiped->load(std::memory_order_acquire) > wipesBeforeClose);
    QVERIFY(maximumGap < 500);
    qInfo().noquote()
        << QStringLiteral("CAPACITY maximum-policy-heartbeat-gap-ms=%1 close-ms=%2 destruction-wait-ms=%3 wipes-before-close=%4 wipes-after-destruction=%5 recovery-started=%6 recovery-finished=%7")
               .arg(maximumGap)
               .arg(closeMilliseconds)
               .arg(destructionMilliseconds)
               .arg(wipesBeforeClose)
               .arg(wiped->load(std::memory_order_acquire))
               .arg(closeRecoveryStarted.load(std::memory_order_acquire))
               .arg(closeRecoveryFinished.load(std::memory_order_acquire));
}

void DesktopActions::segmented_share_view_is_exact_selectable_accessible_and_bounded() {
    accessibilityObservations.text.clear();
    accessibilityObservations.cursor = 0;
    accessibilityObservations.selection = 0;
    AccessibilityObserverReset accessibilityObserver;
    const auto wiped = std::make_shared<std::atomic<int>>(0);
    WipeObserverReset resetObserver;
    SecureByteBuffer::setWipeObserverForTests([wiped](QByteArrayView bytes) {
        if (bytes.size() == 8 * 1'048'576)
            wiped->fetch_add(1, std::memory_order_release);
    });

    QByteArray payload(8 * 1'048'576, '1');
    for (qsizetype offset = 0; offset < payload.size(); offset += 97)
        payload[offset] = 'z';
    const QByteArray firstHundred = payload.sliced(10, 100);
    QList<QByteArray> expectedChunkHashes;
    for (qsizetype offset = 0; offset < payload.size(); offset += 64 * 1024) {
        expectedChunkHashes.push_back(QCryptographicHash::hash(
            QByteArrayView(payload).sliced(offset, std::min<qsizetype>(64 * 1024,
                                                                       payload.size() - offset)),
            QCryptographicHash::Sha256));
    }
    auto allocationPolicy = std::make_shared<OneShotAllocationPolicy>();
    SegmentedShareView view(allocationPolicy);
    view.resize(720, 240);
    view.show();
    QElapsedTimer install;
    install.start();
    QVERIFY(view.setShare(7, 15, SecureByteBuffer::take(std::move(payload)), true));
    QVERIFY2(install.elapsed() < 500,
             qPrintable(QStringLiteral("segmented reveal install took %1 ms").arg(install.elapsed())));
    QCOMPARE(view.byteSize(), qsizetype(8 * 1'048'576));
    QCOMPARE(view.segmentBytes(), qsizetype(64));
    QCOMPARE(view.segmentCount(), 131'072);
    QVERIFY(view.findChild<QPlainTextEdit *>() == nullptr);
    QCOMPARE(view.textRange(10, 110).toLatin1(), firstHundred);

    QCOMPARE(accessibilityObservations.text.size(), expectedChunkHashes.size());
    for (int index = 0; index < accessibilityObservations.text.size(); ++index) {
        const AccessibilityTextRecord &record = accessibilityObservations.text.at(index);
        QCOMPARE(record.type, QAccessible::TextInserted);
        QCOMPARE(record.position, index * 64 * 1024);
        QVERIFY(record.length > 0 && record.length <= 64 * 1024);
        QCOMPARE(record.observedCharacterCount, int(8 * 1'048'576));
        QCOMPARE(record.sha256, expectedChunkHashes.at(index));
    }
    view.setCursorPosition(9);
    view.setCursorPosition(10);
    QVERIFY(accessibilityObservations.cursor.load() >= 2);
    view.setSelectionRange(10, 110);
    QCOMPARE(view.selection(), (QPair<qsizetype, qsizetype>(10, 110)));
    QVERIFY(accessibilityObservations.selection.load() >= 1);
    QApplication::clipboard()->clear();
    view.copySelection();
    QCOMPARE(QApplication::clipboard()->text().toLatin1(), firstHundred);

    auto *list = view.findChild<QListView *>();
    QVERIFY(list != nullptr);
    list->setFocus();
    QTest::keyClick(list, Qt::Key_Home);
    QTest::keyClick(list, Qt::Key_Right, Qt::ShiftModifier);
    QCOMPARE(view.selection(), (QPair<qsizetype, qsizetype>(64, 65)));
    QTest::keySequence(list, QKeySequence::SelectAll);
    QCOMPARE(view.selection(), (QPair<qsizetype, qsizetype>(0, view.byteSize())));

    QSignalSpy authoritativeCopy(&view, &SegmentedShareView::copyRequested);
    view.setSelectionRange(25, 25);
    view.copySelection();
    QCOMPARE(authoritativeCopy.count(), 1);
    QCOMPARE(authoritativeCopy.at(0).at(0).toULongLong(), quint64(7));
    QCOMPARE(authoritativeCopy.at(0).at(1).toUInt(), uint(15));
    view.setSelectionRange(10, 110);

    QAccessibleInterface *accessible = QAccessible::queryAccessibleInterface(&view);
    QVERIFY(accessible != nullptr);
    auto *text = accessible->textInterface();
    QVERIFY(text != nullptr);
    QCOMPARE(text->characterCount(), int(view.byteSize()));
    const auto preservedSelection = view.selection();
    QSignalSpy allocationFailure(&view, &SegmentedShareView::allocationFailed);
    allocationPolicy->failNext(DesktopAllocationBoundary::AccessibilityPresentation);
    QCOMPARE(text->text(0, text->characterCount()), QString());
    QCOMPARE(allocationFailure.count(), 1);
    QCOMPARE(view.selection(), preservedSelection);
    QCOMPARE(text->text(10, 110).toLatin1(), firstHundred);
    QCOMPARE(text->selectionCount(), 1);

    for (const QPair<qsizetype, qsizetype> range :
         {QPair<qsizetype, qsizetype>(10, 110),
          QPair<qsizetype, qsizetype>(0, view.byteSize())}) {
        view.setSelectionRange(range.first, range.second);
        QApplication::clipboard()->setText(QStringLiteral("sentinel"));
        allocationPolicy->failNext(DesktopAllocationBoundary::ClipboardHandoff);
        view.copySelection();
        QCOMPARE(QApplication::clipboard()->text(), QStringLiteral("sentinel"));
        QCOMPARE(view.selection(), range);
        view.copySelection();
        QCOMPARE(QApplication::clipboard()->text().size(), int(range.second - range.first));
    }

    for (const bool dark : {false, true}) {
        QPalette palette = view.palette();
        if (dark) {
            palette.setColor(QPalette::Base, QColor(30, 30, 30));
            palette.setColor(QPalette::Text, QColor(235, 235, 235));
        } else {
            palette.setColor(QPalette::Base, Qt::white);
            palette.setColor(QPalette::Text, Qt::black);
        }
        view.setPalette(palette);
        QPixmap rendered(view.size());
        view.render(&rendered);
        QVERIFY(!rendered.isNull());
    }

    const int eventsBeforeClear = accessibilityObservations.text.size();
    view.clearSensitive();
    QCOMPARE(view.byteSize(), qsizetype(0));
    QCOMPARE(view.segmentCount(), 0);
    QCOMPARE(wiped->load(std::memory_order_acquire), 1);
    QCOMPARE(accessibilityObservations.text.size() - eventsBeforeClear,
             expectedChunkHashes.size());
    for (int index = 0; index < expectedChunkHashes.size(); ++index) {
        const AccessibilityTextRecord &record =
            accessibilityObservations.text.at(eventsBeforeClear + index);
        const int expectedChunk = expectedChunkHashes.size() - index - 1;
        QCOMPARE(record.type, QAccessible::TextRemoved);
        QCOMPARE(record.position, expectedChunk * 64 * 1024);
        QVERIFY(record.length > 0 && record.length <= 64 * 1024);
        QCOMPARE(record.observedCharacterCount, 0);
        QCOMPARE(record.sha256, expectedChunkHashes.at(expectedChunk));
    }
    QVERIFY(!view.setShare(8, 0, SecureByteBuffer::take(QByteArray("not admitted")), false));
    QVERIFY(!view.setShare(8, 0, SecureByteBuffer::take(QByteArray(1, char(0xff))), true));
    QCOMPARE(view.byteSize(), qsizetype(0));

    SegmentedShareView narrow;
    narrow.resize(120, 90);
    narrow.show();
    QByteArray narrowBytes(64, 'a');
    narrowBytes[63] = 'Z';
    QVERIFY(narrow.setShare(9, 0, SecureByteBuffer::take(std::move(narrowBytes)), true));
    QCoreApplication::processEvents();
    auto *narrowList = narrow.findChild<QListView *>();
    QVERIFY(narrowList != nullptr);
    QVERIFY(narrowList->horizontalScrollBar()->maximum() > 0);
    narrow.scrollToOffset(63);
    QCoreApplication::processEvents();
    const QRect finalCharacter = narrow.characterRect(63);
    QVERIFY(narrowList->viewport()->rect().contains(
        narrowList->viewport()->mapFromGlobal(finalCharacter.center())));
    QCOMPARE(narrow.offsetAtGlobalPoint(finalCharacter.topLeft() + QPoint(1, 1)), qsizetype(63));
    const QRect dragStartCharacter = narrow.characterRect(60);
    QWidget *narrowViewport = narrowList->viewport();
    const QPoint dragStart = narrowViewport->mapFromGlobal(dragStartCharacter.topLeft() + QPoint(1, 1));
    const QPoint dragEnd = narrowViewport->mapFromGlobal(finalCharacter.bottomRight() - QPoint(1, 1));
    QTest::mousePress(narrowViewport, Qt::LeftButton, Qt::NoModifier, dragStart);
    QTest::mouseMove(narrowViewport, dragEnd, 10);
    QTest::mouseRelease(narrowViewport, Qt::LeftButton, Qt::NoModifier, dragEnd);
    QVERIFY(narrow.selection().first != narrow.selection().second);
    QVERIFY(std::max(narrow.selection().first, narrow.selection().second) >= 63);
    narrow.setSelectionRange(63, 64);
    narrow.copySelection();
    QCOMPARE(QApplication::clipboard()->text(), QStringLiteral("Z"));

    SegmentedShareView controls;
    controls.resize(220, 90);
    controls.show();
    const QByteArray controlBytes("A\n\r\tB", 5);
    QVERIFY(controls.setShare(10, 0, SecureByteBuffer::take(QByteArray(controlBytes)), true));
    QCOMPARE(controls.textRange(0, 5).toLatin1(), controlBytes);
    controls.setSelectionRange(0, 5);
    controls.copySelection();
#ifdef Q_OS_WIN
    QCOMPARE(readClipboardUtf8(controlBytes.size()).bytes, controlBytes);
#else
    QCOMPARE(QApplication::clipboard()->text().toLatin1(), controlBytes);
#endif
    QPixmap controlRendering(controls.size());
    controls.render(&controlRendering);
    QVERIFY(!controlRendering.isNull());

    const int eventsBeforeReplacement = accessibilityObservations.text.size();
    QVERIFY(controls.setShare(11, 1, SecureByteBuffer::take(QByteArray("replacement")), true));
    QCOMPARE(accessibilityObservations.text.size(), eventsBeforeReplacement + 2);
    const AccessibilityTextRecord &removed = accessibilityObservations.text.at(eventsBeforeReplacement);
    const AccessibilityTextRecord &inserted =
        accessibilityObservations.text.at(eventsBeforeReplacement + 1);
    QCOMPARE(removed.type, QAccessible::TextRemoved);
    QCOMPARE(removed.position, 0);
    QCOMPARE(removed.length, 5);
    QCOMPARE(removed.observedCharacterCount, 0);
    QCOMPARE(inserted.type, QAccessible::TextInserted);
    QCOMPARE(inserted.position, 0);
    QCOMPARE(inserted.length, 11);
    QCOMPARE(inserted.observedCharacterCount, 11);

    SegmentedShareView transitions;
    const int transitionsBegin = accessibilityObservations.text.size();
    QVERIFY(transitions.setShare(20, 0, SecureByteBuffer::take(QByteArray("1")), true));
    QVERIFY(transitions.setShare(21, 15, SecureByteBuffer::take(QByteArray(16, 'x')), true));
    QVERIFY(transitions.setShare(22, 0, SecureByteBuffer::take(QByteArray("1")), true));
    QCOMPARE(accessibilityObservations.text.size(), transitionsBegin + 5);
    const QList<QPair<QAccessible::Event, int>> expectedTransitions = {
        {QAccessible::TextInserted, 1}, {QAccessible::TextRemoved, 1},
        {QAccessible::TextInserted, 16}, {QAccessible::TextRemoved, 16},
        {QAccessible::TextInserted, 1}};
    for (int index = 0; index < expectedTransitions.size(); ++index) {
        const AccessibilityTextRecord &record =
            accessibilityObservations.text.at(transitionsBegin + index);
        QCOMPARE(record.type, expectedTransitions.at(index).first);
        QCOMPARE(record.length, expectedTransitions.at(index).second);
        QCOMPARE(record.position, 0);
    }
}

void DesktopActions::maximum_accessibility_handoff_remains_bounded_and_responsive() {
    accessibilityObservations.text.clear();
    accessibilityObservations.cursor = 0;
    accessibilityObservations.selection = 0;
    AccessibilityObserverReset accessibilityObserver;
    QByteArray payload(8 * 1'048'576, '1');
    for (qsizetype offset = 0; offset < payload.size(); offset += 101)
        payload[offset] = 'z';
    const QByteArray expectedHash = QCryptographicHash::hash(payload, QCryptographicHash::Sha256);
    SegmentedShareView view;
    view.resize(240, 120);
    view.show();

    qint64 maximumHeartbeatGap = 0;
    qint64 lastHeartbeat = 0;
    int heartbeatCount = 0;
    QElapsedTimer heartbeatClock;
    heartbeatClock.start();
    QTimer heartbeat;
    heartbeat.setInterval(15);
    connect(&heartbeat, &QTimer::timeout, &view, [&] {
        const qint64 now = heartbeatClock.elapsed();
        maximumHeartbeatGap = std::max(maximumHeartbeatGap, now - lastHeartbeat);
        lastHeartbeat = now;
        ++heartbeatCount;
    });
    heartbeat.start();
    QTest::qWait(45);

    QElapsedTimer reveal;
    reveal.start();
    QVERIFY(view.setShare(12, 0, SecureByteBuffer::take(std::move(payload)), true));
    const qint64 revealLatency = reveal.elapsed();
    QCOMPARE(accessibilityObservations.text.size(), 128);
    qsizetype insertedTotal = 0;
    for (int index = 0; index < 128; ++index) {
        const AccessibilityTextRecord &record = accessibilityObservations.text.at(index);
        QCOMPARE(record.type, QAccessible::TextInserted);
        QCOMPARE(record.position, index * 64 * 1024);
        QVERIFY(record.length > 0 && record.length <= 64 * 1024);
        QCOMPARE(record.observedCharacterCount, int(8 * 1'048'576));
        insertedTotal += record.length;
    }
    QCOMPARE(insertedTotal, qsizetype(8 * 1'048'576));

    QAccessibleInterface *accessible = QAccessible::queryAccessibleInterface(&view);
    QVERIFY(accessible != nullptr);
    auto *text = accessible->textInterface();
    QVERIFY(text != nullptr);
    QElapsedTimer query;
    query.start();
    QString handoff = text->text(0, text->characterCount());
    const qint64 queryLatency = query.elapsed();
    QCOMPARE(handoff.size(), int(8 * 1'048'576));
    QCOMPARE(QCryptographicHash::hash(handoff.toLatin1(), QCryptographicHash::Sha256), expectedHash);
    handoff.clear();
    handoff.squeeze();

    QElapsedTimer clear;
    clear.start();
    view.clearSensitive();
    const qint64 clearLatency = clear.elapsed();
    QCOMPARE(accessibilityObservations.text.size(), 256);
    qsizetype removedTotal = 0;
    for (int index = 128; index < 256; ++index) {
        const AccessibilityTextRecord &record = accessibilityObservations.text.at(index);
        QCOMPARE(record.type, QAccessible::TextRemoved);
        QVERIFY(record.length > 0 && record.length <= 64 * 1024);
        QCOMPARE(record.observedCharacterCount, 0);
        removedTotal += record.length;
    }
    QCOMPARE(removedTotal, qsizetype(8 * 1'048'576));

    QCoreApplication::processEvents();
    heartbeat.stop();
    maximumHeartbeatGap = std::max(maximumHeartbeatGap, heartbeatClock.elapsed() - lastHeartbeat);
    QVERIFY(heartbeatCount > 0);
    QVERIFY2(std::max({revealLatency, queryLatency, clearLatency}) < 500,
             qPrintable(QStringLiteral("maximum accessibility phase took %1/%2/%3 ms")
                            .arg(revealLatency)
                            .arg(queryLatency)
                            .arg(clearLatency)));
    QVERIFY2(maximumHeartbeatGap < 500,
             qPrintable(QStringLiteral("maximum accessibility heartbeat gap was %1 ms")
                            .arg(maximumHeartbeatGap)));
    qInfo().noquote() << QStringLiteral("CAPACITY maximum-accessibility-reveal-ms=%1")
                             .arg(revealLatency)
                      << QStringLiteral("maximum-accessibility-query-ms=%1").arg(queryLatency)
                      << QStringLiteral("maximum-accessibility-clear-ms=%1").arg(clearLatency)
                      << QStringLiteral("maximum-heartbeat-gap-ms=%1")
                             .arg(maximumHeartbeatGap);
}

void DesktopActions::secure_queued_buffers_wipe_on_final_release() {
    const auto observation = std::make_shared<WipeObservation>();
    WipeObserverReset resetObserver;
    SecureByteBuffer::setWipeObserverForTests([observation](QByteArrayView bytes) {
        if (std::any_of(bytes.begin(), bytes.end(), [](char byte) { return byte != '\0'; }))
            observation->nonzero.fetch_add(1, std::memory_order_relaxed);
        if (bytes.size() == kQueuedCreatePassphraseSize)
            observation->queuedCreatePassphrases.fetch_add(1, std::memory_order_release);
        if (bytes.size() == kQueuedRecoveryPassphraseSize)
            observation->queuedRecoveryPassphrases.fetch_add(1, std::memory_order_release);
        observation->count.fetch_add(1, std::memory_order_release);
    });

    SecureByteBuffer first = SecureByteBuffer::take(QByteArray("final-owner-marker"));
    SecureByteBuffer finalOwner = first;
    first = {};
    QCOMPARE(observation->count.load(std::memory_order_acquire), 0);
    finalOwner = {};
    QCOMPARE(observation->count.load(std::memory_order_acquire), 1);

    {
        DesktopWindow window;
        window.show();
        pasteIntoCreate(window, QStringLiteral("queued create input"));
        QTest::mouseClick(required<QPushButton>(&window, "createButton"), Qt::LeftButton);
        QTRY_VERIFY_WITH_TIMEOUT(required<QWidget>(&window, "createdShares")->isVisible(), 10'000);
        QTRY_VERIFY_WITH_TIMEOUT(observation->count.load(std::memory_order_acquire) >= 2, 10'000);

        QTest::mouseClick(required<QPushButton>(&window, "startOverButton"), Qt::LeftButton);
        pasteIntoCreate(window, QStringLiteral("queued protected create input"));
        required<QCheckBox>(&window, "protectWithPassphrase")->setChecked(true);
        const QString createPassphrase(kQueuedCreatePassphraseSize, QLatin1Char('p'));
        replaceExact(required<ExactTextEdit>(&window, "createPassphrase"), createPassphrase);
        replaceExact(required<ExactTextEdit>(&window, "confirmPassphrase"), createPassphrase);
        QTest::mouseClick(required<QPushButton>(&window, "createButton"), Qt::LeftButton);
        QTRY_VERIFY_WITH_TIMEOUT(required<QWidget>(&window, "createdShares")->isVisible(), 10'000);
        QTRY_VERIFY_WITH_TIMEOUT(observation->queuedCreatePassphrases.load(
                                     std::memory_order_acquire)
                                     >= 1,
                                 10'000);

        QTest::mouseClick(required<QPushButton>(&window, "copyShare1"), Qt::LeftButton);
        QTest::mouseClick(required<QPushButton>(&window, "startOverButton"), Qt::LeftButton);
        QTRY_VERIFY_WITH_TIMEOUT(required<QAction>(&window, "openAction")->isEnabled(), 10'000);
        QVERIFY(!required<QPushButton>(&window, "createButton")->isEnabled());
        QTRY_VERIFY_WITH_TIMEOUT(observation->count.load(std::memory_order_acquire) >= 3, 10'000);

        chooseRecover(window);
        pasteRecovery(window, QStringLiteral("malformed handled recovery input"));
        QVERIFY(required<QLabel>(&window, "recoveryStatus")->text().contains(QStringLiteral("could not be decoded")));
        QTRY_VERIFY_WITH_TIMEOUT(observation->count.load(std::memory_order_acquire) >= 7, 10'000);

        const QStringList protectedShares = fixtureText(QStringLiteral(
            "crates/safeparts_core/tests/fixtures/protected_surface_interoperability/desktop/base64url.txt"))
                                                .split(QRegularExpression(QStringLiteral("[\\r\\n]+")),
                                                       Qt::SkipEmptyParts);
        setRecoveryField(window, 1, protectedShares.at(0));
        setRecoveryField(window, 2, protectedShares.at(1));
        replaceExact(required<ExactTextEdit>(&window, "recoveryPassphrase"),
                     QStringLiteral("issue-142 synthetic interoperability passphrase"));
        QTRY_VERIFY_WITH_TIMEOUT(required<QPushButton>(&window, "recoverButton")->isEnabled(),
                                 10'000);
        QTest::mouseClick(required<QPushButton>(&window, "recoverButton"), Qt::LeftButton);
        QTRY_VERIFY_WITH_TIMEOUT(required<QWidget>(&window, "recoveryResult")->isVisible(), 10'000);
        QTRY_VERIFY_WITH_TIMEOUT(observation->queuedRecoveryPassphrases.load(
                                     std::memory_order_acquire)
                                     >= 1,
                                 10'000);
    }

    const int beforeClose = observation->count.load(std::memory_order_acquire);
    {
        DesktopWindow closing;
        closing.show();
        pasteIntoCreate(closing, QString(500'000, QLatin1Char('c')));
        QTest::mouseClick(required<QPushButton>(&closing, "createButton"), Qt::LeftButton);
        closing.close();
    }

    QCoreApplication::sendPostedEvents();
    QTRY_VERIFY_WITH_TIMEOUT(observation->count.load(std::memory_order_acquire) > beforeClose, 10'000);
    QCOMPARE(observation->nonzero.load(std::memory_order_acquire), 0);
    QVERIFY(observation->count.load(std::memory_order_acquire) >= 5);
}

void DesktopActions::ordinary_create_edits_reject_stale_success_and_error_results() {
    DesktopWindow window;
    window.show();
    auto *editor = required<ExactTextEdit>(&window, "secretInput");
    pasteIntoCreate(window, QString(500'000, QLatin1Char('s')));
    QTest::mouseClick(required<QPushButton>(&window, "createButton"), Qt::LeftButton);
    QKeyEvent staleSuccessEdit(QEvent::KeyPress, Qt::Key_Y, Qt::NoModifier, QStringLiteral("y"));
    QApplication::sendEvent(editor, &staleSuccessEdit);
    QTRY_VERIFY_WITH_TIMEOUT(required<QPushButton>(&window, "createButton")->isEnabled(), 10'000);
    QVERIFY(!required<QWidget>(&window, "createdShares")->isVisible());
    QVERIFY(editor->exactUtf8().endsWith('y'));

    QTest::mouseClick(required<QPushButton>(&window, "startOverButton"), Qt::LeftButton);
    // Bypass the linked ranges only here to send a real invalid 4-of-3 request to Rust.
    auto *threshold = required<QSpinBox>(&window, "thresholdInput");
    {
        const QSignalBlocker blocker(threshold);
        threshold->setMaximum(4);
        threshold->setValue(4);
    }
    pasteIntoCreate(window, QStringLiteral("synthetic stale error"));
    QVERIFY(!required<QPushButton>(&window, "createButton")->isEnabled());
    QVERIFY(required<QLabel>(&window, "createStatus")->text().contains(QStringLiteral("more shares")));
    QSignalSpy creates(&window, &DesktopWindow::requestCreate);
    QVERIFY(QMetaObject::invokeMethod(&window, "createShares", Qt::DirectConnection));
    QCOMPARE(creates.size(), 1);
    QCOMPARE(creates.first().at(2).toInt(), 4);
    QCOMPARE(creates.first().at(3).toInt(), 3);
    QKeyEvent staleErrorEdit(QEvent::KeyPress, Qt::Key_Z, Qt::NoModifier, QStringLiteral("z"));
    QApplication::sendEvent(editor, &staleErrorEdit);
    threshold->setValue(2);
    QTRY_VERIFY_WITH_TIMEOUT(required<QPushButton>(&window, "createButton")->isEnabled(), 10'000);
    QVERIFY(!required<QWidget>(&window, "createdShares")->isVisible());
    QVERIFY(editor->exactUtf8().endsWith('z'));
    QVERIFY(required<QLabel>(&window, "createStatus")->text().isEmpty());
}

void DesktopActions::start_over_rejects_stale_success_and_error_results() {
    DesktopWindow window;
    window.show();
    const QString large(500'000, QLatin1Char('x'));
    pasteIntoCreate(window, large);
    QTest::mouseClick(required<QPushButton>(&window, "createButton"), Qt::LeftButton);
    QTest::mouseClick(required<QPushButton>(&window, "startOverButton"), Qt::LeftButton);
    QCOMPARE(required<ExactTextEdit>(&window, "secretInput")->exactUtf8(), QByteArray());
    QTest::qWait(1'500);
    QVERIFY(!required<QWidget>(&window, "createdShares")->isVisible());

    chooseRecover(window);
    auto *recoveryEditor = required<ExactTextEdit>(&window, "recoveryShare1");
    QApplication::clipboard()->setText(QString(300'000, QLatin1Char('z')));
    recoveryEditor->setFocus();
    QTest::keySequence(recoveryEditor, QKeySequence::Paste);
    QTest::mouseClick(required<QPushButton>(&window, "startOverButton"), Qt::LeftButton);
    QVERIFY(required<QLabel>(&window, "recoveryStatus")->text().isEmpty());
    QTest::qWait(1'000);
    QVERIFY(required<QLabel>(&window, "recoveryStatus")->text().isEmpty());
    QCOMPARE(recoveryEditor->exactUtf8(), QByteArray());
    QVERIFY(!required<QWidget>(&window, "recoveryResult")->isVisible());
}

void DesktopActions::close_does_not_restore_sensitive_state() {
    {
        DesktopWindow first;
        first.show();
        pasteIntoCreate(first, QStringLiteral("synthetic close lifecycle"));
        first.close();
    }
    DesktopWindow reopened;
    reopened.show();
    QCOMPARE(required<ExactTextEdit>(&reopened, "secretInput")->exactUtf8(), QByteArray());
    QVERIFY(!required<QWidget>(&reopened, "recoveryResult")->isVisible());
}

QTEST_MAIN(DesktopActions)
#include "desktop_actions.moc"
