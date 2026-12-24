#include "ui/NavigationActions.h"

#include "core/BackgroundTasks.h"
#include "core/FileIndex.h"
#include "syntax/DocumentMirror.h"
#include "syntax/SyntaxOutline.h"
#include "syntax/SyntaxTree.h"
#include "ui/CodeEditor.h"
#include "ui/QuickOpenDialog.h"

#include <QDirIterator>
#include <QFutureWatcher>
#include <QKeyEvent>
#include <QLineEdit>
#include <QMainWindow>
#include <QSignalBlocker>
#include <QStatusBar>
#include <QTabBar>
#include <QtConcurrentRun>

#include <tree_sitter/api.h>

#include <algorithm>

namespace je {
namespace {

constexpr qsizetype kFolderLimit = 30000;
constexpr int kStatusMessageMs = 5000;
// 大綱縮排：每層兩格，最多十二層，免得深層巢狀把名稱推出畫面
// Outline indent: two spaces a level, capped at twelve levels so deep nesting keeps names on screen.
constexpr int kOutlineIndent = 2;
constexpr int kOutlineMaxDepth = 12;

struct BarItem {
    enum class Kind { Folder, File, Symbol };
    Kind kind;
    NavigationPoint point;
};

struct BarSnapshot {
    ProjectLayout layout;
    QString currentFile;
    QString text;
    std::shared_ptr<TSTree> tree;
};

QuickItem pathItem(const QString& path, bool folder) {
    const auto kind = folder ? BarItem::Kind::Folder : BarItem::Kind::File;
    const auto detail = folder ? QObject::tr("Folder") + QStringLiteral("  ›") : QString();
    return {QFileInfo(path).fileName(), detail, QVariant::fromValue(BarItem{kind, {path, 0, 0}})};
}

QuickSource folderItems(const BarSnapshot& snapshot, const QString& folder, const std::atomic_bool& cancelled) {
    QList<QuickItem> items;
    const auto& active = snapshot.currentFile;
    const auto key = pathKey(active);
    bool found = false;
    QDirIterator it(folder, QDir::Dirs | QDir::Files | QDir::NoDotAndDotDot | QDir::Hidden | QDir::NoSymLinks);
    while (!cancelled && it.hasNext() && items.size() < kFolderLimit) {
        const auto entry = it.nextFileInfo();
        if ((entry.isDir() && isIgnoredDirectory(entry.fileName())) || !snapshot.layout.contains(entry.filePath())) {
            continue;
        }
        items.append(pathItem(entry.filePath(), entry.isDir()));
        found |= pathKey(entry.filePath()) == key;
    }
    if (cancelled) {
        return {};
    }
    // 尚未落盤的編輯中檔案也要出現在所在資料夾。
    // The active buffer can be newer than the directory listing.
    if (!found && !active.isEmpty() && pathKey(QFileInfo(active).absolutePath()) == pathKey(folder)) {
        items.append(pathItem(active, false));
    }
    std::sort(items.begin(), items.end(), [](const QuickItem& a, const QuickItem& b) {
        if (a.detail.isEmpty() != b.detail.isEmpty()) {
            return !a.detail.isEmpty();
        }
        return a.text.compare(b.text, Qt::CaseInsensitive) < 0;
    });
    if (items.size() >= kFolderLimit) {
        items.prepend({QObject::tr("Folder listing limited to %1 entries").arg(kFolderLimit), {}, {}});
    }
    return QuickSource::fromItems(items);
}

QuickSource outlineItems(const BarSnapshot& snapshot, const std::atomic_bool& cancelled) {
    QList<QuickItem> items;
    if (snapshot.tree) {
        const auto entries = syntaxSymbols(snapshot.tree.get(), snapshot.text, &cancelled);
        for (const auto& entry : entries) {
            if (cancelled) {
                return {};
            }
            const auto at = entry.position;
            BarItem item{BarItem::Kind::Symbol, {snapshot.currentFile, at.line, at.character}};
            const QString name = QString(std::min(kOutlineMaxDepth, entry.depth) * kOutlineIndent, u' ') + entry.name;
            items.append({name, QString::number(at.line + 1), QVariant::fromValue(item)});
        }
    }
    if (items.isEmpty()) {
        items.append(pathItem(snapshot.currentFile, false));
    }
    return QuickSource::fromItems(items);
}

class NavigationBar final : public QuickOpenDialog {
public:
    NavigationBar(QWidget* parent, BarSnapshot snapshot)
        : QuickOpenDialog(parent, tr("Search this folder or use ← → to navigate")), snapshot_(std::move(snapshot)) {
        setKeepOrder(true);
        setTabs({});
        tabBar()->setExpanding(false);
        tabBar()->setUsesScrollButtons(true);
        tabBar()->setElideMode(Qt::ElideMiddle);
        connect(this, &QuickOpenDialog::tabChanged, this, &NavigationBar::load);
        const auto& file = snapshot_.currentFile;
        setPath(file.isEmpty() ? snapshot_.layout.root() : QFileInfo(file).absolutePath(), !file.isEmpty());
    }

    ~NavigationBar() override { cancel(); }

protected:
    bool enterGroup(const QVariant& selected) override {
        const auto item = selected.value<BarItem>();
        if (item.kind != BarItem::Kind::Folder) {
            return false;
        }
        if (currentTab() + 1 < paths_.size() && paths_.at(currentTab() + 1) == item.point.path) {
            tabBar()->setCurrentIndex(currentTab() + 1);
        } else {
            setPath(item.point.path, false);
        }
        return true;
    }

    bool eventFilter(QObject* watched, QEvent* event) override {
        if (watched == queryEditor() && event->type() == QEvent::KeyPress && query().isEmpty()) {
            const auto* key = static_cast<QKeyEvent*>(event);
            const bool back = key->key() == Qt::Key_Left || key->key() == Qt::Key_Backspace;
            if ((back || key->key() == Qt::Key_Right) && key->modifiers() == Qt::NoModifier) {
                tabBar()->setCurrentIndex(std::clamp(currentTab() + (back ? -1 : 1), 0, tabBar()->count() - 1));
                return true;
            }
        }
        return QuickOpenDialog::eventFilter(watched, event);
    }

private:
    void setPath(const QString& folder, bool showFile) {
        const QString root = snapshot_.layout.contentRootFor(folder);
        if (root.isEmpty()) {
            return;
        }
        paths_ = {root};
        QStringList labels{QDir(root).dirName().isEmpty() ? root : QDir(root).dirName()};
        const auto relative = QDir(root).relativeFilePath(folder);
        if (relative != QStringLiteral(".")) {
            for (const auto& label : relative.split(u'/', Qt::SkipEmptyParts)) {
                paths_.append(QDir(paths_.last()).filePath(label));
                labels.append(label);
            }
        }
        const int selected = static_cast<int>(paths_.size()) - 1;
        if (showFile) {
            paths_.append(snapshot_.currentFile);
            labels.append(QFileInfo(snapshot_.currentFile).fileName());
        }
        const QSignalBlocker blocker(tabBar());
        setTabs(labels);
        for (int i = 0; i < paths_.size(); ++i) {
            tabBar()->setTabToolTip(i, QDir::toNativeSeparators(paths_.at(i)));
        }
        tabBar()->setCurrentIndex(selected);
        load(selected);
    }

    void cancel() {
        if (cancel_) {
            cancel_->store(true);
        }
    }

    void load(int index) {
        if (index < 0 || index >= paths_.size()) {
            return;
        }
        cancel();
        queryEditor()->clear();
        setItems({});
        const auto token = cancel_ = std::make_shared<std::atomic_bool>(false);
        const auto path = paths_.at(index);
        const bool outline = path == snapshot_.currentFile;
        auto* watcher = new QFutureWatcher<QuickSource>(this);
        BackgroundTasks::instance().watch(watcher, tr("Reading navigation items…"), [token] { token->store(true); });
        connect(watcher, &QFutureWatcherBase::finished, this, [this, watcher, token] {
            watcher->deleteLater();
            if (token == cancel_ && !token->load()) {
                setSource(watcher->future().takeResult());
            }
        });
        watcher->setFuture(QtConcurrent::run([snapshot = snapshot_, path, outline, token] {
            return outline ? outlineItems(snapshot, *token) : folderItems(snapshot, path, *token);
        }));
    }

    BarSnapshot snapshot_;
    QStringList paths_;
    std::shared_ptr<std::atomic_bool> cancel_;
};

}  // namespace

void NavigationActions::showNavigationBar() {
    CodeEditor* editor = hooks_.currentEditor();
    FileIndex* index = hooks_.fileIndex ? hooks_.fileIndex() : nullptr;
    BarSnapshot snapshot;
    snapshot.layout = index ? index->layout() : ProjectLayout(hooks_.projectRoot());
    if (editor && !editor->filePath().isEmpty()) {
        snapshot.currentFile = editor->filePath();
        if (!snapshot.layout.contains(snapshot.currentFile)) {
            snapshot.layout = ProjectLayout(QFileInfo(snapshot.currentFile).absolutePath());
        }
        if (auto* syntax = editor->syntaxTree(); syntax && syntax->completeTree()) {
            snapshot.text = editor->currentText();
            snapshot.tree.reset(ts_tree_copy(syntax->tree()), ts_tree_delete);
        }
    }
    if (snapshot.layout.root().isEmpty()) {
        window_->statusBar()->showMessage(tr("Open a project or file first."), kStatusMessageMs);
        return;
    }
    auto* dialog = new NavigationBar(window_, std::move(snapshot));
    if (index) {
        connect(index, &FileIndex::projectChanged, dialog, &QDialog::reject);
    }
    if (editor) {
        connect(editor, &QObject::destroyed, dialog, &QDialog::reject);
        connect(editor, &CodeEditor::pathChanged, dialog, &QDialog::reject);
        connect(editor->mirror(), &DocumentMirror::changed, dialog, &QDialog::reject);
        connect(editor->mirror(), &DocumentMirror::reset, dialog, &QDialog::reject);
    }
    connect(dialog, &QuickOpenDialog::chosen, this, [this](const QVariant& data) {
        const auto item = data.value<BarItem>();
        hooks_.recordPlace();
        if (item.kind == BarItem::Kind::Symbol) {
            hooks_.openLocation(item.point.path, {item.point.line, item.point.column});
        } else {
            hooks_.openFile(item.point.path);
        }
    });
    dialog->popup();
}

}  // namespace je
