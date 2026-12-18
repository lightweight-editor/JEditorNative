// MainWindow 的 Tasks & Contexts：把一組開啟的檔案存成有名字的情境，之後再載入。
// The Tasks & Contexts part of MainWindow: save a set of open files as a named context and load it later.

#include "ui/MainWindow.h"

#include "core/Settings.h"
#include "core/WorkContexts.h"
#include "ui/CodeEditor.h"
#include "ui/EditingTools.h"
#include "ui/MarkdownPane.h"
#include "ui/QuickOpenDialog.h"

#include <QFileInfo>
#include <QInputDialog>
#include <QLocale>
#include <QMenu>
#include <QStatusBar>
#include <QTabWidget>

namespace je {

namespace {

constexpr int kStatusMs = 5000;
constexpr char kContextsKey[] = "contexts";

QString contextsKey(const QString& root) {
    return projectGroup(root) + u'/' + QLatin1StringView(kContextsKey);
}

QList<WorkContext> storedContexts(const QString& root) {
    return readWorkContexts(openSettings()->value(contextsKey(root)).toByteArray());
}

void storeContexts(const QString& root, const QList<WorkContext>& contexts) {
    openSettings()->setValue(contextsKey(root), writeWorkContexts(contexts));
}

}  // namespace

void MainWindow::addContextActions(QMenu* tools) {
    QMenu* menu = tools->addMenu(tr("Tasks && Contexts"));
    addAction(menu, tr("Save Context…"), QKeySequence(Qt::ALT | Qt::SHIFT | Qt::Key_S), [this] { saveContext(); });
    addAction(menu, tr("Load Context…"), QKeySequence(Qt::ALT | Qt::SHIFT | Qt::Key_L), [this] { chooseContext(false); });
    addAction(menu, tr("Clear Context"), QKeySequence(Qt::ALT | Qt::SHIFT | Qt::Key_X), [this] { applyContext({}); });
    addAction(menu, tr("Delete Context…"), QKeySequence(), [this] { chooseContext(true); });
}

void MainWindow::saveContext() {
    if (projectRoot_.isEmpty()) {
        statusBar()->showMessage(tr("Open a project to save a context"), kStatusMs);
        return;
    }
    CodeEditor* current = currentEditor();
    const QString suggestion = current ? QFileInfo(current->filePath()).completeBaseName() : QString();
    bool ok = false;
    const QString name = QInputDialog::getText(this, tr("Save Context"), tr("Context name:"), QLineEdit::Normal, suggestion, &ok);
    if (!ok || name.trimmed().isEmpty()) {
        return;
    }
    WorkContext context{name, {}, current ? current->filePath() : QString(), {}, QDateTime::currentDateTimeUtc()};
    for (CodeEditor* editor : editors()) {
        if (!editor->filePath().isEmpty() && !context.files.contains(editor->filePath())) {
            context.files.append(editor->filePath());
            context.states.insert(editor->filePath(), QJsonObject::fromVariantMap(EditingTools::editorState(editor)));
        }
    }
    storeContexts(projectRoot_, withContext(storedContexts(projectRoot_), context));
    const int count = static_cast<int>(std::min<qsizetype>(context.files.size(), kMaxContextFiles));
    statusBar()->showMessage(tr("Saved context %1 with %n file(s)", nullptr, count).arg(name.trimmed()), kStatusMs);
}

void MainWindow::chooseContext(bool remove) {
    const QList<WorkContext> contexts = projectRoot_.isEmpty() ? QList<WorkContext>() : storedContexts(projectRoot_);
    if (contexts.isEmpty()) {
        statusBar()->showMessage(tr("No saved contexts in this project"), kStatusMs);
        return;
    }
    auto* dialog = new QuickOpenDialog(this, remove ? tr("Delete context") : tr("Load context"));
    dialog->setKeepOrder(true);
    QList<QuickItem> items;
    for (const auto& context : contexts) {
        const QString saved = QLocale().toString(context.saved.toLocalTime(), QLocale::ShortFormat);
        items.append({context.name, tr("%n file(s) · %1", nullptr, static_cast<int>(context.files.size())).arg(saved),
                      context.name});
    }
    dialog->setItems(std::move(items));
    connect(dialog, &QuickOpenDialog::chosen, this, [this, remove, root = projectRoot_](const QVariant& value) {
        if (root != projectRoot_) {
            return;
        }
        const QString name = value.toString();
        const QList<WorkContext> stored = storedContexts(root);
        if (remove) {
            storeContexts(root, withoutContext(stored, name));
            statusBar()->showMessage(tr("Deleted context %1").arg(name), kStatusMs);
            return;
        }
        for (const auto& context : stored) {
            if (context.name == name) {
                applyContext(context);
                return;
            }
        }
    });
    dialog->popup();
}

// 先關掉不在情境裡、也沒有未存變更的分頁，有未存變更的一律保留，不會遺失內容
// Close the tabs outside the context that have no unsaved changes first. Modified tabs always stay, so
// nothing is lost.
void MainWindow::applyContext(const WorkContext& context) {
    QList<CodeEditor*> close;
    int kept = 0;
    for (CodeEditor* editor : editors()) {
        if (context.files.contains(editor->filePath())) {
            continue;
        }
        if (editor->document()->isModified()) {
            ++kept;
        } else {
            close.append(editor);
        }
    }
    closeTabs(close);
    navigating_ = true;
    for (const QString& path : context.files) {
        if (CodeEditor* editor = QFileInfo(path).isFile() ? openFile(path) : nullptr) {
            EditingTools::restoreEditorState(editor, context.states.value(path).toObject().toVariantMap());
        }
    }
    if (CodeEditor* editor = context.current.isEmpty() ? nullptr : editorForPath(context.current)) {
        tabs_->setCurrentWidget(MarkdownPane::pageFor(editor));
    }
    navigating_ = false;
    if (kept > 0) {
        statusBar()->showMessage(tr("%n tab(s) with unsaved changes stayed open", nullptr, kept), kStatusMs);
    }
}

}  // namespace je
