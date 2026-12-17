#include "ui/StructurePanel.h"

#include "syntax/DocumentMirror.h"
#include "syntax/SyntaxOutline.h"
#include "syntax/SyntaxTree.h"
#include "ui/CodeEditor.h"
#include "ui/EditorLsp.h"

#include <QHBoxLayout>
#include <QHash>
#include <QHeaderView>
#include <QIcon>
#include <QPainter>
#include <QPixmap>
#include <QStyle>
#include <QTimer>
#include <QToolButton>
#include <QTreeWidget>
#include <QVBoxLayout>

namespace je {

namespace {

// 編輯停下多久之後重新整理 / How long after editing stops the tree is refreshed.
constexpr int kRefreshDelayMs = 600;
// 圖示畫成 64 像素，放大的介面與高 DPI 螢幕上縮小顯示仍然清楚
// Icons are drawn at 64 pixels, so they stay sharp when shrunk on a scaled UI or a high-DPI screen.
constexpr int kIconSize = 64;
constexpr int kLineRole = Qt::UserRole + 1;
constexpr int kColumnRole = Qt::UserRole + 2;
constexpr int kKindClass = 5;
constexpr int kKindMethod = 6;
constexpr int kKindFunction = 12;
constexpr int kKindVariable = 13;
constexpr int kKindConstant = 14;

// 像 PyCharm 的符號圖示：有顏色的圓，裡面是種類的字母；同一種只畫一次
// Symbol icons in PyCharm's manner: a coloured disc with the kind's letter, drawn once per kind.
QIcon kindIcon(int kind) {
    static QHash<int, QIcon> cache;
    if (const auto it = cache.constFind(kind); it != cache.cend()) {
        return *it;
    }
    struct Badge {
        QChar letter;
        QColor colour;
    };
    static const QHash<int, Badge> badges = {
        {kKindClass, {u'c', QColor(0x3d, 0x8a, 0xd9)}},    {kKindMethod, {u'm', QColor(0xd9, 0x6c, 0x3d)}},
        {kKindFunction, {u'f', QColor(0xd9, 0x6c, 0x3d)}}, {kKindVariable, {u'v', QColor(0x8a, 0x6b, 0xc9)}},
        {kKindConstant, {u'k', QColor(0x8a, 0x6b, 0xc9)}},
    };
    const QString kindName = symbolKindName(kind);
    const QChar letter = kindName.isEmpty() ? u'?' : kindName.at(0).toLower();
    const Badge badge = badges.value(kind, {letter, QColor(0x6f, 0x73, 0x7a)});
    QPixmap pixmap(kIconSize, kIconSize);
    pixmap.fill(Qt::transparent);
    QPainter painter(&pixmap);
    painter.setRenderHint(QPainter::Antialiasing);
    painter.setPen(Qt::NoPen);
    painter.setBrush(badge.colour);
    painter.drawEllipse(pixmap.rect().adjusted(kIconSize / 16, kIconSize / 16, -kIconSize / 16, -kIconSize / 16));
    painter.setPen(Qt::white);
    QFont font = painter.font();
    font.setBold(true);
    font.setPixelSize(kIconSize * 2 / 3);
    painter.setFont(font);
    painter.drawText(pixmap.rect(), Qt::AlignCenter, QString(badge.letter));
    painter.end();
    return *cache.insert(kind, QIcon(pixmap));
}

}  // namespace

StructurePanel::StructurePanel(QWidget* parent)
    : QWidget(parent), tree_(new QTreeWidget(this)), followButton_(new QToolButton(this)), timer_(new QTimer(this)) {
    auto* bar = new QHBoxLayout;
    bar->setContentsMargins(4, 2, 4, 2);
    followButton_->setText(tr("Follow Caret"));
    followButton_->setCheckable(true);
    followButton_->setChecked(true);
    // 側欄共用各分頁的最小寬度，兩個樹狀操作只顯示圖示。
    // Every side tab shares this minimum width. Keep the two tree controls compact.
    const auto treeButton = [this](QStyle::StandardPixmap icon, const QString& label) {
        auto* button = new QToolButton(this);
        button->setIcon(style()->standardIcon(icon));
        button->setAccessibleName(label);
        button->setToolTip(label);
        button->setAutoRaise(true);
        return button;
    };
    auto* expandButton = treeButton(QStyle::SP_ArrowDown, tr("Expand All"));
    auto* collapseButton = treeButton(QStyle::SP_ArrowUp, tr("Collapse All"));
    bar->addWidget(followButton_);
    bar->addStretch(1);
    bar->addWidget(expandButton);
    bar->addWidget(collapseButton);
    auto* layout = new QVBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(0);
    layout->addLayout(bar);
    layout->addWidget(tree_);
    tree_->setHeaderHidden(true);
    tree_->setUniformRowHeights(true);
    timer_->setSingleShot(true);
    timer_->setInterval(kRefreshDelayMs);
    connect(timer_, &QTimer::timeout, this, &StructurePanel::refresh);
    connect(expandButton, &QToolButton::clicked, tree_, &QTreeWidget::expandAll);
    connect(collapseButton, &QToolButton::clicked, tree_, &QTreeWidget::collapseAll);
    connect(tree_, &QTreeWidget::itemClicked, this, [this](QTreeWidgetItem* item) {
        if (editor_ != nullptr) {
            editor_->goTo({item->data(0, kLineRole).toInt(), item->data(0, kColumnRole).toInt()});
        }
    });
}

void StructurePanel::setEditor(CodeEditor* editor, EditorLsp* lsp) {
    for (const QMetaObject::Connection& connection : std::as_const(connections_)) {
        disconnect(connection);
    }
    connections_.clear();
    editor_ = editor;
    lsp_ = lsp;
    tree_->clear();
    items_.clear();
    symbols_.clear();
    if (editor == nullptr) {
        return;
    }
    connections_.append(connect(editor->mirror(), &DocumentMirror::changed, this, &StructurePanel::scheduleRefresh));
    connections_.append(connect(editor, &CodeEditor::cursorMoved, this, [this](int line) {
        if (followButton_->isChecked() && isVisible()) {
            followCaret(line);
        }
    }));
    dirty_ = true;
    scheduleRefresh();
}

void StructurePanel::showEvent(QShowEvent* event) {
    QWidget::showEvent(event);
    if (dirty_) {
        scheduleRefresh();
    }
}

void StructurePanel::scheduleRefresh() {
    dirty_ = true;
    // 看不見就不問伺服器，等面板打開再說 / Hidden means no request; it waits until the panel opens.
    if (isVisible()) {
        timer_->start();
    }
}

void StructurePanel::refresh() {
    if (editor_ == nullptr || !isVisible()) {
        return;
    }
    dirty_ = false;
    if (lsp_ != nullptr && lsp_->canListSymbols()) {
        const QPointer<CodeEditor> editor = editor_;
        lsp_->requestSymbols([this, editor](const QList<SymbolEntry>& symbols) {
            if (editor == editor_) {
                populate(symbols);
            }
        });
        return;
    }
    // 沒有伺服器時，Python 用語法樹列出類別與函式 / Without a server, Python lists classes and functions from its tree.
    const SyntaxTree* tree = editor_->syntaxTree();
    populate(tree != nullptr ? syntaxSymbols(tree->tree(), editor_->currentText()) : QList<SymbolEntry>{});
}

void StructurePanel::populate(const QList<SymbolEntry>& symbols) {
    tree_->setUpdatesEnabled(false);
    tree_->clear();
    items_.clear();
    symbols_ = symbols;
    QList<QTreeWidgetItem*> parents;
    for (const SymbolEntry& symbol : symbols) {
        while (parents.size() > symbol.depth) {
            parents.removeLast();
        }
        auto* item = parents.isEmpty() ? new QTreeWidgetItem(tree_) : new QTreeWidgetItem(parents.last());
        item->setText(0, symbol.detail.isEmpty() ? symbol.name : QStringLiteral("%1  %2").arg(symbol.name, symbol.detail));
        item->setIcon(0, kindIcon(symbol.kind));
        item->setData(0, kLineRole, symbol.position.line);
        item->setData(0, kColumnRole, symbol.position.character);
        items_.append(item);
        parents.append(item);
    }
    tree_->expandAll();
    tree_->setUpdatesEnabled(true);
    if (editor_ != nullptr && followButton_->isChecked()) {
        followCaret(editor_->textCursor().blockNumber());
    }
}

void StructurePanel::followCaret(int line) {
    // 最後一個從 line 之前開始的符號就是游標所在的定義 / The last symbol starting before line encloses the caret.
    QTreeWidgetItem* best = nullptr;
    for (qsizetype i = 0; i < symbols_.size() && symbols_[i].position.line <= line; ++i) {
        best = items_[i];
    }
    if (best != nullptr && best != tree_->currentItem()) {
        const QSignalBlocker blocker(tree_);
        tree_->setCurrentItem(best);
        tree_->scrollToItem(best);
    }
}

}  // namespace je
