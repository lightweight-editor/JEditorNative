#include "ui/StructurePanel.h"
#include "ui/EmptyHint.h"
#include "ui/ItemViewKeys.h"

#include "syntax/DocumentMirror.h"
#include "syntax/SyntaxTree.h"
#include "ui/CodeEditor.h"
#include "ui/EditorLsp.h"
#include "ui/Icons.h"
#include "ui/UiMetrics.h"

#include <QAbstractItemModel>
#include <QHBoxLayout>
#include <QHash>
#include <QHeaderView>
#include <QIcon>
#include <QPainter>
#include <QPixmap>
#include <QTimer>
#include <QToolButton>
#include <QTreeView>
#include <QVBoxLayout>

namespace je {

namespace {

// 編輯停下多久之後重新整理 / How long after editing stops the tree is refreshed.
constexpr int kRefreshDelayMs = 600;
// 圖示畫成 64 像素，放大的介面與高 DPI 螢幕上縮小顯示仍然清楚
// Icons are drawn at 64 pixels, so they stay sharp when shrunk on a scaled UI or a high-DPI screen.
constexpr int kIconSize = 64;
// 圓與圖示邊緣留的空隙、字母的高度，都是圖示邊長的比例，所以圖示縮放時一起縮放
// The disc's inset and the letter's height are fractions of the icon side, so they scale with the icon.
constexpr int kDiscInset = kIconSize / 16;
constexpr int kLetterPixels = kIconSize * 2 / 3;
// LSP 的 SymbolKind 從 1（File）到 26（TypeParameter）/ LSP SymbolKind runs from 1 (File) to 26 (TypeParameter).
constexpr int kLastSymbolKind = 26;
constexpr int kAutoExpandLimit = 2000;
constexpr int kInitialDelayMs = 30;
constexpr int kKindClass = 5;
constexpr int kKindMethod = 6;
constexpr int kKindFunction = 12;
constexpr int kKindVariable = 13;
constexpr int kKindConstant = 14;

// 像 PyCharm 的符號圖示：有顏色的圓，裡面是種類的字母；同一種只畫一次
// Symbol icons in PyCharm's manner: a coloured disc with the kind's letter, drawn once per kind.
QIcon kindIcon(int kind) {
    if (kind < 1 || kind > kLastSymbolKind) {
        kind = 0;
    }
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
    painter.drawEllipse(pixmap.rect().adjusted(kDiscInset, kDiscInset, -kDiscInset, -kDiscInset));
    painter.setPen(Qt::white);
    QFont font = painter.font();
    font.setBold(true);
    font.setPixelSize(kLetterPixels);
    painter.setFont(font);
    painter.drawText(pixmap.rect(), Qt::AlignCenter, QString(badge.letter));
    painter.end();
    return *cache.insert(kind, QIcon(pixmap));
}

}  // namespace

class StructureModel final : public QAbstractItemModel {
public:
    using QAbstractItemModel::QAbstractItemModel;

    void replace(const EditorOutline& outline) {
        if (outline.symbols.isEmpty() && outline_.symbols.isEmpty()) {
            return;
        }
        beginResetModel();
        outline_ = outline;
        endResetModel();
    }

    int columnCount(const QModelIndex& = {}) const override { return 1; }

    int rowCount(const QModelIndex& parent = {}) const override {
        return static_cast<int>(children(parent).size());
    }

    QModelIndex index(int row, int column, const QModelIndex& parent = {}) const override {
        const auto& list = children(parent);
        if (column != 0 || row < 0 || row >= list.size()) {
            return {};
        }
        return createIndex(row, 0, static_cast<quintptr>(list.at(row)));
    }

    QModelIndex parent(const QModelIndex& index) const override {
        return index.isValid() ? forId(outline_.nodes.at(id(index)).parent) : QModelIndex{};
    }

    QVariant data(const QModelIndex& index, int role) const override {
        if (!index.isValid()) {
            return {};
        }
        const auto& entry = outline_.symbols.at(id(index));
        if (role == Qt::DecorationRole) {
            return kindIcon(entry.kind);
        }
        if (role == Qt::DisplayRole) {
            return entry.detail.isEmpty() ? entry.name : QStringLiteral("%1  %2").arg(entry.name, entry.detail);
        }
        return {};
    }

    QModelIndex atLine(int line) const { return forId(outline_.atLine(line)); }

    LspPosition position(const QModelIndex& index) const { return outline_.symbols.at(id(index)).position; }

private:
    static int id(const QModelIndex& index) { return static_cast<int>(index.internalId()); }

    const QList<int>& children(const QModelIndex& parent) const {
        return parent.isValid() ? outline_.nodes.at(id(parent)).children : outline_.roots;
    }

    QModelIndex forId(int id) const {
        return id < 0 ? QModelIndex{} : createIndex(outline_.nodes.at(id).row, 0, static_cast<quintptr>(id));
    }

    EditorOutline outline_;
};

StructurePanel::StructurePanel(QWidget* parent)
    : QWidget(parent), tree_(new QTreeView(this)), model_(new StructureModel(this)), followButton_(new QToolButton(this)),
      timer_(new QTimer(this)) {
    tree_->setModel(model_);
    EmptyHint::over(tree_, tr("The classes and functions of the open file appear here"));
    auto* bar = new QHBoxLayout;
    bar->setContentsMargins(toolBarMargins());
    bar->setSpacing(toolBarSpacing());
    followButton_->setText(tr("Follow Caret"));
    followButton_->setCheckable(true);
    followButton_->setChecked(true);
    // 側欄共用各分頁的最小寬度，兩個樹狀操作只顯示圖示。
    // Every side tab shares this minimum width. Keep the two tree controls compact.
    const auto treeButton = [this](IconId id, const QString& label) {
        auto* button = new QToolButton(this);
        button->setIcon(icon(id));
        button->setAccessibleName(label);
        button->setToolTip(label);
        button->setAutoRaise(true);
        return button;
    };
    auto* expandButton = treeButton(IconId::ExpandAll, tr("Expand All"));
    auto* collapseButton = treeButton(IconId::CollapseAll, tr("Collapse All"));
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
    connect(expandButton, &QToolButton::clicked, tree_, &QTreeView::expandAll);
    connect(collapseButton, &QToolButton::clicked, tree_, &QTreeView::collapseAll);
    connect(tree_, &QTreeView::clicked, this, &StructurePanel::activate);
    activateOnReturn(tree_);
    connect(tree_, &QTreeView::activated, this, &StructurePanel::activate);
    connect(followButton_, &QToolButton::toggled, this, [this](bool enabled) {
        if (enabled && editor_) {
            followCaret(editor_->textCursor().blockNumber());
        }
    });
}

void StructurePanel::setEditor(CodeEditor* editor, EditorLsp* lsp) {
    for (const auto& connection : std::as_const(connections_)) {
        disconnect(connection);
    }
    connections_.clear();
    request_.cancel();
    timer_->stop();
    editor_ = editor;
    lsp_ = lsp;
    dirty_ = true;
    model_->replace({});
    if (!editor) {
        return;
    }
    connections_.append(connect(editor->mirror(), &DocumentMirror::changed, this, &StructurePanel::scheduleRefresh));
    connections_.append(connect(editor->mirror(), &DocumentMirror::reset, this, &StructurePanel::scheduleRefresh));
    connections_.append(connect(editor, &CodeEditor::pathChanged, this, &StructurePanel::scheduleRefresh));
    connections_.append(connect(editor, &CodeEditor::languageChanged, this, [this] { setEditor(editor_, lsp_); }));
    connections_.append(connect(editor, &QObject::destroyed, this, [this] { setEditor(nullptr, nullptr); }));
    connections_.append(connect(editor, &CodeEditor::cursorMoved, this, [this](int line) {
        if (followButton_->isChecked() && isVisible()) {
            followCaret(line);
        }
    }));
    if (auto* tree = editor->syntaxTree()) {
        connections_.append(connect(tree, &SyntaxTree::rangeInvalidated, this, [this] {
            if (!lsp_ || !lsp_->canListSymbols()) {
                scheduleRefresh();
            }
        }));
    }
    if (lsp) {
        connections_.append(connect(lsp, &EditorLsp::sessionChanged, this, &StructurePanel::scheduleRefresh));
    }
    if (isVisible()) {
        timer_->start(kInitialDelayMs);
    }
}

void StructurePanel::showEvent(QShowEvent* event) {
    QWidget::showEvent(event);
    if (dirty_ && editor_) {
        timer_->start(kInitialDelayMs);
    }
}

void StructurePanel::hideEvent(QHideEvent* event) {
    QWidget::hideEvent(event);
    timer_->stop();
    request_.cancel();
    dirty_ = true;
    model_->replace({});
}

void StructurePanel::scheduleRefresh() {
    dirty_ = true;
    request_.cancel();
    if (isVisible()) {
        timer_->start(kRefreshDelayMs);
    }
}

void StructurePanel::refresh() {
    if (!editor_ || !isVisible()) {
        return;
    }
    request_.start(this, editor_, lsp_, [this](const EditorOutline& outline) {
        dirty_ = false;
        model_->replace(outline);
        if (outline.symbols.size() <= kAutoExpandLimit) {
            tree_->expandAll();
        }
        if (editor_ && followButton_->isChecked()) {
            followCaret(editor_->textCursor().blockNumber());
        }
    });
}

void StructurePanel::activate(const QModelIndex& index) {
    if (!dirty_ && editor_ && index.isValid() && index.model() == model_) {
        editor_->goTo(model_->position(index));
    }
}

void StructurePanel::followCaret(int line) {
    if (dirty_) {
        return;
    }
    const auto index = model_->atLine(line);
    if (index == tree_->currentIndex()) {
        return;
    }
    if (index.isValid()) {
        tree_->scrollTo(index);
    }
    tree_->setCurrentIndex(index);
}

}  // namespace je
