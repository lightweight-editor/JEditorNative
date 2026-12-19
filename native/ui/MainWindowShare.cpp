// MainWindow 的共同編輯（Code With Me）：分享目前的分頁，或用邀請碼加入別人的工作階段。
// The shared-editing part of MainWindow (Code With Me): share the current tab, or join someone's session with an invitation.

#include "ui/MainWindow.h"

#include "core/Settings.h"
#include "ui/CodeEditor.h"
#include "ui/ShareSession.h"

#include <QApplication>
#include <QClipboard>
#include <QDateTime>
#include <QDir>
#include <QFileInfo>
#include <QFutureWatcher>
#include <QInputDialog>
#include <QMenu>
#include <QMessageBox>
#include <QRegularExpression>
#include <QSaveFile>
#include <QStatusBar>
#include <QtConcurrentRun>

namespace je {

namespace {

constexpr int kStatusMs = 8000;
constexpr char kNameKey[] = "share/name";

QString defaultName() {
    const QString user = qEnvironmentVariable("USERNAME", qEnvironmentVariable("USER"));
    return user.isEmpty() ? QStringLiteral("JEditor") : user;
}

// 參與者那邊把快照存成本機檔案再開啟，才有語法上色與語言伺服器；檔名只取最後一段
// A guest saves the snapshot as a local file before opening it, for highlighting and the language server. Only the last
// part of the name is used.
QString writeSnapshot(const QString& fileName, const QString& text, QString* error) {
    QString name = QFileInfo(fileName).fileName();
    name.replace(QRegularExpression(QStringLiteral("[<>:\"/\\\\|?*\\x00-\\x1f]")), QStringLiteral("_"));
    if (name.isEmpty() || name.startsWith(u'.')) {
        name = QStringLiteral("shared.txt");
    }
    const QString folder = QDir(configDirectory()).filePath(
        QStringLiteral("shared/") + QDateTime::currentDateTimeUtc().toString(QStringLiteral("yyyyMMdd-hhmmsszzz")));
    if (!QDir().mkpath(folder)) {
        *error = QStringLiteral("Could not create %1").arg(folder);
        return {};
    }
    QSaveFile file(QDir(folder).filePath(name));
    if (!file.open(QIODevice::WriteOnly) || file.write(text.toUtf8()) < 0 || !file.commit()) {
        *error = file.errorString();
        return {};
    }
    return file.fileName();
}

}  // namespace

void MainWindow::addShareActions(QMenu* tools) {
    QMenu* menu = tools->addMenu(tr("Code With Me"));
    addAction(menu, tr("Share Current File…"), QKeySequence(), [this] { shareCurrentFile(); });
    addAction(menu, tr("Join Session…"), QKeySequence(), [this] { joinShareSession(); });
    addAction(menu, tr("Copy Invitation"), QKeySequence(), [this] {
        if (!share_ || share_->invitation().isEmpty()) {
            statusBar()->showMessage(tr("Share a file first"), kStatusMs);
            return;
        }
        QApplication::clipboard()->setText(share_->invitation());
        statusBar()->showMessage(tr("Invitation copied. Anyone who has it can edit the shared file."), kStatusMs);
    });
    addAction(menu, tr("Participants"), QKeySequence(), [this] {
        const QString text = share_ ? share_->participants().join(u'\n') : tr("No shared session is running.");
        QMessageBox::information(this, tr("Code With Me"), text.isEmpty() ? tr("Waiting for the host…") : text);
    });
    addAction(menu, tr("End Session"), QKeySequence(), [this] {
        if (share_) {
            share_->end();
        }
    });
}

std::optional<QString> MainWindow::askShareName() {
    bool ok = false;
    const auto settings = openSettings();
    const QString name = QInputDialog::getText(this, tr("Code With Me"), tr("Your name, as others will see it:"), QLineEdit::Normal,
                                               settings->value(QLatin1StringView(kNameKey), defaultName()).toString(), &ok)
                             .trimmed();
    if (!ok || name.isEmpty()) {
        return {};
    }
    settings->setValue(QLatin1StringView(kNameKey), name);
    return name;
}

void MainWindow::shareCurrentFile() {
    if (share_) {
        statusBar()->showMessage(tr("A shared session is already running"), kStatusMs);
        return;
    }
    const auto name = askShareName();
    if (!name) {
        return;
    }
    QString error;
    share_ = ShareSession::host(currentEditor(), *name, &error, this);
    if (!share_) {
        QMessageBox::warning(this, tr("Code With Me"), error);
        return;
    }
    watchShareSession(share_);
    // 用送出訊號的那個工作階段：share_ 在結束時會清空 / Use the session that signalled; share_ is cleared when it ends.
    ShareSession* session = share_;
    connect(session, &ShareSession::ready, this, [this, session] {
        QApplication::clipboard()->setText(session->invitation());
        QMessageBox::information(
            this, tr("Code With Me"),
            tr("The invitation is on the clipboard:\n\n%1\n\nAnyone who has it can edit this file until you end the session, so send it "
               "only to people you trust, on a trusted network. Other addresses of this computer: %2")
                .arg(session->invitation(), session->addresses().mid(1).join(QStringLiteral(", "))));
    });
}

void MainWindow::joinShareSession() {
    if (share_) {
        statusBar()->showMessage(tr("A shared session is already running"), kStatusMs);
        return;
    }
    bool ok = false;
    const QString text = QInputDialog::getText(this, tr("Join Session"), tr("Invitation (jeshare:…):"), QLineEdit::Normal,
                                               QApplication::clipboard()->text().trimmed().startsWith(QStringLiteral("jeshare:"))
                                                   ? QApplication::clipboard()->text().trimmed()
                                                   : QString(),
                                               &ok);
    const auto invitation = parseShareInvitation(text);
    if (!ok) {
        return;
    }
    if (!invitation) {
        QMessageBox::warning(this, tr("Join Session"), tr("That is not a valid invitation."));
        return;
    }
    const auto name = askShareName();
    if (!name) {
        return;
    }
    QString error;
    share_ = ShareSession::join(*invitation, *name, &error, this);
    if (!share_) {
        QMessageBox::warning(this, tr("Join Session"), error);
        return;
    }
    watchShareSession(share_);
    statusBar()->showMessage(tr("Connecting to %1…").arg(invitation->host), kStatusMs);
    connect(share_, &ShareSession::snapshotReceived, this, [this, session = share_](const QString& fileName, const QString& text) {
        openSharedSnapshot(session, fileName, text);
    });
}

void MainWindow::openSharedSnapshot(QPointer<ShareSession> session, const QString& fileName, const QString& text) {
    auto* watcher = new QFutureWatcher<std::pair<QString, QString>>(this);
    connect(watcher, &QFutureWatcherBase::finished, this, [this, watcher, session] {
        watcher->deleteLater();
        const auto [path, error] = watcher->result();
        if (!session) {
            return;
        }
        CodeEditor* editor = path.isEmpty() ? nullptr : openFile(path);
        if (editor == nullptr) {
            statusBar()->showMessage(tr("Could not open the shared file: %1").arg(error), kStatusMs);
            session->end();
            return;
        }
        if (editor->isLoading()) {
            connect(editor, &CodeEditor::fileLoaded, session, [session, editor] { session->attach(editor); }, Qt::SingleShotConnection);
        } else {
            session->attach(editor);
        }
        statusBar()->showMessage(tr("Joined the shared session for %1").arg(QFileInfo(path).fileName()), kStatusMs);
    });
    watcher->setFuture(QtConcurrent::run([fileName, text] {
        QString error;
        QString path = writeSnapshot(fileName, text, &error);
        return std::pair{path, error};
    }));
}

void MainWindow::watchShareSession(ShareSession* session) {
    connect(session, &ShareSession::participantsChanged, this, [this, session] {
        statusBar()->showMessage(tr("Code With Me: %1").arg(session->participants().join(QStringLiteral(", "))), kStatusMs);
    });
    connect(session, &ShareSession::ended, this, [this, session](const QString& reason) {
        statusBar()->showMessage(reason, kStatusMs);
        if (share_ == session) {
            share_ = nullptr;
        }
        session->deleteLater();
    });
}

}  // namespace je
