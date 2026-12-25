#pragma once

#include <QPlainTextEdit>

#include <functional>

class QContextMenuEvent;
class QMimeData;

class ExactTextEdit final : public QPlainTextEdit {
    Q_OBJECT

public:
    enum class Change { Typing, Replacement };

    explicit ExactTextEdit(QWidget *parent = nullptr, qsizetype maximumUtf8Bytes = 1'048'576,
                           bool masked = false, bool normalizeLineEndings = true);
    ~ExactTextEdit() override;
    QByteArray exactUtf8() const;
    qsizetype exactUtf8Size() const;
    bool matches(const ExactTextEdit &other) const { return exact_ == other.exact_; }
    void setSoftWrapLimit(qsizetype maximumUtf8Bytes);
    void setSizeAdmission(std::function<bool(qsizetype)> admit);
    void clearExact();
    bool setExactUtf8(QByteArrayView bytes, bool preserveLineEndings = false);

public slots:
    void paste();

signals:
    void exactTextChanged(Change change);
    void inputRejected(int reason);

protected:
    void keyPressEvent(QKeyEvent *event) override;
    void inputMethodEvent(QInputMethodEvent *event) override;
    void insertFromMimeData(const QMimeData *source) override;
    void contextMenuEvent(QContextMenuEvent *event) override;

private:
    void pasteFromClipboard();
    void removeSelectionOrCharacter(bool backwards);
    int exactPosition(int position) const;
    void applyEdit(QTextCursor cursor, const QString &text, Change change);
    void renderAt(int position, QTextCursor cursor = {}, const QString &admitted = {});
    bool copySelection();

    std::function<bool(qsizetype)> admitSize_;
    QString exact_;
    qsizetype exactUtf8Size_ = 0;
    qsizetype maximumUtf8Bytes_ = 0;
    qsizetype softWrapLimit_ = 0;
    bool masked_ = false;
    bool normalizeLineEndings_ = true;
};
