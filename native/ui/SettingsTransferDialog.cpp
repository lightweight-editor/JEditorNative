#include "ui/SettingsTransferDialog.h"

#include "core/BackgroundTasks.h"
#include "core/Settings.h"
#include "core/SettingsRepository.h"

#include <QDialogButtonBox>
#include <QDir>
#include <QFile>
#include <QFileDialog>
#include <QFutureWatcher>
#include <QLabel>
#include <QListWidget>
#include <QMessageBox>
#include <QPointer>
#include <QPushButton>
#include <QSaveFile>
#include <QVBoxLayout>
#include <QtConcurrentRun>

#include <optional>

namespace je {

namespace {

constexpr int kCategoryRole = Qt::UserRole + 1;
constexpr char kRepositoryKey[] = "settingsRepository/folder";
constexpr char kAutomaticKey[] = "settingsRepository/automatic";
constexpr char kSyncedKey[] = "settingsRepository/synced";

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

void applyImport(QWidget* parent, const SettingsBundle& bundle, const QList<SettingsCategory>& chosen,
                 std::function<void()> applied) {
    runInBackground<bool>(
        parent, SettingsTransferDialog::tr("Importing settings…"),
        [bundle, chosen, folder = configDirectory()] { return writeSettingsFiles(bundle, chosen, folder); },
        [parent, bundle, chosen, applied = std::move(applied)](bool written) {
            if (!written) {
                QMessageBox::warning(parent, SettingsTransferDialog::tr("Import Settings"),
                                     SettingsTransferDialog::tr("The live templates or color schemes could not be written. "
                                                                "No setting was changed."));
                return;
            }
            applySettingsValues(bundle, chosen, *openSettings());
            if (applied) {
                applied();
            }
            QMessageBox::information(parent, SettingsTransferDialog::tr("Import Settings"),
                                     SettingsTransferDialog::tr("Settings imported. Restart JEditor Native to apply "
                                                                "every change, including imported color schemes."));
        });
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
            SettingsTransferDialog dialog(tr("Import Settings"),
                                          tr("Each chosen category replaces the current settings of that category."),
                                          bundle->categories, parent);
            if (dialog.exec() == QDialog::Accepted) {
                applyImport(parent, *bundle, dialog.chosen(), std::move(applied));
            }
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
            SettingsTransferDialog dialog(tr("Pull Settings"), tr("Each chosen category replaces the current settings of that category."),
                                          result.bundle->categories, parent);
            if (dialog.exec() == QDialog::Accepted) {
                applyImport(parent, *result.bundle, dialog.chosen(), std::move(applied));
            }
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
    static bool syncing = false;
    const QString folder = repositoryFolder();
    if (folder.isEmpty() || syncing) {
        return;
    }
    syncing = true;
    runInBackground<SettingsSyncResult>(
        parent, tr("Synchronizing settings…"),
        [bundle = collectSettings(*openSettings(), allSettingsCategories()), config = configDirectory(), folder, git = gitExecutable(),
         last = openSettings()->value(kSyncedKey).toByteArray()]() mutable {
            SettingsSyncResult result;
            if (!collectSettingsFiles(bundle, config)) {
                result.repository = {SettingsRepositoryResult::Problem::WriteFailed, tr("A user file exceeds 1 MiB.")};
                return result;
            }
            result = syncSettingsRepository(git, folder, encodeSettings(bundle), last, std::make_shared<std::atomic_bool>(false));
            if (result.action == SettingsSyncAction::ApplyRemote && !writeSettingsFiles(*result.repository.bundle, allSettingsCategories(), config)) {
                result.action = SettingsSyncAction::None;
                result.synced.clear();
                result.repository = {SettingsRepositoryResult::Problem::WriteFailed, tr("Live templates or color schemes")};
            }
            return result;
        },
        [report = std::move(report), applied = std::move(applied)](const SettingsSyncResult& result) {
            syncing = false;
            using Problem = SettingsRepositoryResult::Problem;
            if (result.repository.problem != Problem::None && result.repository.problem != Problem::NoSettingsFile) {
                report(problemText(result.repository));
                return;
            }
            if (result.action == SettingsSyncAction::ApplyRemote) {
                applySettingsValues(*result.repository.bundle, allSettingsCategories(), *openSettings());
                if (applied) {
                    applied();
                }
                report(tr("Settings updated from the repository."));
            } else if (result.action == SettingsSyncAction::KeepLocal) {
                report(tr("Settings changed here and in the repository; this computer's settings were kept and pushed."));
            } else if (result.action == SettingsSyncAction::Push) {
                report(tr("Settings pushed to the repository."));
            }
            if (!result.synced.isEmpty()) {
                openSettings()->setValue(kSyncedKey, result.synced);
            }
        });
}

}  // namespace je
