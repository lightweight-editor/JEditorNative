#include "ui/MainWindow.h"

#include "core/FileIndex.h"
#include "core/JavaScriptDebug.h"
#include "ui/CodeEditor.h"
#include "ui/UiMetrics.h"

#include <QDialog>
#include <QDialogButtonBox>
#include <QDir>
#include <QFileInfo>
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
}

}  // namespace je
