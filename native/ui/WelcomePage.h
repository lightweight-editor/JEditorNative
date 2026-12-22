#pragma once

#include <QWidget>

template <typename T>
class QFutureWatcher;
class QLabel;
class QPushButton;
class QLineEdit;
class QListWidget;
class QListWidgetItem;

namespace je {

/// PyCharm 的歡迎畫面：沒有開專案時顯示；最近專案（可篩選、釘選、移除）與新專案、開啟、從版本控制取得。
/// PyCharm's welcome screen, shown while no project is open: recent projects (filter, pin, remove)
/// plus New Project, Open and Get from VCS.
class WelcomePage : public QWidget {
    Q_OBJECT

public:
    explicit WelcomePage(QWidget* parent = nullptr);

    /// 重新讀最近專案清單（顯示前呼叫）/ Read the recent projects again; called before it shows.
    void refresh();
    /// 這台電腦找不到 Python 時顯示下載提示 / Show the download notice when this computer has no Python.
    void setPythonMissing(bool missing);

signals:
    void openProjectRequested(const QString& root, bool newWindow);
    void newProjectRequested();
    void openFolderRequested();
    void cloneRequested();
    void settingsRequested(const QString& page);
    void downloadPythonRequested();

private:
    QWidget* createActions();
    QWidget* createProjects();
    void paintEvent(QPaintEvent* event) override;
    QWidget* createPreferences();
    QWidget* createPythonNotice();
    void applyFilter();
    /// 在工作執行緒確認每個最近專案的資料夾還在，找不到的變灰；網路路徑再慢也不卡住介面。
    /// Check on a worker that each recent project's folder still exists and grey out the missing ones; a
    /// slow network path never freezes the interface.
    void checkProjects(const QStringList& roots);
    void markMissing(const QString& root);
    void showItemMenu(const QPoint& position);
    void togglePin(const QString& root);
    void removeFromList(const QString& root);

    QWidget* panel_ = nullptr;
    QWidget* preferences_ = nullptr;
    QLabel* recentTitle_ = nullptr;
    QLabel* logo_ = nullptr;
    QPushButton* open_ = nullptr;
    QLineEdit* filter_;
    QListWidget* projects_;
    QWidget* pythonNotice_ = nullptr;
    QFutureWatcher<QString>* checks_ = nullptr;
};

}  // namespace je
