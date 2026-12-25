#pragma once

#include "allocation_policy.h"
#include "exact_text_edit.h"
#include "secure_byte_buffer.h"

#include <QList>
#include <QMainWindow>
#include <QString>
#include <QStringList>

#include <functional>
#include <memory>

class ActionStatus;
class CopyButton;
class QBoxLayout;
class QCheckBox;
class EncodingButton;
class QLabel;
class QPlainTextEdit;
class QPushButton;
class QStackedWidget;
class QTabBar;
class QThread;
class QTimer;
class QVBoxLayout;
class QWidget;
class RustWorker;
class FileIo;
class SegmentedShareView;
class ShareStepper;

class DesktopWindow final : public QMainWindow {
    Q_OBJECT

public:
    using OpenFileDialog = std::function<QString()>;
    using OpenFilesDialog = std::function<QStringList()>;
    using SaveFileDialog = std::function<QString()>;

    explicit DesktopWindow(QWidget *parent = nullptr);
    explicit DesktopWindow(std::shared_ptr<DesktopAllocationPolicy> allocationPolicy,
                           QWidget *parent = nullptr,
                           qsizetype retainedRecoveryLimit = kMaximumRetainedRecoveryBytes);
    ~DesktopWindow() override;
    void setFileServicesForTests(std::shared_ptr<FileIo> fileIo, OpenFileDialog openFile,
                                 OpenFilesDialog openFiles, SaveFileDialog saveFile);

signals:
    void recoveryExecutionStarted(quint64 generation);
    void recoveryExecutionFinished(quint64 generation);
    void requestReset(quint64 generation);
    void requestCreate(quint64 generation, SecureByteBuffer secret, quint8 threshold,
                       quint8 shareCount, int encoding, SecureByteBuffer passphrase);
    void requestEncodeShare(quint64 generation, quint16 index, int purpose);
    void requestReplaceRecovery(quint64 generation, QList<SecureByteBuffer> inputs, int encoding);
    void requestRefreshProtectedInspection(quint64 generation);
    void requestRecover(quint64 generation, SecureByteBuffer passphrase);
    void requestRecoveredBytes(quint64 generation, int purpose);
    void clipboardWriteObserved(qint64 elapsedMilliseconds);

protected:
    void closeEvent(QCloseEvent *event) override;

private slots:
    void switchMode(int index);
    void startOver();
    void createShares();
    void chooseSecretFile();
    void useTextSecret();
    void loadShareFiles();
    void recover();
    void operationFinished(quint64 generation, int status, quint8 threshold, quint16 shareCount,
                           quint16 suppliedCount, quint16 batchCount, int encoding,
                           bool protectedInput, bool ready);
    void bytesFinished(quint64 generation, int status, SecureByteBuffer bytes, int purpose,
                       quint16 index, bool asciiValidated);

private:
    enum class Pending {
        None,
        Reset,
        Create,
        PreviewShares,
        Inspect,
        InspectReset,
        CopyShare,
        SaveShare,
        Recover,
        CopyRecovered,
        SaveRecovered
    };

    void buildUi();
    void refreshPageColors();
    void refreshFileActions();
    QPushButton *saveTarget() const;
    QWidget *buildCreatePage();
    QWidget *buildRecoverPage();
    void clearVisibleState();
    void createInputChanged();
    void refreshCreateState();
    QPushButton *inputsButton(bool split);
    void showRecoveredCard(bool text, bool empty);
    void queueCurrentReset();
    void revealAfterLayout(QWidget *target);
    void showCreated(quint16 shareCount);
    void requestNextGeneratedShare();
    void clearGeneratedPresentation();
    void releaseRevealedGeneratedShare();
    void finishLazyGeneratedPresentation();
    void failGeneratedPresentation(const QString &message);
    void addRecoveryField();
    void removeRecoveryField(ExactTextEdit *editor);
    void renumberRecoveryFields();
    void clearRecoveryFields();
    void clearRecoveredDisplay();
    void recoverySharesChanged(ExactTextEdit::Change change = ExactTextEdit::Change::Replacement);
    void recoveryInputChanged(ExactTextEdit::Change change);
    void synchronizeRecoveryFields();
    void setBusy(bool busy);
    void clearPendingExport();
    void setRecoveryStatus(int status, quint8 threshold, quint16 suppliedCount, bool ready);
    static QString statusText(int status);
    quint64 nextGeneration();

    quint64 generation_ = 0;
    quint64 requestedResetGeneration_ = 0;
    bool resetRequested_ = false;
    bool clearingRecoveryFields_ = false;
    quint64 inFlightInspectionGeneration_ = 0;
    Pending pending_ = Pending::None;
    QThread *thread_ = nullptr;
    RustWorker *worker_ = nullptr;

    QAction *openAction_ = nullptr;
    QAction *saveAction_ = nullptr;
    QAction *primaryAction_ = nullptr;
    QList<QAction *> modeActions_;
    QTabBar *modeSelector_ = nullptr;
    QStackedWidget *pages_ = nullptr;
    ExactTextEdit *secretInput_ = nullptr;
    QLabel *secretFileMetadata_ = nullptr;
    QWidget *fileCard_ = nullptr;
    QPushButton *chooseSecretFileButton_ = nullptr;
    QPushButton *useTextSecretButton_ = nullptr;
    SecureByteBuffer secretFileBytes_;
    bool usesSecretFile_ = false;
    ShareStepper *threshold_ = nullptr;
    ShareStepper *shareCount_ = nullptr;
    EncodingButton *createEncoding_ = nullptr;
    QCheckBox *protectWithPassphrase_ = nullptr;
    QWidget *createPassphrasePanel_ = nullptr;
    ExactTextEdit *createPassphrase_ = nullptr;
    ExactTextEdit *confirmPassphrase_ = nullptr;
    QPushButton *createButton_ = nullptr;
    ActionStatus *createStatus_ = nullptr;
    QLabel *createSummary_ = nullptr;
    bool createReady_ = false;
    QWidget *createdResult_ = nullptr;
    QWidget *createdRows_ = nullptr;
    QList<QPlainTextEdit *> generatedShareDisplays_;
    QList<CopyButton *> generatedShareCopyButtons_;
    QList<QPushButton *> generatedShareSaveButtons_;
    QList<QLabel *> generatedShareStatuses_;
    quint16 nextGeneratedShare_ = 0;
    qsizetype retainedGeneratedPresentationBytes_ = 0;
    bool lazyGeneratedPresentation_ = false;
    int revealedGeneratedShareIndex_ = -1;
    SegmentedShareView *revealedGeneratedShare_ = nullptr;

    static constexpr qsizetype kMaximumRetainedRecoveryBytes = 160 * 1'048'576;
    const qsizetype retainedRecoveryLimit_;
    QVBoxLayout *recoveryFieldsLayout_ = nullptr;
    QList<ExactTextEdit *> recoveryFields_;
    QTimer *recoverySyncTimer_ = nullptr;
    EncodingButton *recoveryEncoding_ = nullptr;
    QLabel *recoveryDetectedFormat_ = nullptr;
    ActionStatus *recoveryStatus_ = nullptr;
    QBoxLayout *recoveredActions_ = nullptr;
    QLabel *recoveredKind_ = nullptr;
    QLabel *recoveredExportStatus_ = nullptr;
    QLabel *binaryHint_ = nullptr;
    QWidget *binaryIcon_ = nullptr;
    QWidget *recoveryPassphrasePanel_ = nullptr;
    ExactTextEdit *recoveryPassphrase_ = nullptr;
    bool recoveryProtected_ = false;
    QPushButton *addRecoveryButton_ = nullptr;
    QPushButton *loadRecoveryFilesButton_ = nullptr;
    QPushButton *recoverButton_ = nullptr;
    QWidget *recoveryResult_ = nullptr;
#ifdef Q_OS_WIN
    ExactTextEdit *recoveredDisplay_ = nullptr;
#else
    QPlainTextEdit *recoveredDisplay_ = nullptr;
#endif
    CopyButton *copyRecovered_ = nullptr;
    QPushButton *saveRecovered_ = nullptr;

    std::shared_ptr<DesktopAllocationPolicy> allocationPolicy_;
    std::shared_ptr<FileIo> fileIo_;
    OpenFileDialog openFileDialog_;
    OpenFilesDialog openFilesDialog_;
    SaveFileDialog saveFileDialog_;
    QString pendingDestination_;
    quint16 pendingShareIndex_ = 0;
};
