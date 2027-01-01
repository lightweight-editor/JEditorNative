#pragma once

#include "core/WorkflowImport.h"

#include <QAbstractTableModel>
#include <QSortFilterProxyModel>

namespace je::workflowUi {

class Rows final : public QAbstractTableModel {
    Q_OBJECT

public:
    enum Column { Item, Status, Line, ColumnCount };
    enum Category { All, Portable, Binding, Decision, Reference, Selected };
    using QAbstractTableModel::QAbstractTableModel;

    int rowCount(const QModelIndex& parent = {}) const override;
    int columnCount(const QModelIndex& parent = {}) const override;
    QVariant headerData(int section, Qt::Orientation orientation, int role) const override;
    QVariant data(const QModelIndex& index, int role) const override;
    Qt::ItemFlags flags(const QModelIndex& index) const override;
    bool setData(const QModelIndex& index, const QVariant& value, int role) override;

    const QList<WorkflowSource>& sources() const { return sources_; }
    const WorkflowSource* source() const;
    int active() const { return active_; }
    void append(const QList<WorkflowSource>& batch);
    void activate(int source);
    void removeCurrent();
    const WorkflowCandidate* row(int index) const;
    WorkflowChoice choice(int index) const;
    bool checked(int index) const;
    void update(const WorkflowChoice& choice);
    void checkRows(const QList<int>& items, bool include);
    WorkflowSelections selections() const;
    void setPrefix(const QString& prefix);
    QString prefix() const { return prefixes_.value(active_); }
    Category category(int index) const;

signals:
    void selectionEdited();

private:
    using Position = QPair<int, int>;
    QList<WorkflowSource> sources_;
    QMap<Position, WorkflowChoice> edits_;
    QList<Position> order_;
    QSet<Position> checked_;
    QMap<int, QString> prefixes_;
    int active_ = -1;
    WorkflowChoice choice(const Position& position) const;
};

class Filter final : public QSortFilterProxyModel {
public:
    explicit Filter(Rows* model);
    void show(const QString& group, Rows::Category category, const QString& text);

protected:
    bool filterAcceptsRow(int sourceRow, const QModelIndex&) const override;

private:
    const Rows* rows_;
    QString group_;
    QString text_;
    Rows::Category category_ = Rows::All;
};

}  // namespace je::workflowUi
