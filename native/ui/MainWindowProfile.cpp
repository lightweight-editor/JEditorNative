#include "ui/MainWindow.h"

#include "core/BackgroundTasks.h"
#include "core/ConsoleProcess.h"
#include "core/FileIndex.h"
#include "core/Settings.h"
#include "ui/ChartPanel.h"
#include "ui/CodeEditor.h"
#include "ui/ProfilePanel.h"
#include "ui/UiMetrics.h"
#include "ui/ToolWindows.h"

#include <QActionGroup>
#include <QDialog>
#include <QDialogButtonBox>
#include <QDir>
#include <QFileInfo>
#include <QFormLayout>
#include <QLabel>
#include <QMenu>
#include <QMessageBox>
#include <QPushButton>
#include <QSpinBox>
#include <QStatusBar>
#include <QTabWidget>
#include <QVBoxLayout>

#include <functional>
#include <memory>
#include <utility>

namespace je {

namespace {

constexpr int kStatusMs = 5000;
constexpr int kDefaultRuns = 3;
constexpr int kDialogWidth = 440;
constexpr auto kProfilerSetting = "profile/profiler";

ProfilerKind savedProfiler() {
    return profilerFromId(openSettings()->value(QLatin1StringView(kProfilerSetting)).toString());
}

void addProfilerMenu(QMenu* runMenu) {
    auto* menu = runMenu->addMenu(MainWindow::tr("Profile With"));
    menu->setObjectName("profilerChoice");
    auto* group = new QActionGroup(menu);
    for (const auto kind : kProfilerKinds) {
        auto* item = menu->addAction(profilerLabel(kind));
        item->setCheckable(true);
        item->setData(profilerId(kind));
        group->addAction(item);
    }
    // 設定可能被匯入或其他視窗改變，每次開啟選單都重新讀取。
    // Another window or a settings import may change the choice, so reread it whenever the menu opens.
    const auto sync = [group] {
        const auto current = profilerId(savedProfiler());
        for (auto* item : group->actions()) {
            item->setChecked(item->data().toString() == current);
        }
    };
    sync();
    QObject::connect(menu, &QMenu::aboutToShow, group, sync);
    QObject::connect(group, &QActionGroup::triggered, group, [](QAction* item) {
        openSettings()->setValue(QLatin1StringView(kProfilerSetting), item->data().toString());
    });
}

using ProfileStart = std::function<void(ProfilerKind)>;
using PackageInstall = std::function<void(std::function<void()>)>;

void offerProfilerInstall(MainWindow* window, FileIndex* index, const QString& python, ProfilerKind kind,
                          const ProfileStart& start, const PackageInstall& install) {
    const auto package = profilerPackage(kind);
    auto* box = new QMessageBox(QMessageBox::Question, MainWindow::tr("Profile"),
                                MainWindow::tr("%1 is not installed for\n%2\n\n"
                                               "Install it now, or profile with the built-in cProfile instead?")
                                    .arg(package, QDir::toNativeSeparators(python)),
                                QMessageBox::Cancel, window);
    box->setObjectName("profilerInstall");
    box->setTextFormat(Qt::PlainText);
    box->setAttribute(Qt::WA_DeleteOnClose);
    auto* accept = box->addButton(MainWindow::tr("Install %1").arg(package), QMessageBox::AcceptRole);
    auto* builtin = box->addButton(MainWindow::tr("Use cProfile"), QMessageBox::NoRole);
    box->setDefaultButton(accept);
    QObject::connect(index, &FileIndex::projectChanged, box, &QMessageBox::reject);
    QObject::connect(box, &QMessageBox::finished, window, [box, accept, builtin, kind, start, install] {
        if (box->clickedButton() == accept) {
            install([start, kind] { start(kind); });
        } else if (box->clickedButton() == builtin) {
            start(ProfilerKind::CProfile);
        }
    }, Qt::SingleShotConnection);
    box->open();
}

/// 在背景確認專案直譯器能匯入所選的分析器；缺少時詢問是否安裝。
/// Check in the background that the project interpreter can import the profiler, and offer to install it.
void checkProfiler(MainWindow* window, FileIndex* index, const RunCommand& command, ProfilerKind kind,
                   const ProfileStart& start, const PackageInstall& install) {
    if (auto* pending = window->findChild<QMessageBox*>("profilerInstall")) {
        pending->raise();
        return;
    }
    const auto package = profilerPackage(kind);
    auto probe = command;
    // 移除 -c 加入的目前目錄，與分析腳本匯入分析器時看到的路徑一致。
    // Drop the current directory that -c adds, matching the path the runner imports the profiler from.
    probe.arguments = {QStringLiteral("-c"),
                       QStringLiteral("import sys; sys.path[:] = [p for p in sys.path if p]; import %1").arg(package)};
    auto* process = new ConsoleProcess(probe, window);
    const auto task = BackgroundTasks::instance().start(process, MainWindow::tr("Check %1 package").arg(package),
                                                        [process] { emit process->stop(); });
    auto stale = std::make_shared<bool>(false);
    QObject::connect(index, &FileIndex::projectChanged, process, [stale] { *stale = true; });
    QObject::connect(process, &ConsoleProcess::finished, window,
                     [=](int exitCode, bool crashed, const QString& error) {
        BackgroundTasks::instance().finish(task);
        process->deleteLater();
        if (*stale || crashed || !error.isEmpty()) {
            if (!error.isEmpty()) {
                window->statusBar()->showMessage(error, kStatusMs);
            }
        } else if (exitCode == 0) {
            start(kind);
        } else {
            offerProfilerInstall(window, index, command.program, kind, start, install);
        }
    });
}

ProfilePanel* profilePanel(MainWindow* window, ToolWindows* tools, FileIndex* index) {
    if (auto* existing = window->findChild<ProfilePanel*>()) {
        return existing;
    }
    auto* panel = new ProfilePanel(window);
    tools->addPanel(QStringLiteral("profiler"), panel, MainWindow::tr("Profiler"));
    QObject::connect(index, &FileIndex::projectChanged, panel, &ProfilePanel::clear);
    QObject::connect(panel, &ProfilePanel::sourceRequested, window, [window](const QString& path, int line) {
        window->openLocation(path, {line - 1, 0});
    });
    return panel;
}

void confirmBenchmark(MainWindow* parent, FileIndex* index, const RunConfig& config, std::function<void(int)> accepted) {
    auto* dialog = new QDialog(parent);
    dialog->setObjectName("benchmarkConfirmation");
    dialog->setWindowTitle(MainWindow::tr("Benchmark %1").arg(config.name));
    dialog->setAttribute(Qt::WA_DeleteOnClose);
    auto* layout = new QVBoxLayout(dialog);
    auto* warning = new QLabel(dialog);
    warning->setObjectName("benchmarkWarning");
    warning->setWordWrap(true);
    warning->setTextFormat(Qt::PlainText);
    warning->setMinimumWidth(scaled(kDialogWidth));
    layout->addWidget(warning);
    auto* counts = new QFormLayout;
    auto* runs = new QSpinBox(dialog);
    runs->setRange(kMinBenchmarkRuns, kMaxBenchmarkRuns);
    runs->setValue(kDefaultRuns);
    counts->addRow(MainWindow::tr("Runs"), runs);
    layout->addLayout(counts);
    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Cancel, dialog);
    auto* start = buttons->addButton(QString(), QDialogButtonBox::AcceptRole);
    start->setObjectName("runBenchmark");
    start->setAutoDefault(false);
    buttons->button(QDialogButtonBox::Cancel)->setDefault(true);
    layout->addWidget(buttons);
    const auto update = [warning, start, target = config.target.isEmpty() ? config.name : config.target](int count) {
        warning->setText(MainWindow::tr("This will run %1 %2 times in separate Python processes. "
                                         "File changes and other side effects repeat on every run.\n\n"
                                         "Timing includes interpreter startup through process exit, without profiling.")
                             .arg(target, QString::number(count)));
        start->setText(MainWindow::tr("Run %1 times").arg(count));
    };
    update(runs->value());
    QObject::connect(runs, &QSpinBox::valueChanged, dialog, update);
    QObject::connect(buttons, &QDialogButtonBox::accepted, dialog, &QDialog::accept);
    QObject::connect(buttons, &QDialogButtonBox::rejected, dialog, &QDialog::reject);
    QObject::connect(index, &FileIndex::projectChanged, dialog, &QDialog::reject);
    QObject::connect(dialog, &QDialog::accepted, parent, [runs, accepted = std::move(accepted)] {
        accepted(runs->value());
    }, Qt::SingleShotConnection);
    dialog->open();
}

bool chartEditor(ChartPanel* panel, CodeEditor* editor, bool allowAnyFile) {
    if (!editor || editor->isLoading()) {
        return false;
    }
    const auto cursor = editor->textCursor();
    const auto suffix = QFileInfo(editor->filePath()).suffix().toLower();
    if (cursor.hasSelection()) {
        // 純文字鏡像可共用，避免在主執行緒逐段複製選取範圍。
        // Share the mirror snapshot. The worker slices the selection without traversing GUI text blocks.
        panel->loadText(MainWindow::tr("Selection in %1").arg(editor->displayName()), editor->currentText(),
                        cursor.selectionStart(), cursor.selectionEnd() - cursor.selectionStart());
    } else if (allowAnyFile || suffix == "csv" || suffix == "tsv") {
        if (editor->isPaged()) {
            panel->loadFile(editor->filePath());
        } else {
            panel->loadText(editor->displayName(), editor->currentText());
        }
    } else {
        return false;
    }
    return true;
}

}  // namespace

void MainWindow::addPerformanceActions(QMenu* runMenu, QMenu* tools) {
    QAction* charts = addAction(tools, tr("Charts"), {}, [this] {
        auto* panel = findChild<ChartPanel*>();
        if (!panel) {
            panel = new ChartPanel(bottomTabs_);
            toolWindows_->addPanel(QStringLiteral("charts"), panel, tr("Charts"));
            connect(fileIndex_, &FileIndex::projectChanged, panel, &ChartPanel::clear);
            connect(panel, &ChartPanel::editorRequested, this, [this, panel] {
                auto* source = currentEditor();
                if (!source && tabs_->currentWidget() == panel) {
                    for (auto* editor : editors()) {
                        if (!source || tabActivation_.value(editor) > tabActivation_.value(source)) {
                            source = editor;
                        }
                    }
                }
                if (!chartEditor(panel, source, true)) {
                    statusBar()->showMessage(tr("Select data in an editor or open a CSV or TSV file."), kStatusMs);
                }
            });
        }
        chartEditor(panel, currentEditor(), false);
        showBottomPanel(panel);
    });
    toolWindows_->link(QStringLiteral("charts"), charts);
    if (!runMenu) {
        return;
    }
    const auto start = [this](ProfileSession::Mode mode) {
        const auto config = selectedRunConfig();
        if (!config || config->kind == RunConfig::Kind::Shell) {
            statusBar()->showMessage(tr("Choose a Python run configuration or open a Python file."), kStatusMs);
            return;
        }
        if (auto* existing = findChild<ProfilePanel*>()) {
            const auto error = existing->capacityError();
            if (!error.isEmpty()) {
                showBottomPanel(existing);
                statusBar()->showMessage(error, kStatusMs);
                return;
            }
        }
        if (mode == ProfileSession::Mode::Profile) {
            measurePython(*config, 1);
        } else {
            confirmBenchmark(this, fileIndex_, *config, [this, config = *config](int runs) { measurePython(config, runs); });
        }
    };
    runMenu->addSeparator();
    addAction(runMenu, tr("Profile"), {}, [start] { start(ProfileSession::Mode::Profile); });
    addProfilerMenu(runMenu);
    addAction(runMenu, tr("Benchmark…"), {}, [start] { start(ProfileSession::Mode::Benchmark); });
    toolWindows_->link(QStringLiteral("profiler"),
                       addAction(runMenu, tr("Show Profiler"), {}, [this] { showBottomPanel(profilePanel(this, toolWindows_, fileIndex_)); }),
                       tr("Profiler"));
}

void MainWindow::measurePython(const RunConfig& config, int iterations) {
    // 只有明確確認過的次數才會進到這裡。等待存檔時不可重新選取組態或重開確認視窗。
    // Resume the confirmed configuration after asynchronous saves without reselecting a target.
    if (!saveAll([this, config, iterations] { measurePython(config, iterations); })) {
        return;
    }
    prepareCommand(config, [this, config, iterations](const RunCommand& command) {
        const auto mode = iterations == 1 ? ProfileSession::Mode::Profile : ProfileSession::Mode::Benchmark;
        // 安裝分析器期間可能換了專案，那時不再啟動舊專案的量測。
        // The project may change while a profiler installs. Never start the old project's measurement then.
        const ProfileStart start = [this, config, command, iterations, mode, project = projectRoot_](ProfilerKind kind) {
            if (projectRoot_ != project) {
                return;
            }
            auto* panel = profilePanel(this, toolWindows_, fileIndex_);
            const auto root = projectRoot_.isEmpty() ? command.workingDirectory : projectRoot_;
            if (!panel->run(config, command, root, mode, iterations, kind)) {
                statusBar()->showMessage(panel->capacityError(), kStatusMs);
            }
            showBottomPanel(panel);
        };
        const auto profiler = savedProfiler();
        const auto package = profilerPackage(profiler);
        if (mode == ProfileSession::Mode::Benchmark || package.isEmpty()) {
            start(profiler);
            return;
        }
        const PackageInstall install = [this, python = command.program, package](const std::function<void()>& done) {
            installPythonPackage(python, package, done);
        };
        checkProfiler(this, fileIndex_, command, profiler, start, install);
    }, RunPlace::ThisComputer);
}

}  // namespace je
