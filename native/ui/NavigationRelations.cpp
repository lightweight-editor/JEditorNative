#include "ui/NavigationActions.h"

#include "core/BackgroundTasks.h"
#include "core/FileIndex.h"
#include "syntax/PythonRelations.h"
#include "ui/CodeEditor.h"
#include "ui/HierarchyPanel.h"
#include "ui/QuickOpenDialog.h"
#include "ui/UsagePanel.h"

#include <QDir>
#include <QFileInfo>
#include <QFutureWatcher>
#include <QMainWindow>
#include <QStatusBar>
#include <QtConcurrentRun>

namespace je {

namespace {

constexpr int kStatusMessageMs = 5000;

HierarchyNode methodNode(const QList<MethodNode>& methods, int id) {
    const auto& target = methods.at(id).target;
    const auto& point = target.point;
    return {target.label, {}, point.path, point.line, point.column, {{"method", id}}};
}

HierarchyPanel::Fetch methodChildren(const QList<MethodNode>& methods) {
    return [methods](const QJsonObject& item, bool reverse, const auto& deliver) {
        const auto& method = methods.at(item.value("method").toInt());
        const auto& children = reverse ? method.overrides : method.parents;
        QList<HierarchyNode> nodes;
        nodes.reserve(children.size());
        for (int id : children) {
            nodes.append(methodNode(methods, id));
        }
        deliver(nodes);
    };
}

QList<QuickItem> relationChoices(const PythonRelations& relations, bool baseOnly) {
    QList<QuickItem> choices;
    auto append = [&choices](const RelationTarget& target) {
        const auto& point = target.point;
        const auto detail = QStringLiteral("%1:%2").arg(QDir::toNativeSeparators(point.path)).arg(point.line + 1);
        choices.append({target.label, detail, QVariantList{point.path, point.line, point.column}});
    };
    if (baseOnly) {
        for (int id : relations.methods.at(relations.root).parents) {
            append(relations.methods.at(id).target);
        }
    } else {
        for (const auto& target : relations.related) {
            append(target);
        }
    }
    return choices;
}

}  // namespace

void NavigationActions::cancelRelations() {
    if (relationCancel_) {
        relationCancel_->store(true);
        relationCancel_.reset();
    }
}

void NavigationActions::showRelations(RelationView view) {
    auto* editor = hooks_.currentEditor();
    if (!editor || editor->filePath().isEmpty() || editor->isLoading() || editor->isPaged()
        || (editor->languageId() != QStringLiteral("python") && !editor->filePath().endsWith(QStringLiteral(".pyi")))) {
        window_->statusBar()->showMessage(tr("Open a Python file to find related symbols"), kStatusMessageMs);
        return;
    }
    const auto current = navigationGuard(editor);
    auto* index = hooks_.fileIndex ? hooks_.fileIndex() : nullptr;
    if (index && index->isIndexing()) {
        // 等待同一輪索引，不再同時掃一次專案 / Reuse the pending scan instead of walking the project twice.
        auto* pending = new QObject(this);
        connect(index, &FileIndex::cancelled, pending, &QObject::deleteLater);
        connect(index, &FileIndex::rebuilding, pending, &QObject::deleteLater);
        connect(index, &FileIndex::ready, pending, [this, current, view, pending] {
            pending->deleteLater();
            if (current()) {
                showRelations(view);
            }
        });
        return;
    }
    RelationRequest request;
    request.source = placeOf(editor);
    request.root = hooks_.projectRoot();
    const auto editors = hooks_.editors();
    request.buffers = usageBuffers(editors);
    const auto layout = index ? index->layout() : ProjectLayout(request.root);
    request.sourceRoots = layout.workspaceFolders();
    if (index) {
        request.files = index->files();
    }
    QStringList open;
    for (auto* tab : editors) {
        if (tab && !tab->filePath().isEmpty() && layout.contains(tab->filePath())) {
            open.append(tab->filePath());
        }
    }
    startRelations(view, std::move(request), open, current);
}

void NavigationActions::startRelations(RelationView view, RelationRequest request, const QStringList& open,
                                       const std::function<bool()>& current) {
    auto* watcher = new QFutureWatcher<PythonRelations>(this);
    const auto token = relationCancel_ = std::make_shared<std::atomic_bool>(false);
    BackgroundTasks::instance().watch(watcher, tr("Finding related Python symbols…"), [token] { token->store(true); });
    connect(watcher, &QFutureWatcherBase::finished, this, [this, watcher, current, view, token] {
        watcher->deleteLater();
        if (relationCancel_ == token) {
            relationCancel_.reset();
        }
        if (current() && !token->load()) {
            presentRelations(view, watcher->result());
        }
    });
    watcher->setFuture(QtConcurrent::run([request = std::move(request), open, token]() mutable {
        // 加入索引建立後的新分頁。清單若需要複製，也只會在工作執行緒進行。
        // Include tabs created after indexing. Detach the shared path list only on the worker.
        if (!token->load()) {
            request.files.append(open);
        }
        return pythonRelations(request, *token);
    }));
}

void NavigationActions::presentRelations(RelationView view, const PythonRelations& relations) {
    if (view != RelationView::Related && relations.root < 0) {
        window_->statusBar()->showMessage(tr("The caret is not inside a method"), kStatusMessageMs);
        return;
    }
    if (relations.limited) {
        window_->statusBar()->showMessage(tr("Symbol search reached its limit. Results may be incomplete."), kStatusMessageMs);
    }
    if (view == RelationView::Methods) {
        hierarchy_->showRoot(tr("Method Hierarchy"), tr("Super methods"), tr("Overriding methods"),
                             methodNode(relations.methods, relations.root), methodChildren(relations.methods));
        hooks_.showPanel(hierarchy_);
        return;
    }
    const bool baseOnly = view == RelationView::Base;
    auto choices = relationChoices(relations, baseOnly);
    if (choices.isEmpty()) {
        if (baseOnly) {
            goToSuperMethod(relations.method, relations.firstBase);
        } else if (!relations.limited) {
            window_->statusBar()->showMessage(tr("No related symbols found"), kStatusMessageMs);
        }
        return;
    }
    const auto jump = [this](const QVariant& value) {
        const auto point = value.toList();
        hooks_.recordPlace();
        hooks_.openLocation(point.at(0).toString(), {point.at(1).toInt(), point.at(2).toInt()});
    };
    if (baseOnly && choices.size() == 1) {
        jump(choices.first().data);
        return;
    }
    auto* dialog = new QuickOpenDialog(window_, baseOnly ? tr("Super methods") : tr("Related symbols"));
    dialog->setKeepOrder(true);
    dialog->setItems(std::move(choices));
    connect(dialog, &QuickOpenDialog::chosen, this, jump);
    dialog->popup();
}

}  // namespace je
