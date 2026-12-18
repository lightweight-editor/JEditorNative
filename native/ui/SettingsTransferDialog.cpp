#include "ui/SettingsTransferDialog.h"

#include "core/BackgroundTasks.h"
#include "core/Settings.h"
#include "core/SettingsRepository.h"
#include "ui/UiMetrics.h"

#include <QDialogButtonBox>
#include <QDir>
#include <QFile>
#include <QFileDialog>
#include <QFutureWatcher>
#include <QGuiApplication>
#include <QHeaderView>
#include <QLabel>
#include <QListWidget>
#include <QMessageBox>
#include <QPointer>
#include <QPushButton>
#include <QSaveFile>
#include <QTableWidget>
#include <QVBoxLayout>
#include <QtConcurrentRun>

#include <memory>
#include <optional>

namespace je {

namespace {

constexpr int kCategoryRole = Qt::UserRole + 1;
constexpr char kRepositoryKey[] = "settingsRepository/folder";
constexpr char kAutomaticKey[] = "settingsRepository/automatic";
constexpr char kSyncedKey[] = "settingsRepository/synced";
// 使用者保留目前程式設定後這台電腦設定的雜湊（見 decideSettingsSync）/ The hash of this computer's settings after the
// user kept the current programs (see decideSettingsSync).
constexpr char kKeptKey[] = "settingsRepository/kept";
constexpr int kConfirmWidth = 720;
constexpr int kConfirmHeight = 320;
enum ProgramColumn { kProgramKey, kProgramIncoming, kProgramCurrent, kProgramColumns };

// 一次只跑一個自動同步，包括等使用者回答程式確認的期間 / One automatic sync at a time, including while it waits
// for the user to answer the program confirmation.
bool syncRunning = false;

using SyncReport = std::function<void(const QString&)>;

QString repositoryFolder() {
    return openSettings()->value(kRepositoryKey).toString();
}

QString problemText(const SettingsRepositoryResult& result) {
    using Problem = SettingsRepositoryResult::Problem;
    switch (result.problem) {
    case Problem::None: return {};
    case Problem::NotRepository: return SettingsTransferDialog::tr("Choose the top folder of a cloned Git repository.");
    case Problem::WriteFailed: return SettingsTransferDialog::tr("The settings file could not be written: %1").arg(result.detail);
    case Problem::NoSettingsFile: return SettingsTransferDialog::tr("The repository has no jeditor-settings.json yet. Push settings first.");
    case Problem::InvalidSettings: return SettingsTransferDialog::tr("The repository's jeditor-settings.json is damaged or not a JEditor Native export.");
    case Problem::Git: return SettingsTransferDialog::tr("git failed: %1").arg(result.detail);
    }
    return {};
}

QString fileFilter() {
    return SettingsTransferDialog::tr("JEditor Native settings (*.json)");
}

bool writeExport(SettingsBundle bundle, const QString& configDirectory, const QString& target) {
    if (!collectSettingsFiles(bundle, configDirectory)) {
        return false;
    }
    const QByteArray data = encodeSettings(bundle);
    QSaveFile file(target);
    return data.size() <= kMaxSettingsExport && file.open(QIODevice::WriteOnly) && file.write(data) == data.size()
           && file.commit();
}

std::optional<SettingsBundle> readExport(const QString& source) {
    QFile file(source);
    if (file.size() > kMaxSettingsExport || !file.open(QIODevice::ReadOnly)) {
        return {};
    }
    const QByteArray data = file.read(kMaxSettingsExport + 1);
    return file.error() == QFile::NoError ? decodeSettings(data) : std::nullopt;
}

// 在工作執行緒跑 work，完成時若 parent 還在就呼叫 done / Run work on a worker and call done if parent still exists.
template <typename Result, typename Work, typename Done>
void runInBackground(QWidget* parent, const QString& title, Work work, Done done) {
    auto* watcher = new QFutureWatcher<Result>(parent);
    // 這些工作只讀寫幾個小檔案，不提供取消 / These jobs touch a few small files, so they offer no cancellation.
    BackgroundTasks::instance().watch(watcher, title, [] {});
    QObject::connect(watcher, &QFutureWatcherBase::finished, parent, [watcher, done = std::move(done)]() mutable {
        watcher->deleteLater();
        done(watcher->future().takeResult());
    });
    watcher->setFuture(QtConcurrent::run(std::move(work)));
}

void applyImport(QWidget* parent, const SettingsBundle& bundle, const QList<SettingsCategory>& chosen, const QStringList& kept,
                 std::function<void()> applied) {
    runInBackground<bool>(
        parent, SettingsTransferDialog::tr("Importing settings…"),
        [bundle, chosen, folder = configDirectory()] { return writeSettingsFiles(bundle, chosen, folder); },
        [parent, bundle, chosen, kept, applied = std::move(applied)](bool written) {
            if (!written) {
                QMessageBox::warning(parent, SettingsTransferDialog::tr("Import Settings"),
                                     SettingsTransferDialog::tr("The live templates or color schemes could not be written. "
                                                                "No setting was changed."));
                return;
            }
            applySettingsValues(bundle, chosen, *openSettings(), kept);
            if (applied) {
                applied();
            }
            QMessageBox::information(parent, SettingsTransferDialog::tr("Import Settings"),
                                     SettingsTransferDialog::tr("Settings imported. Restart JEditor Native to apply "
                                                                "every change, including imported color schemes."));
        });
}

// 選類別、確認會改變的程式設定，再套用 / Choose the categories, confirm the program settings that change, then apply.
void chooseAndApply(QWidget* parent, const QString& title, const SettingsBundle& bundle, std::function<void()> applied) {
    SettingsTransferDialog dialog(title, SettingsTransferDialog::tr("Each chosen category replaces the current settings of that category."),
                                  bundle.categories, parent);
    if (dialog.exec() != QDialog::Accepted) {
        return;
    }
    const QList<SettingsCategory> chosen = dialog.chosen();
    const QStringList kept =
        SettingsTransferDialog::confirmPrograms(parent, executableSettingChanges(bundle, chosen, *openSettings()));
    applyImport(parent, bundle, chosen, kept, std::move(applied));
}

QTableWidget* programTable(QWidget* parent, const QList<ExecutableSettingChange>& changes) {
    auto* table = new QTableWidget(static_cast<int>(changes.size()), kProgramColumns, parent);
    table->setHorizontalHeaderLabels({SettingsTransferDialog::tr("Setting"), SettingsTransferDialog::tr("New program"),
                                      SettingsTransferDialog::tr("Current program")});
    table->setEditTriggers(QAbstractItemView::NoEditTriggers);
    table->setSelectionBehavior(QAbstractItemView::SelectRows);
    table->setWordWrap(true);
    table->verticalHeader()->hide();
    table->horizontalHeader()->setSectionResizeMode(QHeaderView::Stretch);
    table->horizontalHeader()->setSectionResizeMode(kProgramKey, QHeaderView::ResizeToContents);
    for (int row = 0; row < table->rowCount(); ++row) {
        const ExecutableSettingChange& change = changes.at(row);
        const QString current = change.current.isEmpty() ? SettingsTransferDialog::tr("(default)") : change.current;
        const QStringList cells{change.key, change.incoming, current};
        for (int column = kProgramKey; column < kProgramColumns; ++column) {
            auto* item = new QTableWidgetItem(cells.at(column));
            item->setToolTip(cells.at(column));
            table->setItem(row, column, item);
        }
    }
    table->resizeRowsToContents();
    return table;
}

QList<ExecutableSettingChange> programChanges(const SettingsBundle& bundle) {
    return executableSettingChanges(bundle, allSettingsCategories(), *openSettings());
}

// 記下同步結果並結束這次同步；kept 為 nullopt 時不動原本的 kept 雜湊，空的表示清掉
// Record the sync and end it. A nullopt kept leaves the stored kept hash alone; an empty one clears it.
void finishSync(const QByteArray& synced, const std::optional<QByteArray>& kept) {
    const auto settings = openSettings();
    if (!synced.isEmpty()) {
        settings->setValue(kSyncedKey, synced);
    }
    if (kept && kept->isEmpty()) {
        settings->remove(kKeptKey);
    } else if (kept) {
        settings->setValue(kKeptKey, *kept);
    }
    syncRunning = false;
}

void applyRemote(QWidget* parent, const SettingsSyncResult& result, const QStringList& kept, SyncReport report,
                 std::function<void()> applied) {
    applySettingsValues(*result.repository.bundle, allSettingsCategories(), *openSettings(), kept);
    if (applied) {
        applied();
    }
    if (kept.isEmpty()) {
        finishSync(result.synced, QByteArray());
        report(SettingsTransferDialog::tr("Settings updated from the repository."));
        return;
    }
    // 記下保留目前程式後的雜湊，下次同步才不會把差異推回倉庫或再問一次
    // Record the hash after keeping the current programs, so the next sync neither pushes the difference back nor asks again.
    runInBackground<QByteArray>(
        parent, SettingsTransferDialog::tr("Synchronizing settings…"),
        [bundle = collectSettings(*openSettings(), allSettingsCategories()), config = configDirectory()]() mutable {
            return collectSettingsFiles(bundle, config) ? settingsHash(encodeSettings(bundle)) : QByteArray();
        },
        [synced = result.synced, report = std::move(report)](const QByteArray& hash) {
            finishSync(synced, hash);
            report(SettingsTransferDialog::tr("Settings updated from the repository; the current programs were kept."));
        });
}

// 使用者在這個程式裡時才詢問：背景同步不在別的程式上跳出對話框，也不在沒人時默默套用
// Ask only while the user is in this application: a background sync never pops a dialog over another program, nor
// applies anything silently while nobody is there.
void whenUserPresent(QWidget* parent, std::function<void()> ask) {
    if (QGuiApplication::applicationState() == Qt::ApplicationActive) {
        ask();
        return;
    }
    auto connection = std::make_shared<QMetaObject::Connection>();
    *connection = QObject::connect(qGuiApp, &QGuiApplication::applicationStateChanged, parent,
                                   [connection, ask = std::move(ask)](Qt::ApplicationState state) {
                                       if (state != Qt::ApplicationActive) {
                                           return;
                                       }
                                       const auto run = ask;
                                       QObject::disconnect(*connection);
                                       run();
                                   });
}

// 倉庫帶來新的程式設定時先問；其餘設定照常套用 / Ask first when the repository brings new program settings; the
// other settings are applied as usual.
void applyRemoteWhenConfirmed(QWidget* parent, const SettingsSyncResult& result, SyncReport report,
                              std::function<void()> applied) {
    if (programChanges(*result.repository.bundle).isEmpty()) {
        applyRemote(parent, result, {}, std::move(report), std::move(applied));
        return;
    }
    whenUserPresent(parent, [parent, result, report = std::move(report), applied = std::move(applied)] {
        // 等待期間設定可能變了，問之前重新比較 / The settings may have changed while waiting, so compare again.
        const QStringList kept = SettingsTransferDialog::confirmPrograms(parent, programChanges(*result.repository.bundle));
        applyRemote(parent, result, kept, report, applied);
    });
}

void finishAutomaticSync(QWidget* parent, const SettingsSyncResult& result, SyncReport report,
                         std::function<void()> applied) {
    using Problem = SettingsRepositoryResult::Problem;
    if (result.repository.problem != Problem::None && result.repository.problem != Problem::NoSettingsFile) {
        syncRunning = false;
        report(problemText(result.repository));
        return;
    }
    switch (result.action) {
    case SettingsSyncAction::ApplyRemote:
        applyRemoteWhenConfirmed(parent, result, std::move(report), std::move(applied));
        return;
    case SettingsSyncAction::None:
        finishSync(result.synced, std::nullopt);
        return;
    case SettingsSyncAction::KeepLocal:
        finishSync(result.synced, QByteArray());
        report(SettingsTransferDialog::tr("Settings changed here and in the repository; this computer's settings were kept and pushed."));
        return;
    case SettingsSyncAction::Push:
        finishSync(result.synced, QByteArray());
        report(SettingsTransferDialog::tr("Settings pushed to the repository."));
        return;
    }
}

}  // namespace

SettingsTransferDialog::SettingsTransferDialog(const QString& title, const QString& note,
                                               const QList<SettingsCategory>& available, QWidget* parent)
    : QDialog(parent), list_(new QListWidget(this)), available_(available) {
    setWindowTitle(title);
    auto* layout = new QVBoxLayout(this);
    auto* label = new QLabel(note, this);
    label->setWordWrap(true);
    layout->addWidget(label);
    for (const auto category : available) {
        auto* item = new QListWidgetItem(categoryTitle(category), list_);
        item->setFlags(Qt::ItemIsEnabled | Qt::ItemIsUserCheckable);
        item->setCheckState(Qt::Checked);
        item->setData(kCategoryRole, static_cast<int>(category));
    }
    layout->addWidget(list_);
    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, this);
    layout->addWidget(buttons);
    connect(buttons, &QDialogButtonBox::accepted, this, &QDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
    connect(list_, &QListWidget::itemChanged, this,
            [this, ok = buttons->button(QDialogButtonBox::Ok)] { ok->setEnabled(!chosen().isEmpty()); });
}

QList<SettingsCategory> SettingsTransferDialog::chosen() const {
    QList<SettingsCategory> categories;
    for (int i = 0; i < list_->count(); ++i) {
        if (list_->item(i)->checkState() == Qt::Checked) {
            categories.append(static_cast<SettingsCategory>(list_->item(i)->data(kCategoryRole).toInt()));
        }
    }
    return categories;
}

QString SettingsTransferDialog::categoryTitle(SettingsCategory category) {
    switch (category) {
    case SettingsCategory::Appearance: return tr("Appearance and fonts");
    case SettingsCategory::Editor: return tr("Editor and code style");
    case SettingsCategory::Keymap: return tr("Keymap");
    case SettingsCategory::Languages: return tr("Language servers and linters");
    case SettingsCategory::Tools: return tr("Terminal, version control and debugger");
    case SettingsCategory::Plugins: return tr("Disabled plugins");
    case SettingsCategory::LiveTemplates: return tr("Live templates");
    case SettingsCategory::ColorSchemes: return tr("Color schemes");
    }
    return {};
}

QStringList SettingsTransferDialog::confirmPrograms(QWidget* parent, const QList<ExecutableSettingChange>& changes) {
    QStringList keys;
    for (const auto& change : changes) {
        keys.append(change.key);
    }
    if (keys.isEmpty()) {
        return keys;
    }
    QDialog dialog(parent);
    dialog.setWindowTitle(tr("Confirm Programs"));
    dialog.setSizeGripEnabled(true);
    auto* layout = new QVBoxLayout(&dialog);
    auto* note = new QLabel(tr("These settings change programs that JEditor Native runs. Apply them only if you trust "
                               "where the settings came from. Keeping the current programs still applies every other "
                               "setting."),
                            &dialog);
    note->setWordWrap(true);
    layout->addWidget(note);
    layout->addWidget(programTable(&dialog, changes), 1);
    auto* buttons = new QDialogButtonBox(&dialog);
    QPushButton* keep = buttons->addButton(tr("Keep Current Programs"), QDialogButtonBox::RejectRole);
    QPushButton* apply = buttons->addButton(tr("Apply New Programs"), QDialogButtonBox::AcceptRole);
    // 預設按鈕是保留目前的程式，按 Enter 不會套用 / Keeping the current programs is the default, so Enter applies nothing.
    apply->setAutoDefault(false);
    keep->setDefault(true);
    keep->setFocus();
    layout->addWidget(buttons);
    connect(buttons, &QDialogButtonBox::accepted, &dialog, &QDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
    dialog.resize(scaled(kConfirmWidth), scaled(kConfirmHeight));
    return dialog.exec() == QDialog::Accepted ? QStringList() : keys;
}

void SettingsTransferDialog::exportSettings(QWidget* parent) {
    SettingsTransferDialog dialog(tr("Export Settings"),
                                  tr("Window layout, projects, interpreters, database connections and commit history "
                                     "are never exported."),
                                  allSettingsCategories(), parent);
    if (dialog.exec() != QDialog::Accepted) {
        return;
    }
    const QString target = QFileDialog::getSaveFileName(parent, tr("Export Settings"),
                                                        QDir::home().filePath(QStringLiteral("jeditor-settings.json")),
                                                        fileFilter());
    if (target.isEmpty()) {
        return;
    }
    runInBackground<bool>(
        parent, tr("Exporting settings…"),
        [bundle = collectSettings(*openSettings(), dialog.chosen()), folder = configDirectory(), target] {
            return writeExport(bundle, folder, target);
        },
        [parent, target](bool written) {
            if (written) {
                QMessageBox::information(parent, tr("Export Settings"),
                                         tr("Settings exported to %1.").arg(QDir::toNativeSeparators(target)));
            } else {
                QMessageBox::warning(parent, tr("Export Settings"),
                                     tr("The settings could not be exported. A user file may exceed 1 MiB, or the "
                                        "target may not be writable."));
            }
        });
}

void SettingsTransferDialog::importSettings(QWidget* parent, std::function<void()> applied) {
    const QString source = QFileDialog::getOpenFileName(parent, tr("Import Settings"), QDir::homePath(), fileFilter());
    if (source.isEmpty()) {
        return;
    }
    runInBackground<std::optional<SettingsBundle>>(
        parent, tr("Reading settings…"), [source] { return readExport(source); },
        [parent, applied = std::move(applied)](const std::optional<SettingsBundle>& bundle) mutable {
            if (!bundle || bundle->categories.isEmpty()) {
                QMessageBox::warning(parent, tr("Import Settings"),
                                     tr("The file is not a JEditor Native settings export, or it is damaged."));
                return;
            }
            chooseAndApply(parent, tr("Import Settings"), *bundle, std::move(applied));
        });
}

void SettingsTransferDialog::chooseRepository(QWidget* parent) {
    const QString folder = QFileDialog::getExistingDirectory(parent, tr("Settings Repository"), repositoryFolder());
    if (!folder.isEmpty()) {
        openSettings()->setValue(kRepositoryKey, QDir::cleanPath(folder));
    }
}

// 每次都匯出全部類別；倉庫只放一份檔案，git 會記下歷史 / Every push exports all categories into one file; git keeps the history.
void SettingsTransferDialog::pushRepository(QWidget* parent) {
    const QString folder = repositoryFolder();
    if (folder.isEmpty()) {
        chooseRepository(parent);
        return;
    }
    runInBackground<SettingsRepositoryResult>(
        parent, tr("Pushing settings…"),
        [bundle = collectSettings(*openSettings(), allSettingsCategories()), config = configDirectory(), folder,
         git = gitExecutable()]() mutable {
            if (!collectSettingsFiles(bundle, config)) {
                return SettingsRepositoryResult{SettingsRepositoryResult::Problem::WriteFailed, tr("A user file exceeds 1 MiB.")};
            }
            return pushSettingsRepository(git, folder, encodeSettings(bundle), std::make_shared<std::atomic_bool>(false));
        },
        [parent](const SettingsRepositoryResult& result) {
            if (result.problem != SettingsRepositoryResult::Problem::None) {
                QMessageBox::warning(parent, tr("Push Settings"), problemText(result));
            } else {
                QMessageBox::information(parent, tr("Push Settings"),
                                         result.committed ? tr("Settings committed and pushed.") : tr("Settings were already up to date."));
            }
        });
}

void SettingsTransferDialog::pullRepository(QWidget* parent, std::function<void()> applied) {
    const QString folder = repositoryFolder();
    if (folder.isEmpty()) {
        chooseRepository(parent);
        return;
    }
    runInBackground<SettingsRepositoryResult>(
        parent, tr("Pulling settings…"),
        [folder, git = gitExecutable()] { return pullSettingsRepository(git, folder, std::make_shared<std::atomic_bool>(false)); },
        [parent, applied = std::move(applied)](const SettingsRepositoryResult& result) mutable {
            if (!result.bundle) {
                QMessageBox::warning(parent, tr("Pull Settings"), problemText(result));
                return;
            }
            chooseAndApply(parent, tr("Pull Settings"), *result.bundle, std::move(applied));
        });
}

QString SettingsTransferDialog::repository() {
    return repositoryFolder();
}

bool SettingsTransferDialog::automaticSync() {
    return openSettings()->value(kAutomaticKey, false).toBool();
}

void SettingsTransferDialog::setAutomaticSync(bool enabled) {
    openSettings()->setValue(kAutomaticKey, enabled);
}

// 像 JetBrains 的 Settings Sync：拉取、比較、只改有變的那一邊；兩邊都改時保留這台電腦的並推送
// Like JetBrains Settings Sync: pull, compare and change only the side that is behind; when both changed, keep this
// computer's settings and push them.
void SettingsTransferDialog::syncAutomatically(QWidget* parent, std::function<void(const QString&)> report,
                                               std::function<void()> applied) {
    const QString folder = repositoryFolder();
    if (folder.isEmpty() || syncRunning) {
        return;
    }
    syncRunning = true;
    const auto settings = openSettings();
    runInBackground<SettingsSyncResult>(
        parent, tr("Synchronizing settings…"),
        [bundle = collectSettings(*settings, allSettingsCategories()), config = configDirectory(), folder, git = gitExecutable(),
         last = settings->value(kSyncedKey).toByteArray(), kept = settings->value(kKeptKey).toByteArray()]() mutable {
            SettingsSyncResult result;
            if (!collectSettingsFiles(bundle, config)) {
                result.repository = {SettingsRepositoryResult::Problem::WriteFailed, tr("A user file exceeds 1 MiB.")};
                return result;
            }
            result = syncSettingsRepository(git, folder, encodeSettings(bundle), last, std::make_shared<std::atomic_bool>(false), kept);
            if (result.action == SettingsSyncAction::ApplyRemote && !writeSettingsFiles(*result.repository.bundle, allSettingsCategories(), config)) {
                result.action = SettingsSyncAction::None;
                result.synced.clear();
                result.repository = {SettingsRepositoryResult::Problem::WriteFailed, tr("Live templates or color schemes")};
            }
            return result;
        },
        [parent, report = std::move(report), applied = std::move(applied)](const SettingsSyncResult& result) mutable {
            finishAutomaticSync(parent, result, std::move(report), std::move(applied));
        });
}

}  // namespace je
