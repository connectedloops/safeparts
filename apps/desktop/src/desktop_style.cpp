#include "desktop_style.h"

#include <QApplication>
#include <QFontDatabase>
#include <QIconEngine>
#include <QPainter>
#include <QPainterPath>
#include <QStyleHints>

namespace DesktopStyle {

bool dark() {
    const auto scheme = QGuiApplication::styleHints()->colorScheme();
    return scheme == Qt::ColorScheme::Dark || (scheme == Qt::ColorScheme::Unknown
        && QApplication::palette().color(QPalette::Window).lightnessF() < 0.5);
}

QColor accent() { return dark() ? QColor(0xe6f6f2) : QColor(0x00675b); }
QColor onAccent() { return dark() ? QColor(0x102c48) : QColor(Qt::white); }
QColor graphic() { return dark() ? QColor(0x73dfcf) : QColor(0x028978); }
QColor muted() { return dark() ? QColor(0xbbcfdf) : QColor(0x435e77); }

QFont font(int pixels, QFont::Weight weight) {
    QFont result = QApplication::font();
    static const bool hasPlex = QFontDatabase::hasFamily(QStringLiteral("IBM Plex Sans"));
    if (hasPlex)
        result.setFamily(QStringLiteral("IBM Plex Sans"));
    result.setPixelSize(pixels);
    result.setWeight(weight);
    return result;
}

QFont fixedFont() {
    QFont result = QFontDatabase::systemFont(QFontDatabase::FixedFont);
    static const bool hasMono = QFontDatabase::hasFamily(QStringLiteral("JetBrains Mono"));
    result.setFamily(hasMono ? QStringLiteral("JetBrains Mono") : result.family());
    result.setPixelSize(13);
    return result;
}

namespace {
// 24-unit paths, painted directly at the destination scale (including fractional DPI).
class SymbolEngine final : public QIconEngine {
public:
    SymbolEngine(Symbol symbol, QColor color) : symbol_(symbol), color_(color) {}
    QIconEngine *clone() const override { return new SymbolEngine(symbol_, color_); }
    void paint(QPainter *p, const QRect &rect, QIcon::Mode mode, QIcon::State) override {
        p->save();
        p->translate(rect.topLeft());
        p->scale(rect.width() / 24.0, rect.height() / 24.0);
        p->setRenderHint(QPainter::Antialiasing);
        const auto color = color_.isValid() ? color_ : accent();
        p->setPen(QPen(color, symbol_ == Symbol::Check ? 3 : rect.width() > 32 ? 1.2 : 1.8,
                       Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
        p->setBrush(Qt::NoBrush);
        if (mode == QIcon::Disabled)
            p->setOpacity(0.5);
        QPainterPath path;
        switch (symbol_) {
        case Symbol::Brand:
            // Use the original 420-unit safeparts-mark-white.svg paths without a Qt SVG plugin.
            p->scale(24.0 / 420, 24.0 / 420);
            p->setPen(Qt::NoPen);
            p->setBrush(Qt::white);
            path.moveTo(10, 80); path.arcTo(10, 0, 176, 160, 180, -90);
            path.lineTo(338, 0); path.arcTo(266, 0, 144, 160, 90, -90); path.closeSubpath();
            path.addRect(10, 100, 200, 50);
            path.moveTo(10, 170); path.lineTo(338, 170); path.arcTo(266, 170, 144, 160, 90, -90);
            path.lineTo(82, 250); path.arcTo(10, 90, 144, 160, 270, -90); path.closeSubpath();
            path.addRect(210, 270, 200, 50);
            path.moveTo(410, 340); path.arcTo(234, 260, 176, 160, 0, -90);
            path.lineTo(82, 420); path.arcTo(10, 260, 144, 160, 270, -90); path.closeSubpath();
            break;
        case Symbol::Split:
            path.moveTo(3, 12); path.lineTo(6, 12);
            for (int y : {5, 19}) {
                path.moveTo(6, 12); path.cubicTo(12, 12, 11, y, 17, y); path.lineTo(21, y);
                path.moveTo(18, y - 3); path.lineTo(21, y); path.lineTo(18, y + 3);
            }
            break;
        case Symbol::Combine:
            for (int y : {5, 19}) {
                path.moveTo(3, y); path.lineTo(6, y); path.cubicTo(12, y, 11, 12, 17, 12);
            }
            path.lineTo(21, 12); path.moveTo(17, 8); path.lineTo(21, 12); path.lineTo(17, 16);
            break;
        case Symbol::Reset:
            path.moveTo(4, 4); path.lineTo(4, 10); path.lineTo(10, 10);
            path.arcMoveTo(QRectF(4, 4, 16, 16), 166);
            path.arcTo(QRectF(4, 4, 16, 16), 166, -306);
            break;
        case Symbol::Help:
            path.addEllipse(QRectF(2.5, 2.5, 19, 19));
            path.moveTo(9.3, 9); path.cubicTo(10, 4.8, 17, 7, 13.6, 11.4);
            path.quadTo(12, 12.5, 12, 13.8); path.moveTo(12, 17); path.lineTo(12, 17.1);
            break;
        case Symbol::Shield:
            path.moveTo(12, 2); path.lineTo(3.5, 5.5); path.lineTo(3.5, 11);
            path.cubicTo(3.5, 16.3, 6.7, 19.6, 12, 22);
            path.cubicTo(17.3, 19.6, 20.5, 16.3, 20.5, 11);
            path.lineTo(20.5, 5.5); path.closeSubpath();
            path.addEllipse(QPointF(12, 10), 1.8, 1.8); path.moveTo(12, 12); path.lineTo(12, 15);
            break;
        case Symbol::Stack:
            path.moveTo(12, 2); path.lineTo(22, 7); path.lineTo(12, 12); path.lineTo(2, 7);
            path.closeSubpath();
            for (int y : {12, 17}) {
                path.moveTo(2, y); path.lineTo(12, y + 5); path.lineTo(22, y);
            }
            break;
        case Symbol::Folder:
            path.moveTo(2, 7); path.quadTo(2, 4, 4, 4); path.lineTo(9, 4); path.lineTo(11.5, 7);
            path.lineTo(20, 7); path.quadTo(22, 7, 22, 9); path.lineTo(22, 18);
            path.quadTo(22, 20, 20, 20); path.lineTo(4, 20); path.quadTo(2, 20, 2, 18);
            path.closeSubpath(); path.moveTo(2, 10); path.lineTo(22, 10);
            break;
        case Symbol::Document:
            path.moveTo(6, 2); path.lineTo(14, 2); path.lineTo(19, 7); path.lineTo(19, 20);
            path.quadTo(19, 22, 17, 22); path.lineTo(6, 22); path.quadTo(4, 22, 4, 20);
            path.lineTo(4, 4); path.quadTo(4, 2, 6, 2);
            path.moveTo(13, 2); path.lineTo(13, 8); path.lineTo(19, 8);
            break;
        case Symbol::Lock:
            path.moveTo(7, 10); path.lineTo(7, 7); path.arcTo(QRectF(7, 2, 10, 10), 180, -180);
            path.lineTo(17, 10); path.addRoundedRect(QRectF(4, 10, 16, 12), 2, 2);
            path.moveTo(12, 15); path.lineTo(12, 17);
            break;
        case Symbol::Plus:
            path.moveTo(12, 4); path.lineTo(12, 20);
            [[fallthrough]];
        case Symbol::Minus:
            path.moveTo(4, 12); path.lineTo(20, 12);
            break;
        case Symbol::Chevrons:
            path.moveTo(7, 9); path.lineTo(12, 4); path.lineTo(17, 9);
            path.moveTo(7, 15); path.lineTo(12, 20); path.lineTo(17, 15);
            break;
        case Symbol::Success:
            path.addEllipse(QRectF(2, 2, 20, 20));
            path.moveTo(7.5, 12); path.lineTo(10.5, 15); path.lineTo(16.5, 9);
            break;
        case Symbol::Inputs:
            path.moveTo(5, 15); path.lineTo(12, 8); path.lineTo(19, 15);
            break;
        case Symbol::Copy:
            path.addRoundedRect(QRectF(8, 8, 12, 12), 1, 1);
            path.moveTo(5, 15); path.lineTo(4, 15); path.quadTo(3, 15, 3, 14);
            path.lineTo(3, 4); path.quadTo(3, 3, 4, 3); path.lineTo(14, 3);
            path.quadTo(15, 3, 15, 4); path.lineTo(15, 5);
            break;
        case Symbol::Check:
            path.moveTo(4, 12); path.lineTo(9, 17); path.lineTo(20, 6);
            break;
        case Symbol::Save:
            path.moveTo(12, 2); path.lineTo(12, 15);
            path.moveTo(7, 10); path.lineTo(12, 15); path.lineTo(17, 10);
            path.moveTo(3, 15); path.lineTo(3, 19); path.quadTo(3, 21, 5, 21);
            path.lineTo(19, 21); path.quadTo(21, 21, 21, 19); path.lineTo(21, 15);
            break;
        }
        p->drawPath(path);
        p->restore();
    }
    QPixmap pixmap(const QSize &size, QIcon::Mode mode, QIcon::State state) override {
        QPixmap result(size);
        result.fill(Qt::transparent);
        QPainter painter(&result);
        paint(&painter, QRect(QPoint(), size), mode, state);
        return result;
    }
private:
    Symbol symbol_;
    QColor color_;
};

class SymbolView final : public QWidget {
public:
    SymbolView(Symbol symbol, int size) : symbol_(symbol) { setFixedSize(size, size); }
protected:
    void paintEvent(QPaintEvent *) override {
        QPainter painter(this);
        icon(symbol_, graphic()).paint(&painter, rect());
    }
private:
    Symbol symbol_;
};
} // namespace

QIcon icon(Symbol symbol, QColor color) { return QIcon(new SymbolEngine(symbol, color)); }
QWidget *symbol(Symbol symbol, int size) { return new SymbolView(symbol, size); }

void apply(QWidget *central) {
    const bool night = dark();
    QPalette palette = QApplication::palette();
    const auto text = night ? QColor(Qt::white) : QColor(0x102c48);
    const auto paper = night ? QColor(0x193955) : QColor(Qt::white);
    const auto window = night ? QColor(0x102c48) : QColor(Qt::white);
    for (auto role : {QPalette::Text, QPalette::WindowText, QPalette::ButtonText}) {
        palette.setColor(role, text);
        palette.setColor(QPalette::Disabled, role, muted());
    }
    palette.setColor(QPalette::PlaceholderText, muted());
    palette.setColor(QPalette::Base, paper);
    palette.setColor(QPalette::Button, paper);
    palette.setColor(QPalette::Window, window);
    palette.setColor(QPalette::Highlight, accent());
    palette.setColor(QPalette::HighlightedText, onAccent());
    palette.setColor(QPalette::Link, accent());
    central->window()->setPalette(palette);
    central->setFont(font(13));
    QString style = QStringLiteral(R"(
        QWidget#desktop { background: %window; }
        QLabel, QCheckBox, QPlainTextEdit, QSpinBox, QLineEdit, QPushButton { color: %text; }
        QFrame#toolbar { background: #102c48; border-bottom: 1px solid #32536e; }
        QFrame#toolbar QLabel, QFrame#toolbar QPushButton { color: white; }
        QFrame#toolbar QPushButton:hover { background: #274965; }
        QFrame#toolbar QPushButton:pressed { background: #365b77; }
        QFrame#toolbar QPushButton:focus { border-color: #e6f6f2; }
        QFrame[paper="true"], QFrame#settings, QPlainTextEdit[boxed="true"] {
            background: %paper; border: 1px solid %outline; border-radius: 10px;
        }
        QFrame#settings { background: %mint; border-color: %edge; }
        QFrame[rule="true"] { background: %edge; border: none; }
        QPlainTextEdit {
            border: none; background: transparent; placeholder-text-color: %muted;
            selection-background-color: %accent; selection-color: %onAccent;
        }
        QPlainTextEdit[boxed="true"] { padding: 4px 10px; border-radius: 6px; }
        QPlainTextEdit#secretInput { padding: 14px 16px; border-radius: 10px; }
        QPlainTextEdit[boxed="true"]:focus { border: 2px solid %focus; padding: 3px 9px; }
        QPlainTextEdit#secretInput:focus { border: 2px solid %focus; padding: 13px 15px; }
        QLabel[secondary="true"] { color: %muted; }
        QLabel[result="true"], QLabel#detectedRecoveryEncoding { color: %accent; }
        QLabel[shareLabel="true"] {
            color: %accent; background: %mint; border-radius: 5px; padding: 2px 8px;
        }
        QLabel[error="true"] { color: %error; }
        QPushButton, QFrame[stepper="true"] {
            background: %paper; border: 1px solid %outline; border-radius: 7px; padding: 0 12px;
        }
        QPushButton:flat { background: transparent; border-color: transparent; padding: 0 8px; }
        QPushButton:hover { background: %mint; border-color: %accent; }
        QPushButton:pressed { background: %pressed; }
        QPushButton:disabled { color: %muted; }
        QPushButton:focus { border: 2px solid %focus; }
        QPushButton::menu-indicator { image: none; width: 0; }
        QPushButton#helpButton, QPushButton[step="true"], QFrame[stepper="true"] { padding: 0; }
        QPushButton[step="true"] { margin: 2px; border-radius: 4px; }
        QSpinBox { background: transparent; border: 1px solid transparent; border-radius: 4px; padding: 0; }
        QSpinBox:focus { border: 2px solid %focus; }
        QPushButton[primary="true"] { background: %accent; border: 1px solid transparent; border-radius: 8px; }
        QPushButton[primary="true"]:hover { background: %primaryHover; }
        QPushButton[primary="true"]:pressed { background: %primaryDown; }
        QPushButton[primary="true"]:disabled { background: %disabled; }
        QPushButton[primary="true"]:focus { border: 2px solid %text; }
    )");
    style.replace("%window", window.name());
    style.replace("%text", text.name());
    style.replace("%paper", paper.name());
    style.replace("%mint", night ? "#164453" : "#e6f6f2");
    style.replace("%edge", night ? "#3d6475" : "#b1d5d1");
    style.replace("%outline", night ? "#7795aa" : "#7892a5");
    style.replace("%pressed", night ? "#225968" : "#c8eae4");
    style.replace("%disabled", night ? "#284b67" : "#e1ebf0");
    style.replace("%muted", muted().name());
    style.replace("%accent", accent().name());
    style.replace("%onAccent", onAccent().name());
    style.replace("%focus", graphic().name());
    style.replace("%error", night ? "#ffb8b1" : "#a32b28");
    style.replace("%primaryHover", night ? "#b6f1e8" : "#00584e");
    style.replace("%primaryDown", night ? "#92e4d6" : "#004940");
    central->setStyleSheet(style);
}

} // namespace DesktopStyle
