#pragma once

#include <QProcessEnvironment>
#include <QStringList>
#include <QWidget>

#include <memory>

class QFileSystemWatcher;
class QLabel;
class QListWidget;
class QScrollArea;
class QTemporaryDir;

namespace je {

/// PyCharm 的 Plots 工具視窗：執行的程式用 matplotlib 畫圖時，圖存成 PNG 交給這裡顯示，不另開視窗。
/// PyCharm's Plots tool window: when a program draws with matplotlib, the figures are saved as PNG
/// and shown here instead of in windows of their own.
class PlotsPanel : public QWidget {
    Q_OBJECT

public:
    static constexpr int kMaxPlots = 50;

    explicit PlotsPanel(QWidget* parent = nullptr);
    ~PlotsPanel() override;

    /// 加上 matplotlib 後端需要的環境變數；使用者自己設了 MPLBACKEND 時不動。暫存資料夾用到時才建立。
    /// Add the environment the matplotlib backend needs, leaving a user's own MPLBACKEND alone. The
    /// temporary folder is created on first use.
    QProcessEnvironment prepareEnvironment(QProcessEnvironment environment);

signals:
    void plotAdded();

private:
    bool ensureDirectory();
    void scanForPlots();
    void showPlot(int row);
    void closeCurrent();
    void closeAll();
    void saveCurrent();
    void copyCurrent();
    QString currentPath() const;

    std::unique_ptr<QTemporaryDir> directory_;
    QString plotsPath_;
    QFileSystemWatcher* watcher_ = nullptr;
    QStringList known_;
    QListWidget* thumbnails_;
    QScrollArea* scroll_;
    QLabel* view_;
};

}  // namespace je
