#include "desktop_window.h"

#include "clipboard.h"
#include "file_io.h"
#include "rust_worker.h"
#include "segmented_share_view.h"

#include <QAccessible>
#include <QCheckBox>
#include <QCloseEvent>
#include <QActionGroup>
#include <QApplication>
#include <QScrollBar>
#include <QWheelEvent>
#include <QElapsedTimer>
#include <QFileDialog>
#include <QFileInfo>
#include <QFontDatabase>
#include <QFrame>
#include <QGridLayout>
#include <QGuiApplication>
#include <QHBoxLayout>
#include <QIcon>
#include <QIconEngine>
#include <QMenuBar>
#include <QMenu>
#include <QKeyEvent>
#include <QLabel>
#include <QMessageBox>
#include <QMetaObject>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QPixmap>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QScopeGuard>
#include <QScrollArea>
#include <QSpinBox>
#include <QStackedWidget>
#include <QStyleHints>
#include <QStyleOptionButton>
#include <QUtf8StringView>
#include <QTabBar>
#include <QThread>
#include <QTimer>
#include <QVBoxLayout>

#include <algorithm>
#include <limits>
#include <utility>

namespace {
constexpr qsizetype kMaximumPassphraseBytes = 1'048'576;
constexpr qsizetype kMaximumWrappedShareBytes = 8 * 1024;
constexpr qsizetype kMaximumRecoveryFieldBytes = 16 * 1'048'576;
constexpr qsizetype kMaximumGeneratedPresentationBytes = 160 * 1'048'576;
constexpr qsizetype kGeneratedPresentationExpansion = 4;
constexpr qsizetype kGeneratedWorstCasePerPacketByte = 16;
constexpr qsizetype kMaximumRecoveryFields = 255;
constexpr int kShareClipboardPurpose = 0;
constexpr int kRecoveredDisplayPurpose = 1;
constexpr int kRecoveredClipboardPurpose = 2;
constexpr int kShareDisplayPurpose = 3;
constexpr int kShareSavePurpose = 4;
constexpr int kRecoveredSavePurpose = 5;
constexpr qsizetype kMaximumSecretBytes = 1'048'576;
constexpr qsizetype kMaximumShareFileBytes = 16 * 1'048'576;

int statusCode(Status status) {
    return static_cast<int>(static_cast<std::uint8_t>(status));
}

QString encodingName(int encoding) {
    switch (encoding) {
    case 1:
        return QStringLiteral("Base64url");
    case 2:
        return QStringLiteral("Base58check");
    case 3:
        return QStringLiteral("Words");
    case 4:
        return QStringLiteral("BIP-39");
    default:
        return QStringLiteral("Auto");
    }
}

class PrimaryButton final : public QPushButton {
public:
    explicit PrimaryButton(const QString &text) : QPushButton(text) {
        setDefault(true);
        setFixedSize(106, 32);
    }
protected:
    void keyPressEvent(QKeyEvent *event) override {
        if (event->key() != Qt::Key_Return && event->key() != Qt::Key_Enter)
            QPushButton::keyPressEvent(event);
    }
};

class ShareStepper final : public QSpinBox {
public:
    ShareStepper(const QString &name, int initial) {
        setAccessibleName(name);
        setRange(1, 255);
        setValue(initial);
        setAlignment(Qt::AlignCenter);
        setFixedWidth(78);
        setFocusPolicy(Qt::StrongFocus);
    }
protected:
    void wheelEvent(QWheelEvent *event) override { event->ignore(); }
};

QString saveStatus(FileIo::Status status) {
    if (status == FileIo::Status::Ok)
        return QStringLiteral("Saved.");
    if (status == FileIo::Status::OpenFailed) {
#ifdef Q_OS_WIN
        return QStringLiteral("File could not be saved. An empty file may remain. Try a new filename on NTFS.");
#else
        return QStringLiteral("File could not be saved. Choose another location.");
#endif
    }
    return QStringLiteral("File could not be saved. It may be incomplete.");
}

QString inputError(int reason, const QString &limit, const QString &invalid) {
    switch (static_cast<ClipboardRead::Status>(reason)) {
    case ClipboardRead::Status::Unavailable:
        return QStringLiteral("Clipboard unavailable. Try again.");
#ifdef Q_OS_WIN
    case ClipboardRead::Status::Empty:
        return QStringLiteral("No text on the clipboard.");
    case ClipboardRead::Status::InvalidUtf8:
        return QStringLiteral("The text contains invalid Unicode.");
#endif
    case ClipboardRead::Status::TooLarge:
        return limit;
    default:
        return invalid;
    }
}

QColor blend(const QColor &first, const QColor &second, qreal amount) {
    return QColor::fromRgbF(first.redF() * (1.0 - amount) + second.redF() * amount,
                            first.greenF() * (1.0 - amount) + second.greenF() * amount,
                            first.blueF() * (1.0 - amount) + second.blueF() * amount, 1.0);
}

QFont pointFont(const QWidget *widget, qreal points, QFont::Weight weight = QFont::Normal) {
    QFont font = widget->font();
    font.setPointSizeF(points);
    font.setWeight(weight);
    return font;
}

class ModeSelector final : public QTabBar {
public:
    explicit ModeSelector(QWidget *parent = nullptr) : QTabBar(parent) {
        addTab(QStringLiteral("Split"));
        addTab(QStringLiteral("Combine"));
        setObjectName(QStringLiteral("modeSelector"));
        setAccessibleName(QStringLiteral("Choose Split or Combine"));
        setFocusPolicy(Qt::StrongFocus);
        setUsesScrollButtons(false);
        setExpanding(true);
        setDrawBase(false);
        setFixedSize(218, 30);
    }

protected:
    void paintEvent(QPaintEvent *) override {
        QPainter painter(this);
        painter.setRenderHint(QPainter::Antialiasing);
        const QColor window = palette().color(QPalette::Window);
        const QColor text = palette().color(QPalette::WindowText);
        const bool dark = window.lightnessF() < 0.5;
        const QRectF bounds = QRectF(rect()).adjusted(0.5, 0.5, -0.5, -0.5);
        QColor edge = text;
        edge.setAlphaF(dark ? 0.12 : 0.08);
        painter.setPen(QPen(edge, 1));
        painter.setBrush(blend(window, text, dark ? 0.10 : 0.07));
        painter.drawRoundedRect(bounds, 8, 8);

        const qreal half = width() / 2.0;
        const QRectF selected(currentIndex() == 0 ? 2.5 : half + 0.5, 2.5, half - 3.0,
                              height() - 5.0);
        painter.setPen(Qt::NoPen);
        painter.setBrush(blend(window, text, dark ? 0.19 : 0.015));
        painter.drawRoundedRect(selected, 6, 6);
#ifdef Q_OS_WIN
        if (hasFocus()) {
            painter.setPen(QPen(palette().color(QPalette::Highlight), 2));
            painter.drawLine(selected.bottomLeft() + QPointF(10, -1),
                             selected.bottomRight() + QPointF(-10, -1));
        }
#endif

        painter.setPen(text);
        painter.setFont(pointFont(this, 13, currentIndex() == 0 ? QFont::DemiBold : QFont::Medium));
        painter.drawText(QRectF(0, 0, half, height()), Qt::AlignCenter, tabText(0));
        painter.setFont(pointFont(this, 13, currentIndex() == 1 ? QFont::DemiBold : QFont::Medium));
        painter.drawText(QRectF(half, 0, half, height()), Qt::AlignCenter, tabText(1));
    }

    void mousePressEvent(QMouseEvent *event) override {
        bool primary = event->button() == Qt::LeftButton;
#ifdef Q_OS_MACOS
        // Qt maps the physical Control key to Meta on macOS.
        primary = primary && !event->modifiers().testFlag(Qt::MetaModifier);
#endif
        if (!primary) {
            event->ignore();
            return;
        }
        setCurrentIndex(event->position().x() < width() / 2.0 ? 0 : 1);
        setFocus(Qt::MouseFocusReason);
        event->accept();
    }

    void keyPressEvent(QKeyEvent *event) override {
        if (event->key() == Qt::Key_Left || event->key() == Qt::Key_Up) {
            setCurrentIndex(0);
            event->accept();
            return;
        }
        if (event->key() == Qt::Key_Right || event->key() == Qt::Key_Down) {
            setCurrentIndex(1);
            event->accept();
            return;
        }
        QTabBar::keyPressEvent(event);
    }
};

class SecondaryLabel final : public QLabel {
public:
    explicit SecondaryLabel(const QString &text) : QLabel(text) {
        setForegroundRole(QPalette::PlaceholderText);
        refreshForeground();
    }
protected:
    void changeEvent(QEvent *event) override {
        QLabel::changeEvent(event);
        if (event->type() == QEvent::PaletteChange)
            refreshForeground();
    }
private:
    void refreshForeground() {
        QPalette colors = palette();
        QColor foreground = colors.color(QPalette::WindowText);
        foreground.setAlphaF(0.64);
        if (colors.color(QPalette::PlaceholderText) != foreground) {
            colors.setColor(QPalette::PlaceholderText, foreground);
            setPalette(colors);
        }
    }
};

QLabel *label(const QString &text, bool secondary = false) {
    auto *widget = secondary ? new SecondaryLabel(text) : new QLabel(text);
    widget->setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Maximum);
    widget->setTextFormat(Qt::PlainText);
    widget->setWordWrap(true);
    return widget;
}

QLabel *heading(const QString &text, QWidget *result = nullptr) {
    auto *title = label(text);
    title->setFont(pointFont(title, 15, QFont::DemiBold));
    title->setWordWrap(false);
    if (result) {
        title->setFocusPolicy(Qt::ClickFocus);
        result->setFocusProxy(title);
    }
    return title;
}

QWidget *surface() {
    auto *widget = new QFrame;
    widget->setProperty("surface", true);
    return widget;
}

void configureEditor(QPlainTextEdit *editor, int minimumHeight = 0) {
    QFont font = QFontDatabase::systemFont(QFontDatabase::FixedFont);
    font.setPointSizeF(12);
    editor->setFont(font);
    if (minimumHeight) {
        // Ignore the default tall text-edit hint when Qt computes the scrolling page height.
        editor->setMinimumHeight(minimumHeight);
        editor->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Ignored);
    }
    editor->setTabChangesFocus(true);
    editor->setFrameShape(QFrame::NoFrame);
    editor->setLineWrapMode(QPlainTextEdit::NoWrap);
}

class CopyIconEngine final : public QIconEngine {
public:
    CopyIconEngine(QColor color, bool copied) : color_(color), copied_(copied) {}
    QIconEngine *clone() const override { return new CopyIconEngine(color_, copied_); }
    void paint(QPainter *target, const QRect &rect, QIcon::Mode, QIcon::State) override {
        target->save();
        target->translate(rect.topLeft());
        target->scale(rect.width() / 24.0, rect.height() / 24.0);
        QPainter &painter = *target;
        painter.setRenderHint(QPainter::Antialiasing);
        QPen pen(color_, 2.0, Qt::SolidLine, Qt::RoundCap,
                 Qt::RoundJoin);
        painter.setPen(pen);
        painter.setBrush(Qt::NoBrush);
        if (copied_) {
            pen.setWidthF(3.0);
            painter.setPen(pen);
            QPainterPath check;
            check.moveTo(3, 12);
            check.lineTo(9, 18);
            check.lineTo(21, 5);
            painter.drawPath(check);
            target->restore();
            return;
        }
        painter.drawRoundedRect(QRectF(8, 8, 10, 10), 0.8, 0.8);
        QPainterPath rear;
        rear.moveTo(5, 14);
        rear.lineTo(4, 14);
        rear.quadTo(3, 14, 3, 13);
        rear.lineTo(3, 4);
        rear.quadTo(3, 3, 4, 3);
        rear.lineTo(13, 3);
        rear.quadTo(14, 3, 14, 4);
        rear.lineTo(14, 5);
        painter.drawPath(rear);
        target->restore();
    }
    QPixmap pixmap(const QSize &size, QIcon::Mode mode, QIcon::State state) override {
        QPixmap result(size);
        result.fill(Qt::transparent);
        QPainter painter(&result);
        paint(&painter, QRect(QPoint(), size), mode, state);
        return result;
    }
private:
    QColor color_;
    bool copied_;
};

#ifdef Q_OS_WIN
// Qt 6.9 consumes Home and End without moving the highlight in non-scrolling menus.
class EncodingMenu final : public QMenu {
public:
    using QMenu::QMenu;

protected:
    void keyPressEvent(QKeyEvent *event) override {
        const int key = event->key();
        if (!event->modifiers() && (key == Qt::Key_Home || key == Qt::Key_End)
            && !actions().isEmpty()) {
            setActiveAction(key == Qt::Key_Home ? actions().first() : actions().last());
            event->accept();
            return;
        }
        QMenu::keyPressEvent(event);
    }
};
#else
using EncodingMenu = QMenu;
#endif
} // namespace

class EncodingButton final : public QPushButton {
public:
    EncodingButton(QLabel *label, bool allowAuto, const std::function<void()> &changed)
        : choices_(this) {
        label->setBuddy(this);
        setFocusPolicy(Qt::StrongFocus);
        setAutoDefault(false);
        setMinimumSize(100, 30);
        auto *popup = new EncodingMenu(this);
        setMenu(popup);
        for (int id = allowAuto ? 0 : 1; id <= 4; ++id) {
            auto *action = popup->addAction(encodingName(id));
            action->setCheckable(true);
            action->setData(id);
            choices_.addAction(action);
            if (id == (allowAuto ? 0 : 3))
                initial_ = action;
            connect(action, &QAction::toggled, this, [this, action, changed](bool checked) {
                if (checked) {
                    setText(action->text());
                    setAccessibleName(QStringLiteral("Share format: %1").arg(text()));
                    if (!signalsBlocked())
                        changed();
                }
            });
        }
        reset();
    }

    int encoding() const { return choices_.checkedAction()->data().toInt(); }
    void reset() {
        const QSignalBlocker blocker(this);
        initial_->setChecked(true);
    }
protected:
    void initStyleOption(QStyleOptionButton *option) const override {
        QPushButton::initStyleOption(option);
        // Keep native button feedback without the accented pop-up bezel.
        option->features &= ~QStyleOptionButton::HasMenu;
        option->text += QStringLiteral("   ▾");
    }
private:
    QAction *initial_ = nullptr;
    QActionGroup choices_;
};

class CopyButton final : public QPushButton {
public:
    explicit CopyButton(const QString &name) {
        setIconSize(QSize(20, 20));
        setAccessibleName(name);
        setToolTip(name);
        setAutoDefault(false);
        setFlat(true);
        setFixedSize(32, 30);
        feedback_.setSingleShot(true);
        connect(&feedback_, &QTimer::timeout, this, &CopyButton::refresh);
        connect(this, &QPushButton::clicked, this, &CopyButton::resetFeedback);
        refresh();
    }

    void acknowledge(const QString &message) {
        feedback_.start(1500);
        refresh();
        QAccessibleAnnouncementEvent event(this, message);
        QAccessible::updateAccessibility(&event);
    }

    void resetFeedback() {
        if (feedback_.isActive()) {
            feedback_.stop();
            refresh();
        }
    }

protected:
    void changeEvent(QEvent *event) override {
        QPushButton::changeEvent(event);
        if (event->type() == QEvent::PaletteChange)
            refresh();
    }

private:
    void refresh() {
        const QColor color = palette().color(QPalette::Active, QPalette::ButtonText);
        setIcon(QIcon(new CopyIconEngine(color, feedback_.isActive())));
    }
    QTimer feedback_;
};

namespace {
QWidget *scrollingPage(QWidget *content) {
    content->layout()->setContentsMargins(24, 0, 24, 20);
    auto *scroll = new QScrollArea;
    scroll->setFrameShape(QFrame::NoFrame);
    scroll->setWidgetResizable(true);
    scroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    scroll->setWidget(content);
    return scroll;
}
} // namespace

DesktopWindow::DesktopWindow(QWidget *parent)
    : DesktopWindow(defaultDesktopAllocationPolicy(), parent) {}

DesktopWindow::DesktopWindow(std::shared_ptr<DesktopAllocationPolicy> allocationPolicy,
                             QWidget *parent, qsizetype retainedRecoveryLimit)
    : QMainWindow(parent),
      retainedRecoveryLimit_(std::clamp(retainedRecoveryLimit, qsizetype(0), kMaximumRetainedRecoveryBytes)),
      allocationPolicy_(std::move(allocationPolicy)),
      fileIo_(std::make_shared<FileIo>()) {
    if (allocationPolicy_ == nullptr)
        allocationPolicy_ = defaultDesktopAllocationPolicy();
    openFileDialog_ = [this] { return QFileDialog::getOpenFileName(this, QStringLiteral("Choose Secret file")); };
    openFilesDialog_ = [this] { return QFileDialog::getOpenFileNames(this, QStringLiteral("Load Recovery share files")); };
    saveFileDialog_ = [this] { return QFileDialog::getSaveFileName(this, QStringLiteral("Save exact bytes")); };
    setWindowTitle(QStringLiteral("Safeparts"));
    resize(704, 508);
    setMinimumSize(620, 480);

    thread_ = new QThread(this);
    worker_ = new RustWorker;
    worker_->moveToThread(thread_);
    connect(this, &DesktopWindow::requestReset, worker_, &RustWorker::reset, Qt::QueuedConnection);
    connect(this, &DesktopWindow::requestCreate, worker_, &RustWorker::create, Qt::QueuedConnection);
    connect(this, &DesktopWindow::requestEncodeShare, worker_, &RustWorker::encodeShare, Qt::QueuedConnection);
    connect(this, &DesktopWindow::requestReplaceRecovery, worker_, &RustWorker::replaceRecovery,
            Qt::QueuedConnection);
    connect(this, &DesktopWindow::requestRefreshProtectedInspection, worker_,
            &RustWorker::refreshProtectedInspection, Qt::QueuedConnection);
    connect(this, &DesktopWindow::requestRecover, worker_, &RustWorker::recover, Qt::QueuedConnection);
    connect(this, &DesktopWindow::requestRecoveredBytes, worker_, &RustWorker::recoveredBytes, Qt::QueuedConnection);
    connect(worker_, &RustWorker::recoveryExecutionStarted, this,
            &DesktopWindow::recoveryExecutionStarted, Qt::DirectConnection);
    connect(worker_, &RustWorker::recoveryExecutionFinished, this,
            &DesktopWindow::recoveryExecutionFinished, Qt::DirectConnection);
    connect(worker_, &RustWorker::operationFinished, this, &DesktopWindow::operationFinished);
    connect(worker_, &RustWorker::bytesFinished, this, &DesktopWindow::bytesFinished);
    thread_->start();

    recoverySyncTimer_ = new QTimer(this);
    recoverySyncTimer_->setObjectName(QStringLiteral("recoverySyncTimer"));
    recoverySyncTimer_->setSingleShot(true);
    connect(recoverySyncTimer_, &QTimer::timeout, this, &DesktopWindow::synchronizeRecoveryFields);

    buildUi();
#ifdef Q_OS_WIN
    // The Windows menu bar occupies space inside the main window.
    const int menuHeight = menuBar()->sizeHint().height();
    resize(width(), height() + menuHeight);
    setMinimumHeight(minimumHeight() + menuHeight);
#endif
    // Qt emits colorSchemeChanged before installing the new palette used by stylesheet brushes.
    connect(QGuiApplication::styleHints(), &QStyleHints::colorSchemeChanged, this,
            &DesktopWindow::refreshPageColors, Qt::QueuedConnection);
    switchMode(0);
}

DesktopWindow::~DesktopWindow() {
    disconnect(qApp, &QApplication::focusChanged, this, &DesktopWindow::refreshFileActions);
    if (worker_ != nullptr && thread_->isRunning()) {
        const quint64 finalGeneration = ++generation_;
        QMetaObject::invokeMethod(worker_, [this, finalGeneration] { worker_->reset(finalGeneration); },
                                  Qt::BlockingQueuedConnection);
        RustWorker *ownedWorker = worker_;
        QMetaObject::invokeMethod(ownedWorker, [ownedWorker] { delete ownedWorker; },
                                  Qt::BlockingQueuedConnection);
        worker_ = nullptr;
        thread_->quit();
        thread_->wait();
    }
}

void DesktopWindow::setFileServicesForTests(std::shared_ptr<FileIo> fileIo, OpenFileDialog openFile,
                                            OpenFilesDialog openFiles, SaveFileDialog saveFile) {
    fileIo_ = std::move(fileIo);
    openFileDialog_ = std::move(openFile);
    openFilesDialog_ = std::move(openFiles);
    saveFileDialog_ = std::move(saveFile);
}

void DesktopWindow::refreshPageColors() {
    const auto base = QApplication::palette().color(QPalette::Base);
    const auto text = QApplication::palette().color(QPalette::Text);
    for (auto *area : pages_->findChildren<QScrollArea *>()) {
        area->widget()->setStyleSheet(QStringLiteral(
            "QFrame[surface=\"true\"] { border: 1px solid palette(midlight); border-radius: 14px; background: palette(base); }"
            "QPlainTextEdit { border: 1px solid %1; border-radius: 8px; padding: 7px; background: palette(base); placeholder-text-color: %2; }"
            "QPlainTextEdit:focus { border: 2px solid palette(highlight); padding: 6px; }")
                .arg(blend(base, text, 0.24).name(), blend(base, text, 0.56).name()));
    }
}

QPushButton *DesktopWindow::saveTarget() const {
    if (pending_ != Pending::None)
        return nullptr;
    if (pages_->currentIndex() == 1)
        return !recoveryResult_->isHidden() && saveRecovered_->isEnabled() ? saveRecovered_ : nullptr;
    auto *focus = focusWidget();
    if (!focus || createdResult_->isHidden() || !createdRows_->isAncestorOf(focus))
        return nullptr;
    for (auto *save : generatedShareSaveButtons_) {
        if (save->isEnabled() && save->parentWidget()->isAncestorOf(focus))
            return save;
    }
    return nullptr;
}

void DesktopWindow::refreshFileActions() {
    const bool split = pages_->currentIndex() == 0;
    const bool idle = pending_ == Pending::None;
    openAction_->setText(!split ? QStringLiteral("Load Recovery Share Files…")
                         : usesSecretFile_ ? QStringLiteral("Replace Secret File…")
                                           : QStringLiteral("Choose Secret File…"));
    openAction_->setEnabled(idle);
    auto *target = saveTarget();
    saveAction_->setText(!split ? QStringLiteral("Save Recovered Secret…")
                         : target ? QStringLiteral("Save Share %1…").arg(generatedShareSaveButtons_.indexOf(target) + 1)
                                  : QStringLiteral("Save Selected Share…"));
    saveAction_->setEnabled(target != nullptr);
    auto *primary = split ? createButton_ : recoverButton_;
    primaryAction_->setText(primary->text());
    primaryAction_->setEnabled(idle && primary->isEnabled()
                               && (split ? createdResult_ : recoveryResult_)->isHidden());
}

void DesktopWindow::buildUi() {
    auto *central = new QWidget;
    auto *root = new QVBoxLayout(central);
    root->setContentsMargins(0, 0, 0, 0);
    root->setSpacing(0);

    auto *toolbar = new QWidget;
    auto *header = new QHBoxLayout(toolbar);
    header->setContentsMargins(24, 16, 24, 14);
    header->setSpacing(8);
    modeSelector_ = new ModeSelector;
    header->addWidget(modeSelector_);
    header->addStretch();
    auto *help = new QPushButton(QStringLiteral("Help"));
    help->setObjectName(QStringLiteral("helpButton"));
    help->setFlat(true);
    auto *startOverButton = new QPushButton(QStringLiteral("Start over"));
    startOverButton->setObjectName(QStringLiteral("startOverButton"));
    header->addWidget(help);
    header->addWidget(startOverButton);
    root->addWidget(toolbar);

    pages_ = new QStackedWidget;
    pages_->addWidget(scrollingPage(buildCreatePage()));
    pages_->addWidget(scrollingPage(buildRecoverPage()));
    root->addWidget(pages_, 1);
    setCentralWidget(central);

    refreshPageColors();

    connect(modeSelector_, &QTabBar::currentChanged, this, &DesktopWindow::switchMode);
    connect(startOverButton, &QPushButton::clicked, this, &DesktopWindow::startOver);
    const auto showHelp = [this] {
        QMessageBox::information(this, QStringLiteral("Safeparts help"),
                                 QStringLiteral("Split: create 3 shares with a threshold of 2. Any 2 can recover the secret. Store them separately.\n\n"
                                                "Combine: paste or load shares from one set. Auto detects the format. If you use a passphrase, keep it separately. No share contains it.\n\n"
                                                "Save preserves exact bytes, including binary files. Copy sends text to the system clipboard.\n\n"
                                                "Start over, switching modes and closing discard unsaved work. They don’t clear the clipboard, delete saved files or guarantee forensic erasure."));
    };
    connect(help, &QPushButton::clicked, this, showHelp);
    auto *fileMenu = menuBar()->addMenu(QStringLiteral("File"));
    auto *resetAction = fileMenu->addAction(QStringLiteral("Start over"));
    resetAction->setObjectName(QStringLiteral("startOverAction"));
    resetAction->setShortcut(QKeySequence::New);
    connect(resetAction, &QAction::triggered, this, &DesktopWindow::startOver);
    openAction_ = fileMenu->addAction(QString());
    openAction_->setObjectName(QStringLiteral("openAction"));
    openAction_->setShortcut(QKeySequence::Open);
    connect(openAction_, &QAction::triggered, this, [this] {
        if (pending_ == Pending::None)
            (pages_->currentIndex() == 0 ? chooseSecretFileButton_ : loadRecoveryFilesButton_)->click();
    });
    saveAction_ = fileMenu->addAction(QString());
    saveAction_->setObjectName(QStringLiteral("saveAction"));
    saveAction_->setShortcut(QKeySequence::Save);
    connect(saveAction_, &QAction::triggered, this, [this] {
        if (auto *target = saveTarget())
            target->click();
    });
    fileMenu->addSeparator();
    primaryAction_ = fileMenu->addAction(QString());
    primaryAction_->setObjectName(QStringLiteral("primaryAction"));
    primaryAction_->setShortcut(QKeySequence(Qt::CTRL | Qt::Key_Return));
    primaryAction_->setAutoRepeat(false);
    connect(primaryAction_, &QAction::triggered, this, [this] {
        refreshFileActions();
        if (primaryAction_->isEnabled())
            (pages_->currentIndex() == 0 ? createButton_ : recoverButton_)->click();
    });
    connect(qApp, &QApplication::focusChanged, this, &DesktopWindow::refreshFileActions);
    connect(fileMenu, &QMenu::aboutToShow, this, &DesktopWindow::refreshFileActions);
    fileMenu->addSeparator();
    auto *closeAction = fileMenu->addAction(QStringLiteral("Close"));
    closeAction->setObjectName(QStringLiteral("closeAction"));
    closeAction->setShortcut(QKeySequence::Close);
    connect(closeAction, &QAction::triggered, this, &QWidget::close);
    auto *viewMenu = menuBar()->addMenu(QStringLiteral("View"));
    auto *modes = new QActionGroup(viewMenu);
    for (int index = 0; index < 2; ++index) {
        auto *action = viewMenu->addAction(index == 0 ? QStringLiteral("Split") : QStringLiteral("Combine"));
        modes->addAction(action);
        modeActions_.append(action);
        action->setCheckable(true);
        action->setObjectName(index == 0 ? QStringLiteral("splitModeAction") : QStringLiteral("combineModeAction"));
        action->setShortcut(QKeySequence(Qt::CTRL | (index == 0 ? Qt::Key_1 : Qt::Key_2)));
        connect(action, &QAction::triggered, this, [this, index] {
            if (pages_->currentIndex() != index)
                switchMode(index);
        });
    }
    auto *helpMenu = menuBar()->addMenu(QStringLiteral("Help"));
    auto *helpAction = helpMenu->addAction(QStringLiteral("Safeparts help"));
    helpAction->setMenuRole(QAction::NoRole);
#ifdef Q_OS_WIN
    fileMenu->setTitle(QStringLiteral("&File"));
    viewMenu->setTitle(QStringLiteral("&View"));
    helpMenu->setTitle(QStringLiteral("&Help"));
    helpAction->setShortcut(QKeySequence::HelpContents);
#endif
    connect(helpAction, &QAction::triggered, this, showHelp);
    auto *aboutAction = helpMenu->addAction(QStringLiteral("About Safeparts"));
    aboutAction->setMenuRole(QAction::AboutRole);
    connect(aboutAction, &QAction::triggered, this, [this] {
        QMessageBox::about(this, QStringLiteral("About Safeparts"),
                           QStringLiteral("Safeparts\nExperimental desktop app. Splitting and recovery run locally, without an account or internet connection."));
    });
}

QWidget *DesktopWindow::buildCreatePage() {
    auto *entry = new QWidget;
    auto *entryLayout = new QVBoxLayout(entry);
    entryLayout->setSpacing(12);
    entryLayout->setSizeConstraint(QLayout::SetMinimumSize);
    auto *group = surface();
    group->setObjectName(QStringLiteral("createSurface"));
    auto *groupLayout = new QVBoxLayout(group);
    groupLayout->setSizeConstraint(QLayout::SetMinAndMaxSize);
    groupLayout->setContentsMargins(20, 16, 20, 16);
    groupLayout->setSpacing(12);
    auto *sourceActions = new QHBoxLayout;
    auto *secretLabel = heading(QStringLiteral("Secret"));
    sourceActions->addWidget(secretLabel);
    sourceActions->addStretch();
    chooseSecretFileButton_ = new QPushButton(QStringLiteral("Choose file…"));
    chooseSecretFileButton_->setObjectName(QStringLiteral("chooseSecretFileButton"));
    useTextSecretButton_ = new QPushButton(QStringLiteral("Use text instead"));
    useTextSecretButton_->setObjectName(QStringLiteral("useTextSecretButton"));
    useTextSecretButton_->hide();
    sourceActions->addWidget(useTextSecretButton_);
    sourceActions->addWidget(chooseSecretFileButton_);
    groupLayout->addLayout(sourceActions);
    secretInput_ = new ExactTextEdit;
    secretInput_->setObjectName(QStringLiteral("secretInput"));
    secretInput_->setAccessibleName(QStringLiteral("Secret"));
    secretInput_->setPlaceholderText(QStringLiteral("Type or paste text"));
    configureEditor(secretInput_, 86);
    secretLabel->setBuddy(secretInput_);
    groupLayout->addWidget(secretInput_, 1);
    secretFileMetadata_ = label({}, true);
    secretFileMetadata_->setObjectName(QStringLiteral("secretFileMetadata"));
    secretFileMetadata_->hide();
    groupLayout->addWidget(secretFileMetadata_);

    auto *settings = new QHBoxLayout;
    auto *thresholdLabel = label(QStringLiteral("Needed to recover"));
    threshold_ = new ShareStepper(QStringLiteral("Minimum shares to recover"), 2);
    threshold_->setObjectName(QStringLiteral("thresholdInput"));
    thresholdLabel->setBuddy(threshold_);
    settings->addWidget(thresholdLabel);
    settings->addWidget(threshold_);
    settings->addStretch();
    auto *shareCountLabel = label(QStringLiteral("Shares to create"));
    shareCount_ = new ShareStepper(shareCountLabel->text(), 3);
    shareCount_->setObjectName(QStringLiteral("shareCountInput"));
    shareCountLabel->setBuddy(shareCount_);
    settings->addWidget(shareCountLabel);
    settings->addWidget(shareCount_);
    groupLayout->addLayout(settings);

    auto *options = new QHBoxLayout;
    protectWithPassphrase_ = new QCheckBox(QStringLiteral("Protect with passphrase"));
    protectWithPassphrase_->setObjectName(QStringLiteral("protectWithPassphrase"));
    options->addWidget(protectWithPassphrase_);
    options->addStretch();
    auto *formatLabel = label(QStringLiteral("Share format"));
    createEncoding_ = new EncodingButton(formatLabel, false, [this] { createInputChanged(); });
    createEncoding_->setObjectName(QStringLiteral("createEncoding"));
    options->addWidget(formatLabel);
    options->addWidget(createEncoding_);
    groupLayout->addLayout(options);
    createPassphrasePanel_ = new QWidget;
    auto *passphraseLayout = new QGridLayout(createPassphrasePanel_);
    passphraseLayout->setSizeConstraint(QLayout::SetMinAndMaxSize);
    passphraseLayout->setContentsMargins(0, 0, 0, 0);
    auto *passphraseLabel = label(QStringLiteral("Passphrase"));
    createPassphrase_ = new ExactTextEdit(nullptr, kMaximumPassphraseBytes, true, false);
    createPassphrase_->setObjectName(QStringLiteral("createPassphrase"));
    createPassphrase_->setAccessibleName(QStringLiteral("Passphrase input (contents hidden)"));
    configureEditor(createPassphrase_);
    createPassphrase_->setFixedHeight(48);
    auto *confirmationLabel = label(QStringLiteral("Confirm passphrase"));
    confirmPassphrase_ = new ExactTextEdit(nullptr, kMaximumPassphraseBytes, true, false);
    confirmPassphrase_->setObjectName(QStringLiteral("confirmPassphrase"));
    confirmPassphrase_->setAccessibleName(QStringLiteral("Passphrase confirmation (contents hidden)"));
    configureEditor(confirmPassphrase_);
    confirmPassphrase_->setFixedHeight(48);
    passphraseLabel->setBuddy(createPassphrase_);
    confirmationLabel->setBuddy(confirmPassphrase_);
    passphraseLayout->addWidget(passphraseLabel, 0, 0);
    passphraseLayout->addWidget(createPassphrase_, 1, 0);
    passphraseLayout->addWidget(confirmationLabel, 0, 1);
    passphraseLayout->addWidget(confirmPassphrase_, 1, 1);
    passphraseLayout->addWidget(label(QStringLiteral("Keep the passphrase separate from the shares. You’ll need both."), true),
                                2, 0, 1, 2);
    createPassphrasePanel_->hide();
    groupLayout->addWidget(createPassphrasePanel_);
    connect(protectWithPassphrase_, &QCheckBox::toggled, this, [this](bool enabled) {
        createPassphrasePanel_->setVisible(enabled);
        if (!enabled) {
            createPassphrase_->clearExact();
            confirmPassphrase_->clearExact();
        }
        createInputChanged();
        if (enabled)
            revealAfterLayout(createButton_);
    });
    connect(createPassphrase_, &ExactTextEdit::exactTextChanged, this, &DesktopWindow::createInputChanged);
    connect(confirmPassphrase_, &ExactTextEdit::exactTextChanged, this, &DesktopWindow::createInputChanged);

    auto *action = new QHBoxLayout;
    action->setSpacing(12);
    createStatus_ = label({}, true);
    createStatus_->setObjectName(QStringLiteral("createStatus"));
    action->addWidget(createStatus_, 1);
    createButton_ = new PrimaryButton(QStringLiteral("Split"));
    createButton_->setObjectName(QStringLiteral("createButton"));
    action->addWidget(createButton_);
    groupLayout->addLayout(action);
    entryLayout->addWidget(group, 1);

    createdResult_ = new QWidget;
    createdResult_->setObjectName(QStringLiteral("createdResult"));
    auto *createdLayout = new QVBoxLayout(createdResult_);
    createdLayout->setContentsMargins(0, 6, 0, 0);
    createdLayout->setSpacing(10);
    createdLayout->setSizeConstraint(QLayout::SetMinimumSize);
    auto *resultHeader = new QHBoxLayout;
    resultHeader->addWidget(heading(QStringLiteral("Recovery shares"), createdResult_));
    resultHeader->addStretch();
    auto *storageHint = label(QStringLiteral("Store each share separately."), true);
    storageHint->setWordWrap(false);
    resultHeader->addWidget(storageHint);
    createdLayout->addLayout(resultHeader);
    createdRows_ = surface();
    createdRows_->setObjectName(QStringLiteral("createdShares"));
    createdLayout->addWidget(createdRows_);
    createdResult_->hide();
    entryLayout->addWidget(createdResult_, 2);
    entryLayout->addStretch();

    connect(createButton_, &QPushButton::clicked, this, &DesktopWindow::createShares);
    connect(chooseSecretFileButton_, &QPushButton::clicked, this, &DesktopWindow::chooseSecretFile);
    connect(useTextSecretButton_, &QPushButton::clicked, this, &DesktopWindow::useTextSecret);
    connect(secretInput_, &ExactTextEdit::exactTextChanged, this, &DesktopWindow::createInputChanged);
    connect(secretInput_, &ExactTextEdit::inputRejected, this, [this](int reason) {
        createStatus_->setText(inputError(reason, QStringLiteral("Secret cannot exceed the 1 MiB UTF-8 limit."),
                                          QStringLiteral("Secret must be valid UTF-8.")));
    });
    connect(threshold_, &QSpinBox::valueChanged, this, &DesktopWindow::createInputChanged);
    connect(shareCount_, &QSpinBox::valueChanged, this, &DesktopWindow::createInputChanged);
    return entry;
}

QWidget *DesktopWindow::buildRecoverPage() {
    auto *page = new QWidget;
    auto *layout = new QVBoxLayout(page);
    layout->setSpacing(12);
    auto *group = surface();
    group->setObjectName(QStringLiteral("recoverSurface"));
    auto *groupLayout = new QVBoxLayout(group);
    groupLayout->setSizeConstraint(QLayout::SetMinimumSize);
    groupLayout->setContentsMargins(20, 16, 20, 16);
    groupLayout->setSpacing(10);
    auto *sourceActions = new QHBoxLayout;
    sourceActions->addWidget(heading(QStringLiteral("Shares")));
    sourceActions->addStretch();
    loadRecoveryFilesButton_ = new QPushButton(QStringLiteral("Load share files…"));
    loadRecoveryFilesButton_->setObjectName(QStringLiteral("loadRecoveryFilesButton"));
    sourceActions->addWidget(loadRecoveryFilesButton_);
    groupLayout->addLayout(sourceActions);

    auto *fields = new QWidget;
    fields->setObjectName(QStringLiteral("recoveryFields"));
    recoveryFieldsLayout_ = new QVBoxLayout(fields);
    recoveryFieldsLayout_->setContentsMargins(0, 0, 0, 0);
    recoveryFieldsLayout_->setSpacing(10);
    recoveryFieldsLayout_->setSizeConstraint(QLayout::SetMinimumSize);
    groupLayout->addWidget(fields, 1);
    addRecoveryField();
    addRecoveryField();

    auto *fieldActions = new QHBoxLayout;
    addRecoveryButton_ = new QPushButton(QStringLiteral("Add share"));
    addRecoveryButton_->setObjectName(QStringLiteral("addRecoveryShareButton"));
    addRecoveryButton_->setFixedHeight(32);
    fieldActions->addWidget(addRecoveryButton_);
    fieldActions->addStretch();
    auto *formatLabel = label(QStringLiteral("Share format"));
    recoveryEncoding_ = new EncodingButton(formatLabel, true, [this] { recoverySharesChanged(); });
    recoveryEncoding_->setObjectName(QStringLiteral("recoveryEncoding"));
    recoveryDetectedFormat_ = label({}, true);
    recoveryDetectedFormat_->setObjectName(QStringLiteral("detectedRecoveryEncoding"));
    fieldActions->addWidget(recoveryDetectedFormat_);
    fieldActions->addSpacing(10);
    fieldActions->addWidget(formatLabel);
    fieldActions->addWidget(recoveryEncoding_);
    groupLayout->addLayout(fieldActions);

    auto *action = new QHBoxLayout;
    recoveryPassphrasePanel_ = new QWidget;
    recoveryPassphrasePanel_->setObjectName(QStringLiteral("recoveryPassphrasePanel"));
    auto *recoveryPassphraseLayout = new QHBoxLayout(recoveryPassphrasePanel_);
    recoveryPassphraseLayout->setContentsMargins(0, 0, 0, 0);
    auto *recoveryPassphraseLabel = label(QStringLiteral("Passphrase"));
    recoveryPassphrase_ = new ExactTextEdit(nullptr, kMaximumPassphraseBytes, true, false);
    recoveryPassphrase_->setObjectName(QStringLiteral("recoveryPassphrase"));
    recoveryPassphrase_->setAccessibleName(QStringLiteral("Passphrase input (contents hidden)"));
    configureEditor(recoveryPassphrase_);
    recoveryPassphrase_->setFixedHeight(48);
    recoveryPassphraseLabel->setBuddy(recoveryPassphrase_);
    recoveryPassphraseLayout->addWidget(recoveryPassphraseLabel);
    recoveryPassphraseLayout->addWidget(recoveryPassphrase_, 1);
    recoveryPassphrasePanel_->hide();
    groupLayout->addWidget(recoveryPassphrasePanel_);
    connect(recoveryPassphrase_, &ExactTextEdit::exactTextChanged, this, &DesktopWindow::recoveryInputChanged);

    recoveryStatus_ = label({}, true);
    recoveryStatus_->setObjectName(QStringLiteral("recoveryStatus"));
    action->addWidget(recoveryStatus_, 1);
    recoverButton_ = new PrimaryButton(QStringLiteral("Combine"));
    recoverButton_->setObjectName(QStringLiteral("recoverButton"));
    recoverButton_->setEnabled(false);
    action->addWidget(recoverButton_);
    groupLayout->addLayout(action);
    for (ExactTextEdit *input : {createPassphrase_, confirmPassphrase_, recoveryPassphrase_}) {
        connect(input, &ExactTextEdit::inputRejected, this, [this, input](int reason) {
            auto *status = input == recoveryPassphrase_ ? recoveryStatus_ : createStatus_;
            status->setText(inputError(reason, QStringLiteral("Passphrase cannot exceed the 1 MiB UTF-8 limit."),
                                       QStringLiteral("Passphrase must be valid UTF-8.")));
        });
    }

    layout->addWidget(group);
    recoveryResult_ = surface();
    recoveryResult_->setObjectName(QStringLiteral("recoveryResult"));
    auto *resultLayout = new QVBoxLayout(recoveryResult_);
    resultLayout->setSizeConstraint(QLayout::SetMinAndMaxSize);
    resultLayout->setContentsMargins(20, 12, 20, 16);
#ifdef Q_OS_WIN
    // Qt's Windows Copy truncates at NUL. Map selections back to the exact recovered text.
    recoveredDisplay_ = new ExactTextEdit(nullptr, kMaximumSecretBytes, false, false);
    connect(recoveredDisplay_, &ExactTextEdit::inputRejected, this, [this](int) {
        recoveryStatus_->setText(QStringLiteral("Selection could not be copied."));
    });
#else
    recoveredDisplay_ = new QPlainTextEdit;
#endif
    recoveredDisplay_->setObjectName(QStringLiteral("recoveredText"));
    recoveredDisplay_->setAccessibleName(QStringLiteral("Recovered secret"));
    recoveredDisplay_->setReadOnly(true);
    recoveredDisplay_->setUndoRedoEnabled(false);
    configureEditor(recoveredDisplay_, 130);
    copyRecovered_ = new CopyButton(QStringLiteral("Copy recovered Secret"));
    copyRecovered_->setObjectName(QStringLiteral("copyRecoveredButton"));
    auto *resultActions = new QHBoxLayout;
    resultActions->addWidget(heading(QStringLiteral("Recovered secret"), recoveryResult_));
    resultActions->addStretch();
    resultActions->addWidget(copyRecovered_);
    saveRecovered_ = new QPushButton(QStringLiteral("Save…"));
    saveRecovered_->setObjectName(QStringLiteral("saveRecoveredButton"));
    resultActions->addWidget(saveRecovered_);
    resultLayout->addLayout(resultActions);
    resultLayout->addWidget(recoveredDisplay_, 1);
    recoveryResult_->hide();
    layout->addWidget(recoveryResult_);

    connect(addRecoveryButton_, &QPushButton::clicked, this, [this] {
        addRecoveryField();
        recoveryFields_.last()->setFocus(Qt::OtherFocusReason);
        revealAfterLayout(recoveryFields_.last()->parentWidget());
    });
    connect(loadRecoveryFilesButton_, &QPushButton::clicked, this, &DesktopWindow::loadShareFiles);
    connect(recoverButton_, &QPushButton::clicked, this, &DesktopWindow::recover);
    connect(copyRecovered_, &QPushButton::clicked, this, [this] {
        if (pending_ != Pending::None || recoveryResult_->isHidden() || copyRecovered_->isHidden())
            return;
        recoveryStatus_->clear();
        pending_ = Pending::CopyRecovered;
        setBusy(true);
        emit requestRecoveredBytes(generation_, kRecoveredClipboardPurpose);
    });
    connect(saveRecovered_, &QPushButton::clicked, this, [this] {
        if (pending_ != Pending::None || recoveryResult_->isHidden())
            return;
        const quint64 generation = generation_;
        const QString destination = saveFileDialog_();
        if (generation != generation_ || pending_ != Pending::None)
            return;
        if (destination.isEmpty()) {
            recoveryStatus_->setText(QStringLiteral("Save canceled."));
            return;
        }
        recoveryStatus_->clear();
        pendingDestination_ = destination;
        pending_ = Pending::SaveRecovered;
        setBusy(true);
        emit requestRecoveredBytes(generation_, kRecoveredSavePurpose);
    });
    return page;
}

void DesktopWindow::switchMode(int index) {
    if (pages_ == nullptr || index < 0 || index > 1)
        return;
    modeSelector_->blockSignals(true);
    modeSelector_->setCurrentIndex(index);
    modeSelector_->blockSignals(false);
    modeActions_.at(index)->setChecked(true);
    pages_->setCurrentIndex(index);
    startOver();
}

void DesktopWindow::startOver() {
    nextGeneration();
    pending_ = Pending::Reset;
    clearVisibleState();
    setBusy(true);
    queueCurrentReset();
}

void DesktopWindow::chooseSecretFile() {
    const quint64 generation = generation_;
    const QString path = openFileDialog_();
    if (path.isEmpty() || generation != generation_)
        return;
    if (!allocationPolicy_->allow(DesktopAllocationBoundary::FileAcquisition)) {
        createStatus_->setText(QStringLiteral("Operation could not reserve memory."));
        return;
    }
    const qsizetype logicalMaximum = (16 * 1'048'576) / shareCount_->value();
    const qsizetype maximum = std::min(kMaximumSecretBytes, logicalMaximum);
    FileIo::ReadResult result = fileIo_->readBounded(path, maximum);
    if (result.status != FileIo::Status::Ok) {
        createStatus_->setText(result.status == FileIo::Status::TooLarge
                                   ? QStringLiteral("Secret file exceeds the operation limit.")
                                   : QStringLiteral("Secret file could not be read."));
        return;
    }
    if (result.bytes.isEmpty()) {
        createStatus_->setText(QStringLiteral("Secret cannot be empty."));
        return;
    }
    secretInput_->blockSignals(true);
    secretInput_->clearExact();
    secretInput_->blockSignals(false);
    secretFileBytes_ = std::move(result.bytes);
    usesSecretFile_ = true;
    secretInput_->hide();
    secretFileMetadata_->setText(QStringLiteral("%1 · %2 bytes")
                                     .arg(QFileInfo(path).fileName())
                                     .arg(secretFileBytes_.size()));
    secretFileMetadata_->show();
    chooseSecretFileButton_->setText(QStringLiteral("Replace file…"));
    useTextSecretButton_->show();
    createInputChanged();
}

void DesktopWindow::useTextSecret() {
    if (!usesSecretFile_)
        return;
    secretFileBytes_ = {};
    usesSecretFile_ = false;
    secretFileMetadata_->clear();
    secretFileMetadata_->hide();
    secretInput_->show();
    chooseSecretFileButton_->setText(QStringLiteral("Choose file…"));
    useTextSecretButton_->hide();
    createInputChanged();
}

void DesktopWindow::loadShareFiles() {
    const quint64 generation = generation_;
    const QStringList paths = openFilesDialog_();
    if (paths.isEmpty() || generation != generation_)
        return;
    qsizetype availableEmpty = 0;
    qsizetype retainedBytes = 0;
    for (ExactTextEdit *field : std::as_const(recoveryFields_)) {
        retainedBytes += field->exactUtf8Size();
        if (field->exactUtf8Size() == 0)
            ++availableEmpty;
    }
    if (paths.size() > availableEmpty + kMaximumRecoveryFields - recoveryFields_.size()) {
        recoveryStatus_->setText(QStringLiteral("At most 255 Recovery share batches are accepted."));
        return;
    }
    QList<SecureByteBuffer> acquired;
    for (const QString &path : paths) {
        if (!allocationPolicy_->allow(DesktopAllocationBoundary::FileAcquisition)) {
            recoveryStatus_->setText(QStringLiteral("Operation could not reserve memory."));
            return;
        }
        FileIo::ReadResult result = fileIo_->readBounded(path, kMaximumShareFileBytes);
        if (result.status != FileIo::Status::Ok) {
            recoveryStatus_->setText(result.status == FileIo::Status::TooLarge
                                         ? QStringLiteral("A Recovery share file exceeds 16 MiB.")
                                         : QStringLiteral("Recovery share files could not be read."));
            return;
        }
        if (result.bytes.isEmpty()) {
            recoveryStatus_->setText(QStringLiteral("Recovery share files cannot be empty."));
            return;
        }
        const QUtf8StringView utf8(result.bytes.data(), result.bytes.size());
        if (!utf8.isValidUtf8()) {
            recoveryStatus_->setText(QStringLiteral("Recovery share files must be valid UTF-8."));
            return;
        }
        if (retainedBytes > retainedRecoveryLimit_ - result.bytes.size()) {
            recoveryStatus_->setText(QStringLiteral("Retained Recovery share input exceeds 160 MiB."));
            return;
        }
        retainedBytes += result.bytes.size();
        acquired.append(std::move(result.bytes));
    }
    for (const SecureByteBuffer &bytes : std::as_const(acquired)) {
        ExactTextEdit *target = nullptr;
        for (ExactTextEdit *field : std::as_const(recoveryFields_)) {
            if (field->exactUtf8Size() == 0) {
                target = field;
                break;
            }
        }
        if (target == nullptr) {
            addRecoveryField();
            target = recoveryFields_.last();
        }
        if (!target->setExactUtf8(bytes.view(), true)) {
            recoveryStatus_->setText(QStringLiteral("Recovery share file could not be retained."));
            return;
        }
    }
    recoverySyncTimer_->stop();
    synchronizeRecoveryFields();
}

void DesktopWindow::createShares() {
    if (!allocationPolicy_->allow(DesktopAllocationBoundary::EditorUtf8)) {
        createStatus_->setText(QStringLiteral("Operation could not reserve memory."));
        return;
    }
    QByteArray passphraseBytes = createPassphrase_->exactUtf8();
    QByteArray confirmationBytes = confirmPassphrase_->exactUtf8();
    if (protectWithPassphrase_->isChecked()
        && (passphraseBytes.isEmpty() || passphraseBytes != confirmationBytes)) {
        createStatus_->setText(QStringLiteral("Enter and confirm the same nonempty passphrase."));
        passphraseBytes.fill(0);
        confirmationBytes.fill(0);
        return;
    }
    if (passphraseBytes.size() > kMaximumPassphraseBytes) {
        createStatus_->setText(QStringLiteral("Passphrase cannot exceed the 1 MiB UTF-8 limit."));
        passphraseBytes.fill(0);
        confirmationBytes.fill(0);
        return;
    }
    confirmationBytes.fill(0);
    SecureByteBuffer passphrase = SecureByteBuffer::take(
        protectWithPassphrase_->isChecked() ? std::move(passphraseBytes) : QByteArray());
    passphraseBytes.fill(0);
    SecureByteBuffer secret = usesSecretFile_
                                  ? secretFileBytes_
                                  : SecureByteBuffer::take(secretInput_->exactUtf8());
    const quint64 requestGeneration = nextGeneration();
    pending_ = Pending::Create;
    setBusy(true);
    createStatus_->clear();
    QTimer::singleShot(300, this, [this, requestGeneration] {
        if (requestGeneration == generation_ && (pending_ == Pending::Create || pending_ == Pending::PreviewShares))
            createStatus_->setText(QStringLiteral("Creating shares…"));
    });
    emit requestCreate(requestGeneration, std::move(secret), static_cast<quint8>(threshold_->value()),
                       static_cast<quint8>(shareCount_->value()),
                       createEncoding_->encoding(), std::move(passphrase));
}

void DesktopWindow::addRecoveryField() {
    if (recoveryFieldsLayout_ == nullptr || recoveryFields_.size() >= kMaximumRecoveryFields)
        return;

    auto *field = new QWidget;
    auto *fieldLayout = new QVBoxLayout(field);
    fieldLayout->setContentsMargins(0, 0, 0, 0);
    fieldLayout->setSpacing(5);
    auto *header = new QHBoxLayout;
    auto *fieldLabel = label({});
    fieldLabel->setProperty("recoveryFieldLabel", true);
    header->addWidget(fieldLabel);
    header->addStretch();
    auto *remove = new QPushButton(QStringLiteral("Remove"));
    remove->setProperty("recoveryRemoveButton", true);
    remove->setFlat(true);
    remove->setAutoDefault(false);
    header->addWidget(remove);
    fieldLayout->addLayout(header);

    auto *editor = new ExactTextEdit(nullptr, kMaximumRecoveryFieldBytes);
    editor->setSizeAdmission([this, editor](qsizetype resultingBytes) {
        qsizetype remaining = retainedRecoveryLimit_;
        for (const auto *other : std::as_const(recoveryFields_)) {
            if (other != editor)
                remaining -= other->exactUtf8Size();
        }
        if (resultingBytes <= remaining)
            return true;
        recoveryStatus_->setText(statusText(statusCode(Status::RetainedInputTooLarge)));
        return false;
    });
    editor->setPlaceholderText(QStringLiteral("Paste a share here…"));
    configureEditor(editor, 80);
    editor->setSoftWrapLimit(kMaximumWrappedShareBytes);
    fieldLayout->addWidget(editor, 1);
    recoveryFields_.append(editor);
    recoveryFieldsLayout_->addWidget(field);

    connect(editor, &ExactTextEdit::exactTextChanged, this, &DesktopWindow::recoverySharesChanged);
    connect(editor, &ExactTextEdit::inputRejected, this, [this](int reason) {
        recoveryStatus_->setText(inputError(reason,
            QStringLiteral("A Recovery share batch cannot exceed the 16 MiB UTF-8 limit."),
            QStringLiteral("A Recovery share must be valid UTF-8.")));
    });
    connect(remove, &QPushButton::clicked, this, [this, editor] { removeRecoveryField(editor); });
    if (clearingRecoveryFields_)
        return;
    renumberRecoveryFields();
    if (recoveryFields_.size() > 2)
        recoverySharesChanged();
}

void DesktopWindow::removeRecoveryField(ExactTextEdit *editor) {
    if (recoveryFields_.size() <= 2 || !recoveryFields_.contains(editor))
        return;
    QWidget *container = editor->parentWidget();
    recoveryFields_.removeOne(editor);
    delete container;
    renumberRecoveryFields();
    recoverySharesChanged();
}

void DesktopWindow::renumberRecoveryFields() {
    const bool canRemove = recoveryFields_.size() > 2;
    for (qsizetype index = 0; index < recoveryFields_.size(); ++index) {
        ExactTextEdit *editor = recoveryFields_.at(index);
        QWidget *container = editor->parentWidget();
        auto *fieldLabel = container->findChild<QLabel *>(QString(), Qt::FindDirectChildrenOnly);
        auto *remove = container->findChild<QPushButton *>(QString(), Qt::FindChildrenRecursively);
        const QString fieldName = QStringLiteral("Recovery share %1").arg(index + 1);
        if (fieldLabel != nullptr) {
            fieldLabel->setText(QStringLiteral("Share %1").arg(index + 1));
            fieldLabel->setObjectName(QStringLiteral("recoveryShareLabel%1").arg(index + 1));
            fieldLabel->setBuddy(editor);
        }
        editor->setObjectName(QStringLiteral("recoveryShare%1").arg(index + 1));
        editor->setAccessibleName(fieldName);
        if (remove != nullptr) {
            remove->setObjectName(QStringLiteral("removeRecoveryShare%1").arg(index + 1));
            remove->setAccessibleName(QStringLiteral("Remove Recovery share %1").arg(index + 1));
            remove->setVisible(canRemove);
            remove->setEnabled(canRemove);
        }
    }
    if (addRecoveryButton_ != nullptr)
        addRecoveryButton_->setEnabled(recoveryFields_.size() < kMaximumRecoveryFields);
}

void DesktopWindow::clearRecoveryFields() {
    if (recoveryFieldsLayout_ == nullptr)
        return;
    clearingRecoveryFields_ = true;
    while (recoveryFields_.size() > 2) {
        ExactTextEdit *editor = recoveryFields_.takeLast();
        delete editor->parentWidget();
    }
    for (ExactTextEdit *editor : std::as_const(recoveryFields_))
        editor->clearExact();
    clearingRecoveryFields_ = false;
    renumberRecoveryFields();
}

void DesktopWindow::clearRecoveredDisplay() {
#ifdef Q_OS_WIN
    recoveredDisplay_->clearExact();
#else
    recoveredDisplay_->clear();
#endif
}

void DesktopWindow::recoverySharesChanged(ExactTextEdit::Change change) {
    recoveryProtected_ = false;
    recoveryInputChanged(change);
}

void DesktopWindow::recoveryInputChanged(ExactTextEdit::Change change) {
    if (clearingRecoveryFields_)
        return;
    clearPendingExport();
    nextGeneration();
    recoverySyncTimer_->start(change == ExactTextEdit::Change::Typing ? 250 : 0);
    if (!recoveryResult_->isHidden()) {
        copyRecovered_->resetFeedback();
        recoveryResult_->hide();
        clearRecoveredDisplay();
    }
    recoverButton_->setEnabled(false);
    pending_ = Pending::Inspect;
    recoveryStatus_->clear();
    recoveryDetectedFormat_->clear();
    refreshFileActions();
}

void DesktopWindow::synchronizeRecoveryFields() {
    // Leave newer edits in the editors until the worker releases the previous batch.
    if (inFlightInspectionGeneration_ != 0)
        return;
    if (recoveryProtected_) {
        inFlightInspectionGeneration_ = generation_;
        setBusy(true);
        emit requestRefreshProtectedInspection(generation_);
        return;
    }
    qsizetype aggregateBytes = 0;
    int nonempty = 0;
    for (const ExactTextEdit *editor : std::as_const(recoveryFields_)) {
        const qsizetype fieldBytes = editor->exactUtf8Size();
        if (fieldBytes == 0)
            continue;
        if (aggregateBytes > retainedRecoveryLimit_ - fieldBytes) {
            pending_ = Pending::InspectReset;
            setBusy(true);
            recoveryStatus_->setText(QStringLiteral("Retained Recovery share input would exceed 160 MiB."));
            emit requestReset(generation_);
            return;
        }
        aggregateBytes += fieldBytes;
        ++nonempty;
    }

    if (!allocationPolicy_->allow(DesktopAllocationBoundary::RecoveryTransport)) {
        pending_ = Pending::None;
        setBusy(false);
        recoveryStatus_->setText(QStringLiteral("Operation could not reserve memory."));
        return;
    }
    QList<SecureByteBuffer> inputs;
    inputs.reserve(nonempty);
    for (ExactTextEdit *editor : std::as_const(recoveryFields_)) {
        if (editor->exactUtf8Size() > 0)
            inputs.append(SecureByteBuffer::take(editor->exactUtf8()));
    }
    inFlightInspectionGeneration_ = generation_;
    pending_ = Pending::Inspect;
    setBusy(true);
    emit requestReplaceRecovery(generation_, std::move(inputs),
                                recoveryEncoding_->encoding());
}

void DesktopWindow::recover() {
    if (!allocationPolicy_->allow(DesktopAllocationBoundary::EditorUtf8)) {
        setBusy(false);
        recoveryStatus_->setText(QStringLiteral("Operation could not reserve memory."));
        return;
    }
    QByteArray passphraseBytes = recoveryPassphrase_->exactUtf8();
    if (recoveryProtected_ && passphraseBytes.isEmpty()) {
        recoveryStatus_->setText(QStringLiteral("Enter the passphrase required by these Recovery shares."));
        passphraseBytes.fill(0);
        return;
    }
    if (passphraseBytes.size() > kMaximumPassphraseBytes) {
        recoveryStatus_->setText(QStringLiteral("Passphrase cannot exceed the 1 MiB UTF-8 limit."));
        passphraseBytes.fill(0);
        return;
    }
    SecureByteBuffer passphrase = SecureByteBuffer::take(std::move(passphraseBytes));
    passphraseBytes.fill(0);
    copyRecovered_->resetFeedback();
    recoveryResult_->hide();
    clearRecoveredDisplay();
    pending_ = Pending::Recover;
    setBusy(true);
    recoveryStatus_->clear();
    QTimer::singleShot(300, this, [this, generation = generation_] {
        if (generation == generation_ && pending_ == Pending::Recover)
            recoveryStatus_->setText(QStringLiteral("Recovering secret…"));
    });
    emit requestRecover(generation_, std::move(passphrase));
}

void DesktopWindow::operationFinished(quint64 generation, int status, quint8 threshold,
                                      quint16 shareCount, quint16 suppliedCount,
                                      quint16 batchCount, int encoding, bool protectedInput,
                                      bool ready) {
    const auto refresh = qScopeGuard([this] { refreshFileActions(); });
    if (generation == inFlightInspectionGeneration_) {
        inFlightInspectionGeneration_ = 0;
        if (generation != generation_ && pending_ == Pending::Inspect
            && !recoverySyncTimer_->isActive())
            recoverySyncTimer_->start(0);
    }
    if (generation != generation_) {
        if (pending_ == Pending::Reset)
            queueCurrentReset();
        return;
    }
    setBusy(false);
    if (pending_ == Pending::Reset || pending_ == Pending::InspectReset) {
        pending_ = Pending::None;
        return;
    }
    if (pending_ == Pending::Create) {
        if (status == statusCode(Status::Ok)) {
            showCreated(shareCount);
            return;
        }
        createStatus_->setText(statusText(status));
    } else if (pending_ == Pending::Inspect) {
        Q_UNUSED(batchCount);
        const bool validInspection = status == statusCode(Status::Ok)
                                     || status == statusCode(Status::NotEnoughShares)
                                     || status == statusCode(Status::PassphraseRequired);
        recoveryProtected_ = status == statusCode(Status::PassphraseRequired) && protectedInput;
        if (validInspection) {
            recoveryPassphrasePanel_->setVisible(protectedInput);
            if (!protectedInput && recoveryPassphrase_->exactUtf8Size() != 0) {
                const QSignalBlocker blocker(recoveryPassphrase_);
                recoveryPassphrase_->clearExact();
            }
        }
        if (validInspection && encoding != 0 && recoveryEncoding_->encoding() == 0)
            recoveryDetectedFormat_->setText(QStringLiteral("Detected: %1").arg(encodingName(encoding)));
        if (validInspection && recoveryFields_.size() < threshold) {
            // Empty placeholders do not change the worker's inspected set.
            clearingRecoveryFields_ = true;
            while (recoveryFields_.size() < threshold)
                addRecoveryField();
            clearingRecoveryFields_ = false;
            renumberRecoveryFields();
        }
        const bool protectedReady = recoveryProtected_ && suppliedCount >= threshold
                                    && recoveryPassphrase_->exactUtf8Size() != 0;
        setRecoveryStatus(status, threshold, suppliedCount, ready || protectedReady);
    }
    pending_ = Pending::None;
}

void DesktopWindow::bytesFinished(quint64 generation, int status, SecureByteBuffer bytes, int purpose,
                                  quint16 index, bool asciiValidated) {
    if (generation != generation_)
        return;
    if (purpose == kShareDisplayPurpose) {
        if (status != statusCode(Status::Ok)) {
            failGeneratedPresentation(statusText(status));
            return;
        }
        if (!asciiValidated) {
            failGeneratedPresentation(QStringLiteral("Recovery share encoding was not ASCII."));
            return;
        }
        if (index != nextGeneratedShare_
            || index >= static_cast<quint16>(generatedShareDisplays_.size())) {
            failGeneratedPresentation(QStringLiteral("Recovery shares could not be displayed safely."));
            return;
        }
        const qsizetype remaining = kMaximumGeneratedPresentationBytes
                                    - retainedGeneratedPresentationBytes_;
        if (bytes.size() > remaining / kGeneratedPresentationExpansion) {
            finishLazyGeneratedPresentation();
            return;
        }
        if (!allocationPolicy_->allow(DesktopAllocationBoundary::GeneratedPresentation)) {
            failGeneratedPresentation(QStringLiteral("Operation could not reserve memory."));
            return;
        }
        retainedGeneratedPresentationBytes_ += bytes.size() * kGeneratedPresentationExpansion;
        auto *display = generatedShareDisplays_.at(index);
        display->setLineWrapMode(bytes.size() <= kMaximumWrappedShareBytes
                                     ? QPlainTextEdit::WidgetWidth : QPlainTextEdit::NoWrap);
        display->setPlainText(QString::fromUtf8(bytes.data(), bytes.size()));
        ++nextGeneratedShare_;
        requestNextGeneratedShare();
        return;
    }

    const Pending expected = purpose == kShareClipboardPurpose   ? Pending::CopyShare
                             : purpose == kShareSavePurpose      ? Pending::SaveShare
                             : purpose == kRecoveredDisplayPurpose ? Pending::Recover
                             : purpose == kRecoveredClipboardPurpose ? Pending::CopyRecovered
                             : purpose == kRecoveredSavePurpose  ? Pending::SaveRecovered
                                                                 : Pending::None;
    if (expected == Pending::None || pending_ != expected
        || ((purpose == kShareClipboardPurpose || purpose == kShareSavePurpose)
            && index != pendingShareIndex_))
        return;

    const auto refresh = qScopeGuard([this] { refreshFileActions(); });
    setBusy(false);
    if (status != statusCode(Status::Ok)) {
        if (purpose == kShareClipboardPurpose || purpose == kShareSavePurpose) {
            generatedShareStatuses_.at(index)->setText(statusText(status));
        } else {
            recoveryStatus_->setText(statusText(status));
            recoverButton_->setEnabled(purpose == kRecoveredDisplayPurpose);
        }
        clearPendingExport();
        pending_ = Pending::None;
        return;
    }
    if (purpose == kShareClipboardPurpose) {
        bool copied = false;
        const bool clipboardAllowed =
            allocationPolicy_->allow(DesktopAllocationBoundary::ClipboardHandoff);
        if (!clipboardAllowed) {
            generatedShareStatuses_.at(index)->setText(QStringLiteral("Operation could not reserve memory."));
        } else if (!asciiValidated) {
            generatedShareStatuses_.at(index)->setText(QStringLiteral("Recovery share encoding was not ASCII."));
        } else {
            QElapsedTimer clipboardTimer;
            clipboardTimer.start();
            copied = writeClipboardUtf8(bytes.view());
            emit clipboardWriteObserved(clipboardTimer.elapsed());
            if (generation != generation_ || pending_ != Pending::CopyShare)
                return;
            if (copied) {
                generatedShareCopyButtons_.at(index)->acknowledge(
                    QStringLiteral("Share %1 copied").arg(index + 1));
            } else {
                generatedShareStatuses_.at(index)->setText(QStringLiteral("Share could not be copied."));
            }
        }
        if (copied && lazyGeneratedPresentation_) {
            releaseRevealedGeneratedShare();
            QPlainTextEdit *placeholder = generatedShareDisplays_.at(index);
            auto *viewer = new SegmentedShareView(allocationPolicy_);
            viewer->setObjectName(placeholder->objectName());
            viewer->setAccessibleName(placeholder->accessibleName());
            viewer->setFixedHeight(72);
            connect(viewer, &SegmentedShareView::copyRequested, this,
                    [this, viewer](quint64 generation, quint16 index) {
                        if (generation == generation_ && viewer == revealedGeneratedShare_
                            && index < static_cast<quint16>(generatedShareCopyButtons_.size()))
                            generatedShareCopyButtons_.at(index)->click();
                    });
            connect(viewer, &SegmentedShareView::copyFailed, this, [this, viewer, index] {
                if (viewer == revealedGeneratedShare_)
                    generatedShareStatuses_.at(index)->setText(QStringLiteral("Selection could not be copied."));
            });
            connect(viewer, &SegmentedShareView::allocationFailed, this, [this, viewer, index] {
                if (viewer == revealedGeneratedShare_)
                    generatedShareStatuses_.at(index)->setText(QStringLiteral("Operation could not reserve memory."));
            });
            if (!viewer->setShare(generation, index, std::move(bytes), true)) {
                viewer->deleteLater();
                failGeneratedPresentation(QStringLiteral("Recovery share could not be revealed."));
                return;
            }
            placeholder->parentWidget()->layout()->replaceWidget(placeholder, viewer);
            generatedShareDisplays_[index] = nullptr;
            placeholder->deleteLater();
            revealedGeneratedShare_ = viewer;
            revealedGeneratedShareIndex_ = index;
            retainedGeneratedPresentationBytes_ = viewer->byteSize();
        }
    } else if (purpose == kShareSavePurpose) {
        const FileIo::Status result = fileIo_->writeDirect(pendingDestination_, bytes);
        generatedShareStatuses_.at(index)->setText(saveStatus(result));
    } else if (purpose == kRecoveredDisplayPurpose) {
        if (!allocationPolicy_->allow(DesktopAllocationBoundary::RecoveredPresentation)) {
            recoveryResult_->hide();
            clearRecoveredDisplay();
            recoverButton_->setEnabled(true);
            recoveryStatus_->setText(QStringLiteral("Operation could not reserve memory."));
            clearPendingExport();
            pending_ = Pending::None;
            return;
        }
#ifdef Q_OS_WIN
        const bool validUtf8 = bytes.view().isValidUtf8()
                               && recoveredDisplay_->setExactUtf8(bytes.view(), true);
#else
        const bool validUtf8 = bytes.view().isValidUtf8();
#endif
        recoveredDisplay_->setVisible(validUtf8);
        copyRecovered_->setVisible(validUtf8);
#ifndef Q_OS_WIN
        if (validUtf8)
            recoveredDisplay_->setPlainText(QString::fromUtf8(bytes.view()));
#endif
        if (!validUtf8)
            clearRecoveredDisplay();
        saveRecovered_->show();
        recoveryResult_->show();
        revealAfterLayout(recoveryResult_);
        copyRecovered_->setEnabled(validUtf8);
        saveRecovered_->setEnabled(true);
        recoverButton_->setEnabled(true);
        recoveryStatus_->setText(validUtf8 ? QString()
                                           : QStringLiteral("Recovered binary Secret. Save exact bytes."));
    } else if (purpose == kRecoveredClipboardPurpose) {
        if (!allocationPolicy_->allow(DesktopAllocationBoundary::ClipboardHandoff))
            recoveryStatus_->setText(QStringLiteral("Operation could not reserve memory."));
        else if (writeClipboardUtf8(bytes.view())) {
            if (generation != generation_ || pending_ != Pending::CopyRecovered)
                return;
            recoveryStatus_->clear();
#ifdef Q_OS_WIN
            if (bytes.view().contains('\0'))
                recoveryStatus_->setText(QStringLiteral("Contains NUL. Paste in Safeparts or use Save for other apps."));
#endif
            copyRecovered_->acknowledge(QStringLiteral("Recovered secret copied"));
        } else {
            recoveryStatus_->setText(QStringLiteral("Recovered secret could not be copied."));
        }
    } else if (purpose == kRecoveredSavePurpose) {
        const FileIo::Status result = fileIo_->writeDirect(pendingDestination_, bytes);
        recoveryStatus_->setText(saveStatus(result));
    }
    clearPendingExport();
    pending_ = Pending::None;
}

void DesktopWindow::closeEvent(QCloseEvent *event) {
    ++generation_;
    pending_ = Pending::None;
    clearVisibleState();
    refreshFileActions();
    event->accept();
}

void DesktopWindow::clearVisibleState() {
    if (recoverySyncTimer_ != nullptr)
        recoverySyncTimer_->stop();
    if (secretInput_ != nullptr)
        secretInput_->clearExact();
    secretFileBytes_ = {};
    usesSecretFile_ = false;
    clearPendingExport();
    if (secretFileMetadata_ != nullptr) {
        secretFileMetadata_->clear();
        secretFileMetadata_->hide();
        secretInput_->show();
        chooseSecretFileButton_->setText(QStringLiteral("Choose file…"));
        useTextSecretButton_->hide();
    }
    if (threshold_ != nullptr)
        threshold_->setValue(2);
    if (shareCount_ != nullptr)
        shareCount_->setValue(3);
    if (protectWithPassphrase_ != nullptr) {
        protectWithPassphrase_->setChecked(false);
        createPassphrase_->clearExact();
        confirmPassphrase_->clearExact();
    }
    createEncoding_->reset();
    clearGeneratedPresentation();
    if (createdResult_ != nullptr)
        createdResult_->hide();
    createStatus_->clear();
    clearRecoveryFields();
    recoveryEncoding_->reset();
    recoveryDetectedFormat_->clear();
    for (auto *area : pages_->findChildren<QScrollArea *>())
        area->verticalScrollBar()->setValue(0);
    recoveryProtected_ = false;
    if (recoveryPassphrase_ != nullptr) {
        const QSignalBlocker blocker(recoveryPassphrase_);
        recoveryPassphrase_->clearExact();
    }
    if (recoveryPassphrasePanel_ != nullptr)
        recoveryPassphrasePanel_->hide();
    if (recoveryStatus_ != nullptr)
        recoveryStatus_->clear();
    if (recoverButton_ != nullptr)
        recoverButton_->setEnabled(false);
    if (recoveryResult_ != nullptr)
        recoveryResult_->hide();
    if (recoveredDisplay_ != nullptr) {
        clearRecoveredDisplay();
        recoveredDisplay_->show();
    }
    if (copyRecovered_ != nullptr) {
        copyRecovered_->resetFeedback();
        copyRecovered_->show();
    }
}

void DesktopWindow::createInputChanged() {
    clearPendingExport();
    const bool invalidatesCreatedShares = createdResult_ != nullptr && !createdResult_->isHidden();
    nextGeneration();
    if (invalidatesCreatedShares) {
        clearGeneratedPresentation();
        createdResult_->hide();
    }
    createStatus_->clear();
    if (pending_ == Pending::Create || invalidatesCreatedShares) {
        pending_ = Pending::Reset;
        setBusy(true);
        queueCurrentReset();
    } else {
        refreshFileActions();
    }
}

void DesktopWindow::queueCurrentReset() {
    if (resetRequested_ && requestedResetGeneration_ == generation_)
        return;
    resetRequested_ = true;
    requestedResetGeneration_ = generation_;
    emit requestReset(generation_);
}

void DesktopWindow::revealAfterLayout(QWidget *target) {
    QTimer::singleShot(0, target, [this, target, generation = generation_] {
        if (generation != generation_ || !target->isVisible())
            return;
        if (target == createdResult_ || target == recoveryResult_) {
            if (target->isAncestorOf(focusWidget()))
                return;
            if (qobject_cast<ExactTextEdit *>(focusWidget()))
                target->setFocus(Qt::OtherFocusReason);
        }
        auto *page = qobject_cast<QScrollArea *>(pages_->currentWidget());
        if (target == createdResult_)
            page->verticalScrollBar()->setValue(target->mapTo(page->widget(), QPoint()).y());
        else
            page->ensureWidgetVisible(target, 0, 24);
    });
}

void DesktopWindow::showCreated(quint16 shareCount) {
    clearGeneratedPresentation();
    generatedShareDisplays_.clear();
    generatedShareCopyButtons_.clear();
    generatedShareSaveButtons_.clear();
    generatedShareStatuses_.clear();
    if (QLayout *oldRows = createdRows_->layout(); oldRows != nullptr) {
        while (QLayoutItem *item = oldRows->takeAt(0)) {
            delete item->widget();
            delete item;
        }
        delete oldRows;
    }
    auto *rows = new QVBoxLayout(createdRows_);
    rows->setContentsMargins(20, 6, 20, 6);
    rows->setSpacing(0);
    rows->setSizeConstraint(QLayout::SetMinimumSize);
    for (quint16 index = 0; index < shareCount; ++index) {
        if (index > 0) {
            auto *separator = new QFrame;
            separator->setObjectName(QStringLiteral("shareSeparator"));
            separator->setFrameShape(QFrame::HLine);
            separator->setFrameShadow(QFrame::Plain);
            QColor line = separator->palette().color(QPalette::WindowText);
            line.setAlphaF(0.10);
            QPalette separatorPalette = separator->palette();
            separatorPalette.setColor(QPalette::WindowText, line);
            separator->setPalette(separatorPalette);
            rows->addWidget(separator);
        }
        auto *row = new QWidget;
        auto *rowLayout = new QVBoxLayout(row);
        rowLayout->setContentsMargins(0, 6, 0, 9);
        rowLayout->setSpacing(4);
        auto *rowHeader = new QHBoxLayout;
        auto *number = label(QStringLiteral("Share %1").arg(index + 1));
        QFont numberFont = number->font();
        numberFont.setWeight(QFont::DemiBold);
        number->setFont(numberFont);
        rowHeader->addWidget(number);
        rowHeader->addStretch();
        rowLayout->addLayout(rowHeader);

        auto *share = new QPlainTextEdit;
        share->setObjectName(QStringLiteral("generatedShare%1").arg(index + 1));
        share->setAccessibleName(QStringLiteral("Recovery share %1").arg(index + 1));
        share->setPlaceholderText(QStringLiteral("Loading…"));
        share->setReadOnly(true);
        share->setUndoRedoEnabled(false);
        share->setTextInteractionFlags(Qt::TextSelectableByKeyboard | Qt::TextSelectableByMouse);
        configureEditor(share, 60);
        generatedShareDisplays_.append(share);
        rowLayout->addWidget(share, 1);

        auto *status = label({}, true);
        status->setObjectName(QStringLiteral("shareExportStatus%1").arg(index + 1));
        generatedShareStatuses_.append(status);
        rowHeader->addWidget(status);
        auto *copy = new CopyButton(QStringLiteral("Copy Recovery share %1").arg(index + 1));
        copy->setObjectName(QStringLiteral("copyShare%1").arg(index + 1));
        copy->setEnabled(false);
        connect(copy, &QPushButton::clicked, this, [this, index] {
            if (pending_ != Pending::None)
                return;
            generatedShareStatuses_.at(index)->clear();
            pending_ = Pending::CopyShare;
            pendingShareIndex_ = index;
            setBusy(true);
            emit requestEncodeShare(generation_, index, kShareClipboardPurpose);
        });
        generatedShareCopyButtons_.append(copy);
        rowHeader->addWidget(copy);
        auto *save = new QPushButton(QStringLiteral("Save…"));
        save->setObjectName(QStringLiteral("saveShare%1").arg(index + 1));
        save->setEnabled(false);
        connect(save, &QPushButton::clicked, this, [this, index] {
            if (pending_ != Pending::None)
                return;
            const quint64 generation = generation_;
            const QString destination = saveFileDialog_();
            if (generation != generation_ || pending_ != Pending::None)
                return;
            if (destination.isEmpty()) {
                generatedShareStatuses_.at(index)->setText(QStringLiteral("Save canceled."));
                return;
            }
            // A confirmed overwrite can invalidate any previous success, even if the write fails.
            for (auto *status : std::as_const(generatedShareStatuses_)) {
                if (status == generatedShareStatuses_.at(index)
                    || status->text() == saveStatus(FileIo::Status::Ok))
                    status->clear();
            }
            pendingDestination_ = destination;
            pending_ = Pending::SaveShare;
            pendingShareIndex_ = index;
            setBusy(true);
            emit requestEncodeShare(generation_, index, kShareSavePurpose);
        });
        generatedShareSaveButtons_.append(save);
        rowHeader->addWidget(save);
        rows->addWidget(row);
    }
    createdRows_->show();
    createdResult_->show();
    createdResult_->updateGeometry();
    revealAfterLayout(createdResult_);
    const qsizetype secretBytes = usesSecretFile_ ? secretFileBytes_.size()
                                                   : secretInput_->exactUtf8Size();
    const qsizetype shareCountSize = qsizetype(shareCount);
    const bool presentationEstimateOverflows =
        shareCountSize > 0
        && secretBytes > std::numeric_limits<qsizetype>::max() / shareCountSize
                              / kGeneratedWorstCasePerPacketByte;
    const qsizetype worstCasePresentation = presentationEstimateOverflows
                                                ? std::numeric_limits<qsizetype>::max()
                                                : secretBytes * shareCountSize
                                                      * kGeneratedWorstCasePerPacketByte;
    if (worstCasePresentation > kMaximumGeneratedPresentationBytes) {
        finishLazyGeneratedPresentation();
        return;
    }
    pending_ = Pending::PreviewShares;
    setBusy(true);
    requestNextGeneratedShare();
}

void DesktopWindow::requestNextGeneratedShare() {
    if (pending_ != Pending::PreviewShares)
        return;
    if (nextGeneratedShare_ >= static_cast<quint16>(generatedShareDisplays_.size())) {
        pending_ = Pending::None;
        setBusy(false);
        createStatus_->clear();
        return;
    }
    emit requestEncodeShare(generation_, nextGeneratedShare_, kShareDisplayPurpose);
}

void DesktopWindow::clearGeneratedPresentation() {
    releaseRevealedGeneratedShare();
    for (QPlainTextEdit *display : std::as_const(generatedShareDisplays_))
        display->clear();
    for (CopyButton *copy : std::as_const(generatedShareCopyButtons_)) {
        copy->resetFeedback();
        copy->setEnabled(false);
    }
    for (QPushButton *save : std::as_const(generatedShareSaveButtons_))
        save->setEnabled(false);
    for (QLabel *status : std::as_const(generatedShareStatuses_))
        status->clear();
    nextGeneratedShare_ = 0;
    retainedGeneratedPresentationBytes_ = 0;
    lazyGeneratedPresentation_ = false;
}

void DesktopWindow::releaseRevealedGeneratedShare() {
    if (revealedGeneratedShare_ == nullptr) {
        revealedGeneratedShareIndex_ = -1;
        return;
    }
    const int index = revealedGeneratedShareIndex_;
    SegmentedShareView *previous = revealedGeneratedShare_;
    previous->clearSensitive();
    auto *replacement = new QPlainTextEdit;
    replacement->setObjectName(previous->objectName());
    replacement->setAccessibleName(previous->accessibleName());
    replacement->setPlaceholderText(QStringLiteral("Copy to reveal this Recovery share."));
    replacement->setReadOnly(true);
    replacement->setUndoRedoEnabled(false);
    replacement->setTextInteractionFlags(Qt::TextSelectableByKeyboard | Qt::TextSelectableByMouse);
    replacement->setFixedHeight(72);
    configureEditor(replacement);
    previous->parentWidget()->layout()->replaceWidget(previous, replacement);
    if (index >= 0 && index < generatedShareDisplays_.size())
        generatedShareDisplays_[index] = replacement;
    revealedGeneratedShare_ = nullptr;
    revealedGeneratedShareIndex_ = -1;
    previous->deleteLater();
}

void DesktopWindow::finishLazyGeneratedPresentation() {
    for (QPlainTextEdit *display : std::as_const(generatedShareDisplays_)) {
        display->clear();
        display->setFixedHeight(72);
        display->setPlaceholderText(QStringLiteral("Copy to reveal this Recovery share."));
    }
    retainedGeneratedPresentationBytes_ = 0;
    lazyGeneratedPresentation_ = true;
    nextGeneratedShare_ = static_cast<quint16>(generatedShareDisplays_.size());
    pending_ = Pending::None;
    setBusy(false);
    createStatus_->setText(
        QStringLiteral("Copy any share to reveal it. Only the last copy stays visible."));
}

void DesktopWindow::failGeneratedPresentation(const QString &message) {
    clearGeneratedPresentation();
    if (createdResult_ != nullptr)
        createdResult_->hide();
    pending_ = Pending::None;
    setBusy(false);
    createStatus_->setText(message);
}

void DesktopWindow::setBusy(bool busy) {
    if (createButton_ != nullptr)
        createButton_->setEnabled(!busy);
    const bool generatedSharesReady = !busy && createdResult_ != nullptr
                                      && !createdResult_->isHidden()
                                      && nextGeneratedShare_
                                             == static_cast<quint16>(generatedShareDisplays_.size());
    for (QPushButton *copy : std::as_const(generatedShareCopyButtons_))
        copy->setEnabled(generatedSharesReady);
    for (QPushButton *save : std::as_const(generatedShareSaveButtons_))
        save->setEnabled(generatedSharesReady);
    if (addRecoveryButton_ != nullptr)
        addRecoveryButton_->setEnabled(!busy && recoveryFields_.size() < kMaximumRecoveryFields);
    for (ExactTextEdit *editor : std::as_const(recoveryFields_)) {
        QWidget *container = editor->parentWidget();
        if (auto *remove = container->findChild<QPushButton *>(); remove != nullptr)
            remove->setEnabled(!busy && recoveryFields_.size() > 2);
    }
    if (recoverButton_ != nullptr && busy)
        recoverButton_->setEnabled(false);
    const bool recoveredReady = !busy && recoveryResult_ != nullptr
                                && !recoveryResult_->isHidden();
    if (copyRecovered_ != nullptr)
        copyRecovered_->setEnabled(recoveredReady && !copyRecovered_->isHidden());
    if (saveRecovered_ != nullptr)
        saveRecovered_->setEnabled(recoveredReady);
    refreshFileActions();
}

void DesktopWindow::clearPendingExport() {
    pendingDestination_.clear();
    pendingShareIndex_ = 0;
    if (pending_ == Pending::CopyShare || pending_ == Pending::SaveShare
        || pending_ == Pending::CopyRecovered || pending_ == Pending::SaveRecovered)
        pending_ = Pending::None;
}

void DesktopWindow::setRecoveryStatus(int status, quint8 threshold, quint16 suppliedCount, bool ready) {
    recoverButton_->setEnabled(ready);
    if (suppliedCount > 0 && suppliedCount < threshold) {
        recoveryStatus_->setText(QStringLiteral("%1 of %2 shares. Add %3 more.")
                                     .arg(suppliedCount).arg(threshold).arg(threshold - suppliedCount));
    } else if (ready) {
        recoveryStatus_->setText(QStringLiteral("%1 supplied · %2 required").arg(suppliedCount).arg(threshold));
    } else if (status == statusCode(Status::NotEnoughShares)) {
        recoveryStatus_->clear();
    } else {
        recoveryStatus_->setText(statusText(status));
    }
}

QString DesktopWindow::statusText(int status) {
    if (status == statusCode(Status::EmptySecret))
        return QStringLiteral("Enter at least one UTF-8 byte. Whitespace is allowed.");
    if (status == statusCode(Status::InvalidThreshold))
        return QStringLiteral("You can’t require more shares than you create.");
    if (status == statusCode(Status::SecretTooLarge))
        return QStringLiteral("The secret exceeds the 1 MiB limit.");
    if (status == statusCode(Status::LogicalVolumeTooLarge))
        return QStringLiteral("Secret size × supplied or requested shares exceeds 16 MiB.");
    if (status == statusCode(Status::PasteTooLarge))
        return QStringLiteral("This paste exceeds the 16 MiB limit.");
    if (status == statusCode(Status::RetainedInputTooLarge))
        return QStringLiteral("Retained recovery input would exceed 160 MiB.");
    if (status == statusCode(Status::TokenLimit))
        return QStringLiteral("This paste contains too many words.");
    if (status == statusCode(Status::DuplicateShare))
        return QStringLiteral("Remove the duplicate recovery share.");
    if (status == statusCode(Status::MixedShareSet))
        return QStringLiteral("All recovery shares must come from one compatible set.");
    if (status == statusCode(Status::UnsupportedInput))
        return QStringLiteral("Choose one supported Share format.");
    if (status == statusCode(Status::PassphraseRequired))
        return QStringLiteral("Enter the passphrase required by these Recovery shares.");
    if (status == statusCode(Status::UnsupportedParameters))
        return QStringLiteral("These Recovery shares use unsupported protection parameters.");
    if (status == statusCode(Status::UnsupportedVersion))
        return QStringLiteral("This Recovery share packet version is not supported.");
    if (status == statusCode(Status::MixedEncoding))
        return QStringLiteral("Use one Share format for every Recovery share.");
    if (status == statusCode(Status::MixedVersion))
        return QStringLiteral("Recovery shares from different packet versions cannot be mixed.");
    if (status == statusCode(Status::MalformedInput))
        return QStringLiteral("A complete Recovery share could not be decoded in the selected format.");
    if (status == statusCode(Status::NotEnoughShares))
        return QStringLiteral("Add enough distinct recovery shares.");
    if (status == statusCode(Status::InvalidUtf8))
        return QStringLiteral("Input or recovered output is not valid UTF-8.");
    if (status == statusCode(Status::IntegrityFailure))
        return QStringLiteral("The passphrase may be incorrect or the Recovery shares may be damaged. No output was shown.");
    if (status == statusCode(Status::PassphraseTooLarge))
        return QStringLiteral("Passphrase cannot exceed the 1 MiB UTF-8 limit.");
    if (status == statusCode(Status::InternalPanic))
        return QStringLiteral("Processing stopped safely. Start over before retrying.");
    return QStringLiteral("The operation could not be completed.");
}

quint64 DesktopWindow::nextGeneration() {
    return ++generation_;
}
