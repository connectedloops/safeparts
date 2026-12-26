#include "desktop_window.h"

#include "clipboard.h"
#include "desktop_style.h"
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
#include <QWindow>
#include <QMenuBar>
#include <QMenu>
#include <QKeyEvent>
#include <QLabel>
#include <QLineEdit>
#include <QMessageBox>
#include <QMetaObject>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QScreen>
#include <QStyle>
#include <QTextDocument>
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

using DesktopStyle::Symbol;
using DesktopStyle::symbol;

#ifdef Q_OS_MACOS
void configureMacWindowChrome(WId windowId);
#endif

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
constexpr qsizetype kMaximumShareVolumeBytes = 16 * 1'048'576;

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
        setProperty("primary", true);
        setFont(DesktopStyle::font(14, QFont::DemiBold));
        setFixedSize(std::max(132, contentWidth() + 36), 38);
    }
protected:
    void paintEvent(QPaintEvent *event) override {
        QPushButton::paintEvent(event);
        QPainter p(this);
        QColor color = isEnabled() ? DesktopStyle::onAccent() : DesktopStyle::muted();
        p.setPen(color);
        const int left = (width() - contentWidth()) / 2;
        p.drawText(rect().adjusted(left, 0, 0, 0), Qt::AlignVCenter | Qt::AlignLeft, text());
        color.setAlphaF(0.8);
        p.setPen(color);
        p.setFont(DesktopStyle::font(13, QFont::Medium));
        p.drawText(rect().adjusted(0, 0, -left, 0), Qt::AlignVCenter | Qt::AlignRight, shortcut_);
    }
    void initStyleOption(QStyleOptionButton *option) const override {
        QPushButton::initStyleOption(option);
        option->text.clear();
    }
    void keyPressEvent(QKeyEvent *event) override {
        if (event->key() != Qt::Key_Return && event->key() != Qt::Key_Enter)
            QPushButton::keyPressEvent(event);
    }
private:
    int contentWidth() const {
        return fontMetrics().horizontalAdvance(text()) + 14
               + QFontMetrics(DesktopStyle::font(13, QFont::Medium)).horizontalAdvance(shortcut_);
    }
#ifdef Q_OS_MACOS
    const QString shortcut_ = QStringLiteral("⌘↩");
#else
    const QString shortcut_ = QStringLiteral("Ctrl+Enter");
#endif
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

class Toolbar final : public QFrame {
protected:
    void mousePressEvent(QMouseEvent *event) override {
        if (event->button() == Qt::LeftButton && !childAt(event->position().toPoint())
            && window()->windowHandle() && window()->windowHandle()->startSystemMove()) {
            event->accept();
            return;
        }
        QFrame::mousePressEvent(event);
    }
};

class ProtectionSwitch final : public QCheckBox {
public:
    ProtectionSwitch() : QCheckBox(QStringLiteral("Protect with passphrase")) {
        setFont(DesktopStyle::font(13, QFont::Medium));
        setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
        setFocusPolicy(Qt::TabFocus);
        setAttribute(Qt::WA_MacShowFocusRect, false);
    }
protected:
    bool hitButton(const QPoint &pos) const override { return trackShape().contains(pos); }
    void mousePressEvent(QMouseEvent *event) override {
        QCheckBox::mousePressEvent(event);
        if (event->isAccepted())
            setFocus(Qt::MouseFocusReason);
    }
    void paintEvent(QPaintEvent *) override {
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing);
        DesktopStyle::icon(Symbol::Lock, DesktopStyle::muted()).paint(&p, 18, (height() - 18) / 2, 18, 18);
        p.setPen(palette().color(QPalette::WindowText));
        p.drawText(rect().adjusted(44, 0, -60, 0), Qt::AlignLeft | Qt::AlignVCenter, text());
        const auto shape = trackShape();
        const auto track = shape.boundingRect();
        const bool dark = DesktopStyle::dark();
        if (hasFocus()) {
            p.setPen(QPen(DesktopStyle::accent(), 2));
            p.drawRoundedRect(track.adjusted(-3, -3, 3, 3), 14, 14);
        }
        p.setPen(Qt::NoPen);
        p.setBrush(isChecked() ? QColor(dark ? 0x159a86 : 0x008670) : QColor(dark ? 0x737779 : 0xc5c9cb));
        p.drawPath(shape);
        p.setBrush(Qt::white);
        p.drawEllipse(track.topLeft() + QPointF(isChecked() ? 25 : 11, 11), 9, 9);
    }
private:
    QPainterPath trackShape() const {
        QPainterPath shape;
        shape.addRoundedRect(width() - 54, (height() - 22) / 2, 36, 22, 11, 11);
        return shape;
    }
};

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
        setFixedSize(232, 36);
        setAttribute(Qt::WA_MacShowFocusRect, false);
    }

protected:
    void focusInEvent(QFocusEvent *event) override {
        if (event->reason() != Qt::ActiveWindowFocusReason)
            keyboardFocus_ = event->reason() != Qt::MouseFocusReason;
        QTabBar::focusInEvent(event);
    }

    void paintEvent(QPaintEvent *) override {
        QPainter painter(this);
        painter.setRenderHint(QPainter::Antialiasing);
        painter.setPen(QPen(QColor(0, 0, 0, 9), 1));
        painter.setBrush(DesktopStyle::dark() ? QColor(0, 0, 0, 59) : QColor(25, 39, 53, 20));
        painter.drawRoundedRect(QRectF(rect()).adjusted(0.5, 0.5, -0.5, -0.5), 18, 18);
        for (int i = 0; i < count(); ++i) {
            const bool active = i == currentIndex();
            const QRect tab(3 + i * 113, 3, 113, 30);
            if (active) {
                painter.setPen(Qt::NoPen);
                painter.setBrush(QColor(0, 0, 0, 20));
                painter.drawRoundedRect(tab.translated(0, 1), 15, 15);
                painter.setBrush(DesktopStyle::accent());
                painter.drawRoundedRect(tab, 15, 15);
            }
            const auto color = active ? DesktopStyle::onAccent() : DesktopStyle::muted();
            painter.setFont(DesktopStyle::font(13, active ? QFont::DemiBold : QFont::Medium));
            const int textWidth = painter.fontMetrics().horizontalAdvance(tabText(i));
            const int left = tab.x() + (tab.width() - textWidth - 22) / 2;
            DesktopStyle::icon(i ? Symbol::Combine : Symbol::Split, color).paint(&painter, left, 10, 16, 16);
            painter.setPen(color);
            painter.drawText(QRect(left + 22, 0, textWidth, height()), Qt::AlignCenter, tabText(i));
            if (active && hasFocus() && keyboardFocus_) {
                painter.setBrush(Qt::NoBrush);
                painter.setPen(QPen(color, 2));
                painter.drawRoundedRect(tab.adjusted(3, 3, -3, -3), 12, 12);
            }
        }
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
        keyboardFocus_ = false;
        update();
        setCurrentIndex(event->position().x() < width() / 2.0 ? 0 : 1);
        setFocus(Qt::MouseFocusReason);
        event->accept();
    }

    QSize tabSizeHint(int) const override { return QSize(116, 36); }
    void wheelEvent(QWheelEvent *event) override { event->ignore(); }
    void keyPressEvent(QKeyEvent *event) override {
        keyboardFocus_ = true;
        update();
        if (event->key() == Qt::Key_Left || event->key() == Qt::Key_Up || event->key() == Qt::Key_Home) {
            setCurrentIndex(0);
            event->accept();
            return;
        }
        if (event->key() == Qt::Key_Right || event->key() == Qt::Key_Down || event->key() == Qt::Key_End) {
            setCurrentIndex(1);
            event->accept();
            return;
        }
        QTabBar::keyPressEvent(event);
    }
private:
    bool keyboardFocus_ = false;
};

QLabel *label(const QString &text, bool secondary = false) {
    auto *widget = new QLabel(text);
    widget->setProperty("secondary", secondary);
    widget->setFont(DesktopStyle::font(13, secondary ? QFont::Normal : QFont::Medium));
    widget->setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Maximum);
    widget->setTextFormat(Qt::PlainText);
    widget->setWordWrap(true);
    return widget;
}

QLabel *heading(const QString &text, QWidget *result = nullptr) {
    auto *title = label(text);
    QFont font = DesktopStyle::font(21, QFont::Bold);
    font.setLetterSpacing(QFont::AbsoluteSpacing, -0.5);
    title->setFont(font);
    title->setWordWrap(false);
    if (result) {
        title->setFocusPolicy(Qt::ClickFocus);
        title->setProperty("result", true);
        result->setFocusProxy(title);
    }
    return title;
}

class Card final : public QFrame {
public:
    Card() { setProperty("paper", true); }
protected:
    void paintEvent(QPaintEvent *event) override {
        QFrame::paintEvent(event);
        auto *focus = QApplication::focusWidget();
        if (focus && focus->parentWidget() == this && qobject_cast<QAbstractScrollArea *>(focus)) {
            QPainter p(this);
            p.setRenderHint(QPainter::Antialiasing);
            p.setPen(QPen(DesktopStyle::accent(), 2));
            p.drawRoundedRect(rect().adjusted(1, 1, -1, -1), 14, 14);
        }
    }
};

class SymbolButton : public QPushButton {
public:
    SymbolButton(const QString &text, Symbol symbol, bool plain = false)
        : QPushButton(text), symbol_(symbol) {
        setFlat(plain);
        setAutoDefault(false);
        setFixedHeight(30);
        setFocusPolicy(Qt::StrongFocus);
        setFont(DesktopStyle::font(13, QFont::Medium));
        const int size = symbol == Symbol::Help ? 20 : 16;
        setIconSize(QSize(size, size));
        refresh();
    }
protected:
    void changeEvent(QEvent *event) override {
        QPushButton::changeEvent(event);
        if (event->type() == QEvent::PaletteChange)
            refresh();
    }
private:
    void refresh() {
        const bool tinted = symbol_ == Symbol::Folder || symbol_ == Symbol::Inputs
                            || (symbol_ == Symbol::Plus && !text().isEmpty());
        setIcon(DesktopStyle::icon(symbol_, tinted ? DesktopStyle::accent()
                                                  : palette().color(QPalette::Active, QPalette::ButtonText)));
    }
    Symbol symbol_;
};

QWidget *rule(bool vertical = false) {
    auto *line = new QFrame;
    line->setProperty("rule", true);
    if (vertical)
        line->setFixedWidth(1);
    else
        line->setFixedHeight(1);
    return line;
}

class StepButton final : public SymbolButton {
public:
    using SymbolButton::SymbolButton;
protected:
    // The stylesheet margin insets the highlight, not the click target.
    bool hitButton(const QPoint &pos) const override { return rect().contains(pos); }
};

QWidget *stepper(QSpinBox *input, QSpinBox *other) {
    auto *box = new QFrame;
    box->setFixedSize(134, 30);
    box->setProperty("stepper", true);
    auto *layout = new QHBoxLayout(box);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(0);
    for (bool increase : {false, true}) {
        auto *step = new StepButton({}, increase ? Symbol::Plus : Symbol::Minus, true);
        step->setProperty("step", true);
        step->setFixedSize(39, 28);
        step->setAutoRepeat(true);
        step->setObjectName(input->objectName() + (increase ? QStringLiteral("Plus") : QStringLiteral("Minus")));
        step->setAccessibleName((increase ? QStringLiteral("Increase ") : QStringLiteral("Decrease "))
                                + input->accessibleName().toLower());
        QObject::connect(step, &QPushButton::clicked, input, increase ? &QSpinBox::stepUp : &QSpinBox::stepDown);
        const auto updateButton = [input, step, increase] {
            step->setEnabled(increase ? input->value() < input->maximum() : input->value() > input->minimum());
        };
        QObject::connect(input, &QSpinBox::valueChanged, step, updateButton);
        QObject::connect(other, &QSpinBox::valueChanged, step, updateButton);
        updateButton();
        layout->addWidget(step);
        if (!increase) {
            auto *left = rule(true);
            auto *right = rule(true);
            left->setFixedHeight(20);
            right->setFixedHeight(20);
            layout->addWidget(left);
            layout->addWidget(input);
            layout->addWidget(right);
        }
    }
    return box;
}

void configureEditor(QPlainTextEdit *editor, int minimumHeight = 0) {
    QFont font = QFontDatabase::systemFont(QFontDatabase::FixedFont);
    font.setPixelSize(13);
    editor->setFont(font);
    if (!minimumHeight || editor->property("boxed").toBool())
        editor->document()->setDocumentMargin(0);
    editor->setTabStopDistance(4 * QFontMetricsF(font).horizontalAdvance(QLatin1Char(' ')));
    editor->setAttribute(Qt::WA_MacShowFocusRect, false);
    if (minimumHeight) {
        // Ignore the default tall text-edit hint when Qt computes the scrolling page height.
        editor->setMinimumHeight(minimumHeight);
        editor->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Ignored);
    }
    editor->setTabChangesFocus(true);
    editor->setFrameShape(QFrame::NoFrame);
    editor->setLineWrapMode(QPlainTextEdit::NoWrap);
}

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
} // namespace

class ShareStepper final : public QSpinBox {
public:
    ShareStepper(const QString &name, int initial) {
        setAccessibleName(name);
        setRange(1, 255);
        setValue(initial);
        setAlignment(Qt::AlignCenter);
        setButtonSymbols(QAbstractSpinBox::NoButtons);
        setFixedSize(50, 26);
        setFont(DesktopStyle::font(14, QFont::DemiBold));
        setFocusPolicy(Qt::StrongFocus);

        // textEdited precedes textChanged and selectionChanged. Only an erase or
        // replacement corrects a rejection, not more digits in the same entry.
        const auto rememberEdit = [this] {
            hadSelection_ = lineEdit()->hasSelectedText();
            previousLength_ = lineEdit()->text().size();
        };
        rememberEdit();
        connect(lineEdit(), &QLineEdit::inputRejected, this, [this] {
            rejected = true;
            rejectedKey_ = true;
        });
        connect(lineEdit(), &QLineEdit::selectionChanged, this, rememberEdit);
        connect(lineEdit(), &QLineEdit::textChanged, this, rememberEdit);
        connect(lineEdit(), &QLineEdit::textEdited, this, [this](const QString &text) {
            if (hadSelection_ || text.size() < previousLength_)
                rejected = false;
        });
    }
    bool rejected = false;
protected:
    void keyPressEvent(QKeyEvent *event) override {
        rejectedKey_ = false;
        QSpinBox::keyPressEvent(event);
        // Qt can restore the old selection after rejecting the first digit.
        if (rejectedKey_)
            lineEdit()->deselect();
    }
    void stepBy(int steps) override {
        if ((steps > 0 && value() < maximum()) || (steps < 0 && value() > minimum()))
            rejected = false;
        QSpinBox::stepBy(steps);
    }
    void wheelEvent(QWheelEvent *event) override { event->ignore(); }
private:
    bool rejectedKey_ = false;
    bool hadSelection_ = false;
    qsizetype previousLength_ = 0;
};

class EncodingButton final : public QPushButton {
public:
    EncodingButton(QLabel *label, bool allowAuto, const std::function<void()> &changed)
        : choices_(this) {
        label->setBuddy(this);
        setFocusPolicy(Qt::StrongFocus);
        setAutoDefault(false);
        setFixedSize(134, 30);
        setFont(DesktopStyle::font(13, QFont::Medium));
        setProperty("format", true);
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
        option->text.clear();
    }
    void paintEvent(QPaintEvent *event) override {
        QPushButton::paintEvent(event);
        QPainter p(this);
        const QColor textColor = palette().color(QPalette::ButtonText);
        p.setPen(textColor);
        p.drawText(rect().adjusted(12, 0, -26, 0), Qt::AlignLeft | Qt::AlignVCenter, text());
        DesktopStyle::icon(Symbol::Chevrons, textColor).paint(&p, 109, 7, 16, 16);
    }
private:
    QAction *initial_ = nullptr;
    QActionGroup choices_;
};

class CopyButton final : public QPushButton {
public:
    explicit CopyButton(const QString &name) {
        setText(QStringLiteral("Copy"));
        setFont(DesktopStyle::font(13, QFont::Medium));
        setIconSize(QSize(16, 16));
        setAccessibleName(name);
        setToolTip(name);
        setAutoDefault(false);
        setFlat(true);
        setFixedHeight(30);
        setFocusPolicy(Qt::StrongFocus);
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
        setIcon(feedback_.isActive() ? DesktopStyle::icon(Symbol::Check) : DesktopStyle::icon(Symbol::Copy, color));
    }
    QTimer feedback_;
};

namespace {
void colorStatus(QLabel *label, bool error) {
    if (label->property("error").toBool() != error) {
        label->setProperty("error", error);
        label->style()->unpolish(label);
        label->style()->polish(label);
    }
}
} // namespace

class ActionStatus final : public QLabel {
public:
    explicit ActionStatus(QWidget *hint) : hint_(hint) {
        setTextFormat(Qt::PlainText);
        setWordWrap(true);
        setProperty("secondary", true);
        setFont(DesktopStyle::font(13));
        hide();
    }
    void mirrorExports(QLabel *status) { exportStatus_ = status; }
    void clear() { setText({}, false); }
    void setText(const QString &text, bool error = true) {
        QLabel::setText(text);
        if (exportStatus_) {
            exportStatus_->setText(text);
            colorStatus(exportStatus_, error);
        }
        hint_->setVisible(text.isEmpty());
        setVisible(!text.isEmpty());
        colorStatus(this, error && !text.isEmpty());
    }
private:
    QWidget *hint_;
    QLabel *exportStatus_ = nullptr;
};

namespace {
// The input and result sections share a native scroll area. A zero-width strut
// gives each section a viewport floor without capping long share lists.
class Panel final : public QWidget {
public:
    Panel() {
        auto *outer = new QHBoxLayout(this);
        outer->setContentsMargins(0, 0, 0, 0);
        outer->setSpacing(0);
        strut = new QWidget;
        strut->setFixedWidth(0);
        outer->addWidget(strut);
        auto *layout = new QVBoxLayout;
        outer->addLayout(layout, 1);
        header = new QHBoxLayout;
        header->setSpacing(8);
        layout->addLayout(header);
        body = new QVBoxLayout;
        layout->addLayout(body, 1);
        layout_ = layout;
    }
    void showPassphraseFields(QWidget *fields, bool enabled) {
        // The trailing stretch absorbs the fields in file mode; never borrow editor height if we can grow.
        const int spare = body->itemAt(body->count() - 1)->geometry().height();
        fields->setVisible(enabled);
        auto *host = window();
        const bool normal = host->isVisible() && !host->isMaximized() && !host->isFullScreen()
                            && !host->isMinimized();
        if (!enabled) {
            const int added = std::exchange(addedHeight_, 0);
            if (normal && added && host->size() == expandedSize_)
                host->resize(host->width(), host->height() - added);
            return;
        }
        if (!normal || !host->screen())
            return;
        const int needed = fields->heightForWidth(toggle->width()) - spare;
        const int room = host->screen()->availableGeometry().bottom() - host->frameGeometry().bottom();
        addedHeight_ = std::max(0, std::min({needed, room, host->maximumHeight() - host->height()}));
        if (addedHeight_) {
            expandedSize_ = host->size() + QSize(0, addedHeight_);
            host->resize(expandedSize_);
        }
    }
    void fit(int height) {
        if (addedHeight_ && window()->size() != expandedSize_)
            addedHeight_ = 0;
        // Automatic expansion must not switch the form out of its compact layout.
        const bool compact = height - addedHeight_ <= 485;
        const int gap = compact ? 12 : 16;
        strut->setFixedHeight(height);
        layout_->setContentsMargins(0, gap, 0, compact ? 16 : 22);
        layout_->setSpacing(gap - 5);
        body->setSpacing(gap);
        if (rows)
            rows->setSpacing(gap);
        if (options) {
            const int padding = compact ? 13 : 18;
            options->setContentsMargins(0, padding, 0, padding);
            toggle->setFixedHeight(compact ? 44 : 48);
        }
    }
    QHBoxLayout *header;
    QVBoxLayout *body;
    QVBoxLayout *rows = nullptr;
    QHBoxLayout *options = nullptr;
    QCheckBox *toggle = nullptr;
private:
    QWidget *strut;
    QVBoxLayout *layout_;
    QSize expandedSize_;
    int addedHeight_ = 0;
};

class Page final : public QScrollArea {
public:
    Page(::Panel *form, ::Panel *result, QWidget *generatedRows = nullptr)
        : form_(form), result_(result), generatedRows_(generatedRows) {
        auto *content = new QWidget;
        auto *layout = new QVBoxLayout(content);
        layout->setContentsMargins(26, 0, 26, 0);
        layout->setSpacing(0);
        layout->setSizeConstraint(QLayout::SetMinimumSize);
        layout->addWidget(form);
        layout->addWidget(result);
        setFrameShape(QFrame::NoFrame);
        setWidgetResizable(true);
        setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
        setWidget(content);
        content->setAutoFillBackground(false);
        viewport()->setAutoFillBackground(false);
        setAutoFillBackground(false);
    }
protected:
    void resizeEvent(QResizeEvent *event) override {
        auto *bar = verticalScrollBar();
        const int offset = bar->value() - result_->y();
        auto *focus = window()->focusWidget();
        auto *card = generatedRows_ && focus && focus->isVisible() && generatedRows_->isAncestorOf(focus)
                         ? focus->parentWidget() : nullptr;
        // Don't jump back to a focused share that the user scrolled past.
        const QRect oldViewport(QPoint(), event->oldSize());
        const bool keepCard = card && oldViewport.intersects(QRect(card->mapTo(viewport(), QPoint()), card->size()));
        const bool onResults = result_->isVisible() && (offset >= 0 || keepCard);
        const bool atEnd = keepCard && bar->value() == bar->maximum();
        form_->fit(viewport()->height());
        result_->fit(viewport()->height());
        if (onResults) {
            // Resolve both panels' new minimum heights before restoring the scroll position.
            form_->layout()->activate();
            result_->layout()->activate();
            widget()->layout()->activate();
        }
        QScrollArea::resizeEvent(event);
        if (onResults)
            bar->setValue(atEnd ? bar->maximum() : result_->y() + offset);
        if (keepCard)
            ensureWidgetVisible(card, 0, 0);
    }
private:
    ::Panel *form_;
    ::Panel *result_;
    QWidget *generatedRows_;
};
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
#ifdef Q_OS_MACOS
    if (QGuiApplication::platformName() == QStringLiteral("cocoa")) {
        setWindowFlags(windowFlags() | Qt::ExpandedClientAreaHint | Qt::NoTitleBarBackgroundHint);
        setAttribute(Qt::WA_ContentsMarginsRespectsSafeArea, false);
        configureMacWindowChrome(winId());
    }
#endif
    resize(700, 560);
    setMinimumSize(600, 480);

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
    DesktopStyle::apply(centralWidget());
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
    central->setObjectName(QStringLiteral("desktop"));
    auto *root = new QVBoxLayout(central);
    root->setContentsMargins(0, 0, 0, 0);
    root->setSpacing(0);

    auto *toolbar = new Toolbar;
    toolbar->setObjectName(QStringLiteral("toolbar"));
    toolbar->setFixedHeight(60);
    auto *header = new QHBoxLayout(toolbar);
    header->setContentsMargins(18, 0, 18, 0);
    header->setSpacing(0);
    auto *brand = label(QStringLiteral("Safeparts"));
    brand->setFont(DesktopStyle::font(14, QFont::DemiBold));
    brand->setWordWrap(false);
    brand->setAttribute(Qt::WA_TransparentForMouseEvents);
#ifdef Q_OS_MACOS
    brand->setContentsMargins(80, 0, 0, 0);
#endif
    header->addWidget(brand, 1);
    modeSelector_ = new ModeSelector;
    header->addWidget(modeSelector_);
    auto *tools = new QHBoxLayout;
    tools->setSpacing(2);
    tools->addStretch();
    auto *startOverButton = new SymbolButton(QStringLiteral("Start over"), Symbol::Reset, true);
    startOverButton->setObjectName(QStringLiteral("startOverButton"));
    tools->addWidget(startOverButton);
    auto *help = new SymbolButton({}, Symbol::Help, true);
    help->setObjectName(QStringLiteral("helpButton"));
    help->setAccessibleName(QStringLiteral("Help"));
    help->setToolTip(QStringLiteral("Safeparts help"));
    help->setFixedWidth(30);
    tools->addWidget(help);
    header->addLayout(tools, 1);
    root->addWidget(toolbar);

    pages_ = new QStackedWidget;
    pages_->addWidget(buildCreatePage());
    pages_->addWidget(buildRecoverPage());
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
    connect(qApp, &QApplication::focusChanged, central, [](QWidget *before, QWidget *after) {
        for (auto *widget : {before, after}) {
            if (qobject_cast<QAbstractScrollArea *>(widget) && widget->parentWidget())
                widget->parentWidget()->update();
        }
    });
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

QPushButton *DesktopWindow::inputsButton(bool split) {
    auto *button = new SymbolButton(QStringLiteral("Inputs"), Symbol::Inputs);
    button->setObjectName(split ? QStringLiteral("createdInputsButton") : QStringLiteral("recoveryInputsButton"));
    connect(button, &QPushButton::clicked, this, [this, split] {
        if (split && usesSecretFile_)
            (chooseSecretFileButton_->isEnabled() ? chooseSecretFileButton_ : useTextSecretButton_)
                ->setFocus(Qt::OtherFocusReason);
        else
            (split ? secretInput_ : recoveryFields_.first())->setFocus(Qt::OtherFocusReason);
        auto *page = qobject_cast<QScrollArea *>(pages_->currentWidget());
        page->verticalScrollBar()->setValue(0);
    });
    return button;
}

QWidget *DesktopWindow::buildCreatePage() {
    auto *group = new Panel;
    group->setObjectName(QStringLiteral("createSurface"));
    auto *groupLayout = group->body;
    auto *sourceActions = group->header;
    sourceActions->addWidget(symbol(Symbol::Shield, 23));
    auto *secretLabel = heading(QStringLiteral("Secret"));
    sourceActions->addWidget(secretLabel);
    sourceActions->addStretch();
    chooseSecretFileButton_ = new SymbolButton(QStringLiteral("Choose file…"), Symbol::Folder);
    chooseSecretFileButton_->setObjectName(QStringLiteral("chooseSecretFileButton"));
    useTextSecretButton_ = new QPushButton(QStringLiteral("Use text instead"));
    useTextSecretButton_->setObjectName(QStringLiteral("useTextSecretButton"));
    useTextSecretButton_->setFlat(true);
    useTextSecretButton_->setFixedHeight(30);
    useTextSecretButton_->setFont(DesktopStyle::font(13, QFont::Medium));
    useTextSecretButton_->hide();
    sourceActions->addWidget(useTextSecretButton_);
    sourceActions->addWidget(chooseSecretFileButton_);
    secretInput_ = new ExactTextEdit;
    secretInput_->setProperty("boxed", true);
    secretInput_->setObjectName(QStringLiteral("secretInput"));
    secretInput_->setAccessibleName(QStringLiteral("Secret"));
    secretInput_->setPlaceholderText(QStringLiteral("Type or paste your secret"));
    configureEditor(secretInput_, 62);
    secretLabel->setBuddy(secretInput_);
    groupLayout->addWidget(secretInput_, 1);
    fileCard_ = new Card;
    auto *fileLayout = new QHBoxLayout(fileCard_);
    fileLayout->setContentsMargins(18, 18, 18, 18);
    fileLayout->setSpacing(12);
    fileLayout->addWidget(symbol(Symbol::Document, 26));
    secretFileMetadata_ = label({});
    secretFileMetadata_->setObjectName(QStringLiteral("secretFileMetadata"));
    secretFileMetadata_->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
    fileLayout->addWidget(secretFileMetadata_, 1);
    fileCard_->hide();
    groupLayout->addWidget(fileCard_);

    auto *settings = new QFrame;
    settings->setObjectName(QStringLiteral("settings"));
    auto *settingsLayout = new QVBoxLayout(settings);
    settingsLayout->setContentsMargins(0, 0, 0, 0);
    settingsLayout->setSpacing(0);
    auto *options = new QHBoxLayout;
    group->options = options;
    options->setSpacing(0);
    const auto column = [options](QLabel *label, QWidget *control) {
        if (options->count())
            options->addWidget(rule(true));
        auto *layout = new QVBoxLayout;
        layout->setSpacing(9);
        label->setWordWrap(false);
        label->setMinimumHeight(17);
        layout->addWidget(label, 0, Qt::AlignHCenter);
        layout->addWidget(control, 0, Qt::AlignHCenter);
        options->addLayout(layout, 1);
    };
    auto *thresholdLabel = label(QStringLiteral("Needed to recover"));
    threshold_ = new ShareStepper(QStringLiteral("Minimum shares to recover"), 2);
    threshold_->setObjectName(QStringLiteral("thresholdInput"));
    thresholdLabel->setBuddy(threshold_);
    auto *shareCountLabel = label(QStringLiteral("Shares to create"));
    shareCount_ = new ShareStepper(shareCountLabel->text(), 3);
    shareCount_->setObjectName(QStringLiteral("shareCountInput"));
    shareCountLabel->setBuddy(shareCount_);
    // Update the opposite range before the step buttons check their limits.
    threshold_->setMaximum(shareCount_->value());
    shareCount_->setMinimum(threshold_->value());
    connect(shareCount_, &QSpinBox::valueChanged, threshold_, &QSpinBox::setMaximum);
    connect(threshold_, &QSpinBox::valueChanged, shareCount_, &QSpinBox::setMinimum);
    column(thresholdLabel, stepper(threshold_, shareCount_));
    column(shareCountLabel, stepper(shareCount_, threshold_));
    auto *formatLabel = label(QStringLiteral("Share format"));
    createEncoding_ = new EncodingButton(formatLabel, false, [this] { createInputChanged(); });
    createEncoding_->setObjectName(QStringLiteral("createEncoding"));
    column(formatLabel, createEncoding_);
    settingsLayout->addLayout(options);
    settingsLayout->addWidget(rule());
    protectWithPassphrase_ = new ProtectionSwitch;
    protectWithPassphrase_->setObjectName(QStringLiteral("protectWithPassphrase"));
    group->toggle = protectWithPassphrase_;
    settingsLayout->addWidget(protectWithPassphrase_);
    groupLayout->addWidget(settings);
    createPassphrasePanel_ = new QWidget;
    auto *passphraseLayout = new QGridLayout(createPassphrasePanel_);
    passphraseLayout->setContentsMargins(18, 0, 18, 14);
    passphraseLayout->setHorizontalSpacing(16);
    passphraseLayout->setVerticalSpacing(6);
    auto *passphraseLabel = label(QStringLiteral("Passphrase"));
    createPassphrase_ = new ExactTextEdit(nullptr, kMaximumPassphraseBytes, true, false);
    createPassphrase_->setObjectName(QStringLiteral("createPassphrase"));
    createPassphrase_->setAccessibleName(QStringLiteral("Passphrase input (contents hidden)"));
    configureEditor(createPassphrase_);
    createPassphrase_->setFixedHeight(32);
    createPassphrase_->setProperty("boxed", true);
    auto *confirmationLabel = label(QStringLiteral("Confirm passphrase"));
    confirmPassphrase_ = new ExactTextEdit(nullptr, kMaximumPassphraseBytes, true, false);
    confirmPassphrase_->setObjectName(QStringLiteral("confirmPassphrase"));
    confirmPassphrase_->setAccessibleName(QStringLiteral("Passphrase confirmation (contents hidden)"));
    configureEditor(confirmPassphrase_);
    confirmPassphrase_->setFixedHeight(32);
    confirmPassphrase_->setProperty("boxed", true);
    passphraseLabel->setBuddy(createPassphrase_);
    confirmationLabel->setBuddy(confirmPassphrase_);
    passphraseLayout->addWidget(passphraseLabel, 0, 0);
    passphraseLayout->addWidget(createPassphrase_, 1, 0);
    passphraseLayout->addWidget(confirmationLabel, 0, 1);
    passphraseLayout->addWidget(confirmPassphrase_, 1, 1);
    auto *hint = label(QStringLiteral("Keep the passphrase separate from the shares. You’ll need both."), true);
    hint->setFont(DesktopStyle::font(12));
    passphraseLayout->addWidget(hint, 2, 0, 1, 2);
    createPassphrasePanel_->hide();
    settingsLayout->addWidget(createPassphrasePanel_);
    connect(protectWithPassphrase_, &QCheckBox::toggled, this, [this, group](bool enabled) {
        group->showPassphraseFields(createPassphrasePanel_, enabled);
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
    action->setContentsMargins(0, 3, 0, 0);
    action->setSpacing(12);
    auto *summary = new QWidget;
    auto *summaryLayout = new QHBoxLayout(summary);
    summaryLayout->setContentsMargins(0, 0, 0, 0);
    summaryLayout->setSpacing(8);
    summaryLayout->addWidget(symbol(Symbol::Stack, 16));
    createSummary_ = label({}, true);
    createSummary_->setObjectName(QStringLiteral("createSummary"));
    summaryLayout->addWidget(createSummary_, 1);
    action->addWidget(summary, 1);
    createStatus_ = new ActionStatus(summary);
    createStatus_->setObjectName(QStringLiteral("createStatus"));
    action->addWidget(createStatus_, 1);
    createButton_ = new PrimaryButton(QStringLiteral("Split"));
    createButton_->setObjectName(QStringLiteral("createButton"));
    action->addWidget(createButton_);
    groupLayout->addLayout(action);
    groupLayout->addStretch();

    auto *result = new Panel;
    createdResult_ = result;
    createdResult_->setObjectName(QStringLiteral("createdResult"));
    auto *resultHeader = result->header;
    resultHeader->addWidget(symbol(Symbol::Success, 23));
    resultHeader->addWidget(heading(QStringLiteral("Recovery shares"), createdResult_));
    resultHeader->addStretch();
    auto *storageHint = label(QStringLiteral("Store each share separately."), true);
    storageHint->setWordWrap(false);
    resultHeader->addWidget(storageHint);
    resultHeader->addSpacing(6);
    resultHeader->addWidget(inputsButton(true));
    createdRows_ = new QWidget;
    createdRows_->setObjectName(QStringLiteral("createdShares"));
    auto *rows = new QVBoxLayout(createdRows_);
    rows->setContentsMargins(0, 0, 0, 0);
    // A changing gap shifts late shares by hundreds of pixels at the compact breakpoint.
    rows->setSpacing(12);
    result->body->addWidget(createdRows_, 1);
    createdResult_->hide();

    connect(createButton_, &QPushButton::clicked, this, &DesktopWindow::createShares);
    connect(chooseSecretFileButton_, &QPushButton::clicked, this, &DesktopWindow::chooseSecretFile);
    connect(useTextSecretButton_, &QPushButton::clicked, this, &DesktopWindow::useTextSecret);
    connect(secretInput_, &ExactTextEdit::exactTextChanged, this, &DesktopWindow::createInputChanged);
    connect(secretInput_, &ExactTextEdit::inputRejected, this, [this](int reason) {
        createStatus_->setText(inputError(reason, QStringLiteral("Secret cannot exceed the 1 MiB UTF-8 limit."),
                                          QStringLiteral("Secret must be valid UTF-8.")));
    });
    for (auto *input : {threshold_, shareCount_}) {
        auto *edit = input->findChild<QLineEdit *>();
        connect(edit, &QLineEdit::inputRejected, this, &DesktopWindow::createInputChanged);
        connect(input, &QSpinBox::valueChanged, this, &DesktopWindow::createInputChanged);
        // A blank spin box keeps its last value and does not emit valueChanged.
        connect(edit, &QLineEdit::textEdited, this, [this, input] {
            if (!input->hasAcceptableInput())
                createInputChanged();
            else {
                refreshCreateState();
                refreshFileActions();
            }
        });
        connect(input, &QSpinBox::editingFinished, this, [this] {
            refreshCreateState();
            refreshFileActions();
        });
    }
    auto *page = new Page(group, result, createdRows_);
    // Qt otherwise gives the scroll area focus before the switch can reject a label click.
    page->setFocusPolicy(Qt::TabFocus);
    return page;
}

QWidget *DesktopWindow::buildRecoverPage() {
    auto *group = new Panel;
    group->setObjectName(QStringLiteral("recoverSurface"));
    auto *groupLayout = group->body;
    auto *sourceActions = group->header;
    sourceActions->addWidget(symbol(Symbol::Stack, 23));
    sourceActions->addWidget(heading(QStringLiteral("Recovery shares")));
    sourceActions->addStretch();
    loadRecoveryFilesButton_ = new SymbolButton(QStringLiteral("Load share files…"), Symbol::Folder);
    loadRecoveryFilesButton_->setObjectName(QStringLiteral("loadRecoveryFilesButton"));
    sourceActions->addWidget(loadRecoveryFilesButton_);

    auto *fields = new QWidget;
    fields->setObjectName(QStringLiteral("recoveryFields"));
    recoveryFieldsLayout_ = new QVBoxLayout(fields);
    recoveryFieldsLayout_->setContentsMargins(0, 0, 0, 0);
    group->rows = recoveryFieldsLayout_;
    recoveryFieldsLayout_->setSizeConstraint(QLayout::SetMinimumSize);
    groupLayout->addWidget(fields, 1);
    addRecoveryField();
    addRecoveryField();

    auto *fieldActions = new QHBoxLayout;
    fieldActions->setSpacing(8);
    addRecoveryButton_ = new SymbolButton(QStringLiteral("Add share"), Symbol::Plus);
    addRecoveryButton_->setObjectName(QStringLiteral("addRecoveryShareButton"));
    fieldActions->addWidget(addRecoveryButton_);
    fieldActions->addStretch();
    auto *formatLabel = label(QStringLiteral("Share format"));
    recoveryEncoding_ = new EncodingButton(formatLabel, true, [this] { recoverySharesChanged(); });
    recoveryEncoding_->setObjectName(QStringLiteral("recoveryEncoding"));
    recoveryDetectedFormat_ = label({}, true);
    recoveryDetectedFormat_->setObjectName(QStringLiteral("detectedRecoveryEncoding"));
    recoveryDetectedFormat_->setFont(DesktopStyle::font(12));
    recoveryDetectedFormat_->setWordWrap(false);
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
    recoveryPassphrase_->setFixedHeight(32);
    recoveryPassphrase_->setProperty("boxed", true);
    recoveryPassphraseLayout->setSpacing(8);
    recoveryPassphraseLayout->addWidget(symbol(Symbol::Lock, 18));
    recoveryPassphraseLabel->setBuddy(recoveryPassphrase_);
    recoveryPassphraseLayout->addWidget(recoveryPassphraseLabel);
    recoveryPassphraseLayout->addWidget(recoveryPassphrase_, 1);
    recoveryPassphrasePanel_->hide();
    groupLayout->addWidget(recoveryPassphrasePanel_);
    connect(recoveryPassphrase_, &ExactTextEdit::exactTextChanged, this, &DesktopWindow::recoveryInputChanged);

    action->setContentsMargins(0, 3, 0, 0);
    action->setSpacing(12);
    auto *hint = label(QStringLiteral("Use shares from the same set."), true);
    action->addWidget(hint, 1);
    recoveryStatus_ = new ActionStatus(hint);
    recoveryStatus_->setObjectName(QStringLiteral("recoveryStatus"));
    action->addWidget(recoveryStatus_, 1);
    recoverButton_ = new PrimaryButton(QStringLiteral("Combine"));
    recoverButton_->setObjectName(QStringLiteral("recoverButton"));
    recoverButton_->setEnabled(false);
    action->addWidget(recoverButton_);
    groupLayout->addLayout(action);
    for (ExactTextEdit *input : {createPassphrase_, confirmPassphrase_, recoveryPassphrase_}) {
        // Keep the masked line visible while the cursor scrolls through long input.
        input->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
        connect(input, &ExactTextEdit::inputRejected, this, [this, input](int reason) {
            auto *status = input == recoveryPassphrase_ ? recoveryStatus_ : createStatus_;
            status->setText(inputError(reason, QStringLiteral("Passphrase cannot exceed the 1 MiB UTF-8 limit."),
                                       QStringLiteral("Passphrase must be valid UTF-8.")));
        });
    }

    auto *result = new Panel;
    recoveryResult_ = result;
    recoveryResult_->setObjectName(QStringLiteral("recoveryResult"));
    result->header->addWidget(symbol(Symbol::Success, 23));
    result->header->addWidget(heading(QStringLiteral("Recovered secret"), recoveryResult_));
    result->header->addStretch();
    binaryHint_ = label(QStringLiteral("Save to keep the exact bytes."), true);
    binaryHint_->setWordWrap(false);
    result->header->addWidget(binaryHint_);
    result->header->addSpacing(6);
    result->header->addWidget(inputsButton(false));
    auto *card = new Card;
    result->body->addWidget(card, 1);
    auto *resultLayout = new QVBoxLayout(card);
    resultLayout->setContentsMargins(16, 11, 16, 13);
    resultLayout->setSpacing(7);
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
    binaryIcon_ = symbol(Symbol::Document, 46);
    recoveredKind_ = label({});
    recoveredKind_->setObjectName(QStringLiteral("recoveredKind"));
    recoveredKind_->setWordWrap(false);
    recoveredKind_->setFont(DesktopStyle::font(14, QFont::DemiBold));
    recoveredExportStatus_ = label({}, true);
    recoveredExportStatus_->setObjectName(QStringLiteral("recoveredExportStatus"));
    recoveryStatus_->mirrorExports(recoveredExportStatus_);
    saveRecovered_ = new SymbolButton(QStringLiteral("Save…"), Symbol::Save);
    saveRecovered_->setObjectName(QStringLiteral("saveRecoveredButton"));
    auto *resultActions = new QHBoxLayout;
    recoveredActions_ = resultActions;
    resultActions->setSpacing(8);
    resultActions->addWidget(binaryIcon_, 0, Qt::AlignCenter);
    resultActions->addWidget(recoveredKind_, 0, Qt::AlignCenter);
    resultActions->addWidget(recoveredExportStatus_, 1);
    resultActions->addWidget(copyRecovered_);
    resultActions->addWidget(saveRecovered_, 0, Qt::AlignCenter);
    // The editor takes the spare height for text; the spacers center the binary actions.
    resultLayout->addStretch();
    resultLayout->addLayout(resultActions);
    resultLayout->addWidget(recoveredDisplay_, 1);
    resultLayout->addStretch();
    recoveryResult_->hide();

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
            recoveryStatus_->setText(QStringLiteral("Save canceled."), false);
            return;
        }
        recoveryStatus_->clear();
        pendingDestination_ = destination;
        pending_ = Pending::SaveRecovered;
        setBusy(true);
        emit requestRecoveredBytes(generation_, kRecoveredSavePurpose);
    });
    return new Page(group, result);
}

void DesktopWindow::showRecoveredCard(bool text, bool empty) {
    recoveredKind_->setText(empty ? QStringLiteral("Empty secret")
                                  : text ? QStringLiteral("Text") : QStringLiteral("Binary file"));
    recoveredExportStatus_->clear();
    recoveredExportStatus_->setAlignment(text ? Qt::AlignVCenter | Qt::AlignRight : Qt::AlignCenter);
    binaryIcon_->setVisible(!text);
    binaryHint_->setVisible(!text);
    recoveredActions_->setDirection(text ? QBoxLayout::LeftToRight : QBoxLayout::TopToBottom);
    recoveredActions_->setStretch(2, text ? 1 : 0);
    recoveredActions_->setSpacing(text ? 8 : 12);
    recoveredDisplay_->setVisible(text);
    copyRecovered_->setVisible(text);
    recoveryResult_->show();
    revealAfterLayout(recoveryResult_);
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
    const qsizetype logicalMaximum = kMaximumShareVolumeBytes / shareCount_->value();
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
    fileCard_->show();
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
    fileCard_->hide();
    secretInput_->show();
    secretInput_->setFocus(Qt::OtherFocusReason);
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
    if (threshold_->rejected || shareCount_->rejected
        || !threshold_->hasAcceptableInput() || !shareCount_->hasAcceptableInput())
        return;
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
            createStatus_->setText(QStringLiteral("Creating shares…"), false);
    });
    emit requestCreate(requestGeneration, std::move(secret), static_cast<quint8>(threshold_->value()),
                       static_cast<quint8>(shareCount_->value()),
                       createEncoding_->encoding(), std::move(passphrase));
}

void DesktopWindow::addRecoveryField() {
    if (recoveryFieldsLayout_ == nullptr || recoveryFields_.size() >= kMaximumRecoveryFields)
        return;

    auto *field = new Card;
    auto *fieldLayout = new QVBoxLayout(field);
    fieldLayout->setContentsMargins(16, 11, 16, 13);
    fieldLayout->setSpacing(7);
    auto *header = new QHBoxLayout;
    auto *fieldLabel = label({});
    fieldLabel->setProperty("recoveryFieldLabel", true);
    fieldLabel->setFont(DesktopStyle::font(14, QFont::DemiBold));
    fieldLabel->setFixedHeight(22);
    header->addWidget(fieldLabel);
    header->addStretch();
    auto *remove = new QPushButton(QStringLiteral("Remove"));
    remove->setProperty("recoveryRemoveButton", true);
    remove->setFont(DesktopStyle::font(12, QFont::Medium));
    remove->setFixedHeight(24);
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
    editor->setPlaceholderText(QStringLiteral("Paste a share here"));
    configureEditor(editor, 40);
    editor->setSoftWrapLimit(kMaximumWrappedShareBytes);
    fieldLayout->addWidget(editor, 1);
    recoveryFields_.append(editor);
    recoveryFieldsLayout_->addWidget(field, 1);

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
            recoveryStatus_->setText(QStringLiteral("Recovering secret…"), false);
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
        auto *status = generatedShareStatuses_.at(index);
        status->setText(saveStatus(result));
        colorStatus(status, result != FileIo::Status::Ok);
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
#ifndef Q_OS_WIN
        if (validUtf8)
            recoveredDisplay_->setPlainText(QString::fromUtf8(bytes.view()));
#endif
        if (!validUtf8)
            clearRecoveredDisplay();
        recoveryStatus_->setText(validUtf8 ? QString()
                                           : QStringLiteral("Recovered binary Secret. Save exact bytes."), false);
        showRecoveredCard(validUtf8, bytes.isEmpty());
        copyRecovered_->setEnabled(validUtf8);
        saveRecovered_->setEnabled(true);
        recoverButton_->setEnabled(false);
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
        recoveryStatus_->setText(saveStatus(result), result != FileIo::Status::Ok);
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
        fileCard_->hide();
        secretInput_->show();
        chooseSecretFileButton_->setText(QStringLiteral("Choose file…"));
        useTextSecretButton_->hide();
    }
    threshold_->rejected = false;
    shareCount_->rejected = false;
    // From 1 of 1, make room for the default threshold first.
    if (shareCount_->value() == 1)
        shareCount_->setValue(3);
    threshold_->setValue(2);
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
    refreshCreateState();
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
    refreshCreateState();
    if (pending_ == Pending::Create || invalidatesCreatedShares) {
        pending_ = Pending::Reset;
        setBusy(true);
        queueCurrentReset();
    } else {
        refreshFileActions();
    }
}

void DesktopWindow::refreshCreateState() {
    const int needed = threshold_->value();
    const int count = shareCount_->value();
    const bool protectedInput = protectWithPassphrase_->isChecked();
    const QString requirement = count == 1 ? QStringLiteral("one share")
                                           : QStringLiteral("%1 of %2 shares").arg(needed).arg(count);
    createSummary_->setText((protectedInput ? QStringLiteral("Recover with %1 and the passphrase.")
                                            : QStringLiteral("Recover with %1.")).arg(requirement));
    const auto bytes = usesSecretFile_ ? secretFileBytes_.size() : secretInput_->exactUtf8Size();
    QString issue;
    if (threshold_->rejected)
        issue = QStringLiteral("Re-enter Needed to recover (1–%1).").arg(count);
    else if (shareCount_->rejected)
        issue = QStringLiteral("Re-enter Shares to create (%1–255).").arg(needed);
    else if (!threshold_->hasAcceptableInput())
        issue = QStringLiteral("Needed to recover: 1–%1.").arg(count);
    else if (!shareCount_->hasAcceptableInput())
        issue = QStringLiteral("Shares to create: %1–255.").arg(needed);
    else if (needed > count)
        issue = statusText(statusCode(Status::InvalidThreshold));
    else if (bytes > kMaximumShareVolumeBytes / count)
        issue = statusText(statusCode(Status::LogicalVolumeTooLarge));
    else if (protectedInput && (!createPassphrase_->exactUtf8Size() || !createPassphrase_->matches(*confirmPassphrase_)))
        issue = QStringLiteral("Enter and confirm the same nonempty passphrase.");
    createStatus_->setText(issue, !issue.isEmpty());
    createReady_ = bytes > 0 && issue.isEmpty();
    createButton_->setEnabled(createReady_ && pending_ == Pending::None && createdResult_->isHidden());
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
        auto *page = qobject_cast<QScrollArea *>(pages_->currentWidget());
        if (target == createdResult_ || target == recoveryResult_) {
            if (!target->isAncestorOf(focusWidget()))
                target->setFocus(Qt::OtherFocusReason);
            page->verticalScrollBar()->setValue(target->mapTo(page->widget(), QPoint()).y());
        } else {
            page->ensureWidgetVisible(target, 0, 24);
        }
    });
}

void DesktopWindow::showCreated(quint16 shareCount) {
    clearGeneratedPresentation();
    generatedShareDisplays_.clear();
    generatedShareCopyButtons_.clear();
    generatedShareSaveButtons_.clear();
    generatedShareStatuses_.clear();
    auto *rows = static_cast<QVBoxLayout *>(createdRows_->layout());
    while (QLayoutItem *item = rows->takeAt(0)) {
        delete item->widget();
        delete item;
    }
    for (quint16 index = 0; index < shareCount; ++index) {
        auto *row = new Card;
        row->setObjectName(QStringLiteral("shareCard%1").arg(index + 1));
        auto *rowLayout = new QVBoxLayout(row);
        rowLayout->setContentsMargins(16, 7, 16, 8);
        rowLayout->setSpacing(3);
        auto *rowHeader = new QHBoxLayout;
        auto *number = label(QStringLiteral("Share %1").arg(index + 1));
        number->setFont(DesktopStyle::font(14, QFont::DemiBold));
        number->setWordWrap(false);
        number->setFocusPolicy(Qt::ClickFocus);
        row->setFocusProxy(number);
        rowHeader->setSpacing(8);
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
        auto *save = new SymbolButton(QStringLiteral("Save…"), Symbol::Save);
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
                auto *status = generatedShareStatuses_.at(index);
                status->setText(QStringLiteral("Save canceled."));
                colorStatus(status, false);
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
        rows->addWidget(row, 1);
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
        QStringLiteral("Copy any share to reveal it. Only the last copy stays visible."), false);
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
        createButton_->setEnabled(!busy && createReady_ && createdResult_->isHidden());
    chooseSecretFileButton_->setEnabled(!busy);
    loadRecoveryFilesButton_->setEnabled(!busy || pending_ == Pending::Inspect);
    const bool generatedSharesReady = !busy && createdResult_ != nullptr
                                      && !createdResult_->isHidden()
                                      && nextGeneratedShare_
                                             == static_cast<quint16>(generatedShareDisplays_.size());
    // Disabling a focused export button would move Command+S to the next share.
    QPushButton *exportButton = nullptr;
    if (pending_ == Pending::CopyShare)
        exportButton = generatedShareCopyButtons_.at(pendingShareIndex_);
    else if (pending_ == Pending::SaveShare)
        exportButton = generatedShareSaveButtons_.at(pendingShareIndex_);
    if (busy && exportButton && exportButton->parentWidget()->isAncestorOf(focusWidget())
        && (qobject_cast<QPushButton *>(focusWidget()) || lazyGeneratedPresentation_))
        exportButton->parentWidget()->setFocus(Qt::OtherFocusReason);
    for (QPushButton *copy : std::as_const(generatedShareCopyButtons_))
        copy->setEnabled(generatedSharesReady);
    for (QPushButton *save : std::as_const(generatedShareSaveButtons_))
        save->setEnabled(generatedSharesReady);
    if (generatedSharesReady && exportButton && focusWidget() == exportButton->parentWidget()->focusProxy())
        exportButton->setFocus(Qt::OtherFocusReason);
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
                                     .arg(suppliedCount).arg(threshold).arg(threshold - suppliedCount), false);
    } else if (ready) {
        recoveryStatus_->setText(QStringLiteral("%1 supplied · %2 required").arg(suppliedCount).arg(threshold), false);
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
