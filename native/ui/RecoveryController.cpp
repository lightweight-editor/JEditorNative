#include "ui/RecoveryController.h"

#include "core/CrashReport.h"
#include "core/Settings.h"
#include "ui/CodeEditor.h"
#include "ui/NotificationCenter.h"

#include <QDesktopServices>
#include <QDir>
#include <QFileInfo>
#include <QFutureWatcher>
#include <QLocale>
#include <QMessageBox>
#include <QPushButton>
#include <QTimer>
#include <QUrl>
#include <QtConcurrentRun>

#include <memory>
#include <utility>

namespace je {

namespace {

// 最多損失這麼久的輸入；連續打字時也照樣備份，不會一直往後延
// At most this much typing is lost. Backups go on during continuous typing instead of being put off.
constexpr int kBackupDelayMs = 4000;
constexpr int kKeptReports = 5;
constexpr int kListedFiles = 12;
constexpr char kSeenReportKey[] = "crash/lastSeenReport";
constexpr char kGroup[] = QT_TRANSLATE_NOOP("je::NotificationCenter", "Crash Recovery");

}  // namespace

QString RecoveryController::backupFolder() {
    return configDirectory() + QStringLiteral("/recovery");
}

QString RecoveryController::reportFolder() {
    return configDirectory() + QStringLiteral("/crashes");
}

RecoveryController::RecoveryController(QWidget* window, OpenFile open)
    : QObject(window), window_(window), open_(std::move(open)), session_(backupFolder()), timer_(new QTimer(this)) {
    timer_->setSingleShot(true);
    timer_->setInterval(kBackupDelayMs);
    connect(timer_, &QTimer::timeout, this, &RecoveryController::backUp);
}

void RecoveryController::setBackupDelay(int milliseconds) {
    timer_->setInterval(milliseconds);
}

void RecoveryController::attach(CodeEditor* editor) {
    connect(editor->document(), &QTextDocument::contentsChanged, this, [this, editor] { changed(editor); });
    connect(editor->document(), &QTextDocument::modificationChanged, this, [this, editor](bool modified) {
        if (!modified) {
            forget(editor);
        }
    });
    connect(editor, &CodeEditor::pathChanged, this, [this, editor] {
        forget(editor);
        changed(editor);
    });
    connect(editor, &QObject::destroyed, this, [this, editor] { forget(editor); });
}

void RecoveryController::changed(CodeEditor* editor) {
    if (editor->document()->isModified() && !editor->filePath().isEmpty()) {
        pending_.insert(editor);
        if (!timer_->isActive()) {
            timer_->start();
        }
    }
}

void RecoveryController::forget(CodeEditor* editor) {
    pending_.remove(editor);
    if (const QString path = stored_.take(editor); !path.isEmpty()) {
        session_.discard(path);
    }
}

void RecoveryController::backUp() {
    for (CodeEditor* editor : std::exchange(pending_, {})) {
        if (editor->isLoading() || editor->isReadOnly() || editor->currentText().size() > RecoverySession::kMaxChars) {
            continue;
        }
        session_.store(editor->filePath(), editor->currentText());
        stored_.insert(editor, editor->filePath());
    }
}

void RecoveryController::offerRecovery() {
    announceReport();
    auto* watcher = new QFutureWatcher<QList<RecoveredDocument>>(this);
    connect(watcher, &QFutureWatcherBase::finished, this, [this, watcher] {
        watcher->deleteLater();
        if (const auto documents = watcher->result(); !documents.isEmpty()) {
            ask(documents);
        }
    });
    watcher->setFuture(QtConcurrent::run(&collectAbandonedBackups, backupFolder()));
}

void RecoveryController::ask(const QList<RecoveredDocument>& documents) {
    QStringList lines;
    for (const RecoveredDocument& document : documents.first(std::min<qsizetype>(documents.size(), kListedFiles))) {
        QString line = QDir::toNativeSeparators(document.path) + QStringLiteral("  (")
                       + QLocale().toString(document.time.toLocalTime(), QLocale::ShortFormat) + u')';
        if (document.changedOnDisk) {
            line += u' ' + tr("— the file on disk changed since");
        }
        lines.append(line);
    }
    if (documents.size() > kListedFiles) {
        lines.append(tr("and %n more", nullptr, static_cast<int>(documents.size() - kListedFiles)));
    }
    auto* box = new QMessageBox(QMessageBox::Question, tr("Restore Unsaved Changes"),
                                tr("JEditor Native did not close normally. These files had unsaved changes:"), QMessageBox::NoButton, window_);
    box->setAttribute(Qt::WA_DeleteOnClose);
    box->setTextFormat(Qt::PlainText);
    box->setInformativeText(lines.join(u'\n') + QStringLiteral("\n\n")
                            + tr("Restored text opens in the editor and is not saved until you save it."));
    auto* restoreButton = box->addButton(tr("Restore"), QMessageBox::AcceptRole);
    auto* discardButton = box->addButton(tr("Discard"), QMessageBox::DestructiveRole);
    auto* laterButton = box->addButton(tr("Decide Later"), QMessageBox::RejectRole);
    box->setDefaultButton(restoreButton);
    box->setEscapeButton(laterButton);
    connect(restoreButton, &QAbstractButton::clicked, this, [this, documents] { restore(documents); });
    connect(discardButton, &QAbstractButton::clicked, this, [documents] { removeBackups(documents); });
    box->open();
}

void RecoveryController::restore(const QList<RecoveredDocument>& documents) {
    for (const RecoveredDocument& document : documents) {
        CodeEditor* editor = QFileInfo(document.path).isFile() ? open_(document.path) : nullptr;
        if (editor == nullptr) {
            // 檔案不見了：備份留著，下次還能決定 / The file is gone. Its backup stays, so the choice comes back next time.
            NotificationCenter::post(this, {.group = QString::fromLatin1(kGroup),
                                            .type = NotificationType::Warning,
                                            .title = tr("Restore Unsaved Changes"),
                                            .content = tr("%1 no longer exists. Its unsaved text is still in %2.")
                                                           .arg(QDir::toNativeSeparators(document.path), QDir::toNativeSeparators(document.file))});
            continue;
        }
        if (editor->isLoading()) {
            connect(editor, &CodeEditor::fileLoaded, this, [this, editor, document] { apply(editor, document); }, Qt::SingleShotConnection);
        } else {
            apply(editor, document);
        }
    }
}

void RecoveryController::apply(CodeEditor* editor, const RecoveredDocument& document) {
    if (editor->isReadOnly()) {
        return;
    }
    editor->replaceDocumentText(document.text);
    // 還原後立刻屬於這次執行的備份，舊的才能刪 / The text now belongs to this run's backups, so the old one can go.
    session_.store(document.path, document.text);
    stored_.insert(editor, document.path);
    removeBackups({document});
}

void RecoveryController::announceReport() {
    const QString folder = reportFolder();
    const QStringList reports = crashReports(folder);
    if (reports.isEmpty()) {
        return;
    }
    pruneCrashReports(folder, kKeptReports);
    const std::unique_ptr<QSettings> settings = openSettings();
    const QString newest = QFileInfo(reports.first()).fileName();
    if (settings->value(QLatin1StringView(kSeenReportKey)).toString() == newest) {
        return;
    }
    settings->setValue(QLatin1StringView(kSeenReportKey), newest);
    NotificationCenter::post(this, {.group = QString::fromLatin1(kGroup),
                                    .type = NotificationType::Warning,
                                    .title = tr("JEditor Native closed unexpectedly"),
                                    .content = tr("A crash report was saved on this computer. Nothing was sent."),
                                    .actions = {{tr("Open Folder"), [folder] { QDesktopServices::openUrl(QUrl::fromLocalFile(folder)); }}}});
}

}  // namespace je
