// NavigationActions 的彈出清單：最近位置、上次編輯、Switcher、分頁清單、檔案路徑、Select In 與
// Search Everywhere。
// The popups of NavigationActions: recent locations, last edit, the Switcher, the tab list, the file
// path, Select In and Search Everywhere.

#include "ui/NavigationActions.h"
#include "ui/ItemViewKeys.h"

#include "core/EditorNavigation.h"
#include "core/FileIndex.h"
#include "core/FuzzyMatch.h"
#include "core/LspNavigation.h"
#include "core/PathReference.h"
#include "syntax/SyntaxNavigation.h"
#include "ui/CodeEditor.h"
#include "ui/ProjectView.h"
#include "ui/QuickOpenDialog.h"

#include <QAction>
#include <QCursor>
#include <QDialog>
#include <QDir>
#include <QDockWidget>
#include <QFileInfo>
#include <QKeyEvent>
#include <QListWidget>
#include <QMainWindow>
#include <QMenu>
#include <QPointer>
#include <QStatusBar>
#include <QTextBlock>
#include <QTimer>
#include <QVBoxLayout>

#include <algorithm>

namespace je {

namespace {

constexpr int kStatusMessageMs = 5000;
constexpr int kSwitcherWidthDivisor = 3;
constexpr int kSwitcherHeightDivisor = 2;
constexpr int kKindFile = 1;
constexpr int kKindSymbol = 2;
constexpr int kKindAction = 3;
constexpr int kKindPlace = 4;
constexpr int kActionsTab = 4;
constexpr int kPlacesTab = 5;

/// Ctrl+Tab 的切換清單：按住 Ctrl 時 Tab 往下選，放開 Ctrl 就開啟選到的那一個。
/// The Ctrl+Tab switcher: while Ctrl is held, Tab moves down, and releasing Ctrl opens the choice.
class SwitcherPopup : public QDialog {
public:
    SwitcherPopup(QWidget* parent, const QList<std::pair<QString, QVariant>>& entries, bool backward)
        : QDialog(parent, Qt::Popup), list_(new QListWidget(this)) {
        setAttribute(Qt::WA_DeleteOnClose);
        auto* layout = new QVBoxLayout(this);
        layout->setContentsMargins(4, 4, 4, 4);
        layout->addWidget(list_);
        for (const auto& [text, payload] : entries) {
            auto* item = new QListWidgetItem(text, list_);
            item->setData(Qt::UserRole, payload);
        }
        // 第二個是上一個檔案：按一下 Ctrl+Tab 就回到它 / The second entry is the previous file.
        const int start = backward ? list_->count() - 1 : std::min(1, list_->count() - 1);
        list_->setCurrentRow(std::max(0, start));
        list_->installEventFilter(this);
        activateOnReturn(list_);
        connect(list_, &QListWidget::itemActivated, this, [this] { choose(); });
    }

    std::function<void(const QVariant&)> onChosen;

protected:
    bool eventFilter(QObject* watched, QEvent* event) override {
        if (event->type() == QEvent::KeyPress) {
            const auto* key = static_cast<QKeyEvent*>(event);
            if (key->key() == Qt::Key_Tab || key->key() == Qt::Key_Backtab) {
                const int step = key->key() == Qt::Key_Tab ? 1 : list_->count() - 1;
                list_->setCurrentRow((list_->currentRow() + step) % std::max(1, list_->count()));
                return true;
            }
        }
        if (event->type() == QEvent::KeyRelease && static_cast<QKeyEvent*>(event)->key() == Qt::Key_Control) {
            choose();
            return true;
        }
        return QDialog::eventFilter(watched, event);
    }

private:
    void choose() {
        const QListWidgetItem* item = list_->currentItem();
        const QVariant payload = item != nullptr ? item->data(Qt::UserRole) : QVariant();
        close();
        if (payload.isValid() && onChosen) {
            onChosen(payload);
        }
    }

    QListWidget* list_;
};

}  // namespace

void NavigationActions::showRecentLocations(bool editsOnly) {
    auto* dialog = new QuickOpenDialog(window_, editsOnly ? tr("Recently changed locations") : tr("Recent locations"));
    QList<QuickItem> items;
    QHash<QString, QStringList> cache;
    for (const RecentLocation& location : recent_.locations()) {
        if (editsOnly && !location.edited) {
            continue;
        }
        QString preview;
        bool found = false;
        for (CodeEditor* editor : hooks_.editors()) {
            if (pathKey(editor->filePath()) == pathKey(location.point.path)) {
                preview = editor->document()->findBlockByNumber(location.point.line).text().trimmed();
                found = true;
            }
        }
        if (!found) {
            preview = tr("(closed file)");
        }
        const QString name = QStringLiteral("%1:%2%3").arg(QFileInfo(location.point.path).fileName()).arg(location.point.line + 1)
                                 .arg(location.edited ? QStringLiteral("  ✎") : QString());
        items.append({name, preview, QVariantList{location.point.path, location.point.line, location.point.column}});
    }
    dialog->setKeepOrder(true);
    dialog->setItems(std::move(items));
    connect(dialog, &QuickOpenDialog::chosen, this, [this](const QVariant& value) {
        const QVariantList point = value.toList();
        hooks_.recordPlace();
        hooks_.openLocation(point.value(0).toString(), {point.value(1).toInt(), point.value(2).toInt()});
    });
    dialog->popup();
}

void NavigationActions::goToLastEdit() {
    CodeEditor* editor = hooks_.currentEditor();
    const NavigationPoint current = editor != nullptr ? placeOf(editor) : NavigationPoint();
    if (const std::optional<NavigationPoint> point = recent_.previousEdit(current)) {
        hooks_.recordPlace();
        hooks_.openLocation(point->path, {point->line, point->column});
    } else {
        window_->statusBar()->showMessage(tr("No earlier edit"), kStatusMessageMs);
    }
}

void NavigationActions::showSwitcher(bool backward) {
    QList<std::pair<QString, QVariant>> entries;
    QStringList seen;
    const QList<CodeEditor*> openEditors = hooks_.editors();
    for (const QString& path : hooks_.recentFiles()) {
        const bool open = std::any_of(openEditors.cbegin(), openEditors.cend(),
                                      [&path](CodeEditor* editor) { return pathKey(editor->filePath()) == pathKey(path); });
        if (open && !seen.contains(pathKey(path))) {
            seen.append(pathKey(path));
            entries.append({QFileInfo(path).fileName(), QVariantList{kKindFile, path}});
        }
    }
    for (QDockWidget* dock : window_->findChildren<QDockWidget*>(QString(), Qt::FindDirectChildrenOnly)) {
        if (!dock->widget()) {
            continue;
        }
        entries.append({tr("Tool window: %1").arg(dock->windowTitle()), QVariantList{0, dock->objectName()}});
    }
    auto* popup = new SwitcherPopup(window_, entries, backward);
    popup->onChosen = [this](const QVariant& data) {
        const QVariantList value = data.toList();
        if (value.value(0).toInt() == kKindFile) {
            hooks_.openFile(value.value(1).toString());
            return;
        }
        if (auto* dock = window_->findChild<QDockWidget*>(value.value(1).toString())) {
            dock->show();
            dock->raise();
            if (QWidget* widget = dock->widget()) {
                widget->setFocus();
            }
        }
    };
    popup->resize(window_->width() / kSwitcherWidthDivisor, window_->height() / kSwitcherHeightDivisor);
    popup->move(window_->geometry().center() - popup->rect().center());
    popup->show();
}

void NavigationActions::showTabList() {
    QMenu menu(window_);
    for (CodeEditor* editor : hooks_.editors()) {
        const QString path = editor->filePath();
        menu.addAction(editor->displayName(), this, [this, path] { hooks_.openFile(path); });
    }
    menu.exec(QCursor::pos());
}

void NavigationActions::showFilePath() {
    CodeEditor* editor = hooks_.currentEditor();
    if (editor == nullptr || editor->filePath().isEmpty()) {
        return;
    }
    // 每一層都可以點開，在檔案總管裡顯示 / Every level can be clicked to show it in the file manager.
    QMenu menu(window_);
    for (const auto& [name, path] : pathComponents(editor->filePath())) {
        menu.addAction(name, this, [path] { ProjectView::revealInFileManager(path); });
    }
    menu.exec(editor->viewport()->mapToGlobal(editor->cursorRect().bottomLeft()));
}

void NavigationActions::selectIn() {
    CodeEditor* editor = hooks_.currentEditor();
    if (editor == nullptr || editor->filePath().isEmpty()) {
        return;
    }
    const QString path = editor->filePath();
    QMenu menu(window_);
    menu.addAction(tr("Project View"), this, [this, path] { hooks_.selectInProject(path); });
    menu.addAction(tr("Explorer"), this, [path] { ProjectView::revealInFileManager(path); });
    menu.addAction(tr("Terminal"), this, [this, path] { hooks_.openTerminalAt(QFileInfo(path).absolutePath()); });
    menu.addAction(tr("Commit"), this, [this] { hooks_.showCommitPanel(); });
    menu.exec(editor->viewport()->mapToGlobal(editor->cursorRect().bottomLeft()));
}

void NavigationActions::switchHeaderSource() {
    const CodeEditor* editor = hooks_.currentEditor();
    if (!editor) {
        return;
    }
    const QFileInfo current(editor->filePath());
    const QString suffix = current.suffix().toLower();
    static const QStringList headers{"h", "hpp", "hh", "hxx", "inl"};
    static const QStringList sources{"cpp", "c", "cc", "cxx", "m", "mm"};
    if (!headers.contains(suffix) && !sources.contains(suffix)) {
        return;
    }
    const QStringList& targets = headers.contains(suffix) ? sources : headers;
    const QString stem = current.completeBaseName();
    for (const QString& extension : targets) {
        const QString sibling = current.dir().filePath(stem + u'.' + extension);
        if (QFileInfo(sibling).isFile()) {
            hooks_.openFile(sibling);
            return;
        }
    }
    // include/ 和 src/ 通常分開，用現有的索引，不在 UI 執行緒掃描磁碟。
    // Headers often live outside src/. Reuse the index rather than walking the project on the UI thread.
    if (const FileIndex* index = hooks_.fileIndex()) {
        const QDir root(index->root());
        for (const QString& path : index->files()) {
            const QFileInfo candidate(root, path);
            if (candidate.completeBaseName().compare(stem, Qt::CaseInsensitive) == 0
                && targets.contains(candidate.suffix().toLower()) && candidate.isFile()) {
                hooks_.openFile(candidate.absoluteFilePath());
                return;
            }
        }
    }
    window_->statusBar()->showMessage(tr("No matching header or source found"), kStatusMessageMs);
}

void NavigationActions::searchEverywhere() {
    auto* dialog = new QuickOpenDialog(window_, tr("Search files, symbols, actions and agents"));
    dialog->setTabs({tr("All"), tr("Classes"), tr("Files"), tr("Symbols"), tr("Actions"), tr("Agents")});
    connect(dialog, &QuickOpenDialog::tabChanged, this, [this, dialog] { fillSearchEverywhere(dialog); });
    if (FileIndex* index = hooks_.fileIndex()) {
        connect(index, &FileIndex::ready, dialog, [this, dialog] { fillSearchEverywhere(dialog); });
        connect(index, &FileIndex::rebuilding, dialog, &QDialog::reject);
    }
    connect(symbols_, &SymbolIndex::ready, dialog, [this, dialog] { fillSearchEverywhere(dialog); });
    if (hooks_.findPlaces) {
        hooks_.findPlaces(dialog, [this, dialog] { fillSearchEverywhere(dialog); });
    }
    const auto choose = [this, dialog](const QVariant& value, bool split) {
        const QVariantList data = value.toList();
        const int kind = data.value(0).toInt();
        if (kind == kKindAction) {
            if (auto* action = data.value(1).value<QPointer<QAction>>().data()) {
                QTimer::singleShot(0, action, &QAction::trigger);
            }
            return;
        }
        if (kind == kKindPlace) {
            QTimer::singleShot(0, window_, data.value(1).value<std::function<void()>>());
            return;
        }
        const QString path = data.value(1).toString();
        const auto position = kind == kKindFile ? parseFileQuery(dialog->query()).position
                                                : std::make_optional(LspPosition{data.value(2).toInt(), data.value(3).toInt()});
        hooks_.recordPlace();
        CodeEditor* editor = split && hooks_.openInSplit ? hooks_.openInSplit(path) : hooks_.openFile(path);
        if (editor && position) {
            editor->goTo(*position);
        }
    };
    connect(dialog, &QuickOpenDialog::chosen, this, [choose](const QVariant& value) { choose(value, false); });
    connect(dialog, &QuickOpenDialog::chosenAlternate, this, [choose](const QVariant& value) { choose(value, true); });
    fillSearchEverywhere(dialog);
    dialog->popup();
}

void NavigationActions::fillSearchEverywhere(QuickOpenDialog* dialog) {
    const int tab = dialog->currentTab();
    const bool all = tab == 0;
    FileIndex* index = hooks_.fileIndex();
    const bool ready = index != nullptr && index->isReady();
    const bool classes = tab == 1;
    const QStringList files = (all || tab == 2) && ready ? index->files() : QStringList{};
    QList<ProjectSymbol> symbols;
    if ((all || classes || tab == 3) && ready && symbols_->ensure(index->root(), index->files())) {
        symbols = symbols_->symbols();
    }
    QList<QuickItem> actions;
    if (all || tab == kActionsTab) {
        for (QAction* action : hooks_.menuActions()) {
            const QString shortcut = action->shortcut().toString(QKeySequence::NativeText);
            actions.append({action->text().section(u'\t', 0, 0).remove(u'&'), shortcut,
                            QVariantList{kKindAction, QVariant::fromValue(QPointer<QAction>(action))}, false, IconId::ChevronRight});
        }
    }
    const QList<QuickItem> places = (all || tab == kPlacesTab) && hooks_.places ? hooks_.places() : QList<QuickItem>();
    for (QuickItem place : places) {
        place.data = QVariantList{kKindPlace, place.data};
        actions.append(place);
    }
    // 不複製整份索引，也不在背景存取 QAction。只為可見的檔案組出絕對路徑。
    // Share snapshots of both indexes. Workers only see action labels. Resolve paths for visible hits.
    QStringList labels;
    labels.reserve(actions.size());
    for (const auto& action : std::as_const(actions)) {
        labels.append(action.text);
    }
    const auto key = [files, symbols, labels, classes](int i, bool filesOnly) -> std::optional<QString> {
        if (i < files.size()) {
            return files.at(i);
        }
        if (filesOnly) {
            return std::nullopt;
        }
        const auto offset = i - files.size();
        if (offset < symbols.size()) {
            const auto& symbol = symbols.at(offset);
            if (classes && !isClassLikeKind(symbol.kind)) {
                return std::nullopt;
            }
            return symbol.name;
        }
        return labels.at(offset - symbols.size());
    };
    const auto item = [files, symbols, actions, root = hooks_.projectRoot()](int i) -> QuickItem {
        if (i < files.size()) {
            const auto& relative = files.at(i);
            return {QFileInfo(relative).fileName(), relative, QVariantList{kKindFile, QDir::cleanPath(QDir(root).filePath(relative))}, true};
        }
        const auto offset = i - files.size();
        if (offset < symbols.size()) {
            const auto& symbol = symbols.at(offset);
            const QString detail = (symbol.container.isEmpty() ? QString() : symbol.container + QStringLiteral("  "))
                                   + pathFromRoot(root, symbol.path);
            return {symbol.name, detail, QVariantList{kKindSymbol, symbol.path, symbol.line, symbol.column}, false,
                    isClassLikeKind(symbol.kind) ? IconId::Structure : IconId::Braces};
        }
        return actions.at(offset - symbols.size());
    };
    dialog->setSource({static_cast<int>(files.size() + symbols.size() + actions.size()), !files.isEmpty(), key, item});
}

}  // namespace je
