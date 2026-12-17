#pragma once

#include "core/PythonInstaller.h"

#include <QDialog>

#include <functional>
#include <memory>
#include <optional>

class QComboBox;
class QLabel;
class QListWidget;
class QPlainTextEdit;
class QProcess;
class QPushButton;
class QTemporaryDir;

namespace je {

/// PyCharm 的「下載並安裝 Python」：選版本與安裝方式（uv、winget、python.org 的安裝程式），顯示進度，可取消。
/// python.org 的安裝程式下載後一律比對釘住的 SHA-256；全部只裝給目前使用者，不需要系統管理員。
/// PyCharm's "Download and install Python": choose a version and a strategy (uv, winget, the python.org
/// installer), with progress and Cancel. The python.org installer is always checked against its pinned
/// SHA-256; everything installs for the current user only, without administrator rights.
class DownloadPythonDialog : public QDialog {
    Q_OBJECT

public:
    explicit DownloadPythonDialog(QWidget* parent = nullptr);
    ~DownloadPythonDialog() override;

    /// 裝好的直譯器路徑，沒有裝好時是空的 / The installed interpreter, or empty.
    QString installedInterpreter() const { return installed_; }

signals:
    void installed(const QString& python);

private:
    void fillVersions(const QList<OfferedPython>& versions);
    void refreshVersionsFromUv();
    void updateStrategies();
    std::optional<OfferedPython> selectedVersion() const;
    void install();
    void runStrategy(InstallStrategy strategy, const OfferedPython& version);
    void installWithUv(const OfferedPython& version);
    void installFromPythonOrg(const OfferedPython& version);
    void runStep(const QStringList& command, const std::function<void(bool ok, const QByteArray& output)>& done);
    void locateInstalled(InstallStrategy strategy, const OfferedPython& version);
    void strategyFailed(InstallStrategy strategy, const OfferedPython& version, const QString& reason);
    void succeed(const QString& python);
    void log(const QString& text);
    void setBusy(bool busy);

    InstallTools tools_;
    QListWidget* versions_;
    QComboBox* strategy_;
    QLabel* location_;
    QPlainTextEdit* log_;
    QPushButton* install_;
    QPushButton* close_;
    QProcess* process_ = nullptr;
    std::unique_ptr<QTemporaryDir> download_;
    QString installed_;
    bool cancelled_ = false;
};

}  // namespace je
