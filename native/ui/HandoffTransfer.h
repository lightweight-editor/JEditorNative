#pragma once

#include "core/HandoffPackage.h"

#include <QCoreApplication>
#include <QHash>
#include <QPointer>
#include <memory>

class QCheckBox;
class QDialog;
class QLabel;
class QLineEdit;
class QListWidget;
class QPlainTextEdit;
class QPushButton;
class QTabWidget;
class QTreeWidget;
class QVBoxLayout;

namespace je {

class AgentHandoffDialog;
class HandoffReplies;
struct HandoffDraft;
struct HandoffReceipt;

struct HandoffTransfer {
    Q_DECLARE_TR_FUNCTIONS(HandoffTransfer)
public:
    explicit HandoffTransfer(AgentHandoffDialog* owner);
    void open();
    void readFile(const QString& path);
    bool canClose();

private:
    friend class HandoffReplies;
    void jump(const ImportedItem& entry);
    std::shared_ptr<HandoffReplies> replies_;
    void createImport(QVBoxLayout* layout);
    void createInbox(QVBoxLayout* layout);
    void createExport(QVBoxLayout* layout);
    void showFile(PackageRead read);
    void includeChecked();
    void refreshInbox();
    void showItem(int row);
    void locate(int row);
    void reviewTest(int row);
    void addDraft();
    QString addSelected(HandoffDraft& draft) const;
    void exportReceipt(const HandoffReceipt& receipt);
    void selectCopy();
    void preview();
    void saveAs();
    bool current() const;

    AgentHandoffDialog* owner_;
    QDialog* window_;
    QTabWidget* tabs_;
    QLabel* destination_;
    QPushButton* open_;
    QLabel* source_;
    QListWidget* entries_;
    QPlainTextEdit* input_;
    QPushButton* include_;
    PackageRead incoming_;
    QListWidget* selected_;
    QPlainTextEdit* details_;
    QPushButton* locate_;
    QPushButton* review_;
    PackageInbox inbox_;
    QTreeWidget* outgoing_;
    QCheckBox* observations_;
    QLineEdit* copy_;
    QLabel* count_;
    QPlainTextEdit* output_;
    QPushButton* save_;
    HandoffPackage package_;
    QByteArray bytes_;
    int receipt_ = 0;
    QHash<int, QString> previous_;
    QHash<QByteArray, int> exporters_;
    int generation_ = 0;
};

}  // namespace je
