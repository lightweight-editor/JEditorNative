#pragma once

#include "core/Database.h"

#include <QTabWidget>

#include <functional>
#include <optional>

class QComboBox;
class QLabel;
class QVBoxLayout;
class QPushButton;
class QSortFilterProxyModel;
class QTableView;
class QToolButton;

namespace je {

class CodeEditor;
class DatabaseTable;

class DatabaseConsole : public QWidget {
    Q_OBJECT
public:
    explicit DatabaseConsole(std::function<QString()> interpreter, QWidget* parent = nullptr);
    void setSources(const QList<DatabaseSource>& sources, const DatabaseSource& preferred = {});
    bool busy() const;
    void cancel();

signals:
    void configureRequested();
    void sourceOpened(const je::DatabaseSource& source);

protected:
    bool eventFilter(QObject* watched, QEvent* event) override;

private:
    using Operation = DatabaseRequest::Operation;
    void addActions(QVBoxLayout* layout);
    QWidget* catalogPane();
    QWidget* queryPane();
    void resetSource();
    void updateActions();
    void openSQLite(bool create);
    void query(bool commit);
    void inspect(Operation operation);
    void run(DatabaseRequest request, const DatabaseSource& source);
    void showResult(const DatabaseResult& result);
    void exportCsv();
    void showSchemaDiagram(const DatabaseResult& result);

    std::function<QString()> interpreter_;
    QList<DatabaseSource> sources_;
    DatabaseRunner runner_;
    DatabaseSource pendingSource_;
    std::optional<Operation> operation_;
    quint64 statusGeneration_ = 0;
    QComboBox* source_;
    QPushButton* refresh_;
    QPushButton* diagram_;
    QPushButton* columns_;
    QPushButton* browse_;
    QPushButton* execute_;
    QPushButton* commit_;
    QPushButton* stop_;
    QPushButton* export_;
    QToolButton* sqlite_;
    DatabaseTable* catalog_;
    DatabaseTable* output_;
    QSortFilterProxyModel* filtered_;
    QTableView* objects_;
    QTableView* results_;
    CodeEditor* sql_;
    QLabel* status_;
};

class DatabasePanel : public QTabWidget {
    Q_OBJECT
public:
    explicit DatabasePanel(std::function<QString()> interpreter, QWidget* parent = nullptr);
    void refreshSources();

signals:
    void configureRequested();

private:
    void newConsole();
    void remember(DatabaseConsole* console, DatabaseSource source);
    std::function<QString()> interpreter_;
    int nextConsole_ = 1;
};

}  // namespace je
