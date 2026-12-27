#pragma once

#include "core/ReplyChecklist.h"

#include <QCoreApplication>
#include <QHash>
#include <functional>

class QComboBox;
class QDialog;
class QLabel;
class QLineEdit;
class QPlainTextEdit;
class QTreeWidget;
class QVBoxLayout;

namespace je {

class AgentHandoffDialog;
struct HandoffTransfer;

class HandoffReplies {
    Q_DECLARE_TR_FUNCTIONS(HandoffReplies)
public:
    HandoffReplies(HandoffTransfer* transfer, QVBoxLayout* layout);
    void compose(const ImportedItem& entry);
    void refresh();
    bool canClose();

private:
    struct Local {
        int comment = 0;
        int receipt = 0;
        int criterion = -1;
        int session = 0;
        QString node;
        QString key;
    };
    struct Line {
        PackageItem original;
        QString sheet;
        Claim claim;
        QString node;
        bool missing = false;
        bool conflict = false;
    };
    void createActions(QVBoxLayout* layout);
    void openSource(bool next);
    void openReply(const SourceRef& expected = {});
    void removeReply();
    void reopen();
    bool saveChecklist();
    void mapVersions();
    void select();
    void runAction();
    void compareTrials();
    void followStep(const QString& id, int step, bool setup, const QString& recipient);
    void link();
    QString evidence(const Local& local, bool* resolved = nullptr) const;
    void prepare();
    std::function<QString()> checkFiles() const;
    void sample();
    void reset();
    void notify(const QString& text) const;
    Line current() const;
    void updateRows();
    QString description(const Line& line) const;
    HandoffTransfer* transfer_;
    AgentHandoffDialog* owner_;
    QDialog* window_;
    QTreeWidget* rows_;
    QPlainTextEdit* details_;
    QLineEdit* question_;
    QComboBox* filter_;
    QComboBox* actions_;
    QLabel* status_;
    QMap<QByteArray, ReplySheet> drafts_;
    QMap<QByteArray, ReplySheet> sheets_;
    QMap<QByteArray, QSet<QString>> missing_;
    QMap<QByteArray, QString> paths_;
    PackageRead source_;
    PackageRead next_;
    ReplyChecklist list_;
    QHash<QString, Local> links_;
    QHash<QString, int> posted_;
    QList<Line> lines_;
    QString tree_;
    QByteArray selectedClaim_;
    bool dirty_ = false;
    int revision_ = 0;
};

}  // namespace je
