#pragma once

#include "core/BackgroundTasks.h"
#include "core/LspTypes.h"
#include "core/Requirements.h"

#include <QElapsedTimer>
#include <QHash>
#include <QList>
#include <QObject>
#include <QPointer>
#include <QSet>
#include <QString>

#include <functional>
#include <optional>

class QFrame;
class QLabel;
class QProcess;
class QTimer;
class QWidget;

namespace je {

class CodeEditor;
class LspManager;

/// PyCharm 的套件需求檢查：目前分頁是 requirements.txt 或 pyproject.toml 時，在編輯器上方顯示
/// 「Package requirements … are not satisfied」橫幅（Install requirements／Ignore requirements），並在不滿足的行上加警告
/// 底線；語言伺服器的診斷保留，兩者合併。已安裝的套件由專案直譯器以非同步程序查詢，解析與比對在工作執行緒上。
/// 另外提供 Tools › Sync Python Requirements…。
/// PyCharm's package requirements check: while the current tab is a requirements.txt or pyproject.toml, a banner above
/// the editor says "Package requirements … are not satisfied" (Install requirements / Ignore requirements) and the
/// unsatisfied lines get warning underlines, merged with the language server's diagnostics rather than replacing them.
/// The installed packages come from the project interpreter in an asynchronous process; parsing and checking run on a
/// worker thread. It also runs Tools › Sync Python Requirements….
class RequirementsInspector : public QObject {
    Q_OBJECT

public:
    struct Hooks {
        std::function<QString()> projectRoot;
        std::function<QString()> interpreter;
        std::function<CodeEditor*()> currentEditor;
        std::function<CodeEditor*(const QString&)> editorForPath;
        std::function<void(const QString&)> openFile;
        std::function<void(const QString&)> log;
        std::function<void(const QString&)> status;
    };

    /// 診斷的來源名稱，用來與其他診斷分開 / The diagnostics' source, which tells them apart from the others.
    static constexpr char kDiagnosticSource[] = "requirements";

    RequirementsInspector(Hooks hooks, LspManager* lsp, QWidget* bannerParent, QObject* parent = nullptr);
    ~RequirementsInspector() override;

    /// 放在編輯器上方的橫幅，由視窗放進版面 / The banner above the editors; the window puts it in its layout.
    QWidget* banner() const;
    /// 目前的分頁換了 / The current tab changed.
    void editorChanged();
    /// 套件裝了或移除了：下次檢查重新查詢 / Packages changed: the next check queries them again.
    void packagesChanged();
    /// Tools › Sync Python Requirements… / Tools › Sync Python Requirements….
    void syncRequirements(QWidget* dialogParent);

signals:
    /// 檢查完成、橫幅與診斷都更新後發出（測試用）/ Emitted once a check has updated the banner and diagnostics (for tests).
    void checked();

private:
    struct CheckResult {
        QString path;
        int revision = 0;
        QList<RequirementProblem> problems;
    };

    void createBanner(QWidget* parent);
    void styleBanner();
    void scheduleCheck(int delayMs);
    void runCheck();
    void startAnalysis(CodeEditor* editor, RequirementsKind kind);
    void applyResult(const CheckResult& result);
    void queryInstalled(const QString& python);
    void runQuery(const QStringList& command, std::function<void(std::optional<InstalledPackages>)> done);
    void clearCurrent();
    void updateBanner();
    QList<Diagnostic> diagnosticsFor(const QList<RequirementProblem>& problems) const;
    void mergeDiagnostics(CodeEditor* editor);
    QString settingsRoot(const QString& path) const;
    QSet<QString> ignoredFor(const QString& path);
    void ignoreProblems();
    void installProblems();
    void startInstall(const QStringList& command);
    void finishInstall(bool success);
    void runSync(const QString& python, const QString& path, const SyncOptions& options);
    void writeSync(const InstalledPackages& installed, const QString& path, const SyncOptions& options);

    Hooks hooks_;
    QFrame* banner_ = nullptr;
    QLabel* message_ = nullptr;
    QLabel* links_ = nullptr;
    QTimer* delay_;
    QPointer<CodeEditor> editor_;
    QList<QMetaObject::Connection> editorConnections_;
    std::optional<InstalledPackages> installed_;
    QString installedPython_;
    QElapsedTimer installedAge_;
    bool installedDirty_ = true;
    bool querying_ = false;
    QList<QPointer<QProcess>> processes_;
    int generation_ = 0;
    QList<RequirementProblem> problems_;
    QHash<QString, QList<Diagnostic>> diagnostics_;
    QString ignoredRoot_;
    QSet<QString> ignored_;
    QPointer<QProcess> install_;
    BackgroundTasks::Id installTask_ = 0;
    bool syncing_ = false;
};

}  // namespace je
