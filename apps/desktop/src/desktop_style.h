#pragma once

#include <QIcon>
#include <QWidget>

namespace DesktopStyle {

enum class Symbol {
    Split, Combine, Reset, Help, Shield, Stack, Folder, Document, Lock,
    Plus, Minus, Chevrons, Success, Inputs, Copy, Check, Save, Brand
};

void configureApplication();
QColor base();
QColor text();
QColor outline();
QColor accent();
QColor muted();
QFont font(int pixels, QFont::Weight weight = QFont::Normal);
QFont fixedFont();
QIcon icon(Symbol symbol, QColor color = {});
QWidget *symbol(Symbol symbol, int size);
void apply(QWidget *central);

} // namespace DesktopStyle
