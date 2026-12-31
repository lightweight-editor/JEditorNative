#pragma once

#include "core/Notebook.h"
#include "core/NotebookKernel.h"
#include "core/NotebookWidgets.h"

#include <QMainWindow>

#include <optional>

class QDockWidget;
class QListView;
class QTimer;
class QToolBar;

namespace je {

class CodeEditor;
class NotebookListModel;
class NotebookOutput;
class NotebookWidgetView;
class WidgetHostClient;

/// 同時只建立一個儲存格編輯器，未選取的儲存格只有資料。
/// One reusable cell editor per notebook. Inactive cells need no editor widgets.
class NotebookWindow final : public QMainWindow {
    Q_OBJECT

public:
    static NotebookWindow* open(const QString& path, const QString& interpreter, bool create = false);
    void goToCell(int cell, int line, int column);
    void openWidgetInBrowser(const QString& modelId);
    void openWidgetLive(const QString& modelId);
    static void createNotebook(QWidget* parent, const QString& project, const QString& interpreter);

protected:
    void closeEvent(QCloseEvent* event) override;
    bool eventFilter(QObject* watched, QEvent* event) override;

private:
    enum class Phase { Loading, Editing, Saving, Running, Invalid };
    enum class RunMode { Current, Advance, All };

    NotebookWindow(QString path, QString interpreter);
    void createWorkspace();
    QDockWidget* createOutputDock();
    void createActions();
    void createCellActions(QToolBar* toolbar);
    void load();
    void save(const QString& target, bool closeAfterSave);
    void saveAs();
    void setPath(const QString& path);
    void setPhase(Phase phase, const QString& message);
    void refreshActions();
    void selectCell();
    void editSource();
    void updateOutput();
    void insertCell(NotebookCell::Kind kind);
    void deleteCell();
    void moveCell(int delta);
    void clearOutputs();
    int row() const;
    void focusRow(int index);
    bool runnable(int index) const;
    void choosePython();
    void run(RunMode mode);
    void runNext(int start);
    void completed(const QJsonArray& outputs, const QJsonValue& count, bool ok);
    void stop();

    struct Location {
        int cell;
        int line;
        int column;
    };
    std::optional<Location> pendingLocation_;
    QString path_;
    QString interpreter_;
    Notebook notebook_;
    QByteArray diskHash_;
    Phase phase_ = Phase::Loading;
    NotebookKernel kernel_;
    RunMode runMode_ = RunMode::Current;
    int executing_ = -1;
    int liveOutputBytes_ = 0;
    NotebookListModel* model_ = nullptr;
    QListView* cells_ = nullptr;
    CodeEditor* editor_ = nullptr;
    NotebookOutput* output_ = nullptr;
    WidgetStore widgets_;
    NotebookWidgetView* widgetView_ = nullptr;
    WidgetHostClient* widgetHost_ = nullptr;
    QTimer* preview_ = nullptr;
    QToolBar* cellBar_ = nullptr;
    QAction* save_ = nullptr;
    QAction* saveAs_ = nullptr;
    QAction* python_ = nullptr;
    QAction* up_ = nullptr;
    QAction* down_ = nullptr;
    QAction* remove_ = nullptr;
    QAction* run_ = nullptr;
    QAction* runAll_ = nullptr;
    QAction* stop_ = nullptr;
    QAction* clear_ = nullptr;
};

}  // namespace je
