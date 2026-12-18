// MainWindow 的本機整行補全：從專案的 Python 檔學出 n-gram 模型（工作執行緒），離線補完目前這一行。
// The local full-line completion part of MainWindow: learns an n-gram model from the project's Python files on a
// worker and completes the current line offline.

#include "ui/MainWindow.h"

#include "core/BackgroundTasks.h"
#include "core/FileIndex.h"
#include "core/LineModel.h"
#include "syntax/DocumentMirror.h"
#include "ui/CodeEditor.h"
#include "ui/LocalModelCompletion.h"

#include <QComboBox>
#include <QDialog>
#include <QDialogButtonBox>
#include <QDir>
#include <QFormLayout>
#include <QFutureWatcher>
#include <QLineEdit>
#include <QMessageBox>
#include <QStatusBar>
#include <QTextCursor>
#include <QtConcurrentRun>

#include <atomic>
#include <memory>

namespace je {

namespace {

constexpr int kStatusMs = 5000;
// 專案會變：模型用超過這麼久就在背景重學，這次先用舊的 / Projects change: past this age the model relearns in the
// background, and the old one serves meanwhile.
constexpr qint64 kModelLifetimeMs = 10 * 60 * 1000;
constexpr int kMaxTrainingFiles = 5000;

}  // namespace

void MainWindow::completeLineLocally() {
    CodeEditor* editor = currentEditor();
    if (!editor || editor->isReadOnly() || projectRoot_.isEmpty()) {
        return;
    }
    const bool current = lineModel_ && lineModelRoot_ == projectRoot_;
    if (!current || lineModelAge_.elapsed() > kModelLifetimeMs) {
        trainLineModel(current ? std::function<void()>() : [this] { completeLineLocally(); });
        if (!current) {
            return;
        }
    }
    QTextCursor cursor = editor->textCursor();
    if (cursor.hasSelection()) {
        cursor.setPosition(cursor.selectionStart());
    }
    const QString suggestion = lineModel_->complete(editor->mirror()->text().left(cursor.position()));
    if (suggestion.isEmpty()) {
        statusBar()->showMessage(tr("No confident completion here"), kStatusMs);
        return;
    }
    // 插入後選取：繼續打字就取代，Ctrl+Z 移除 / Inserted and selected: typing replaces it, Ctrl+Z removes it.
    const int start = cursor.position();
    cursor.insertText(suggestion);
    cursor.setPosition(start);
    cursor.setPosition(start + static_cast<int>(suggestion.size()), QTextCursor::KeepAnchor);
    editor->setTextCursor(cursor);
}

void MainWindow::trainLineModel(std::function<void()> then) {
    if (lineModelTraining_ || !fileIndex_ || !fileIndex_->isReady()) {
        statusBar()->showMessage(tr("Learning from the project… try again in a moment"), kStatusMs);
        return;
    }
    QStringList files;
    const QDir root(projectRoot_);
    for (const QString& relative : fileIndex_->files()) {
        if (relative.endsWith(QLatin1String(".py")) && files.size() < kMaxTrainingFiles) {
            files.append(root.filePath(relative));
        }
    }
    lineModelTraining_ = true;
    const auto cancel = std::make_shared<std::atomic_bool>(false);
    auto* watcher = new QFutureWatcher<LineModel>(this);
    BackgroundTasks::instance().watch(watcher, tr("Learning completions from the project…"), [cancel] { cancel->store(true); });
    connect(watcher, &QFutureWatcherBase::finished, this, [this, watcher, cancel, project = projectRoot_, then = std::move(then)] {
        watcher->deleteLater();
        lineModelTraining_ = false;
        if (cancel->load() || project != projectRoot_) {
            return;
        }
        lineModel_ = std::make_shared<const LineModel>(watcher->result());
        lineModelRoot_ = project;
        lineModelAge_.start();
        if (then) {
            then();
        }
    });
    watcher->setFuture(QtConcurrent::run([files, cancel] { return LineModel::train(files, *cancel); }));
}

void MainWindow::completeLineWithLocalModel() {
    auto* completion = findChild<LocalModelCompletion*>();
    if (!completion) {
        completion = new LocalModelCompletion({}, this);
        connect(completion, &LocalModelCompletion::message, this, [this](const QString& text) { statusBar()->showMessage(text, kStatusMs); });
    }
    const LocalModelConfig config = LocalModelCompletion::storedConfig();
    if (!config.problem().isEmpty()) {
        configureLocalModel();
        return;
    }
    completion->complete(currentEditor(), config);
}

// 本機模型伺服器的設定：種類、位址（只能是本機）與模型名稱 / The local model server: kind, address (local only) and model.
void MainWindow::configureLocalModel() {
    LocalModelConfig config = LocalModelCompletion::storedConfig();
    QDialog dialog(this);
    dialog.setWindowTitle(tr("Configure Local Model"));
    auto* form = new QFormLayout(&dialog);
    auto* kind = new QComboBox(&dialog);
    kind->addItems({tr("Ollama"), tr("OpenAI-compatible (llama.cpp server, LM Studio)")});
    kind->setCurrentIndex(config.kind == LocalModelConfig::Kind::Ollama ? 0 : 1);
    auto* url = new QLineEdit(config.url, &dialog);
    auto* model = new QLineEdit(config.model, &dialog);
    model->setPlaceholderText(QStringLiteral("qwen2.5-coder:1.5b"));
    form->addRow(tr("Server:"), kind);
    form->addRow(tr("Address:"), url);
    form->addRow(tr("Model:"), model);
    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, &dialog);
    form->addRow(buttons);
    connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
    connect(buttons, &QDialogButtonBox::accepted, &dialog, [&] {
        config.kind = kind->currentIndex() == 0 ? LocalModelConfig::Kind::Ollama : LocalModelConfig::Kind::OpenAiCompatible;
        config.url = url->text().trimmed();
        config.model = model->text().trimmed();
        if (const QString problem = config.problem(); !problem.isEmpty()) {
            QMessageBox::warning(&dialog, tr("Configure Local Model"), problem);
            return;
        }
        dialog.accept();
    });
    if (dialog.exec() == QDialog::Accepted) {
        LocalModelCompletion::storeConfig(config);
    }
}

}  // namespace je
