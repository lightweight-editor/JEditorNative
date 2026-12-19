// MainWindow 的網頁框架執行設定：在背景偵測 Django、Flask 與 FastAPI，沒有設定時在 Run 選單建議它們，
// 以及 Tools › Run manage.py Task…（像 PyCharm Professional）。
// The web framework run configurations of MainWindow: Django, Flask and FastAPI are detected in the background
// and suggested in the Run selector while there is no configuration, plus Tools › Run manage.py Task… (as in
// PyCharm Professional).

#include "ui/MainWindow.h"

#include "core/FrameworkRun.h"
#include "core/Settings.h"
#include "ui/RunJobs.h"

#include <QAction>
#include <QInputDialog>
#include <QMenu>
#include <QStatusBar>

#include <algorithm>
#include <utility>

namespace je {

namespace {

constexpr int kStatusMessageMs = 5000;
// 每個專案最近用過的 manage.py 工作，排在補完清單最前面（PyCharm 也記得歷史）。
// Each project's recently used manage.py tasks, first in the completion list (PyCharm keeps a history too).
constexpr char kRecentTasksKey[] = "django/recentManageTasks";
constexpr qsizetype kRecentTaskLimit = 10;

bool hasName(const QList<RunConfig>& configs, const QString& name) {
    return std::any_of(configs.cbegin(), configs.cend(), [&name](const RunConfig& config) { return config.name == name; });
}

}  // namespace

void MainWindow::addFrameworkActions(QMenu* tools) {
    // PyCharm 的 Tools › Run manage.py Task…（Ctrl+Alt+R），放在 Tools › Django 子選單，只有 Django 專案能用。
    // PyCharm's Tools › Run manage.py Task… (Ctrl+Alt+R), in a Tools › Django submenu, available in Django projects
    // only.
    QMenu* django = tools->addMenu(QStringLiteral("Django"));
    manageTaskAction_ = addAction(django, tr("Run manage.py Task…"), QKeySequence(Qt::CTRL | Qt::ALT | Qt::Key_R),
                                  [this] { runManageTask(); });
    manageTaskAction_->setEnabled(djangoRunConfig().has_value());
}

void MainWindow::detectRunFrameworks(std::function<void()> done) {
    if (projectRoot_.isEmpty()) {
        detectedRunConfigs_.clear();
        refreshRunSelector();
        return;
    }
    detectFrameworks(this, fileIndex_, projectRoot_, [this, root = projectRoot_, done = std::move(done)](FrameworkScan scan) {
        if (root != projectRoot_) {
            return;
        }
        detectedRunConfigs_ = std::move(scan.configs);
        refreshRunSelector();
        if (done) {
            done();
        }
    });
}

std::optional<RunConfig> MainWindow::djangoRunConfig() const {
    // 選取中的 Django 設定優先，其次是任何 Django 設定，最後才用偵測到的 manage.py。
    // The selected Django configuration first, then any Django configuration, and the detected manage.py last.
    if (projectRoot_.isEmpty()) {
        return std::nullopt;
    }
    const auto django = [](const RunConfig& config) { return config.kind == RunConfig::Kind::DjangoServer; };
    for (const RunConfig& config : runConfigs_) {
        if (django(config) && config.name == selectedRun_) {
            return config;
        }
    }
    for (const QList<RunConfig>* list : {&runConfigs_, &detectedRunConfigs_}) {
        const auto found = std::find_if(list->cbegin(), list->cend(), django);
        if (found != list->cend()) {
            return *found;
        }
    }
    return std::nullopt;
}

void MainWindow::addSuggestedRunConfig(int index) {
    if (index < 0 || index >= detectedRunConfigs_.size()) {
        refreshRunSelector();
        return;
    }
    RunConfig config = detectedRunConfigs_.at(index);
    const QString base = config.name;
    for (int suffix = 2; hasName(runConfigs_, config.name); ++suffix) {
        config.name = QStringLiteral("%1 (%2)").arg(base).arg(suffix);
    }
    runConfigs_.append(config);
    selectedRun_ = config.name;
    saveRunConfigs();
    refreshRunSelector();
}

void MainWindow::runManageTask() {
    const std::optional<RunConfig> django = djangoRunConfig();
    if (!django) {
        statusBar()->showMessage(tr("No Django manage.py was found in this project."), kStatusMessageMs);
        return;
    }
    const QString key = projectKey(projectRoot_, QLatin1StringView(kRecentTasksKey));
    QStringList recent = openSettings()->value(key).toStringList();
    QStringList items = recent;
    for (const QString& task : manageTaskSuggestions()) {
        if (!items.contains(task)) {
            items.append(task);
        }
    }
    // 可編輯的下拉清單會邊打邊補完；程式要的輸入在 Run 視窗下方的輸入列回答。
    // The editable list completes while typing; input the task asks for is answered in the Run window's input line.
    bool chosen = false;
    const QString task = QInputDialog::getItem(this, tr("Run manage.py Task"), tr("manage.py task and arguments:"), items, 0,
                                               true, &chosen)
                             .trimmed();
    if (!chosen || task.isEmpty()) {
        return;
    }
    recent.removeAll(task);
    recent.prepend(task);
    openSettings()->setValue(key, recent.mid(0, kRecentTaskLimit));
    runConfig(manageTaskConfig(*django, task));
}

}  // namespace je
