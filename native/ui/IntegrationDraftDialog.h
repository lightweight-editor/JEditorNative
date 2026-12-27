#pragma once

#include "core/IntegrationDraft.h"

#include <QDialog>
#include <QPointer>

#include <functional>

class QCheckBox;
class QComboBox;
class QLabel;
class QPlainTextEdit;
class QPushButton;
class QTabWidget;
class QTextDocument;
class QTreeWidget;
class QTreeWidgetItem;
class QVBoxLayout;

namespace je {

class CodeEditor;

struct IntegrationDraftHooks {
    enum class Access { Find, Open, Current };
    std::function<CodeEditor*(const QString&, const QString&, Access)> editor;
    std::function<QString(const ChangeRef&)> owner;
    std::function<QString()> project = {};
    std::function<QString(const ChangeRef&)> impact = {};
};

class IntegrationDraftDialog final : public QDialog {
    Q_OBJECT

public:
    IntegrationDraftDialog(QWidget* parent, const WorktreeComparison& comparison, const IntegrationCheck& check,
                           const QList<IntegrationSelection>& selected, const QString& checkpoints,
                           const IntegrationDraftHooks& hooks, int initial);
    ~IntegrationDraftDialog() override;
    static bool closeUnder(QWidget* parent);
    static void cancelApplying(QWidget* parent, const QList<CodeEditor*>& closing);

signals:
    void adopted(const QString& path);

protected:
    void done(int result) override;

private:
    using Token = std::shared_ptr<std::atomic_bool>;
    enum class Operation { Preview, Replan, Apply, Recheck };
    struct Stamp {
        QPointer<CodeEditor> editor;
        QPointer<QTextDocument> document;
        int revision = -1;
        bool modified = false;
        QString buffer;
        bool tooLarge = false;
    };
    struct Applied {
        AdoptionInputs inputs;
        AdoptionPlan plan;
    };
    struct File {
        QTreeWidgetItem* item;
        QList<ChangeRef> refs;
        std::optional<Applied> applied;
        bool skipped = false;
        QPointer<CodeEditor> observed;
        QList<AdoptionResolution> resolutions;
        QStringList resolvedLines, expiredLines;
        std::array<QByteArray, 3> digests;
        bool reviewed = false;
        bool exact = false;
    };
    struct Request {
        QList<ChangeRef> refs;
        QList<int> marked;
        std::optional<QString> buffer;
        QList<AdoptionResolution> resolutions;
        std::optional<Applied> applied;
        std::optional<AdoptionFile> cached;
        std::array<QByteArray, 3> digests;
        bool tooLarge = false;
    };
    struct Sample {
        AdoptionFile file;
        AdoptionInputs selected;
        AdoptionPlan plan;
        std::optional<AdoptionReview> review;
        bool expired = false;
    };
    struct Batch {
        IntegrationCheck check;
        QList<Sample> samples;
        QString error;
    };
    static Sample evaluate(const WorktreeComparison& comparison, const IntegrationCheck& check,
                           const QList<IntegrationSelection>& selected, const Request& request, const Token& token);
    static Batch inspect(const WorktreeComparison& comparison, const IntegrationCheck& check,
                         const QList<IntegrationSelection>& selected, const QList<Request>& requests,
                         const QString& checkpoints, const Token& token, Operation operation);
    void buildLayout();
    void buildPanes();
    void buildActions(QVBoxLayout* layout);
    void populate(int initial);
    void selectFile();
    void focusChange();
    void openEditor();
    void togglePause();
    void skipFile();
    void resetPreview();
    void cancel();
    void start(Operation operation);
    void submit(Operation operation);
    bool unchanged(const QList<Stamp>& stamps, bool all) const;
    void expire(File& file);
    void invalidate();
    void finish(Operation operation, const Batch& result);
    void commit(const Sample& sample);
    void describe();
    void showConflict();
    void resolve(bool skip);
    void updateActions();
    void changed(const QString& path);
    void watch(int index, CodeEditor* editor);
    void updateRows(File& file, const Sample& sample);
    void showReview(const File& file);
    bool stillCurrent(const AdoptionFile& file) const;
    bool confirmClose();
    QString absolutePath(const File& file) const;
    QList<int> marked(const File& file) const;
    Stamp snapshot(const File& file) const;

    WorktreeComparison comparison_;
    IntegrationCheck check_;
    QList<IntegrationSelection> selected_;
    QString checkpoints_;
    IntegrationDraftHooks hooks_;
    QList<File> files_;
    int active_ = -1;
    Stamp stamp_;
    Sample sample_;
    Token token_;
    bool paused_ = false;
    bool stale_ = false;
    bool closing_ = false;
    bool applying_ = false;
    bool checked_ = false;
    bool manualDirty_ = false;
    QTreeWidget* list_;
    QLabel* status_;
    QTabWidget* tabs_;
    QPlainTextEdit *before_, *after_, *ancestor_, *left_, *right_, *saved_, *review_;
    QComboBox* conflict_;
    QPlainTextEdit *optionA_, *optionB_, *manual_;
    QPlainTextEdit* impact_ = nullptr;
    QPushButton *resolve_, *discard_, *omit_, *open_, *apply_, *pause_, *skip_, *recheck_, *integration_;
    QCheckBox* confirm_;
};

}  // namespace je
