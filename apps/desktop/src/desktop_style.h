#pragma once

#include <QIcon>
#include <QWidget>

namespace DesktopStyle {

enum class Symbol {
    Split, Combine, Reset, Help, Shield, Stack, Folder, Document, Lock,
    Plus, Minus, Chevrons, Success, Inputs, Copy, Check, Save, Brand
};

bool dark();
QColor accent();
QColor onAccent();
QColor graphic();
QColor muted();
QFont font(int pixels, QFont::Weight weight = QFont::Normal);
QFont fixedFont();
QIcon icon(Symbol symbol, QColor color = {});
QWidget *symbol(Symbol symbol, int size);
void apply(QWidget *central);

} // namespace DesktopStyle
