#include "ui/WorkflowRows.h"

#include <algorithm>
#include <utility>

namespace je::workflowUi {
namespace {

using Row = WorkflowCandidate;
using Choice = WorkflowChoice;

QString label(Rows::Category category) {
    switch (category) {
    case Rows::Binding: return Rows::tr("Needs binding");
    case Rows::Decision: return Rows::tr("Needs a decision");
    case Rows::Reference: return Rows::tr("Reference only");
    default: return Rows::tr("Available");
    }
}

}  // namespace

int Rows::rowCount(const QModelIndex& parent) const {
    return parent.isValid() || !source() ? 0 : static_cast<int>(source()->rows.size());
}

int Rows::columnCount(const QModelIndex& parent) const {
    return parent.isValid() ? 0 : ColumnCount;
}

QVariant Rows::headerData(int section, Qt::Orientation orientation, int role) const {
    if (orientation != Qt::Horizontal || role != Qt::DisplayRole) return {};
    if (section == Item) return tr("Source item");
    return section == Status ? tr("Status") : tr("Line");
}

QVariant Rows::data(const QModelIndex& index, int role) const {
    const auto* item = row(index.row());
    if (!item || !index.isValid()) return {};
    if (role == Qt::CheckStateRole && index.column() == Item && item->kind != Row::Reference)
        return checked(index.row()) ? Qt::Checked : Qt::Unchecked;
    if (role != Qt::DisplayRole) return {};
    if (index.column() == Status) return label(category(index.row()));
    if (index.column() == Line) return item->line;
    const auto picked = choice(index.row());
    if (!picked.text.isNull()) return picked.text;
    if (!item->title.isEmpty()) return item->title;
    return !item->field.isEmpty() ? item->field : item->reason;
}

Qt::ItemFlags Rows::flags(const QModelIndex& index) const {
    auto flags = QAbstractTableModel::flags(index);
    const auto* item = row(index.row());
    if (index.column() == Item && item && item->kind != Row::Reference) flags |= Qt::ItemIsUserCheckable;
    return flags;
}

bool Rows::setData(const QModelIndex& index, const QVariant& value, int role) {
    if (role != Qt::CheckStateRole || !flags(index).testFlag(Qt::ItemIsUserCheckable)) return false;
    checkRows({index.row()}, value.toInt() == Qt::Checked);
    return true;
}

const WorkflowSource* Rows::source() const {
    return active_ < 0 || active_ >= sources_.size() ? nullptr : &sources_.at(active_);
}

void Rows::append(const QList<WorkflowSource>& batch) {
    if (batch.isEmpty()) return;
    beginResetModel();
    active_ = static_cast<int>(sources_.size());
    sources_.append(batch);
    endResetModel();
}

void Rows::activate(int source) {
    if (source == active_ || source < 0 || source >= sources_.size()) return;
    beginResetModel();
    active_ = source;
    endResetModel();
}

void Rows::removeCurrent() {
    if (!source()) return;
    beginResetModel();
    sources_.removeAt(active_);
    const auto oldEdits = std::exchange(edits_, {});
    for (auto it = oldEdits.cbegin(); it != oldEdits.cend(); ++it) {
        auto value = it.value();
        if (value.source == active_) continue;
        if (value.source > active_) --value.source;
        edits_.insert({value.source, value.row}, value);
    }
    order_.removeIf([this](const Position& position) { return position.first == active_; });
    checked_.clear();
    for (auto& position : order_) {
        if (position.first > active_) --position.first;
        checked_.insert(position);
    }
    for (int i = active_; i < sources_.size(); ++i) prefixes_[i] = prefixes_.value(i + 1);
    prefixes_.remove(static_cast<int>(sources_.size()));
    active_ = std::min(active_, static_cast<int>(sources_.size()) - 1);
    endResetModel();
}

const WorkflowCandidate* Rows::row(int index) const {
    return index < 0 || index >= rowCount() ? nullptr : &source()->rows.at(index);
}

WorkflowChoice Rows::choice(int index) const {
    return row(index) ? choice({active_, index}) : WorkflowChoice{};
}

WorkflowChoice Rows::choice(const Position& position) const {
    if (const auto edit = edits_.constFind(position); edit != edits_.constEnd()) return *edit;
    const auto& row = sources_.at(position.first).rows.at(position.second);
    WorkflowChoice result{position.first, position.second};
    if (row.kind == Row::Check || row.kind == Row::CiStep) result.use = Choice::Check;
    if (row.kind == Row::Report) result.use = Choice::Attachment;
    return result;
}

bool Rows::checked(int index) const {
    return checked_.contains({active_, index});
}

void Rows::update(const WorkflowChoice& value) {
    if (value.source != active_ || !row(value.row)) return;
    edits_.insert({active_, value.row}, value);
    emit dataChanged(index(value.row, Item), index(value.row, Status));
    emit selectionEdited();
}

void Rows::checkRows(const QList<int>& items, bool include) {
    if (items.isEmpty()) return;
    int first = rowCount();
    int last = -1;
    for (int i : items) {
        if (!row(i) || row(i)->kind == Row::Reference || checked(i) == include) continue;
        const Position position{active_, i};
        if (include) {
            checked_.insert(position);
            order_.append(position);
        } else {
            checked_.remove(position);
            order_.removeOne(position);
        }
        first = std::min(first, i);
        last = std::max(last, i);
    }
    if (last < 0) return;
    emit dataChanged(index(first, Item), index(last, Status));
    emit selectionEdited();
}

WorkflowSelections Rows::selections() const {
    WorkflowSelections result;
    result.prefixes = prefixes_;
    for (const auto& position : order_) result.choices.append(choice(position));
    return result;
}

void Rows::setPrefix(const QString& prefix) {
    if (!source()) return;
    prefixes_[active_] = prefix;
    emit selectionEdited();
}

Rows::Category Rows::category(int index) const {
    const auto* item = row(index);
    if (!item || item->kind == Row::Reference) return Reference;
    if (item->kind == Row::Decision || (item->kind == Row::Instruction && !item->reason.isEmpty())) return Decision;
    if (item->kind == Row::Check || item->kind == Row::CiStep || item->kind == Row::Report || item->kind == Row::Definition)
        return item->kind == Row::Definition && std::holds_alternative<std::monostate>(source()->plan->steps.at(item->step).task)
                   ? Portable : Binding;
    return Portable;
}

Filter::Filter(Rows* model) : QSortFilterProxyModel(model), rows_(model) {
    setSourceModel(model);
}

void Filter::show(const QString& group, Rows::Category category, const QString& text) {
    group_ = group;
    category_ = category;
    text_ = text;
    invalidate();
}

bool Filter::filterAcceptsRow(int sourceRow, const QModelIndex&) const {
    const auto* item = rows_->row(sourceRow);
    if (!item || (!group_.isEmpty() && item->group != group_)) return false;
    if (category_ == Rows::Selected && !rows_->checked(sourceRow)) return false;
    if (category_ != Rows::All && category_ != Rows::Selected && category_ != rows_->category(sourceRow)) return false;
    return text_.isEmpty() || item->title.contains(text_, Qt::CaseInsensitive) || item->field.contains(text_, Qt::CaseInsensitive)
           || item->reason.contains(text_, Qt::CaseInsensitive);
}

}  // namespace je::workflowUi
