#include "ui/WorkflowWidgets.h"

#include <QHeaderView>
#include <QLabel>
#include <QLineEdit>
#include <QMessageBox>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QScrollArea>
#include <QSplitter>
#include <QTableWidget>
#include <QVBoxLayout>

namespace je::workflowUi {
namespace {

constexpr int kMinTwoPanes = 760;
constexpr int kSourceWidth = 370;
constexpr int kDetailsWidth = 510;
constexpr int kIdWidth = 138;
constexpr int kFieldWidth = 96;

}  // namespace

QLabel* note(const QString& text) {
    auto* label = new QLabel;
    label->setTextFormat(Qt::PlainText);
    label->setWordWrap(true);
    label->setTextInteractionFlags(Qt::TextSelectableByMouse);
    label->setText(text);
    auto policy = label->sizePolicy();
    policy.setHorizontalPolicy(QSizePolicy::Ignored);
    label->setSizePolicy(policy);
    return label;
}

QLineEdit* line(const QString& name, const QString& label) {
    auto* field = new QLineEdit;
    field->setObjectName(name);
    field->setAccessibleName(label);
    field->setMinimumWidth(scaled(kFieldWidth));
    return field;
}

QPushButton* action(const QString& text, const QString& name) {
    auto* button = new QPushButton(text);
    button->setObjectName(name);
    button->setAutoDefault(false);
    return button;
}

QPlainTextEdit* view(const QString& name, const QString& label) {
    auto* text = new QPlainTextEdit;
    text->setReadOnly(true);
    text->setObjectName(name);
    text->setAccessibleName(label);
    text->setTabChangesFocus(true);
    return text;
}

QWidget* scrollable(QWidget* page) {
    auto* scroll = new QScrollArea;
    scroll->setFrameShape(QFrame::NoFrame);
    scroll->setWidgetResizable(true);
    scroll->setWidget(page);
    return scroll;
}

QTableWidget* pairs(const QString& name, const QString& label) {
    auto* table = new QTableWidget(0, 2);
    table->setObjectName(name);
    table->setAccessibleName(label);
    table->setSelectionBehavior(QAbstractItemView::SelectRows);
    table->setSelectionMode(QAbstractItemView::SingleSelection);
    table->setEditTriggers(QAbstractItemView::DoubleClicked | QAbstractItemView::SelectedClicked
                           | QAbstractItemView::EditKeyPressed | QAbstractItemView::AnyKeyPressed);
    table->setHorizontalHeaderLabels({QStringLiteral("ID"), label});
    table->setColumnWidth(0, scaled(kIdWidth));
    table->horizontalHeader()->setStretchLastSection(true);
    table->verticalHeader()->hide();
    return table;
}

void appendPair(QTableWidget* table, const QString& key, const QString& value) {
    const int row = table->rowCount();
    table->insertRow(row);
    table->setItem(row, 0, new QTableWidgetItem(key));
    table->setItem(row, 1, new QTableWidgetItem(value));
}

bool confirm(QWidget* parent, const QString& text) {
    QMessageBox question(QMessageBox::Question, parent->window()->windowTitle(), text, QMessageBox::Yes | QMessageBox::Cancel, parent);
    question.setTextFormat(Qt::PlainText);
    question.setDefaultButton(QMessageBox::Cancel);
    return question.exec() == QMessageBox::Yes;
}

QThreadPool* filePool() {
    static auto* pool = createWorkerPool(2);
    return pool;
}

Panes::Panes(QWidget* list, const QString& title, const QString& name)
    : list_(list), title_(title), tabs_(new QTabWidget), split_(new QSplitter) {
    setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Expanding);
    auto* layout = new QVBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->addWidget(split_);
    split_->addWidget(list_);
    split_->addWidget(tabs_);
    split_->setChildrenCollapsible(false);
    split_->setSizes({scaled(kSourceWidth), scaled(kDetailsWidth)});
    tabs_->setObjectName(name);
    tabs_->setUsesScrollButtons(true);
}

void Panes::showList() {
    if (tabs_->indexOf(list_) >= 0) tabs_->setCurrentWidget(list_);
}

void Panes::resizeEvent(QResizeEvent* event) {
    QWidget::resizeEvent(event);
    const auto index = tabs_->indexOf(list_);
    if (width() < scaled(kMinTwoPanes) && index < 0) {
        const bool selected = first_ || list_->isAncestorOf(focusWidget());
        tabs_->insertTab(0, list_, title_);
        if (selected) showList();
    } else if (width() >= scaled(kMinTwoPanes) && index >= 0) {
        tabs_->removeTab(index);
        split_->insertWidget(0, list_);
        list_->show();
        split_->setSizes({scaled(kSourceWidth), scaled(kDetailsWidth)});
    }
    first_ = false;
}

}  // namespace je::workflowUi
