#include "ui/DebugPanel.h"

#include "core/DataView.h"
#include "core/FileIndex.h"
#include "core/InlineDebugValues.h"
#include "core/Settings.h"
#include "ui/DataViewPanel.h"
#include "ui/IconButton.h"
#include "ui/Theme.h"
#include "ui/UiMetrics.h"

#include <QAction>
#include <QClipboard>
#include <QGuiApplication>
#include <QInputDialog>
#include <QKeyEvent>
#include <QMenu>
#include <QComboBox>
#include <QFileInfo>
#include <QFutureWatcher>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QSignalBlocker>
#include <QSplitter>
#include <QTabWidget>
#include <QToolBar>
#include <QToolButton>
#include <QTreeWidget>
#include <QVBoxLayout>

namespace je {

namespace {

constexpr int kLoadedRole = Qt::UserRole + 2;
constexpr int kExpressionRole = Qt::UserRole + 3;
constexpr int kReadOnlyRole = Qt::UserRole + 4;
constexpr int kToolbarIcon = 16;
constexpr int kNameColumn = 0;
constexpr int kValueColumn = 1;
constexpr int kFramesShare = 1;
constexpr int kVariablesShare = 2;
constexpr int kNameColumnWidth = 200;
constexpr int kValueColumnWidth = 360;
constexpr QChar kPathSeparator = u'\x1f';

QString frameLabel(const DebugFrame& frame) {
    if (frame.path.isEmpty()) {
        return frame.name;
    }
    return QStringLiteral("%1, %2:%3").arg(frame.name, QFileInfo(frame.path).fileName()).arg(frame.line + 1);
}

QMenu* itemMenu(QTreeWidget* tree) {
    auto* menu = new QMenu(tree);
    QObject::connect(tree->model(), &QAbstractItemModel::modelAboutToBeReset, menu, &QMenu::close);
    QObject::connect(menu, &QMenu::aboutToHide, menu, &QObject::deleteLater);
    return menu;
}

}  // namespace

DebugPanel::DebugPanel(DebugSession* session, QWidget* parent, FileIndex* files)
    : QWidget(parent),
      session_(session),
      files_(files),
      toolbar_(new QToolBar(this)),
      status_(new QLabel(this)),
      tabs_(new QTabWidget(this)),
      threads_(new QComboBox(this)),
      frames_(new QListWidget(this)),
      variables_(new QTreeWidget(this)),
      console_(new ConsoleOutput(this)),
      prompt_(new QLineEdit(this)) {
    // 窄視窗讓後面的動作進入延伸選單，保留偵錯狀態與編輯區空間。
    // QToolBar moves excess actions into an overflow menu and leaves room for the status.
    toolbar_->setToolButtonStyle(Qt::ToolButtonIconOnly);
    toolbar_->setIconSize(QSize(scaled(kToolbarIcon), scaled(kToolbarIcon)));
    toolbar_->setMovable(false);
    auto* controls = new QHBoxLayout;
    controls->setContentsMargins(toolBarMargins());
    controls->setSpacing(toolBarSpacing());
    controls->addWidget(toolbar_, 1);
    controls->addWidget(createSettingsButton());
    controls->addWidget(status_);
    tabs_->setDocumentMode(true);
    tabs_->addTab(createDebuggerTab(), tr("Debugger"));
    tabs_->addTab(createConsoleTab(), tr("Console"));
    tabs_->addTab(createWatchesTab(), tr("Watches"));
    auto* layout = new QVBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(0);
    layout->addLayout(controls);
    layout->addWidget(tabs_, 1);

    connect(session_, &DebugSession::stateChanged, this, &DebugPanel::onStateChanged);
    connect(session_, &DebugSession::threadsChanged, this, &DebugPanel::onThreadsChanged);
    connect(session_, &DebugSession::framesChanged, this, &DebugPanel::onFramesChanged);
    connect(session_, &DebugSession::scopesChanged, this, &DebugPanel::onScopesChanged);
    connect(session_, &DebugSession::output, this, [this](const QString& text, const QString& category) {
        appendConsole(text, category == "stderr");
    });
    onStateChanged(session_->state());
    variables_->installEventFilter(this);
    watches_->installEventFilter(this);
}

bool DebugPanel::eventFilter(QObject* watched, QEvent* event) {
    if (event->type() != QEvent::ShortcutOverride && event->type() != QEvent::KeyPress) {
        return QWidget::eventFilter(watched, event);
    }
    const auto* key = static_cast<QKeyEvent*>(event);
    const auto chord = key->keyCombination();
    const bool insert = (watched == variables_ || watched == watches_) && chord == QKeyCombination(Qt::Key_Insert);
    const bool set = watched == variables_ && chord == QKeyCombination(Qt::Key_F2);
    const bool jump = watched == variables_ && chord == (Qt::SHIFT | Qt::Key_F4);
    if (!insert && !set && !jump) {
        return QWidget::eventFilter(watched, event);
    }
    // 先攔下視窗的 F2 與 Shift+F4，否則 Qt 會在兩個動作間判定衝突。
    // Claim F2 and Shift+F4 before Qt resolves the window shortcuts as ambiguous.
    event->accept();
    if (event->type() == QEvent::KeyPress && !key->isAutoRepeat()) {
        if (insert) {
            newWatch();
        } else {
            const auto index = variables_->indexFromItem(variables_->currentItem());
            if (set) {
                setVariableValue(index);
            } else {
                jumpToTypeSource(index);
            }
        }
    }
    return true;
}

QWidget* DebugPanel::createDebuggerTab() {
    auto* stack = new QWidget(this);
    auto* stackLayout = new QVBoxLayout(stack);
    stackLayout->setContentsMargins(0, 0, 0, 0);
    stackLayout->setSpacing(0);
    stackLayout->addWidget(threads_);
    stackLayout->addWidget(frames_, 1);
    threads_->hide();
    connect(threads_, &QComboBox::activated, this, [this](int index) {
        session_->selectThread(threads_->itemData(index).toInt(), threads_->itemData(index, kProcessRole).toLongLong());
    });
    connect(frames_, &QListWidget::itemClicked, this, [this](QListWidgetItem* item) { session_->selectFrame(frames_->row(item)); });
    connect(frames_, &QListWidget::itemDoubleClicked, this, [this](QListWidgetItem* item) {
        const QList<DebugFrame> frames = session_->frames();
        const int row = frames_->row(item);
        if (row >= 0 && row < frames.size() && !frames[row].path.isEmpty()) {
            emit locationActivated(frames[row].path, frames[row].line, frames[row].column);
        }
    });

    variables_->setColumnCount(kTypeColumn + 1);
    variables_->setHeaderLabels({tr("Name"), tr("Value"), tr("Type")});
    variables_->setUniformRowHeights(true);
    variables_->header()->resizeSection(kNameColumn, scaled(kNameColumnWidth));
    variables_->header()->resizeSection(kValueColumn, scaled(kValueColumnWidth));
    connect(variables_, &QTreeWidget::itemExpanded, this, &DebugPanel::onItemExpanded);
    connect(variables_->model(), &QAbstractItemModel::modelAboutToBeReset, this, [this] {
        ++generation_;
        if (typeLookup_) {
            typeLookup_->cancel();
        }
    });
    variables_->setContextMenuPolicy(Qt::CustomContextMenu);
    connect(variables_, &QWidget::customContextMenuRequested, this, &DebugPanel::showVariableMenu);
    connect(variables_, &QTreeWidget::itemCollapsed, this,
            [this](QTreeWidgetItem* item) { expandedPaths_.remove(itemPath(item)); });

    auto* splitter = new QSplitter(Qt::Horizontal, this);
    splitter->addWidget(stack);
    splitter->addWidget(variables_);
    splitter->setStretchFactor(0, kFramesShare);
    splitter->setStretchFactor(1, kVariablesShare);
    return splitter;
}

// PyCharm 除錯工具視窗的設定選單 / The settings menu of PyCharm's Debug tool window.
QWidget* DebugPanel::createSettingsButton() {
    auto* button = new QToolButton(this);
    button->setObjectName("debugSettings");
    button->setText(tr("Settings"));
    showIconOnly(button, IconId::Settings);
    button->setPopupMode(QToolButton::InstantPopup);
    auto* menu = new QMenu(button);
    showValuesInline_ = menu->addAction(tr("Show Values Inline"));
    showValuesInline_->setObjectName("showValuesInline");
    showValuesInline_->setCheckable(true);
    showValuesInline_->setChecked(openSettings()->value(inline_debug::kShowValuesInlineKey, true).toBool());
    connect(showValuesInline_, &QAction::toggled, this, [this](bool on) {
        openSettings()->setValue(inline_debug::kShowValuesInlineKey, on);
        emit showValuesInlineChanged(on);
    });
    menu->addSeparator();
    justMyCode_ = addLaunchOption(menu, tr("Just My Code"), settings_keys::kDebugJustMyCode,
                                  tr("Stop and step only in your own code, not in libraries. Applies to the next debug session."));
    childProcesses_ = addLaunchOption(menu, tr("Debug Child Processes"), settings_keys::kDebugChildProcesses,
                                      tr("Also debug the Python processes that the program starts. Applies to the next debug session."));
    menu->setToolTipsVisible(true);
    // 設定對話框也能改這個值，打開選單前先同步 / The Settings dialog can change it too, so sync before showing.
    connect(menu, &QMenu::aboutToShow, this, &DebugPanel::reloadSettings);
    button->setMenu(menu);
    return button;
}

QAction* DebugPanel::addLaunchOption(QMenu* menu, const QString& text, const char* key, const QString& tip) {
    QAction* option = menu->addAction(text);
    option->setObjectName(QLatin1StringView(key));
    option->setCheckable(true);
    option->setChecked(openSettings()->value(key, true).toBool());
    option->setToolTip(tip);
    connect(option, &QAction::triggered, this, [key](bool on) { openSettings()->setValue(key, on); });
    return option;
}

bool DebugPanel::showValuesInline() const {
    return showValuesInline_->isChecked();
}

void DebugPanel::reloadSettings() {
    // 只同步勾選狀態，不寫回設定 / Only sync the check mark; nothing is written back.
    const std::unique_ptr<QSettings> settings = openSettings();
    justMyCode_->setChecked(settings->value(settings_keys::kDebugJustMyCode, true).toBool());
    childProcesses_->setChecked(settings->value(settings_keys::kDebugChildProcesses, true).toBool());
    const bool on = settings->value(inline_debug::kShowValuesInlineKey, true).toBool();
    if (on != showValuesInline_->isChecked()) {
        const QSignalBlocker blocker(showValuesInline_);
        showValuesInline_->setChecked(on);
        emit showValuesInlineChanged(on);
    }
}

QWidget* DebugPanel::createConsoleTab() {
    auto* page = new QWidget(this);
    auto* layout = new QVBoxLayout(page);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(0);
    prompt_->setFont(editorFont());
    prompt_->setPlaceholderText(tr("Evaluate an expression in the current frame (Enter)"));
    layout->addWidget(console_, 1);
    layout->addWidget(prompt_);
    connect(prompt_, &QLineEdit::returnPressed, this, &DebugPanel::evaluatePrompt);
    connect(&ThemeManager::instance(), &ThemeManager::editorFontChanged, this, [this] { prompt_->setFont(editorFont()); });
    return page;
}

QWidget* DebugPanel::createWatchesTab() {
    auto* page = new QWidget(this);
    auto* layout = new QVBoxLayout(page);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(0);
    watches_ = new QTreeWidget(page);
    watches_->setHeaderLabels({tr("Expression"), tr("Value")});
    watches_->setRootIsDecorated(false);
    watches_->header()->resizeSection(kNameColumn, scaled(kNameColumnWidth));
    watches_->setContextMenuPolicy(Qt::CustomContextMenu);
    watchInput_ = new QLineEdit(page);
    watchInput_->setPlaceholderText(tr("Add a watch expression (Enter)"));
    layout->addWidget(watches_, 1);
    layout->addWidget(watchInput_);
    connect(watchInput_, &QLineEdit::returnPressed, this, [this] {
        addWatch(watchInput_->text().trimmed());
        watchInput_->clear();
    });
    connect(watches_, &QWidget::customContextMenuRequested, this, &DebugPanel::showWatchMenu);
    return page;
}

void DebugPanel::newWatch() {
    tabs_->setCurrentWidget(watches_->parentWidget());
    watchInput_->setFocus();
    watchInput_->selectAll();
}

void DebugPanel::showWatchMenu(const QPoint& position) {
    const QPersistentModelIndex index = watches_->indexAt(position).siblingAtColumn(kNameColumn);
    auto* menu = itemMenu(watches_);
    menu->addAction(tr("New Watch") + QStringLiteral("\tIns"), this, &DebugPanel::newWatch);
    if (index.isValid()) {
        menu->addAction(tr("Remove Watch"), this, [this, index] {
            if (index.isValid()) {
                delete watches_->itemFromIndex(index);
            }
        });
    }
    if (watches_->topLevelItemCount() > 0) {
        menu->addAction(tr("Remove All Watches"), watches_, &QTreeWidget::clear);
    }
    menu->popup(watches_->viewport()->mapToGlobal(position));
}

void DebugPanel::addWatch(const QString& expression) {
    if (!expression.isEmpty()) {
        refreshWatch(new QTreeWidgetItem(watches_, {expression, QString()}));
    }
}

void DebugPanel::refreshWatch(QTreeWidgetItem* item) {
    const QPersistentModelIndex index = watches_->indexFromItem(item);
    const auto receive = [this, index, generation = generation_](bool ok, const QString& result) {
        if (index.isValid() && generation == generation_) {
            auto* watch = watches_->itemFromIndex(index);
            watch->setText(kValueColumn, result);
            watch->setToolTip(kValueColumn, result);
            watch->setForeground(kValueColumn, ok ? currentTheme().foreground : currentTheme().errorUnderline);
        }
    };
    session_->evaluateWatch(item->text(kNameColumn), this, receive);
}

void DebugPanel::showVariableMenu(const QPoint& position) {
    const QPersistentModelIndex index = variables_->indexAt(position).siblingAtColumn(kNameColumn);
    if (!index.parent().isValid()) {
        return;
    }
    auto* menu = itemMenu(variables_);
    menu->addAction(tr("Copy Value"), this, [index] {
        if (index.isValid()) {
            QGuiApplication::clipboard()->setText(index.sibling(index.row(), kValueColumn).data().toString());
        }
    });
    auto* set = menu->addAction(tr("Set Value…") + QStringLiteral("\tF2"), this, [this, index] { setVariableValue(index); });
    set->setEnabled(!index.data(kReadOnlyRole).toBool());
    menu->addAction(tr("Add to Watches"), this, [this, index] { addWatch(index.data(kExpressionRole).toString()); });
    const QString dataView = DataViewPanel::actionText(index.sibling(index.row(), kTypeColumn).data().toString(),
                                                       index.sibling(index.row(), kValueColumn).data().toString());
    if (!dataView.isEmpty() && session_->isPaused() && !session_->isJavaScript()) {
        menu->addAction(dataView, this, [this, index] {
            if (index.isValid()) {
                openDataView(index.data(kExpressionRole).toString(), index.data().toString());
            }
        });
    }
    auto* jump = menu->addAction(tr("Jump to Type Source") + QStringLiteral("\tShift+F4"), this,
                                 [this, index] { jumpToTypeSource(index); });
    jump->setEnabled(!index.sibling(index.row(), kTypeColumn).data().toString().isEmpty());
    menu->popup(variables_->viewport()->mapToGlobal(position));
}

void DebugPanel::openDataView(const QString& expression, const QString& title) {
    const QPointer<DebugSession> session(session_);
    DataViewPage::Source source;
    source.title = title;
    source.owner = this;
    source.columnLimit = data_view::kDebuggerColumns;
    source.maxChars = data_view::kDebuggerChars;
    // 每頁都在目前的框架裡求值一次，什麼都不留在除錯對象裡 / Every page is one evaluation in the current frame,
    // leaving nothing behind in the debuggee.
    source.fetch = [session, expression](const DataRequest& request, QObject* context, DataViewPage::Handler handler) {
        if (session == nullptr || !session->isPaused()) {
            handler(dataErrorWindow(tr("The data can be viewed only while the debugger is paused")));
            return;
        }
        session->evaluate(debuggerDataExpression(expression, request), context, [handler](bool ok, const QString& result) {
            const std::optional<DataWindow> window = ok ? parseDebuggerDataResult(result) : std::nullopt;
            handler(window ? *window : dataErrorWindow(ok ? tr("The debugger returned an unexpected result") : result));
        });
    };
    DataViewPage* view = DataViewPanel::forWindow(this)->open(source);
    // 每次停下來（逐步執行、換框架）都重新載入，和 PyCharm 一樣 / Reload at every stop (a step, another frame), as
    // PyCharm does.
    view->addSourceConnection(connect(session_, &DebugSession::scopesChanged, view, &DataViewPage::reload));
}

void DebugPanel::setVariableValue(const QPersistentModelIndex& index) {
    const auto reference = index.parent().data(kReferenceRole).toInt();
    if (reference <= 0 || !session_->isPaused() || index.data(kReadOnlyRole).toBool()) {
        return;
    }
    if (valueEditor_) {
        valueEditor_->reject();
    }
    const auto name = index.data().toString();
    auto* dialog = new QInputDialog(variables_);
    valueEditor_ = dialog;
    dialog->setAttribute(Qt::WA_DeleteOnClose);
    dialog->setWindowTitle(tr("Set Value"));
    dialog->setLabelText(name);
    dialog->setTextValue(index.sibling(index.row(), kValueColumn).data().toString());
    connect(variables_->model(), &QAbstractItemModel::modelAboutToBeReset, dialog, &QDialog::reject);
    connect(dialog, &QDialog::accepted, this, [this, index, reference, name, dialog] {
        if (!index.isValid()) {
            return;
        }
        session_->setVariable(reference, name, dialog->textValue(), this, [this](bool ok, const QString& result) {
            if (!ok) {
                const auto error = tr("Could not set the value: %1\n").arg(result);
                appendConsole(error, true);
                emit message(error.trimmed());
            }
        });
    });
    dialog->show();
}

void DebugPanel::addToolbarAction(QAction* action) {
    toolbar_->addAction(action);
}

void DebugPanel::focusConsole(const QString& expression) {
    tabs_->setCurrentIndex(1);
    if (!expression.isEmpty()) {
        prompt_->setText(expression);
    }
    prompt_->setFocus();
    prompt_->selectAll();
}

void DebugPanel::addBar(QWidget* bar) {
    static_cast<QVBoxLayout*>(layout())->insertWidget(1, bar);
}

void DebugPanel::showEvaluation(const QString& prompt, bool ok, const QString& result) {
    appendConsole(QStringLiteral(">>> %1\n").arg(prompt), false);
    appendConsole(result + u'\n', !ok);
}

void DebugPanel::clearConsole() {
    console_->clear();
}

void DebugPanel::onStateChanged(DebugSession::State state) {
    switch (state) {
    case DebugSession::State::Idle:
        status_->setText(tr("Not debugging"));
        break;
    case DebugSession::State::Starting:
        status_->setText(tr("Starting…"));
        break;
    case DebugSession::State::Running:
        status_->setText(tr("Running"));
        break;
    case DebugSession::State::Paused:
        status_->setText(tr("Paused"));
        break;
    }
}

void DebugPanel::onThreadsChanged() {
    threads_->clear();
    for (const DebugThread& thread : session_->threads()) {
        const int row = threads_->count();
        threads_->addItem(thread.name, thread.id);
        threads_->setItemData(row, thread.process, kProcessRole);
        if (thread.id == session_->currentThread() && thread.process == session_->currentProcess()) {
            threads_->setCurrentIndex(row);
        }
    }
    threads_->setVisible(threads_->count() > 1);
}

void DebugPanel::onFramesChanged() {
    frames_->clear();
    for (const DebugFrame& frame : session_->frames()) {
        auto* item = new QListWidgetItem(frameLabel(frame), frames_);
        item->setToolTip(frame.path);
    }
    if (session_->frames().isEmpty()) {
        onScopesChanged({});
    }
}

void DebugPanel::onScopesChanged(const QList<DebugVariable>& scopes) {
    variables_->clear();
    frames_->setCurrentRow(session_->currentFrame());
    for (int i = 0; i < watches_->topLevelItemCount(); ++i) {
        auto* item = watches_->topLevelItem(i);
        if (scopes.isEmpty()) {
            item->setText(kValueColumn, {});
            item->setToolTip(kValueColumn, {});
        } else {
            refreshWatch(item);
        }
    }
    for (int i = 0; i < scopes.size(); ++i) {
        QTreeWidgetItem* item = createVariableItem(scopes[i]);
        variables_->addTopLevelItem(item);
        // 第一個範圍（區域變數）預設展開 / The first scope (the locals) opens by default.
        if (i == 0 || expandedPaths_.contains(itemPath(item))) {
            item->setExpanded(true);
        }
    }
}

QTreeWidgetItem* DebugPanel::createVariableItem(const DebugVariable& variable) const {
    auto* item = new QTreeWidgetItem({variable.name, variable.value, variable.type});
    item->setData(kNameColumn, kReferenceRole, variable.reference);
    item->setData(kNameColumn, kLoadedRole, false);
    item->setData(kNameColumn, kExpressionRole, variable.evaluateName.isEmpty() ? variable.name : variable.evaluateName);
    item->setData(kNameColumn, kReadOnlyRole, variable.readOnly);
    item->setToolTip(kValueColumn, variable.value);
    item->setChildIndicatorPolicy(variable.reference > 0 ? QTreeWidgetItem::ShowIndicator
                                                         : QTreeWidgetItem::DontShowIndicator);
    return item;
}

QString DebugPanel::itemPath(const QTreeWidgetItem* item) const {
    QStringList names;
    for (const QTreeWidgetItem* at = item; at != nullptr; at = at->parent()) {
        names.prepend(at->text(kNameColumn));
    }
    return names.join(kPathSeparator);
}

void DebugPanel::onItemExpanded(QTreeWidgetItem* item) {
    expandedPaths_.insert(itemPath(item));
    const int reference = item->data(kNameColumn, kReferenceRole).toInt();
    if (reference <= 0 || item->data(kNameColumn, kLoadedRole).toBool()) {
        return;
    }
    item->setData(kNameColumn, kLoadedRole, true);
    const QPersistentModelIndex index = variables_->indexFromItem(item);
    session_->fetchVariables(reference, this, [this, index](const QList<DebugVariable>& variables) {
        if (index.isValid()) {
            addVariables(variables_->itemFromIndex(index), variables);
            // 樹清掉時索引就失效，所以這份一定屬於目前的框架 / The index dies with the tree, so these are the current frame's.
            if (!index.parent().isValid() && index.row() == 0) {
                emit localsLoaded(variables);
            }
        }
    });
}

QList<DebugVariable> DebugPanel::loadedLocals(bool includeExpanded) const {
    QList<DebugVariable> locals;
    const auto* scope = variables_->topLevelItem(0);
    if (!scope || frames_->currentRow() != session_->currentFrame()) {
        return locals;
    }
    // 只讀使用者已展開的快取欄位，名稱來自樹上的資料，不以運算式要求值。
    // Include only cache fields already expanded by the user. Read their names from the tree without evaluation.
    QList<const QTreeWidgetItem*> groups{scope};
    while (!groups.isEmpty()) {
        const auto* group = groups.takeFirst();
        for (int i = 0; i < group->childCount(); ++i) {
            const auto* row = group->child(i);
            if (!row->text(kValueColumn).isEmpty()) {
                QString name = row->text(kNameColumn);
                if (group != scope) {
                    const auto expression = row->data(kNameColumn, kExpressionRole).toString();
                    name = expression != name ? expression : itemPath(row).section(kPathSeparator, 1).replace(kPathSeparator, u'.');
                }
                locals.append(DebugVariable{name, row->text(kValueColumn), row->text(kTypeColumn), 0, {}, false, group != scope});
            }
            if (includeExpanded && row->isExpanded() && row->childCount() > 0) {
                groups.append(row);
            }
        }
    }
    return locals;
}

void DebugPanel::addVariables(QTreeWidgetItem* parent, const QList<DebugVariable>& variables) {
    for (const DebugVariable& variable : variables) {
        QTreeWidgetItem* child = createVariableItem(variable);
        parent->addChild(child);
        if (variable.reference > 0 && expandedPaths_.contains(itemPath(child))) {
            child->setExpanded(true);
        }
    }
    if (variables.isEmpty()) {
        parent->setChildIndicatorPolicy(QTreeWidgetItem::DontShowIndicator);
    }
}

void DebugPanel::appendConsole(const QString& text, bool error) {
    QString normalised = text;
    normalised.remove(u'\r');
    console_->appendText(normalised, error);
}

void DebugPanel::evaluatePrompt() {
    const QString expression = prompt_->text().trimmed();
    if (expression.isEmpty()) {
        return;
    }
    prompt_->clear();
    appendConsole(QStringLiteral(">>> %1\n").arg(expression), false);
    session_->evaluate(expression, this, [this](bool ok, const QString& result) { appendConsole(result + u'\n', !ok); });
}

}  // namespace je
