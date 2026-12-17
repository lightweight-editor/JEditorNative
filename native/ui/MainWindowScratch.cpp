#include "ui/MainWindow.h"

#include "core/BackgroundTasks.h"
#include "core/LanguageRegistry.h"
#include "core/ScratchFiles.h"
#include "core/Settings.h"
#include "ui/QuickOpenDialog.h"

#include <QDir>
#include <QFutureWatcher>
#include <QLineEdit>
#include <QLocale>
#include <QStatusBar>
#include <QtConcurrentRun>

namespace je {
namespace {

constexpr int kStatusMs = 5000;

QString scratchFolder() {
    return QDir(configDirectory()).filePath(QStringLiteral("scratches"));
}

QuickSource scratchItems(const QString& directory, const QList<ScratchEntry>& files) {
    return {static_cast<int>(files.size()), true, [files](int i, bool) -> std::optional<QString> {
        return files.at(i).name;
    }, [files, dir = QDir(directory)](int i) -> QuickItem {
        const auto& file = files.at(i);
        const auto date = QLocale().toString(file.modified, QLocale::ShortFormat);
        return {file.name, date, dir.filePath(file.name), true};
    }};
}

}  // namespace

void MainWindow::newScratchFile() {
    auto* dialog = new QuickOpenDialog(this, tr("New scratch file: choose a language"));
    QList<QuickItem> items;
    for (const LanguageDefinition& language : LanguageRegistry::instance().languages()) {
        if (!language.extensions.isEmpty()) {
            items.append({language.name, QStringLiteral(".") + language.extensions.first(), language.extensions.first()});
        }
    }
    items.append({tr("Text"), QStringLiteral(".txt"), QStringLiteral("txt")});
    dialog->setItems(std::move(items));
    connect(dialog, &QuickOpenDialog::chosen, this, [this](const QVariant& value) {
        const auto token = std::make_shared<std::atomic_bool>(false);
        auto* watcher = new QFutureWatcher<ScratchCreation>(this);
        connect(watcher, &QObject::destroyed, [token] { token->store(true); });
        BackgroundTasks::instance().watch(watcher, tr("Creating scratch file…"), [token] { token->store(true); });
        connect(watcher, &QFutureWatcherBase::finished, this, [this, token, watcher] {
            watcher->deleteLater();
            const auto result = watcher->future().takeResult();
            if (!token->load() && !result.path.isEmpty()) {
                openFile(result.path);
            } else if (!token->load() && !result.error.isEmpty()) {
                statusBar()->showMessage(result.error, kStatusMs);
            }
        });
        watcher->setFuture(QtConcurrent::run([folder = scratchFolder(), ext = value.toString(), token] {
            return createScratch(folder, ext, *token);
        }));
    });
    dialog->popup();
}

void MainWindow::listScratchFiles() {
    auto* dialog = new QuickOpenDialog(this, tr("Scratch files"));
    dialog->setKeepOrder(true);
    connect(dialog, &QuickOpenDialog::chosen, this, [this](const QVariant& value) { openFile(value.toString()); });
    const auto token = std::make_shared<std::atomic_bool>(false);
    const auto folder = scratchFolder();
    auto* watcher = new QFutureWatcher<ScratchListing>(dialog);
    connect(dialog, &QObject::destroyed, [token] { token->store(true); });
    BackgroundTasks::instance().watch(watcher, tr("Reading scratch files…"), [token] { token->store(true); });
    connect(watcher, &QFutureWatcherBase::finished, dialog, [dialog, folder, token, watcher] {
        watcher->deleteLater();
        if (!token->load()) {
            const auto result = watcher->future().takeResult();
            if (result.truncated) {
                auto* input = dialog->findChild<QLineEdit*>();
                input->setPlaceholderText(tr("Showing the %1 most recent scratch files.").arg(result.files.size()));
            }
            dialog->setSource(scratchItems(folder, result.files));
        } else {
            dialog->reject();
        }
    });
    watcher->setFuture(QtConcurrent::run([folder, token] { return recentScratches(folder, *token); }));
    dialog->popup();
}

}  // namespace je
