#include "ui/RequirementsInspector.h"

#include "core/FileIndex.h"
#include "core/FileSave.h"
#include "core/Packages.h"
#include "core/ProcessCleanup.h"
#include "core/Settings.h"
#include "syntax/DocumentMirror.h"
#include "ui/CodeEditor.h"
#include "ui/LspManager.h"
#include "ui/SyncRequirementsDialog.h"
#include "ui/Theme.h"
#include "ui/UiMetrics.h"

#include <QApplication>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QFrame>
#include <QFutureWatcher>
#include <QHBoxLayout>
#include <QLabel>
#include <QMessageBox>
#include <QProcess>
#include <QStandardPaths>
#include <QTimer>
#include <QtConcurrentRun>

#include <atomic>
#include <memory>
#include <utility>

namespace je {

namespace {

// 打字停下這麼久才重新檢查；換分頁時只等一下，快速切換分頁時不必每次都查
// Edits are checked again once typing pauses this long; a tab switch waits only briefly, so flicking through tabs
// does not check every one.
constexpr int kEditDelayMs = 600;
constexpr int kSwitchDelayMs = 150;
// 已安裝套件的清單過了這麼久，換分頁或回到視窗時重新查詢 / The installed list is queried again on a tab switch or
// window activation once it is this old.
constexpr qint64 kStaleMs = 5000;
constexpr int kQueryTimeoutMs = 60000;
constexpr qsizetype kMaxQueryOutput = qsizetype{32} * 1024 * 1024;
constexpr int kMaxScannedFiles = 50000;
constexpr qint64 kMaxSourceBytes = qint64{1024} * 1024;
constexpr qint64 kMaxRequirementsBytes = qint64{4} * 1024 * 1024;
constexpr qsizetype kMaxBannerNames = 5;
constexpr double kBannerTint = 0.18;
constexpr int kBannerPaddingX = 8;
constexpr int kBannerPaddingY = 4;
constexpr char kIgnoredKey[] = "requirements/ignored";
constexpr char kSyncPathKey[] = "requirements/syncPath";
constexpr char kSyncPolicyKey[] = "requirements/syncPolicy";
constexpr char kSyncRemoveKey[] = "requirements/syncRemoveUnused";
constexpr char kSyncKeepKey[] = "requirements/syncKeepExisting";

QColor blend(const QColor& base, const QColor& tint, double amount) {
    const auto mix = [amount](int from, int to) { return qRound(from + (to - from) * amount); };
    return QColor(mix(base.red(), tint.red()), mix(base.green(), tint.green()), mix(base.blue(), tint.blue()));
}

bool isUsablePython(const QString& python) {
    return !python.isEmpty() && QFileInfo(python).isFile();
}

struct AnalysisInput {
    QString path;
    QString text;
    QString root;
    RequirementsKind kind = RequirementsKind::None;
    InstalledPackages installed;
    QSet<QString> ignored;
};

QList<RequirementProblem> analyse(const AnalysisInput& input) {
    QList<Requirement> requirements;
    if (input.kind == RequirementsKind::Pyproject) {
        requirements = parsePyprojectDependencies(input.text);
    } else {
        const ParsedRequirements parsed = parseRequirementsText(input.text);
        requirements = parsed.requirements;
        requirements += readIncludedRequirements(input.path, parsed.includes, input.root);
    }
    return unsatisfiedRequirements(requirements, input.installed, input.ignored);
}

struct SyncInput {
    QString root;
    QString path;
    std::optional<QString> openText;
    InstalledPackages installed;
    SyncOptions options;
    std::shared_ptr<std::atomic_bool> cancel;
};

struct SyncOutput {
    QString text;
    QString error;
    int count = 0;
    bool cancelled = false;
};

/// 專案 .py 檔 import 的模組，扣掉專案自己的模組 / The modules the project's .py files import, minus its own.
std::optional<QSet<QString>> projectImports(const QString& root, const std::atomic_bool& cancel) {
    const QStringList files = scanProjectFiles(root, kMaxScannedFiles, &cancel);
    QSet<QString> imports;
    QStringList sources;
    const QDir base(root);
    for (const QString& file : files) {
        if (cancel.load()) {
            return std::nullopt;
        }
        if (!file.endsWith(QLatin1String(".py"), Qt::CaseInsensitive)) {
            continue;
        }
        sources.append(file);
        QFile source(base.filePath(file));
        if (source.size() <= kMaxSourceBytes && source.open(QIODevice::ReadOnly)) {
            imports.unite(importedTopLevelModules(QString::fromUtf8(source.readAll())));
        }
    }
    imports.subtract(localModuleNames(sources));
    return imports;
}

SyncOutput composeSync(const SyncInput& input) {
    SyncOutput output;
    const auto imports = projectImports(input.root, *input.cancel);
    if (!imports) {
        output.cancelled = true;
        return output;
    }
    const QList<PackageInfo> used = usedDistributions(*imports, input.installed);
    QString existing = input.openText.value_or(QString());
    if (!input.openText) {
        QFile file(input.path);
        if (file.exists() && (file.size() > kMaxRequirementsBytes || !file.open(QIODevice::ReadOnly))) {
            output.error = file.size() > kMaxRequirementsBytes ? QStringLiteral("too large") : file.errorString();
            return output;
        }
        existing = file.isOpen() ? QString::fromUtf8(file.readAll()) : QString();
    }
    output.text = syncRequirementsText(existing, used, input.options);
    output.count = static_cast<int>(used.size());
    if (!input.openText) {
        output.error = writeFileReplacing(input.path, output.text.toUtf8());
    }
    return output;
}

}  // namespace

RequirementsInspector::RequirementsInspector(Hooks hooks, LspManager* lsp, QWidget* bannerParent, QObject* parent)
    : QObject(parent), hooks_(std::move(hooks)), delay_(new QTimer(this)) {
    createBanner(bannerParent);
    delay_->setSingleShot(true);
    connect(delay_, &QTimer::timeout, this, &RequirementsInspector::runCheck);
    if (lsp != nullptr) {
        // 語言伺服器換掉編輯器的診斷之後補回這裡的；排隊執行，一定在 EditorLsp 之後
        // A language server replaces an editor's diagnostics; add these back afterwards. Queued, so it always runs
        // after EditorLsp.
        connect(
            lsp, &LspManager::diagnosticsChanged, this,
            [this](const QString& path) {
                CodeEditor* editor = diagnostics_.contains(pathKey(path)) ? hooks_.editorForPath(path) : nullptr;
                if (editor != nullptr) {
                    mergeDiagnostics(editor);
                }
            },
            Qt::QueuedConnection);
    }
    connect(qApp, &QGuiApplication::applicationStateChanged, this, [this](Qt::ApplicationState state) {
        // 回到編輯器時，套件可能已在終端機裝好 / Back in the editor, packages may have been installed from a terminal.
        if (state == Qt::ApplicationActive && editor_ != nullptr && (!installedAge_.isValid() || installedAge_.hasExpired(kStaleMs))) {
            installedDirty_ = true;
            scheduleCheck(kSwitchDelayMs);
        }
    });
    connect(&ThemeManager::instance(), &ThemeManager::themeChanged, this, &RequirementsInspector::styleBanner);
}

RequirementsInspector::~RequirementsInspector() {
    for (const QPointer<QProcess>& process : std::as_const(processes_)) {
        retireProcess(process.data(), this);
    }
    retireProcess(install_.data(), this);
}

QWidget* RequirementsInspector::banner() const {
    return banner_;
}

void RequirementsInspector::createBanner(QWidget* parent) {
    banner_ = new QFrame(parent);
    banner_->setObjectName(QStringLiteral("requirementsBanner"));
    banner_->setAutoFillBackground(true);
    message_ = new QLabel(banner_);
    message_->setTextFormat(Qt::PlainText);
    message_->setWordWrap(true);
    links_ = new QLabel(banner_);
    links_->setObjectName(QStringLiteral("requirementsActions"));
    links_->setTextFormat(Qt::RichText);
    links_->setTextInteractionFlags(Qt::LinksAccessibleByMouse | Qt::LinksAccessibleByKeyboard);
    auto* layout = new QHBoxLayout(banner_);
    layout->setContentsMargins(scaled(kBannerPaddingX), scaled(kBannerPaddingY), scaled(kBannerPaddingX), scaled(kBannerPaddingY));
    layout->addWidget(message_, 1);
    layout->addWidget(links_);
    connect(links_, &QLabel::linkActivated, this, [this](const QString& link) {
        if (link == QLatin1String("install")) {
            installProblems();
        } else if (link == QLatin1String("ignore")) {
            ignoreProblems();
        }
    });
    banner_->hide();
    styleBanner();
}

void RequirementsInspector::styleBanner() {
    // 和 PyCharm 的編輯器橫幅一樣帶一點警告色，跟著主題 / A light warning tint like PyCharm's editor banners, following
    // the theme.
    const Theme& theme = currentTheme();
    QPalette palette = banner_->palette();
    palette.setColor(QPalette::Window, blend(theme.panelBackground, theme.warningUnderline, kBannerTint));
    palette.setColor(QPalette::WindowText, theme.foreground);
    banner_->setPalette(palette);
}

void RequirementsInspector::editorChanged() {
    CodeEditor* editor = hooks_.currentEditor ? hooks_.currentEditor() : nullptr;
    if (editor != nullptr && editor->primaryEditor() != nullptr) {
        editor = editor->primaryEditor();
    }
    if (editor != nullptr && requirementsKindForPath(editor->filePath()) == RequirementsKind::None) {
        editor = nullptr;
    }
    if (editor != nullptr && editor == editor_) {
        return;
    }
    clearCurrent();
    if (editor == nullptr) {
        return;
    }
    editor_ = editor;
    // 編輯或從磁碟重新讀入都要重新檢查；大型檔案讀完才檢查 / Edits and reloads from disk are checked again; a large
    // file is checked once it has loaded.
    const auto later = [this] { scheduleCheck(kEditDelayMs); };
    editorConnections_.append(connect(editor->mirror(), &DocumentMirror::changed, this, later));
    editorConnections_.append(connect(editor->mirror(), &DocumentMirror::reset, this, later));
    editorConnections_.append(connect(editor, &CodeEditor::fileLoaded, this, later));
    if (!installedAge_.isValid() || installedAge_.hasExpired(kStaleMs)) {
        installedDirty_ = true;
    }
    scheduleCheck(kSwitchDelayMs);
}

void RequirementsInspector::packagesChanged() {
    installedDirty_ = true;
    if (editor_ != nullptr) {
        scheduleCheck(0);
    }
}

void RequirementsInspector::clearCurrent() {
    for (const QMetaObject::Connection& connection : std::as_const(editorConnections_)) {
        disconnect(connection);
    }
    editorConnections_.clear();
    editor_.clear();
    delay_->stop();
    ++generation_;
    problems_.clear();
    updateBanner();
}

void RequirementsInspector::scheduleCheck(int delayMs) {
    delay_->start(delayMs);
}

void RequirementsInspector::runCheck() {
    CodeEditor* editor = editor_;
    const RequirementsKind kind = editor != nullptr ? requirementsKindForPath(editor->filePath()) : RequirementsKind::None;
    if (kind == RequirementsKind::None || editor->isLoading() || editor->isLargeFile()) {
        problems_.clear();
        updateBanner();
        return;
    }
    const QString python = hooks_.interpreter();
    if (!isUsablePython(python)) {
        // 沒有直譯器就無從比對；PyCharm 另有設定直譯器的提示 / Nothing can be compared without an interpreter; the
        // interpreter prompt is a separate feature.
        applyResult({editor->filePath(), editor->textRevision(), {}});
        return;
    }
    if (installedDirty_ || python != installedPython_) {
        queryInstalled(python);
        return;
    }
    if (!installed_) {
        applyResult({editor->filePath(), editor->textRevision(), {}});
        return;
    }
    startAnalysis(editor, kind);
}

void RequirementsInspector::startAnalysis(CodeEditor* editor, RequirementsKind kind) {
    AnalysisInput input{editor->filePath(), editor->currentText(), hooks_.projectRoot(), kind, *installed_,
                        ignoredFor(editor->filePath())};
    const int revision = editor->textRevision();
    const int generation = ++generation_;
    auto* watcher = new QFutureWatcher<QList<RequirementProblem>>(this);
    connect(watcher, &QFutureWatcherBase::finished, this, [this, watcher, generation, revision, path = input.path] {
        watcher->deleteLater();
        if (generation == generation_) {
            applyResult({path, revision, watcher->result()});
        }
    });
    watcher->setFuture(QtConcurrent::run([input = std::move(input)] { return analyse(input); }));
}

void RequirementsInspector::applyResult(const CheckResult& result) {
    CodeEditor* editor = editor_;
    // 檢查期間改過的文字已經排了下一次檢查 / Text edited during the check has already scheduled the next one.
    if (editor == nullptr || pathKey(editor->filePath()) != pathKey(result.path) || editor->textRevision() != result.revision) {
        return;
    }
    problems_ = result.problems;
    const QString key = pathKey(result.path);
    const QList<Diagnostic> mine = diagnosticsFor(result.problems);
    if (mine.isEmpty()) {
        diagnostics_.remove(key);
    } else {
        diagnostics_.insert(key, mine);
    }
    mergeDiagnostics(editor);
    updateBanner();
    emit checked();
}

void RequirementsInspector::queryInstalled(const QString& python) {
    if (querying_) {
        // 進行中的查詢完成時會再檢查一次 / The running query checks again when it finishes.
        return;
    }
    // 啟動失敗時回呼可能在 runQuery 裡就執行，所以先立旗標 / A failed start may run the callback inside runQuery, so
    // the flag is set first.
    querying_ = true;
    runQuery(installedPackagesCommand(python, false), [this, python](std::optional<InstalledPackages> installed) {
        querying_ = false;
        installed_ = std::move(installed);
        installedPython_ = python;
        installedDirty_ = false;
        installedAge_.start();
        runCheck();
    });
}

void RequirementsInspector::runQuery(const QStringList& command, std::function<void(std::optional<InstalledPackages>)> done) {
    auto* process = new QProcess(this);
    processes_.append(process);
    const QString root = hooks_.projectRoot();
    if (!root.isEmpty()) {
        process->setWorkingDirectory(root);
    }
    process->setStandardInputFile(QProcess::nullDevice());
    process->setStandardErrorFile(QProcess::nullDevice());
    const auto output = std::make_shared<QByteArray>();
    const auto finished = std::make_shared<bool>(false);
    const auto finish = [this, process, output, finished, done = std::move(done)](bool ok) {
        if (std::exchange(*finished, true)) {
            return;
        }
        processes_.removeAll(process);
        process->disconnect(this);
        process->deleteLater();
        done(ok ? parseInstalledPackages(*output) : std::nullopt);
    };
    connect(process, &QProcess::readyReadStandardOutput, this, [process, output] {
        output->append(process->readAllStandardOutput());
        if (output->size() > kMaxQueryOutput) {
            process->kill();
        }
    });
    connect(process, &QProcess::finished, this, [process, output, finish](int exitCode, QProcess::ExitStatus status) {
        output->append(process->readAllStandardOutput());
        finish(status == QProcess::NormalExit && exitCode == 0);
    });
    connect(process, &QProcess::errorOccurred, this, [finish](QProcess::ProcessError error) {
        // 啟動失敗不會有 finished / A failed start never emits finished.
        if (error == QProcess::FailedToStart) {
            finish(false);
        }
    });
    auto* timeout = new QTimer(process);
    timeout->setSingleShot(true);
    connect(timeout, &QTimer::timeout, process, &QProcess::kill);
    timeout->start(kQueryTimeoutMs);
    process->start(command.first(), command.mid(1));
}

QList<Diagnostic> RequirementsInspector::diagnosticsFor(const QList<RequirementProblem>& problems) const {
    QList<Diagnostic> diagnostics;
    for (const RequirementProblem& problem : problems) {
        const Requirement& requirement = problem.requirement;
        // -r 引入的需求不在這個檔案裡，只列在橫幅 / A requirement pulled in by -r is not in this file; only the
        // banner lists it.
        if (requirement.line < 0) {
            continue;
        }
        Diagnostic diagnostic;
        diagnostic.range = {{requirement.line, requirement.column}, {requirement.line, requirement.column + requirement.length}};
        diagnostic.severity = DiagnosticSeverity::Warning;
        diagnostic.source = QString::fromLatin1(kDiagnosticSource);
        diagnostic.message = problem.installed.isEmpty()
                                 ? tr("Package '%1' is not installed").arg(requirement.name)
                                 : tr("Package '%1': version %2 is installed, %3 is required")
                                       .arg(requirement.name, problem.installed, requirement.specifier);
        diagnostics.append(diagnostic);
    }
    return diagnostics;
}

void RequirementsInspector::mergeDiagnostics(CodeEditor* editor) {
    const QList<Diagnostic> mine = diagnostics_.value(pathKey(editor->filePath()));
    const QString source = QString::fromLatin1(kDiagnosticSource);
    QList<CodeEditor*> views = editor->secondaryViews();
    views.prepend(editor);
    for (CodeEditor* view : std::as_const(views)) {
        // 保留其他來源（語言伺服器、ruff）的診斷，只換掉這裡的 / Keep other sources' diagnostics (language servers,
        // ruff) and replace only these.
        QList<Diagnostic> merged;
        for (const Diagnostic& diagnostic : view->diagnostics()) {
            if (diagnostic.source != source) {
                merged.append(diagnostic);
            }
        }
        if (merged.size() != view->diagnostics().size() || !mine.isEmpty()) {
            view->setDiagnostics(merged + mine);
        }
    }
}

void RequirementsInspector::updateBanner() {
    if (install_ != nullptr && editor_ != nullptr) {
        message_->setText(tr("Installing package requirements…"));
        links_->clear();
        banner_->show();
        return;
    }
    QStringList names;
    for (const RequirementProblem& problem : std::as_const(problems_)) {
        const QString quoted = u'\'' + problem.requirement.name + u'\'';
        if (!names.contains(quoted)) {
            names.append(quoted);
        }
    }
    banner_->setVisible(!names.isEmpty());
    if (names.isEmpty()) {
        return;
    }
    QString list = QStringList(names.mid(0, kMaxBannerNames)).join(QStringLiteral(", "));
    if (names.size() > kMaxBannerNames) {
        list += QStringLiteral(", …");
    }
    message_->setText(names.size() == 1 ? tr("Package requirement %1 is not satisfied").arg(list)
                                        : tr("Package requirements %1 are not satisfied").arg(list));
    links_->setText(QStringLiteral("<a href=\"install\">%1</a>&nbsp;&nbsp;&nbsp;<a href=\"ignore\">%2</a>")
                        .arg(tr("Install requirements").toHtmlEscaped(), tr("Ignore requirements").toHtmlEscaped()));
}

QString RequirementsInspector::settingsRoot(const QString& path) const {
    const QString root = hooks_.projectRoot();
    return root.isEmpty() ? QFileInfo(path).absolutePath() : root;
}

QSet<QString> RequirementsInspector::ignoredFor(const QString& path) {
    const QString root = settingsRoot(path);
    if (root != ignoredRoot_) {
        const QStringList saved = openSettings()->value(projectKey(root, QString::fromLatin1(kIgnoredKey))).toStringList();
        ignored_ = QSet<QString>(saved.cbegin(), saved.cend());
        ignoredRoot_ = root;
    }
    return ignored_;
}

void RequirementsInspector::ignoreProblems() {
    if (editor_ == nullptr || problems_.isEmpty()) {
        return;
    }
    // 像 PyCharm 的 Ignore requirements：記在專案設定裡，之後不再提醒這些套件
    // Like PyCharm's Ignore requirements: stored in the project settings, so these packages are not reported again.
    const QString path = editor_->filePath();
    ignoredFor(path);
    for (const RequirementProblem& problem : std::as_const(problems_)) {
        ignored_.insert(problem.requirement.key);
    }
    QStringList saved(ignored_.cbegin(), ignored_.cend());
    saved.sort();
    openSettings()->setValue(projectKey(settingsRoot(path), QString::fromLatin1(kIgnoredKey)), saved);
    problems_.clear();
    updateBanner();
    scheduleCheck(0);
}

void RequirementsInspector::installProblems() {
    const QString python = hooks_.interpreter();
    if (install_ != nullptr || problems_.isEmpty() || !isUsablePython(python)) {
        return;
    }
    // 只裝不滿足的那些，條件照檔案寫的明確列出（像 PyCharm）；參數清單，不經命令殼
    // Install only the unsatisfied ones, with their specifiers spelled out as in PyCharm; an argument list, no shell.
    QStringList specs;
    QSet<QString> keys;
    for (const RequirementProblem& problem : std::as_const(problems_)) {
        if (!keys.contains(problem.requirement.key)) {
            keys.insert(problem.requirement.key);
            specs.append(problem.requirement.installSpec());
        }
    }
    message_->setText(tr("Installing package requirements…"));
    links_->clear();
    auto* watcher = new QFutureWatcher<QStringList>(this);
    connect(watcher, &QFutureWatcherBase::finished, this, [this, watcher] {
        watcher->deleteLater();
        startInstall(watcher->result());
    });
    watcher->setFuture(QtConcurrent::run([python, specs] {
        // 找 pip 與 uv 要讀磁碟與 PATH，放在工作執行緒 / Looking for pip and uv reads the disk and PATH, so it runs on a worker.
        return preferredPackageCommand(python, QStringList{QStringLiteral("install")} + specs, interpreterHasPip(python),
                                       QStandardPaths::findExecutable(QStringLiteral("uv")));
    }));
}

void RequirementsInspector::startInstall(const QStringList& command) {
    if (command.isEmpty() || install_ != nullptr) {
        updateBanner();
        return;
    }
    auto* process = new QProcess(this);
    install_ = process;
    process->setProcessChannelMode(QProcess::MergedChannels);
    process->setStandardInputFile(QProcess::nullDevice());
    const QString root = hooks_.projectRoot();
    if (!root.isEmpty()) {
        process->setWorkingDirectory(root);
    }
    installTask_ = BackgroundTasks::instance().start(process, tr("Install requirements"), [process] { process->kill(); });
    connect(process, &QProcess::readyReadStandardOutput, this, [this, process] {
        const QString text = QString::fromUtf8(process->readAllStandardOutput()).trimmed();
        if (!text.isEmpty()) {
            hooks_.log(text);
        }
    });
    connect(process, &QProcess::finished, this,
            [this](int exitCode, QProcess::ExitStatus status) { finishInstall(status == QProcess::NormalExit && exitCode == 0); });
    connect(process, &QProcess::errorOccurred, this, [this, process](QProcess::ProcessError error) {
        if (error == QProcess::FailedToStart && install_ == process) {
            hooks_.log(tr("Could not start: %1").arg(process->errorString()));
            finishInstall(false);
        }
    });
    hooks_.log(tr("Installing requirements: %1").arg(command.join(u' ')));
    updateBanner();
    process->start(command.first(), command.mid(1));
}

void RequirementsInspector::finishInstall(bool success) {
    QProcess* process = install_;
    if (process == nullptr) {
        return;
    }
    install_.clear();
    BackgroundTasks::instance().finish(installTask_);
    installTask_ = 0;
    process->disconnect(this);
    process->deleteLater();
    hooks_.status(success ? tr("Package requirements installed")
                          : tr("Installing package requirements failed. See the Log panel for details."));
    updateBanner();
    packagesChanged();
}

void RequirementsInspector::syncRequirements(QWidget* dialogParent) {
    const QString root = hooks_.projectRoot();
    const QString python = hooks_.interpreter();
    if (root.isEmpty() || !isUsablePython(python)) {
        hooks_.status(root.isEmpty() ? tr("Sync Python Requirements needs an open project.")
                                     : tr("No Python interpreter is configured for this project."));
        return;
    }
    if (syncing_) {
        return;
    }
    const std::unique_ptr<QSettings> settings = openSettings();
    QString path = settings->value(projectKey(root, QString::fromLatin1(kSyncPathKey))).toString();
    CodeEditor* current = hooks_.currentEditor();
    if (path.isEmpty() && current != nullptr && requirementsKindForPath(current->filePath()) == RequirementsKind::Text) {
        path = current->filePath();
    }
    SyncOptions options;
    const int policy = settings->value(projectKey(root, QString::fromLatin1(kSyncPolicyKey)), 0).toInt();
    options.policy = policy >= 0 && policy <= static_cast<int>(VersionPolicy::None) ? static_cast<VersionPolicy>(policy)
                                                                                    : VersionPolicy::Exact;
    options.removeUnused = settings->value(projectKey(root, QString::fromLatin1(kSyncRemoveKey)), false).toBool();
    options.keepExisting = settings->value(projectKey(root, QString::fromLatin1(kSyncKeepKey)), true).toBool();
    SyncRequirementsDialog dialog(path.isEmpty() ? QDir(root).filePath(QStringLiteral("requirements.txt")) : path, options,
                                  dialogParent);
    if (dialog.exec() != QDialog::Accepted) {
        return;
    }
    path = QDir::cleanPath(QDir(root).absoluteFilePath(dialog.path()));
    const QString relative = QDir(root).relativeFilePath(path);
    if (relative.startsWith(QLatin1String("..")) || QDir::isAbsolutePath(relative)) {
        QMessageBox::warning(dialogParent, tr("Sync Python Requirements"), tr("The requirements file must be inside the project."));
        return;
    }
    options = dialog.options();
    settings->setValue(projectKey(root, QString::fromLatin1(kSyncPathKey)), path);
    settings->setValue(projectKey(root, QString::fromLatin1(kSyncPolicyKey)), static_cast<int>(options.policy));
    settings->setValue(projectKey(root, QString::fromLatin1(kSyncRemoveKey)), options.removeUnused);
    settings->setValue(projectKey(root, QString::fromLatin1(kSyncKeepKey)), options.keepExisting);
    runSync(python, path, options);
}

void RequirementsInspector::runSync(const QString& python, const QString& path, const SyncOptions& options) {
    syncing_ = true;
    hooks_.status(tr("Syncing Python requirements…"));
    // 模組到套件的對照要從直譯器的 importlib.metadata 拿 / The module-to-distribution map comes from the
    // interpreter's importlib.metadata.
    runQuery(installedPackagesCommand(python, true), [this, path, options](std::optional<InstalledPackages> installed) {
        if (!installed) {
            syncing_ = false;
            hooks_.status(tr("Could not read the packages installed in the project interpreter."));
            return;
        }
        writeSync(*installed, path, options);
    });
}

void RequirementsInspector::writeSync(const InstalledPackages& installed, const QString& path, const SyncOptions& options) {
    SyncInput input{hooks_.projectRoot(), path, std::nullopt, installed, options, std::make_shared<std::atomic_bool>(false)};
    // 檔案已經開著就改編輯器裡的文字（可復原），不從底下覆寫 / A file already open is changed in its editor, where it
    // can be undone, instead of being overwritten underneath.
    const QPointer<CodeEditor> open = hooks_.editorForPath(path);
    if (open != nullptr) {
        input.openText = open->currentText();
    }
    auto* watcher = new QFutureWatcher<SyncOutput>(this);
    connect(watcher, &QFutureWatcherBase::finished, this, [this, watcher, open, path] {
        watcher->deleteLater();
        syncing_ = false;
        const SyncOutput output = watcher->result();
        if (output.cancelled) {
            return;
        }
        if (!output.error.isEmpty()) {
            hooks_.status(tr("Could not write %1: %2").arg(QFileInfo(path).fileName(), output.error));
            return;
        }
        if (open != nullptr && open->currentText() != output.text) {
            open->replaceDocumentText(output.text);
        }
        hooks_.openFile(path);
        hooks_.status(tr("%n requirement(s) synced to %1", nullptr, output.count).arg(QFileInfo(path).fileName()));
    });
    const auto cancel = input.cancel;
    BackgroundTasks::instance().watch(watcher, tr("Sync Python Requirements"), [cancel] { cancel->store(true); });
    watcher->setFuture(QtConcurrent::run([input = std::move(input)] { return composeSync(input); }));
}

}  // namespace je
