#include "ui/MainWindow.h"

#include "core/FileIndex.h"
#include "ui/ChartPanel.h"
#include "ui/CodeEditor.h"
#include "ui/ProfilePanel.h"
#include "ui/UiMetrics.h"

#include <QDialog>
#include <QDialogButtonBox>
#include <QFileInfo>
#include <QFormLayout>
#include <QLabel>
#include <QMenu>
#include <QPushButton>
#include <QSpinBox>
#include <QStatusBar>
#include <QTabWidget>
#include <QVBoxLayout>

#include <utility>

namespace je {

namespace {

constexpr int kStatusMs = 5000;
constexpr int kDefaultRuns = 3;
constexpr int kDialogWidth = 440;

ProfilePanel* profilePanel(MainWindow* window, QTabWidget* tools, FileIndex* index) {
    if (auto* existing = window->findChild<ProfilePanel*>()) {
        return existing;
    }
    auto* panel = new ProfilePanel(tools);
    tools->addTab(panel, MainWindow::tr("Profiler"));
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
    addAction(tools, tr("Charts"), {}, [this] {
        auto* panel = findChild<ChartPanel*>();
        if (!panel) {
            panel = new ChartPanel(bottomTabs_);
            bottomTabs_->addTab(panel, tr("Charts"));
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
    addAction(runMenu, tr("Benchmark…"), {}, [start] { start(ProfileSession::Mode::Benchmark); });
    addAction(runMenu, tr("Show Profiler"), {}, [this] { showBottomPanel(profilePanel(this, bottomTabs_, fileIndex_)); });
}

void MainWindow::measurePython(const RunConfig& config, int iterations) {
    // 只有明確確認過的次數才會進到這裡。等待存檔時不可重新選取組態或重開確認視窗。
    // Resume the confirmed configuration after asynchronous saves without reselecting a target.
    if (!saveAll([this, config, iterations] { measurePython(config, iterations); })) {
        return;
    }
    prepareCommand(config, [this, config, iterations](RunCommand command) {
        auto* panel = profilePanel(this, bottomTabs_, fileIndex_);
        const auto mode = iterations == 1 ? ProfileSession::Mode::Profile : ProfileSession::Mode::Benchmark;
        const auto root = projectRoot_.isEmpty() ? command.workingDirectory : projectRoot_;
        if (!panel->run(config, std::move(command), root, mode, iterations)) {
            statusBar()->showMessage(panel->capacityError(), kStatusMs);
        }
        showBottomPanel(panel);
    });
}

}  // namespace je
