#include "ui/DatabasePanel.h"

#include "ui/CodeEditor.h"
#include "ui/DatabaseDiagram.h"
#include "ui/DiagramPanel.h"
#include "ui/IconButton.h"
#include "ui/UiMetrics.h"

#include <QAbstractTableModel>
#include <QComboBox>
#include <QDialog>
#include <QFileDialog>
#include <QFileInfo>
#include <QFutureWatcher>
#include <QHeaderView>
#include <QInputDialog>
#include <QKeyEvent>
#include <QLabel>
#include <QLineEdit>
#include <QMenu>
#include <QMessageBox>
#include <QPushButton>
#include <QScrollArea>
#include <QSignalBlocker>
#include <QSortFilterProxyModel>
#include <QSplitter>
#include <QTableView>
#include <QToolButton>
#include <QVBoxLayout>
#include <QtConcurrent/QtConcurrentRun>

namespace je {

namespace {

// 以 16 像素行高設計的大小 / Sizes designed for a 16-pixel line height.
constexpr int kDiagramWidth = 900;
constexpr int kDiagramHeight = 600;
constexpr int kCatalogWidth = 230;
constexpr int kQueryWidth = 700;
constexpr int kResultColumnWidth = 155;
constexpr int kSqlHeight = 100;
constexpr int kResultsHeight = 180;

}  // namespace

// 只繪製可見儲存格，匯出時與檢視共用不可變快照。
// Render only visible cells. The export worker shares an immutable snapshot with the view.
class DatabaseTable : public QAbstractTableModel {
public:
    explicit DatabaseTable(QObject* parent, bool catalog) : QAbstractTableModel(parent), catalog_(catalog) {}

    void replace(DatabaseResult result) {
        beginResetModel();
        data_ = std::move(result);
        endResetModel();
    }

    const DatabaseResult& result() const { return data_; }

    int rowCount(const QModelIndex& parent = {}) const override {
        return parent.isValid() ? 0 : static_cast<int>(data_.rows.size());
    }

    int columnCount(const QModelIndex& parent = {}) const override {
        return parent.isValid() ? 0 : (catalog_ ? 1 : static_cast<int>(data_.columns.size()));
    }

    QVariant headerData(int section, Qt::Orientation orientation, int role) const override {
        if (orientation == Qt::Horizontal && role == Qt::DisplayRole) {
            return catalog_ ? DatabaseConsole::tr("Tables and views") : data_.columns.value(section);
        }
        return QAbstractTableModel::headerData(section, orientation, role);
    }

    QVariant data(const QModelIndex& index, int role) const override {
        if (!index.isValid() || (role != Qt::DisplayRole && role != Qt::ToolTipRole)) {
            return {};
        }
        const auto& row = data_.rows.at(index.row());
        if (catalog_) {
            const QString label = row.value(0) + u'.' + row.value(1);
            return role == Qt::ToolTipRole ? label + QStringLiteral(" · ") + row.value(2) : label;
        }
        const auto& value = row.at(index.column());
        return value.isNull() ? QStringLiteral("NULL") : value;
    }

private:
    bool catalog_;
    DatabaseResult data_;
};

DatabaseConsole::DatabaseConsole(std::function<QString()> interpreter, QWidget* parent)
    : QWidget(parent), interpreter_(std::move(interpreter)), source_(new QComboBox(this)),
      refresh_(new QPushButton(tr("Refresh"), this)), diagram_(new QPushButton(tr("Diagram"), this)), columns_(new QPushButton(tr("Columns"), this)),
      browse_(new QPushButton(tr("Browse"), this)), execute_(new QPushButton(tr("Run read-only"), this)),
      commit_(new QPushButton(tr("Write…"), this)), stop_(new QPushButton(tr("Stop"), this)),
      export_(new QPushButton(tr("Export CSV…"), this)), sqlite_(new QToolButton(this)),
      catalog_(new DatabaseTable(this, true)), output_(new DatabaseTable(this, false)),
      filtered_(new QSortFilterProxyModel(this)), objects_(new QTableView(this)), results_(new QTableView(this)),
      sql_(new CodeEditor(this)), status_(new QLabel(this)) {
    auto* layout = new QVBoxLayout(this);
    layout->setContentsMargins(toolBarMargins());
    layout->setSpacing(toolBarSpacing());
    addActions(layout);
    auto* splitter = new QSplitter(Qt::Horizontal, this);
    splitter->addWidget(catalogPane());
    splitter->addWidget(queryPane());
    splitter->setStretchFactor(1, 1);
    splitter->setSizes({scaled(kCatalogWidth), scaled(kQueryWidth)});
    layout->addWidget(splitter);
    status_->setTextFormat(Qt::PlainText);
    status_->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
    status_->setTextInteractionFlags(Qt::TextSelectableByMouse);
    layout->addWidget(status_);
    connect(source_, &QComboBox::currentIndexChanged, this, &DatabaseConsole::resetSource);
    connect(&runner_, &DatabaseRunner::finished, this, &DatabaseConsole::showResult);
    setSources(databaseSources());
    resetSource();
}

void DatabaseConsole::addActions(QVBoxLayout* layout) {
    auto* actions = new QHBoxLayout;
    source_->setPlaceholderText(tr("Choose a data source"));
    source_->setObjectName(QStringLiteral("databaseSource"));
    actions->addWidget(source_, 1);
    sqlite_->setText(QStringLiteral("SQLite"));
    sqlite_->setPopupMode(QToolButton::InstantPopup);
    auto* menu = new QMenu(sqlite_);
    menu->addAction(tr("Open SQLite Database…"), this, [this] { openSQLite(false); });
    menu->addAction(tr("New SQLite Database…"), this, [this] { openSQLite(true); });
    sqlite_->setMenu(menu);
    actions->addWidget(sqlite_);
    auto* settings = new QPushButton(tr("Data Sources…"), this);
    actions->addWidget(settings);
    actions->addWidget(refresh_);
    actions->addWidget(diagram_);
    diagram_->setToolTip(tr("Show the tables, columns and foreign keys as a diagram"));
    diagram_->setObjectName(QStringLiteral("databaseDiagramButton"));
    actions->addWidget(execute_);
    actions->addWidget(commit_);
    actions->addWidget(stop_);
    actions->addWidget(export_);
    layout->addLayout(actions);
    execute_->setObjectName(QStringLiteral("databaseRun"));
    execute_->setToolTip(tr("Run selected SQL or the full statement (Ctrl+Enter)"));
    stop_->setObjectName(QStringLiteral("databaseStop"));
    connect(settings, &QPushButton::clicked, this, &DatabaseConsole::configureRequested);
    connect(refresh_, &QPushButton::clicked, this, [this] { inspect(Operation::Catalog); });
    connect(diagram_, &QPushButton::clicked, this, [this] { inspect(Operation::Schema); });
    connect(execute_, &QPushButton::clicked, this, [this] { query(false); });
    connect(commit_, &QPushButton::clicked, this, [this] { query(true); });
    connect(stop_, &QPushButton::clicked, this, &DatabaseConsole::cancel);
    connect(export_, &QPushButton::clicked, this, &DatabaseConsole::exportCsv);
}

QWidget* DatabaseConsole::catalogPane() {
    auto* pane = new QWidget(this);
    auto* layout = new QVBoxLayout(pane);
    layout->setContentsMargins(0, 0, 0, 0);
    auto* filter = new QLineEdit(pane);
    filter->setPlaceholderText(tr("Filter tables and views"));
    layout->addWidget(filter);
    filtered_->setSourceModel(catalog_);
    filtered_->setFilterCaseSensitivity(Qt::CaseInsensitive);
    objects_->setModel(filtered_);
    objects_->setSelectionMode(QAbstractItemView::SingleSelection);
    objects_->verticalHeader()->hide();
    objects_->horizontalHeader()->setStretchLastSection(true);
    layout->addWidget(objects_);
    auto* controls = new QHBoxLayout;
    controls->addWidget(columns_);
    controls->addWidget(browse_);
    layout->addLayout(controls);
    connect(filter, &QLineEdit::textChanged, filtered_, &QSortFilterProxyModel::setFilterFixedString);
    connect(objects_->selectionModel(), &QItemSelectionModel::currentChanged, this, &DatabaseConsole::updateActions);
    connect(objects_, &QTableView::doubleClicked, browse_, &QPushButton::click);
    connect(columns_, &QPushButton::clicked, this, [this] { inspect(Operation::Describe); });
    connect(browse_, &QPushButton::clicked, this, [this] { inspect(Operation::Browse); });
    return pane;
}

QWidget* DatabaseConsole::queryPane() {
    auto* pane = new QSplitter(Qt::Vertical, this);
    sql_->setLanguage(QStringLiteral("sql"));
    sql_->setObjectName(QStringLiteral("databaseSql"));
    sql_->setPlaceholderText(tr("Enter one SQL statement or select a statement to run"));
    sql_->installEventFilter(this);
    pane->addWidget(sql_);
    results_->setObjectName(QStringLiteral("databaseResults"));
    results_->setModel(output_);
    results_->setAlternatingRowColors(true);
    results_->setWordWrap(false);
    results_->horizontalHeader()->setDefaultSectionSize(scaled(kResultColumnWidth));
    pane->addWidget(results_);
    pane->setSizes({scaled(kSqlHeight), scaled(kResultsHeight)});
    connect(sql_, &CodeEditor::textChanged, this, &DatabaseConsole::updateActions);
    return pane;
}

bool DatabaseConsole::eventFilter(QObject* watched, QEvent* event) {
    if (watched == sql_ && (event->type() == QEvent::ShortcutOverride || event->type() == QEvent::KeyPress)) {
        const auto* key = static_cast<QKeyEvent*>(event);
        if (key->modifiers() == Qt::ControlModifier && (key->key() == Qt::Key_Return || key->key() == Qt::Key_Enter)) {
            event->accept();
            if (event->type() == QEvent::KeyPress && !key->isAutoRepeat()) {
                execute_->click();
            }
            return true;
        }
    }
    return QWidget::eventFilter(watched, event);
}

void DatabaseConsole::setSources(const QList<DatabaseSource>& sources, const DatabaseSource& preferred) {
    const auto previous = sources_.value(source_->currentIndex());
    const auto desired = preferred.valid() ? preferred : previous;
    const QSignalBlocker blocked(source_);
    sources_ = sources;
    source_->clear();
    for (const auto& source : sources_) {
        source_->addItem(source.name);
    }
    const int index = static_cast<int>(sources_.indexOf(desired));
    source_->setCurrentIndex(index >= 0 || previous.valid() || sources_.isEmpty() ? index : 0);
    if (sources_.value(source_->currentIndex()) != previous) {
        resetSource();
    }
}

void DatabaseConsole::resetSource() {
    cancel();
    catalog_->replace({});
    output_->replace({});
    source_->setToolTip(sources_.value(source_->currentIndex()).database);
    status_->setText(source_->currentIndex() < 0 ? tr("Open a SQLite file or configure a data source.")
                                                : tr("Refresh to load the schema, or run a read-only query."));
    updateActions();
}

bool DatabaseConsole::busy() const {
    return operation_.has_value();
}

void DatabaseConsole::updateActions() {
    const bool ready = !busy() && source_->currentIndex() >= 0;
    const bool selected = ready && objects_->currentIndex().isValid();
    source_->setEnabled(!busy());
    sqlite_->setEnabled(!busy());
    refresh_->setEnabled(ready);
    diagram_->setEnabled(ready);
    columns_->setEnabled(selected);
    browse_->setEnabled(selected);
    execute_->setEnabled(ready && !sql_->document()->isEmpty());
    commit_->setEnabled(execute_->isEnabled());
    stop_->setEnabled(busy());
    export_->setEnabled(ready && !output_->result().columns.isEmpty());
}

void DatabaseConsole::openSQLite(bool create) {
    const QString filter = tr("SQLite databases (*.db *.sqlite *.sqlite3);;All files (*)");
    const auto path = create ? QFileDialog::getSaveFileName(this, tr("New SQLite Database"), {}, filter, nullptr,
                                                            QFileDialog::DontConfirmOverwrite)
                             : QFileDialog::getOpenFileName(this, tr("Open SQLite Database"), {}, filter);
    if (path.isEmpty()) {
        return;
    }
    DatabaseSource source;
    source.name = QFileInfo(path).fileName();
    source.database = path;
    DatabaseRequest request;
    request.operation = create ? Operation::Create : Operation::Catalog;
    run(request, source);
}

void DatabaseConsole::query(bool commit) {
    auto cursor = sql_->textCursor();
    DatabaseRequest request;
    request.operation = commit ? Operation::Commit : Operation::Query;
    request.sql = cursor.hasSelection() ? cursor.selectedText().replace(QChar::ParagraphSeparator, u'\n') : sql_->toPlainText();
    if (request.sql.trimmed().isEmpty()) {
        return;
    }
    const auto source = sources_.value(source_->currentIndex());
    if (commit) {
        QMessageBox confirm(QMessageBox::Warning, tr("Allow database changes?"), {},
                            QMessageBox::Yes | QMessageBox::Cancel, this);
        confirm.setTextFormat(Qt::PlainText);
        confirm.setText(tr("Execute one statement on %1 and commit its changes? This cannot be undone.").arg(source.name));
        confirm.setDetailedText(request.sql);
        confirm.setDefaultButton(QMessageBox::Cancel);
        if (confirm.exec() != QMessageBox::Yes) {
            return;
        }
    }
    run(request, source);
}

void DatabaseConsole::inspect(Operation operation) {
    DatabaseRequest request;
    request.operation = operation;
    if (operation != Operation::Catalog && operation != Operation::Schema) {
        const auto current = filtered_->mapToSource(objects_->currentIndex());
        if (!current.isValid()) {
            return;
        }
        const auto& relation = catalog_->result().rows.at(current.row());
        request.schema = relation.value(0);
        request.table = relation.value(1);
    }
    run(request, sources_.value(source_->currentIndex()));
}

void DatabaseConsole::run(DatabaseRequest request, const DatabaseSource& source) {
    if (busy()) {
        return;
    }
    const QString python = interpreter_();
    QString password;
    if (!python.isEmpty() && source.driver != DatabaseSource::Driver::SQLite) {
        bool ok = false;
        password = QInputDialog::getText(this, tr("%1 connection").arg(databaseDriverTitle(source.driver)),
                                         tr("Password for %1 on %2\nInterpreter: %3").arg(source.user, source.host, python),
                                         QLineEdit::Password, {}, &ok);
        if (!ok) {
            return;
        }
    }
    ++statusGeneration_;
    operation_ = request.operation;
    pendingSource_ = source;
    if (*operation_ != Operation::Catalog && *operation_ != Operation::Create) {
        output_->replace({});
    }
    status_->setText(tr("Running…"));
    updateActions();
    runner_.start(python, source, request, password);
}

void DatabaseConsole::cancel() {
    ++statusGeneration_;
    if (!busy()) {
        return;
    }
    runner_.cancel();
    const bool writes = *operation_ == Operation::Commit || *operation_ == Operation::Create;
    operation_.reset();
    status_->setText(writes ? tr("Stopped. Check the database before retrying the write.") : tr("Cancelled"));
    updateActions();
}

// 實體關聯圖開在獨立視窗，可以和主控台並排 / The entity-relationship diagram opens in its own window beside the console.
void DatabaseConsole::showSchemaDiagram(const DatabaseResult& result) {
    ClassDiagram diagram = databaseDiagram(result);
    const auto tables = std::count_if(diagram.classes.cbegin(), diagram.classes.cend(),
                                      [](const DiagramClass& box) { return !box.file.isEmpty(); });
    status_->setText(diagram.limited ? tr("Diagram of %n table(s), schema truncated", nullptr, static_cast<int>(tables))
                                     : tr("Diagram of %n table(s)", nullptr, static_cast<int>(tables)));
    auto* window = new QDialog(this);
    window->setAttribute(Qt::WA_DeleteOnClose);
    window->setWindowTitle(tr("Database Diagram — %1").arg(pendingSource_.name));
    auto* scroll = new QScrollArea(window);
    auto* canvas = new DiagramCanvas;
    canvas->setObjectName(QStringLiteral("databaseDiagram"));
    canvas->setDiagram(std::move(diagram));
    scroll->setWidget(canvas);
    scroll->setAlignment(Qt::AlignCenter);
    auto* layout = new QVBoxLayout(window);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->addWidget(scroll);
    window->resize(scaled(kDiagramWidth), scaled(kDiagramHeight));
    window->show();
}

void DatabaseConsole::showResult(const DatabaseResult& result) {
    if (!busy()) {
        return;
    }
    const Operation completed = *operation_;
    operation_.reset();
    if (!result.error.isEmpty()) {
        status_->setText(result.error);
    } else if (completed == Operation::Schema) {
        showSchemaDiagram(result);
    } else {
        const bool schema = completed == Operation::Catalog || completed == Operation::Create;
        if (schema) {
            if (sources_.value(source_->currentIndex()) != pendingSource_) {
                emit sourceOpened(pendingSource_);
            }
            catalog_->replace(result);
            objects_->selectRow(0);
        } else {
            output_->replace(result);
        }
        QString message = result.affected >= 0 ? tr("Rows affected: %1").arg(result.affected)
                                               : tr("Rows returned: %1").arg(result.rows.size());
        if (result.truncated) {
            message += QStringLiteral(" · ") + tr("Preview truncated. Export includes only displayed data.");
        }
        if (completed == Operation::Commit) {
            message += QStringLiteral(" · ") + tr("Committed. Refresh to update the schema.");
        }
        status_->setText(message);
    }
    updateActions();
}

void DatabaseConsole::exportCsv() {
    const QString path = QFileDialog::getSaveFileName(this, tr("Export CSV"), {}, tr("CSV files (*.csv)"));
    if (path.isEmpty()) {
        return;
    }
    auto* watcher = new QFutureWatcher<QString>(this);
    const quint64 generation = ++statusGeneration_;
    status_->setText(tr("Exporting…"));
    connect(watcher, &QFutureWatcher<QString>::finished, this, [this, watcher, generation] {
        watcher->deleteLater();
        if (generation == statusGeneration_) {
            status_->setText(watcher->result().isEmpty() ? tr("CSV exported.") : watcher->result());
        }
    });
    watcher->setFuture(QtConcurrent::run([path, sources = sources_, snapshot = output_->result()] {
        for (const auto& source : sources) {
            if (source.driver == DatabaseSource::Driver::SQLite && QFileInfo(source.database) == QFileInfo(path)) {
                return tr("Choose an export file different from the database.");
            }
        }
        return exportDatabaseCsv(path, snapshot);
    }));
}

DatabasePanel::DatabasePanel(std::function<QString()> interpreter, QWidget* parent)
    : QTabWidget(parent), interpreter_(std::move(interpreter)) {
    setTabsClosable(true);
    setDocumentMode(true);
    // 和終端機一樣的「＋」按鈕：有外框的文字按鈕會貼在分頁列的底線上
    // The same "+" button as the terminal's: a framed text button would sit right on the tab bar's base line.
    auto* add = new QToolButton(this);
    add->setText(tr("New Console"));
    showIconOnly(add, IconId::Plus);
    setCornerWidget(add);
    connect(add, &QToolButton::clicked, this, &DatabasePanel::newConsole);
    connect(this, &QTabWidget::tabCloseRequested, this, [this](int index) {
        auto* console = qobject_cast<DatabaseConsole*>(widget(index));
        if (!console) {
            return;
        }
        if (console->busy() && QMessageBox::question(this, tr("Database"), tr("Stop the query and close this console?"),
                                                    QMessageBox::Yes | QMessageBox::Cancel, QMessageBox::Cancel) != QMessageBox::Yes) {
            return;
        }
        console->cancel();
        removeTab(index);
        console->deleteLater();
        if (count() == 0) {
            newConsole();
        }
    });
    newConsole();
}

void DatabasePanel::newConsole() {
    auto* console = new DatabaseConsole(interpreter_, this);
    addTab(console, tr("Console %1").arg(nextConsole_++));
    setCurrentWidget(console);
    connect(console, &DatabaseConsole::configureRequested, this, &DatabasePanel::configureRequested);
    connect(console, &DatabaseConsole::sourceOpened, this, [this, console](const DatabaseSource& source) {
        remember(console, source);
    });
}

void DatabasePanel::refreshSources() {
    const auto sources = databaseSources();
    for (int i = 0; i < count(); ++i) {
        static_cast<DatabaseConsole*>(widget(i))->setSources(sources);
    }
}

void DatabasePanel::remember(DatabaseConsole* console, DatabaseSource source) {
    auto sources = databaseSources();
    QStringList names;
    for (const auto& existing : std::as_const(sources)) {
        if (existing.driver == source.driver && existing.database == source.database) {
            console->setSources(sources, existing);
            return;
        }
        names.append(existing.name);
    }
    const QString base = source.name;
    for (int n = 2; names.contains(source.name, Qt::CaseInsensitive); ++n) {
        source.name = QStringLiteral("%1 (%2)").arg(base).arg(n);
    }
    sources.append(source);
    saveDatabaseSources(sources);
    console->setSources(sources, source);
    refreshSources();
}

}  // namespace je
