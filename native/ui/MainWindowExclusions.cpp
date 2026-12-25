// MainWindow 對大專案的建議：Git 忽略的大資料夾（下載的素材、轉換的結果）會拖慢搜尋與索引，問要不要排除。
// MainWindow's advice for large projects: big folders that Git ignores, such as downloaded assets and converted files, slow down
// searching and indexing, so it asks whether to exclude them.
#include "ui/MainWindow.h"

#include "core/Checkpoints.h"
#include "core/CrowdedFolders.h"
#include "core/FileIndex.h"
#include "core/Settings.h"
#include "ui/NotificationCenter.h"

#include <QFutureWatcher>
#include <QLocale>
#include <QStatusBar>
#include <QtConcurrentRun>

namespace je {

namespace {

// 比這更少的，搜尋與索引都感覺不到 / With fewer than this, neither searching nor indexing notices.
constexpr int kCrowded = 5000;
constexpr int kMessageMs = 10000;
constexpr char kGroup[] = QT_TRANSLATE_NOOP("je::NotificationCenter", "Project Folders");

}  // namespace

void MainWindow::createExclusionAdvice() {
    // 每個專案只問一次，在索引好了之後 / Asked once for each project, after it has been indexed.
    connect(fileIndex_, &FileIndex::ready, this, [this] {
        if (advisedProject_ != projectRoot_) {
            advisedProject_ = projectRoot_;
            const QStringList excluded = fileIndex_->layout().excluded();
            if (!excluded.isEmpty() && !ProjectLayout::isSaved(projectRoot_)) {
                // 說一聲，搜尋不到時才知道為什麼 / Said once, so that it is clear why a search finds nothing there.
                statusBar()->showMessage(tr("Folders excluded in PyCharm are excluded here too: %1").arg(excluded.join(QStringLiteral(", "))), kMessageMs);
            }
            adviseExclusions();
        }
    });
}

void MainWindow::adviseExclusions() {
    const QStringList files = fileIndex_->files();
    if (files.size() < kCrowded || openSettings()->value(projectKey(projectRoot_, settings_keys::kKeepsCrowded), false).toBool()) {
        return;
    }
    using Folders = QList<CrowdedFolder>;
    auto* watcher = new QFutureWatcher<Folders>(this);
    connect(watcher, &QFutureWatcherBase::finished, this, [this, watcher, root = projectRoot_] {
        watcher->deleteLater();
        if (root == projectRoot_) {
            offerExclusions(watcher->result());
        }
    });
    watcher->setFuture(QtConcurrent::run([files, git = checkpointContext(projectRoot_)] { return ignoredByGit(git, crowdedFolders(files, kCrowded)); }));
}

void MainWindow::offerExclusions(const QList<CrowdedFolder>& folders) {
    if (folders.isEmpty()) {
        return;
    }
    QStringList names;
    for (const CrowdedFolder& folder : folders) {
        names.append(tr("%1 (%2 files)").arg(folder.path, QLocale().toString(folder.files)));
    }
    Notification advice;
    advice.group = QLatin1StringView(kGroup);
    advice.title = tr("Exclude large folders?");
    advice.content = tr("Git ignores these folders, but searching and indexing go through them: %1. Excluded folders stay in the project tree.").arg(names.join(QStringLiteral(", ")));
    advice.sticky = true;
    advice.actions = {{tr("Exclude"), [this, root = projectRoot_, folders] {
                           ProjectLayout project = fileIndex_->layout();
                           if (root != projectRoot_) {
                               return;
                           }
                           for (const CrowdedFolder& folder : folders) {
                               project.mark(folder.path, FolderRole::Excluded);
                           }
                           setProjectLayout(project);
                       }},
                      {tr("Do Not Ask Again"), [root = projectRoot_] { openSettings()->setValue(projectKey(root, settings_keys::kKeepsCrowded), true); }}};
    NotificationCenter::post(this, advice);
}

}  // namespace je
