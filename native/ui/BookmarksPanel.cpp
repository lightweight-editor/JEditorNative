#include "ui/BookmarksPanel.h"

#include "core/BreakpointStore.h"
#include "core/LspTypes.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QHeaderView>
#include <QStringDecoder>
#include <QTreeWidget>
#include <QVBoxLayout>

namespace je {

namespace {

constexpr int kPathRole = Qt::UserRole + 1;
constexpr int kLineRole = Qt::UserRole + 2;
constexpr qint64 kPreviewFileLimit = 2 * 1024 * 1024;

QStringList fileLines(const QString& path) {
    QFile file(path);
    if (file.size() > kPreviewFileLimit || !file.open(QIODevice::ReadOnly)) {
        return {};
    }
    return QString(QStringDecoder(QStringDecoder::Utf8).decode(file.readAll())).split(u'\n');
}

}  // namespace

BookmarksPanel::BookmarksPanel(QWidget* parent) : QWidget(parent), tree_(new QTreeWidget(this)) {
    tree_->setHeaderLabels({tr("Bookmark"), tr("Line")});
    tree_->header()->setSectionResizeMode(0, QHeaderView::Stretch);
    auto* layout = new QVBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->addWidget(tree_);
    connect(tree_, &QTreeWidget::itemActivated, this, [this](QTreeWidgetItem* item) {
        if (item->data(0, kLineRole).isValid()) {
            emit locationActivated(item->data(0, kPathRole).toString(), item->data(0, kLineRole).toInt());
        }
    });
}

void BookmarksPanel::refresh(const BreakpointStore* bookmarks, const QHash<QChar, NavigationPoint>& mnemonics) {
    tree_->clear();
    if (bookmarks == nullptr) {
        return;
    }
    for (const QString& path : bookmarks->paths()) {
        auto* fileItem = new QTreeWidgetItem(tree_, {QFileInfo(path).fileName()});
        fileItem->setToolTip(0, QDir::toNativeSeparators(path));
        // 檔案只在打開面板時讀一次，拿來顯示每個書籤那一行的內容
        // Each file is read once, when the panel opens, to show the bookmarked lines.
        const QStringList lines = fileLines(path);
        for (const int line : bookmarks->lines(path)) {
            QString label = lines.value(line).trimmed();
            for (auto it = mnemonics.cbegin(); it != mnemonics.cend(); ++it) {
                if (it->line == line && pathKey(it->path) == pathKey(path)) {
                    label = QStringLiteral("[%1] %2").arg(it.key(), label);
                }
            }
            auto* item = new QTreeWidgetItem(fileItem, {label, QString::number(line + 1)});
            item->setData(0, kPathRole, path);
            item->setData(0, kLineRole, line);
        }
        fileItem->setExpanded(true);
    }
}

}  // namespace je
