#pragma once

#include "ui/SequenceRuns.h"

#include <QDialog>
#include <memory>

class QComboBox;
class QLabel;
class QPlainTextEdit;
class QPushButton;
class QTabWidget;
class QTreeWidget;
class QVBoxLayout;

namespace je {

class SequenceTransfer final : public QDialog {
public:
    SequenceTransfer(QWidget* parent, SequenceRuns* runs, int session);
    void openHandoff(const QString& path);
    void openAttachment(const QString& path) { openFiles({path}); }
    void openFiles(const QStringList& paths);
    void saveAttachment(const QString& path);
    SequenceSample source() const;
    const SequenceLink& link() const { return link_; }
    void require(const HandoffPackage& source, const QString& criterion);

protected:
    void dragEnterEvent(QDragEnterEvent* event) override;
    void dropEvent(QDropEvent* event) override;

private:
    QString checkFiles(const SequenceFiles& files) const;
    void showTask();
    void addFiles(QVBoxLayout* layout);
    void addPreview(QVBoxLayout* layout);
    void addExport(QVBoxLayout* layout, int session);
    void addImport(QVBoxLayout* layout);
    void updateNodes();
    void showPackage();
    void showReport();
    void showSteps();
    void selectMapping();
    void changeMapping();
    void prepare();
    void save();
    void setSource(const HandoffPackage& source);
    void setPackage(const SequencePackage& package, const QByteArray& bytes);
    void setBusy(bool busy);
    void warn(const QString& text);

    SequenceRuns* runs_;
    bool writing_;
    QString project_;
    SourceRef required_;
    QString criterion_;
    std::optional<HandoffPackage> handoff_;
    SequencePackage package_;
    QByteArray bytes_;
    QList<SequenceSample> reports_;
    QList<SequencePlan> orders_;
    QMap<QString, QString> nodes_;
    QMap<int, QMap<QString, QString>> mappings_;
    SequenceLink link_;
    QPushButton* choose_;
    QPushButton* open_ = nullptr;
    QComboBox* select_;
    QComboBox* report_ = nullptr;
    QTreeWidget* ordersView_ = nullptr;
    QTreeWidget* rows_;
    QComboBox* replacement_ = nullptr;
    QPlainTextEdit* preview_;
    QPlainTextEdit* task_ = nullptr;
    QTabWidget* previews_ = nullptr;
    QLabel* status_;
    QLabel* summary_;
    QPushButton* confirm_;
    QString originalError_;
    QString attachmentError_;
    QString sourcePath_;
    QString attachmentPath_;
    std::shared_ptr<std::atomic_bool> cancelled_ = std::make_shared<std::atomic_bool>(false);
    bool busy_ = false;
};

}  // namespace je
