#include "ui/DebugPanel.h"

#include "core/BackgroundTasks.h"
#include "core/FileIndex.h"
#include "core/LspNavigation.h"
#include "core/NavigationPreview.h"
#include "syntax/SyntaxNavigation.h"
#include "ui/QuickOpenDialog.h"

#include <QDir>
#include <QFutureWatcher>
#include <QTreeWidget>
#include <QtConcurrentRun>

#include <utility>

namespace je {

namespace {

constexpr int kMaxTypeMatches = 100;

void findClasses(const QString& path, const QString& name, QList<ProjectSymbol>& found) {
    if (!path.endsWith(".py") && !path.endsWith(".pyi") && !path.endsWith(".pyw")) {
        return;
    }
    const auto text = navigationText(path, {});
    if (!text.contains(name)) {
        return;
    }
    for (const auto& symbol : scanPythonSymbols(text, path)) {
        if (isClassLikeKind(symbol.kind) && symbol.name == name && found.size() < kMaxTypeMatches) {
            found.append(symbol);
        }
    }
}

// 只讀取型別名稱，不在受偵錯的程式內執行屬性或匯入模組。
// Match the reported type without evaluating a property or importing a module in the debuggee.
void lookup(QPromise<QList<ProjectSymbol>>& promise, const QString& name, const QString& frame,
            const QString& root, const QStringList& files) {
    QList<ProjectSymbol> found;
    findClasses(frame, name, found);
    if (found.isEmpty()) {
        const QDir dir(root);
        const auto frameKey = pathKey(frame);
        const auto total = static_cast<int>(files.size());
        promise.setProgressRange(0, total);
        for (int i = 0; i < total && !promise.isCanceled() && found.size() < kMaxTypeMatches; ++i) {
            promise.setProgressValue(i);
            const auto path = dir.filePath(files.at(i));
            if (pathKey(path) != frameKey) {
                findClasses(path, name, found);
            }
        }
    }
    promise.addResult(std::move(found));
}

}  // namespace

void DebugPanel::jumpToTypeSource(const QPersistentModelIndex& index) {
    const auto frames = session_->frames();
    const int current = session_->currentFrame();
    if (!index.parent().isValid() || !session_->isPaused() || current < 0 || current >= frames.size()) {
        return;
    }
    if (session_->isJavaScript()) {
        session_->requestJavaScriptType(index.data(kReferenceRole).toInt(), this, [this, index](const DebugFrame& source) {
            if (index.isValid()) {
                if (source.path.isEmpty()) {
                    emit message(tr("No type declaration found"));
                } else {
                    emit locationActivated(source.path, source.line, source.column);
                }
            }
        });
        return;
    }
    const auto type = index.sibling(index.row(), kTypeColumn).data().toString();
    if (type.isEmpty()) {
        emit message(tr("No type declaration found"));
        return;
    }
    if (typeLookup_) {
        typeLookup_->cancel();
    }
    auto* watcher = new QFutureWatcher<QList<ProjectSymbol>>(this);
    typeLookup_ = watcher;
    if (files_) {
        connect(files_, &FileIndex::rebuilding, watcher, &QFutureWatcherBase::cancel);
    }
    connect(this, &QObject::destroyed, watcher, &QFutureWatcherBase::cancel);
    BackgroundTasks::instance().watch(watcher, tr("Finding type source…"), [watcher] { watcher->cancel(); });
    connect(watcher, &QFutureWatcherBase::finished, this, [this, watcher, index] {
        watcher->deleteLater();
        if (typeLookup_ != watcher) {
            return;
        }
        typeLookup_ = nullptr;
        if (!index.isValid() || watcher->isCanceled()) {
            return;
        }
        showTypeMatches(watcher->result());
    });
    const auto name = type == "type" ? index.data().toString() : type.section(u'.', -1);
    watcher->setFuture(QtConcurrent::run(lookup, name, frames.at(current).path,
                                         files_ ? files_->root() : QString(), files_ ? files_->files() : QStringList()));
}

void DebugPanel::showTypeMatches(const QList<ProjectSymbol>& matches) {
    if (matches.isEmpty()) {
        emit message(tr("No type declaration found"));
        return;
    }
    if (matches.size() == 1) {
        const auto& match = matches.first();
        emit locationActivated(match.path, match.line, match.column);
        return;
    }
    auto* picker = new QuickOpenDialog(this, tr("Jump to Type Source"));
    QList<QuickItem> items;
    for (const auto& match : matches) {
        const auto where = QStringLiteral("%1:%2").arg(match.path).arg(match.line + 1);
        items.append({match.name, where, items.size()});
    }
    connect(variables_->model(), &QAbstractItemModel::modelAboutToBeReset, picker, &QDialog::reject);
    connect(picker, &QuickOpenDialog::chosen, this, [this, matches](const QVariant& row) {
        const auto& match = matches.at(row.toInt());
        emit locationActivated(match.path, match.line, match.column);
    });
    picker->setItems(items);
    picker->popup();
}

}  // namespace je
