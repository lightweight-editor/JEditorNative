#include "ui/DebugPanel.h"
#include "ui/UiMetrics.h"

#include "ui/Theme.h"

#include <QAction>
#include <QClipboard>
#include <QGuiApplication>
#include <QInputDialog>
#include <QMenu>
#include <QComboBox>
#include <QFileInfo>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QPlainTextEdit>
#include <QScrollBar>
#include <QSplitter>
#include <QTabWidget>
#include <QToolButton>
#include <QShortcut>
#include <QTreeWidget>
#include <QVBoxLayout>

namespace je {

namespace {

constexpr int kReferenceRole = Qt::UserRole + 1;
constexpr int kLoadedRole = Qt::UserRole + 2;
constexpr int kNameColumn = 0;
constexpr int kValueColumn = 1;
constexpr int kTypeColumn = 2;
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

}  // namespace

DebugPanel::DebugPanel(DebugSession* session, QWidget* parent)
    : QWidget(parent),
      session_(session),
      toolbar_(new QHBoxLayout),
      status_(new QLabel(this)),
      tabs_(new QTabWidget(this)),
      threads_(new QComboBox(this)),
      frames_(new QListWidget(this)),
      variables_(new QTreeWidget(this)),
      console_(new QPlainTextEdit(this)),
      prompt_(new QLineEdit(this)) {
    toolbar_->setContentsMargins(4, 2, 4, 2);
    toolbar_->addStretch(1);
    toolbar_->addWidget(status_);
    tabs_->setDocumentMode(true);
    tabs_->addTab(createDebuggerTab(), tr("Debugger"));
    tabs_->addTab(createConsoleTab(), tr("Console"));
    tabs_->addTab(createWatchesTab(), tr("Watches"));
    auto* layout = new QVBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(0);
    layout->addLayout(toolbar_);
    layout->addWidget(tabs_, 1);

    connect(session_, &DebugSession::stateChanged, this, &DebugPanel::onStateChanged);
    connect(session_, &DebugSession::threadsChanged, this, &DebugPanel::onThreadsChanged);
    connect(session_, &DebugSession::framesChanged, this, &DebugPanel::onFramesChanged);
    connect(session_, &DebugSession::scopesChanged, this, &DebugPanel::onScopesChanged);
    connect(session_, &DebugSession::output, this, [this](const QString& text, const QString& category) {
        appendConsole(text, category == "stderr");
    });
    onStateChanged(session_->state());
    setupKeys();
}

void DebugPanel::setupKeys() {
    // PyCharm 的 Variables 裡 F2 設定值、Watches 裡 Insert 新增監看式；只在那個清單有焦點時作用
    // As in PyCharm, F2 sets a value in Variables and Insert adds a watch in Watches; each works only
    // while its list has focus.
    auto* setValue = new QShortcut(QKeySequence(Qt::Key_F2), variables_, nullptr, nullptr, Qt::WidgetShortcut);
    connect(setValue, &QShortcut::activated, this, [this] {
        if (QTreeWidgetItem* item = variables_->currentItem()) {
            setVariableValue(item);
        }
    });
    if (watches_ != nullptr) {
        auto* newWatch = new QShortcut(QKeySequence(Qt::Key_Insert), watches_, nullptr, nullptr, Qt::WidgetShortcut);
        connect(newWatch, &QShortcut::activated, this, [this] { watchInput_->setFocus(); });
    }
}

QWidget* DebugPanel::createDebuggerTab() {
    auto* stack = new QWidget(this);
    auto* stackLayout = new QVBoxLayout(stack);
    stackLayout->setContentsMargins(0, 0, 0, 0);
    stackLayout->setSpacing(0);
    stackLayout->addWidget(threads_);
    stackLayout->addWidget(frames_, 1);
    threads_->hide();
    connect(threads_, &QComboBox::activated, this, [this](int index) { session_->selectThread(threads_->itemData(index).toInt()); });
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

QWidget* DebugPanel::createConsoleTab() {
    auto* page = new QWidget(this);
    auto* layout = new QVBoxLayout(page);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(0);
    console_->setReadOnly(true);
    console_->setFont(editorFont());
    console_->setMaximumBlockCount(kMaxConsoleLines);
    console_->setLineWrapMode(QPlainTextEdit::NoWrap);
    prompt_->setFont(editorFont());
    prompt_->setPlaceholderText(tr("Evaluate an expression in the current frame (Enter)"));
    layout->addWidget(console_, 1);
    layout->addWidget(prompt_);
    connect(prompt_, &QLineEdit::returnPressed, this, &DebugPanel::evaluatePrompt);
    connect(&ThemeManager::instance(), &ThemeManager::editorFontChanged, this, [this] {
        console_->setFont(editorFont());
        prompt_->setFont(editorFont());
    });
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
    connect(watches_, &QWidget::customContextMenuRequested, this, [this](const QPoint& position) {
        QTreeWidgetItem* item = watches_->itemAt(position);
        if (item == nullptr) {
            return;
        }
        QMenu menu(this);
        menu.addAction(tr("Remove Watch"), this, [item] { delete item; });
        menu.addAction(tr("Remove All Watches"), watches_, &QTreeWidget::clear);
        menu.exec(watches_->viewport()->mapToGlobal(position));
    });
    return page;
}

void DebugPanel::addWatch(const QString& expression) {
    if (expression.isEmpty()) {
        return;
    }
    new QTreeWidgetItem(watches_, {expression, QString()});
    refreshWatches();
}

void DebugPanel::refreshWatches() {
    // 每次停下來重新算一次；回應晚到時項目可能已被刪掉，所以用運算式找回它
    // Recomputed at every stop; an item may be gone when a late answer arrives, so it is found again by expression.
    for (int i = 0; i < watches_->topLevelItemCount(); ++i) {
        const QString expression = watches_->topLevelItem(i)->text(kNameColumn);
        session_->evaluateWatch(expression, this, [this, expression](bool ok, const QString& result) {
            for (int j = 0; j < watches_->topLevelItemCount(); ++j) {
                QTreeWidgetItem* item = watches_->topLevelItem(j);
                if (item->text(kNameColumn) == expression) {
                    item->setText(kValueColumn, result);
                    item->setToolTip(kValueColumn, result);
                    item->setForeground(kValueColumn, ok ? currentTheme().foreground : currentTheme().errorUnderline);
                }
            }
        });
    }
}

void DebugPanel::showVariableMenu(const QPoint& position) {
    QTreeWidgetItem* item = variables_->itemAt(position);
    if (item == nullptr || item->parent() == nullptr) {
        return;
    }
    QMenu menu(this);
    menu.addAction(tr("Copy Value"), this, [item] { QGuiApplication::clipboard()->setText(item->text(kValueColumn)); });
    menu.addAction(tr("Set Value…"), this, [this, item] { setVariableValue(item); });
    menu.addAction(tr("Add to Watches"), this, [this, item] { addWatch(item->text(kNameColumn)); });
    menu.exec(variables_->viewport()->mapToGlobal(position));
}

void DebugPanel::setVariableValue(QTreeWidgetItem* item) {
    bool accepted = false;
    const QString value = QInputDialog::getText(this, tr("Set Value"), item->text(kNameColumn), QLineEdit::Normal,
                                                item->text(kValueColumn), &accepted);
    if (!accepted) {
        return;
    }
    const int parentReference = item->parent()->data(kNameColumn, kReferenceRole).toInt();
    const int generation = generation_;
    session_->setVariable(parentReference, item->text(kNameColumn), value, this,
                          [this, item, generation](bool ok, const QString& result) {
                              if (!ok) {
                                  appendConsole(tr("Could not set the value: %1\n").arg(result), true);
                              } else if (generation == generation_) {
                                  item->setText(kValueColumn, result);
                              }
                          });
}

void DebugPanel::addToolbarAction(QAction* action) {
    auto* button = new QToolButton(this);
    button->setDefaultAction(action);
    button->setToolButtonStyle(Qt::ToolButtonTextOnly);
    // 放在狀態文字前面（最後兩項是彈簧與狀態）/ Before the status text (the last two items are the stretch and the status).
    toolbar_->insertWidget(toolbar_->count() - 2, button);
}

void DebugPanel::focusConsole(const QString& expression) {
    tabs_->setCurrentIndex(1);
    if (!expression.isEmpty()) {
        prompt_->setText(expression);
    }
    prompt_->setFocus();
    prompt_->selectAll();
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
        threads_->addItem(thread.name, thread.id);
        if (thread.id == session_->currentThread()) {
            threads_->setCurrentIndex(threads_->count() - 1);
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
        ++generation_;
        variables_->clear();
    }
}

void DebugPanel::onScopesChanged(const QList<DebugVariable>& scopes) {
    ++generation_;
    if (!scopes.isEmpty()) {
        refreshWatches();
    }
    variables_->clear();
    frames_->setCurrentRow(session_->currentFrame());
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
    const int generation = generation_;
    session_->fetchVariables(reference, this, [this, item, generation](const QList<DebugVariable>& variables) {
        // 樹在等待期間被清掉（換了框架或繼續執行）時，item 已經不在
        // If the tree was cleared meanwhile (another frame, or execution resumed), item no longer exists.
        if (generation == generation_) {
            addVariables(item, variables);
        }
    });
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
    QScrollBar* bar = console_->verticalScrollBar();
    const bool atBottom = bar->value() == bar->maximum();
    QTextCursor cursor(console_->document());
    cursor.movePosition(QTextCursor::End);
    QTextCharFormat format;
    format.setForeground(error ? currentTheme().errorUnderline : currentTheme().foreground);
    QString normalised = text;
    normalised.remove(u'\r');
    cursor.insertText(normalised, format);
    if (atBottom) {
        bar->setValue(bar->maximum());
    }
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
