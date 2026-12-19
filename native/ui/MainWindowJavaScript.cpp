#include "ui/MainWindow.h"

#include "core/FileIndex.h"
#include "core/JavaScriptDebug.h"
#include "ui/CodeEditor.h"
#include "ui/UiMetrics.h"

#include <QDialog>
#include <QDialogButtonBox>
#include <QDir>
#include <QFileDialog>
#include <QFileInfo>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QMenu>
#include <QPushButton>
#include <QStatusBar>
#include <QVBoxLayout>

namespace je {

namespace {

constexpr int kNoticeMs = 5000;
constexpr int kDialogWidth = 460;

QLineEdit* addPageInput(QDialog* dialog, const QString& hint) {
    auto* layout = new QVBoxLayout(dialog);
    auto* instructions = new QLabel(hint, dialog);
    instructions->setTextFormat(Qt::PlainText);
    instructions->setWordWrap(true);
    auto* endpoint = new QLineEdit(dialog);
    endpoint->setPlaceholderText(QStringLiteral("ws://127.0.0.1:9222/devtools/page/…"));
    endpoint->setEchoMode(QLineEdit::PasswordEchoOnEdit);
    instructions->setBuddy(endpoint);
    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, dialog);
    auto* ok = buttons->button(QDialogButtonBox::Ok);
    ok->setEnabled(false);
    QObject::connect(endpoint, &QLineEdit::textChanged, ok, [ok](const QString& text) {
        ok->setEnabled(isChromePageEndpoint(text.trimmed()));
    });
    QObject::connect(buttons, &QDialogButtonBox::accepted, dialog, &QDialog::accept);
    QObject::connect(buttons, &QDialogButtonBox::rejected, dialog, &QDialog::reject);
    layout->addWidget(instructions);
    layout->addWidget(endpoint);
    layout->addWidget(buttons);
    dialog->resize(scaled(kDialogWidth), dialog->sizeHint().height());
    return endpoint;
}

void browseForNode(QLineEdit* path) {
#ifdef Q_OS_WIN
    const QString filter = MainWindow::tr("Node.js (node.exe);;Programs (*.exe)");
#else
    const QString filter;
#endif
    const QString current = path->text().trimmed();
    const QString start = current.isEmpty() ? QString() : QFileInfo(current).absolutePath();
    const QString chosen = QFileDialog::getOpenFileName(path->window(), MainWindow::tr("Choose Node.js"), start, filter);
    if (!chosen.isEmpty()) {
        path->setText(QDir::toNativeSeparators(chosen));
    }
}

// 空白表示用 PATH 上的 node；否則必須是存在的執行檔才能按確定。
// Empty means node on PATH; otherwise OK needs an existing executable.
QLineEdit* addNodeInput(QDialog* dialog) {
    auto* layout = new QVBoxLayout(dialog);
    auto* hint = new QLabel(MainWindow::tr("The Node.js that runs JavaScript debugging. Leave it empty to use node "
                                           "from PATH, skipping folders inside the project."), dialog);
    hint->setWordWrap(true);
    auto* path = new QLineEdit(nodeExecutableSetting(), dialog);
    path->setPlaceholderText(MainWindow::tr("node on PATH"));
    path->setClearButtonEnabled(true);
    hint->setBuddy(path);
    auto* browse = new QPushButton(MainWindow::tr("Browse…"), dialog);
    auto* row = new QHBoxLayout;
    row->addWidget(path, 1);
    row->addWidget(browse);
    auto* problem = new QLabel(MainWindow::tr("Choose an existing Node.js executable."), dialog);
    problem->setWordWrap(true);
    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, dialog);
    auto* ok = buttons->button(QDialogButtonBox::Ok);
    const auto validate = [ok, problem](const QString& text) {
        const bool valid = text.trimmed().isEmpty() || isUsableNodeExecutable(text.trimmed());
        ok->setEnabled(valid);
        problem->setVisible(!valid);
    };
    QObject::connect(path, &QLineEdit::textChanged, dialog, validate);
    QObject::connect(browse, &QPushButton::clicked, dialog, [path] { browseForNode(path); });
    QObject::connect(buttons, &QDialogButtonBox::accepted, dialog, &QDialog::accept);
    QObject::connect(buttons, &QDialogButtonBox::rejected, dialog, &QDialog::reject);
    layout->addWidget(hint);
    layout->addLayout(row);
    layout->addWidget(problem);
    layout->addWidget(buttons);
    validate(path->text());
    dialog->resize(scaled(kDialogWidth), dialog->sizeHint().height());
    return path;
}

void showNodeDialog(QWidget* parent, QStatusBar* status) {
    if (auto* open = parent->findChild<QDialog*>("nodeInterpreter"); open && open->isVisible()) {
        open->activateWindow();
        return;
    }
    auto* dialog = new QDialog(parent);
    dialog->setObjectName("nodeInterpreter");
    dialog->setWindowTitle(MainWindow::tr("Node.js Interpreter"));
    dialog->setAttribute(Qt::WA_DeleteOnClose);
    auto* path = addNodeInput(dialog);
    QObject::connect(dialog, &QDialog::accepted, status, [status, path] {
        const QString chosen = path->text().trimmed();
        setNodeExecutableSetting(chosen);
        status->showMessage(chosen.isEmpty() ? MainWindow::tr("JavaScript debugging uses node from PATH.")
                                             : MainWindow::tr("JavaScript debugging uses %1.").arg(chosen),
                            kNoticeMs);
    });
    dialog->show();
}

}  // namespace

void MainWindow::addJavaScriptDebugActions(QMenu* runMenu) {
    addAction(runMenu, tr("Debug JavaScript with Node.js"), {}, [this] {
        if (auto* editor = currentEditor(); editor && isJavaScriptFile(editor->filePath())) {
            debugCurrentFile();
        } else {
            statusBar()->showMessage(tr("Open a .js, .mjs or .cjs file to debug with Node.js."), kNoticeMs);
        }
    });
    addAction(runMenu, tr("Connect to Chrome…"), {}, [this] {
        auto root = projectRoot_;
        if (root.isEmpty() && currentEditor() && !currentEditor()->filePath().isEmpty()) {
            root = QFileInfo(currentEditor()->filePath()).absolutePath();
        }
        if (root.isEmpty()) {
            statusBar()->showMessage(tr("Open a project or file before connecting to Chrome."), kNoticeMs);
            return;
        }
        if (auto* open = findChild<QDialog*>("chromeConnect"); open && open->isVisible()) {
            open->activateWindow();
            return;
        }
        auto* dialog = new QDialog(this);
        dialog->setObjectName("chromeConnect");
        dialog->setWindowTitle(tr("Connect to Chrome"));
        dialog->setAttribute(Qt::WA_DeleteOnClose);
        const auto hint = tr("Paste the page WebSocket URL from a local Chrome debugging session.\n"
                             "Web paths map to %1. Stop leaves the page open.").arg(QDir::toNativeSeparators(root));
        auto* endpoint = addPageInput(dialog, hint);
        connect(fileIndex_, &FileIndex::projectChanged, dialog, &QDialog::reject);
        connect(dialog, &QDialog::accepted, this, [this, root, endpoint] {
            DebugLaunch launch;
            launch.adapter = DebugLaunch::Adapter::Chrome;
            launch.workingDirectory = root;
            launch.endpoint = endpoint->text().trimmed();
            endpoint->clear();
            startDebugging(launch);
        });
        dialog->show();
    });
    addAction(runMenu, tr("Node.js Interpreter…"), {}, [this] { showNodeDialog(this, statusBar()); });
}

}  // namespace je
