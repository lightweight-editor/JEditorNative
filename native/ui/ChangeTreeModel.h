#pragma once

#include "core/ChangeLists.h"
#include "core/GitCommit.h"

#include <QAbstractItemModel>

namespace je {

struct ChangeFilter {
    QString root;
    QString list;
    QString query;
    bool directories = false;
    bool modules = false;
    bool untracked = true;
};

/// 純資料在背景組成樹狀結構，畫面只索取可見列。
/// Assemble plain rows off-thread. The view requests presentation only for visible items.
struct ChangeTree {
    struct Row {
        int parent = -1;
        int ordinal = 0;
        int file = -1;
        int hunk = -1;
        int count = 0;
        int checked = 0;
        QString text;
        QString directory;
        QString key;
        QList<int> children;
    };
    QList<Row> rows{Row{}};
    QList<GitFileStatus> files;
    ChangeLists lists;
    QHash<QString, bool> checks;
    QString visibleList;
    bool reconciled = false;

    void build(const ChangeFilter& filter);

private:
    int append(int parent, Row row);
    void addFile(int parent, int index, const FileAssignment& assignment);
};

class ChangeTreeModel : public QAbstractItemModel {
public:
    explicit ChangeTreeModel(QObject* parent);
    QModelIndex index(int row, int column, const QModelIndex& parent = {}) const override;
    QModelIndex parent(const QModelIndex& index) const override;
    int rowCount(const QModelIndex& parent = {}) const override;
    int columnCount(const QModelIndex& = {}) const override { return 2; }
    QVariant data(const QModelIndex& index, int role) const override;
    Qt::ItemFlags flags(const QModelIndex& index) const override;
    bool setData(const QModelIndex& index, const QVariant& value, int role) override;

    void reset(ChangeTree tree);
    QList<GitSelection> selection(const QModelIndexList& selected, bool checkedOnly) const;
    QList<GitFileStatus> entries(const QModelIndexList& selected) const;
    GitFileStatus file(const QModelIndex& index) const;
    const QHash<QString, bool>& checks() const { return tree_.checks; }

private:
    QModelIndex rowIndex(int id) const;
    void setChecked(int id, bool checked);
    void collect(int id, QSet<int>& rows) const;
    ChangeTree tree_;
};

}  // namespace je
