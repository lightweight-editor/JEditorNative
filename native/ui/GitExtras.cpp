#include "ui/GitExtras.h"

#include "core/Comparison.h"
#include "core/GitParse.h"
#include "core/Settings.h"
#include "core/GitRepository.h"
#include "ui/CodeEditor.h"
#include "ui/DiffView.h"
#include "ui/QuickOpenDialog.h"

#include <QAction>
#include <QDateTime>
#include <QDir>
#include <QFileDialog>
#include <QFileInfo>
#include <QFutureWatcher>
#include <QInputDialog>
#include <QMenu>
#include <QMessageBox>
#include <QPointer>
#include <QProcess>
#include <QPushButton>
#include <QRegularExpression>
#include <QTextBlock>
#include <QUrl>
#include <QtConcurrent/QtConcurrentRun>

namespace je {

namespace {

constexpr int kShortHashLength = 7;
constexpr int kAuthorLength = 12;
constexpr int kHistoryLimit = 500;

QString annotationFor(const BlameLine& line) {
    if (line.commit.isEmpty() || line.uncommitted()) {
        return QString();
    }
    const QString date = QDateTime::fromSecsSinceEpoch(line.authorTime).toString(QStringLiteral("yyyy-MM-dd"));
    return QStringLiteral("%1 %2 %3").arg(line.commit.left(kShortHashLength), date, line.author.left(kAuthorLength));
}

// 這一行的 blame 結果，掛在編輯器底下；編輯器關掉時一起消失
// The blame result for one editor, parented to it so it goes away with the editor.
class BlameData : public QObject {
public:
    BlameData(CodeEditor* editor, QList<BlameLine> lines) : QObject(editor), lines_(std::move(lines)) {
        setObjectName(QStringLiteral("jeBlame"));
    }
    QString commitAt(int line) const { return line >= 0 && line < lines_.size() ? lines_[line].commit : QString(); }

private:
    QList<BlameLine> lines_;
};

}  // namespace

GitExtras::GitExtras(QWidget* window, GitRepository* repository, std::function<CodeEditor*()> currentEditor,
                     std::function<bool(std::function<void()>)> saveAll, std::function<void(const QString&)> openProject)
    : QObject(window), window_(window), repository_(repository), currentEditor_(std::move(currentEditor)),
      saveAll_(std::move(saveAll)), openProject_(std::move(openProject)) {}

bool GitExtras::requireRepository() {
    if (repository_->isValid()) {
        return true;
    }
    emit message(tr("The project is not in a Git repository"));
    return false;
}

void GitExtras::addActions(QMenu* menu) {
    const auto onEditor = [this](auto method) {
        return [this, method] {
            if (CodeEditor* editor = currentEditor_()) {
                method(editor);
            }
        };
    };
    menu->addAction(tr("Annotate with Git Blame"), this, onEditor([this](CodeEditor* editor) { toggleAnnotations(editor); }));
    menu->addAction(tr("Show History for Current File"), this,
                    onEditor([this](CodeEditor* editor) { showHistory(editor->filePath()); }));
    menu->addAction(tr("Compare with Branch…"), this, onEditor([this](CodeEditor* editor) { compareWithBranch(editor); }));
    menu->addAction(tr("Compare with Revision…"), this, onEditor([this](CodeEditor* editor) { compareWithRevision(editor); }));
    menu->addAction(tr("Rollback Lines at Caret"), this,
                    onEditor([this](CodeEditor* editor) { rollbackLines(editor, editor->textCursor().blockNumber()); }));
    QAction* next = menu->addAction(tr("Next Change"), this, onEditor([this](CodeEditor* editor) { jumpToChange(editor, 1); }));
    next->setShortcut(QKeySequence(Qt::CTRL | Qt::ALT | Qt::SHIFT | Qt::Key_Down));
    QAction* previous =
        menu->addAction(tr("Previous Change"), this, onEditor([this](CodeEditor* editor) { jumpToChange(editor, -1); }));
    previous->setShortcut(QKeySequence(Qt::CTRL | Qt::ALT | Qt::SHIFT | Qt::Key_Up));
    menu->addSeparator();
    menu->addAction(tr("Stash Changes…"), this, &GitExtras::stash);
    menu->addAction(tr("Unstash Changes…"), this, &GitExtras::unstash);
    menu->addAction(tr("Get from Version Control…"), this, &GitExtras::cloneRepository);
}

void GitExtras::toggleAnnotations(CodeEditor* editor) {
    if (editor->hasAnnotations()) {
        editor->setAnnotations({});
        return;
    }
    const QString relative = repository_->relativePath(editor->filePath());
    if (!requireRepository() || relative.isEmpty()) {
        return;
    }
    // 以編輯器目前的文字 blame（--contents -），還沒存的修改也對得上行號
    // Blame the editor's current text (--contents -), so unsaved edits still line up.
    const QPointer<CodeEditor> target = editor;
    repository_->run({QStringLiteral("blame"), QStringLiteral("--porcelain"), QStringLiteral("--contents"), QStringLiteral("-"),
                      QStringLiteral("--"), relative},
                     GitRepository::Lane::Read, editor,
                     [this, target](bool ok, const QByteArray& output, const QString& errorText) {
                         if (!ok) {
                             emit message(tr("Git blame failed: %1").arg(errorText.trimmed()));
                             return;
                         }
                         const QList<BlameLine> lines = parseBlamePorcelain(output);
                         QStringList texts;
                         for (const BlameLine& line : lines) {
                             texts.append(annotationFor(line));
                         }
                         delete target->findChild<QObject*>(QStringLiteral("jeBlame"), Qt::FindDirectChildrenOnly);
                         auto* data = new BlameData(target, lines);
                         connect(target, &CodeEditor::annotationClicked, data,
                                 [this, data](int line) { showCommit(data->commitAt(line)); });
                         target->setAnnotations(texts);
                     },
                     editor->currentText().toUtf8());
}

void GitExtras::showCommit(const QString& hash) {
    if (hash.isEmpty() || hash.count(u'0') == hash.size()) {
        return;
    }
    repository_->run({QStringLiteral("-c"), QStringLiteral("core.quotepath=false"), QStringLiteral("show"), QStringLiteral("--stat"),
                      QStringLiteral("-p"), hash},
                     GitRepository::Lane::Read, this, [this, hash](bool ok, const QByteArray& output, const QString& errorText) {
                         showDiffWindow(window_, tr("Commit %1").arg(hash.left(kShortHashLength)),
                                        ok ? QString::fromUtf8(output) : errorText);
                     });
}

void GitExtras::showHistory(const QString& absolutePath) {
    const QString relative = repository_->relativePath(absolutePath);
    if (!requireRepository() || relative.isEmpty()) {
        return;
    }
    repository_->run({QStringLiteral("log"), QStringLiteral("--follow"), QStringLiteral("-n"), QString::number(kHistoryLimit),
                      QStringLiteral("--date=short"), QStringLiteral("--format=%H%x00%h%x00%an%x00%ad%x00%s"),
                      QStringLiteral("--"), relative},
                     GitRepository::Lane::Read, this, [this, relative](bool ok, const QByteArray& output, const QString&) {
                         const QList<GitCommitInfo> commits = ok ? parseGitLog(output) : QList<GitCommitInfo>();
                         auto* dialog = new QuickOpenDialog(window_, tr("History of %1").arg(relative));
                         QList<QuickItem> items;
                         for (const GitCommitInfo& commit : commits) {
                             items.append({commit.shortHash + QStringLiteral("  ") + commit.subject,
                                           commit.author + QStringLiteral("  ") + commit.date, commit.hash});
                         }
                         dialog->setKeepOrder(true);
                         dialog->setItems(std::move(items));
                         connect(dialog, &QuickOpenDialog::chosen, this,
                                 [this, relative](const QVariant& value) { showCommitDiff(value.toString(), relative); });
                         dialog->popup();
                     });
}

void GitExtras::compareWithRef(CodeEditor* editor, const QString& ref) {
    const QString relative = repository_->relativePath(editor->filePath());
    const QPointer<CodeEditor> guard = editor;
    repository_->run({QStringLiteral("show"), ref + u':' + relative}, GitRepository::Lane::Read, this,
                     [this, guard, relative, ref](bool ok, const QByteArray& output, const QString& errorText) {
                         if (guard == nullptr) {
                             return;
                         }
                         if (!ok) {
                             emit message(errorText.trimmed());
                             return;
                         }
                         const QString other = QString::fromUtf8(output).replace(QStringLiteral("\r\n"), QStringLiteral("\n"));
                         showSideBySideDiff(window_, tr("%1 vs %2").arg(relative, ref), ref, other, tr("Your version"),
                                            guard->currentText());
                     });
}

void GitExtras::compareWithBranch(CodeEditor* editor) {
    if (!requireRepository() || repository_->relativePath(editor->filePath()).isEmpty()) {
        return;
    }
    const QPointer<CodeEditor> guard = editor;
    repository_->run({QStringLiteral("branch"), QStringLiteral("-a"), QStringLiteral("--format=%(refname:short)")},
                     GitRepository::Lane::Read, this, [this, guard](bool ok, const QByteArray& output, const QString&) {
                         if (!ok || guard == nullptr) {
                             return;
                         }
                         auto* dialog = new QuickOpenDialog(window_, tr("Compare with branch"));
                         QList<QuickItem> items;
                         for (const QString& name : QString::fromUtf8(output).split(u'\n', Qt::SkipEmptyParts)) {
                             items.append({name.trimmed(), QString(), name.trimmed()});
                         }
                         dialog->setItems(std::move(items));
                         connect(dialog, &QuickOpenDialog::chosen, this, [this, guard](const QVariant& value) {
                             if (guard != nullptr) {
                                 compareWithRef(guard, value.toString());
                             }
                         });
                         dialog->popup();
                     });
}

void GitExtras::compareWithRevision(CodeEditor* editor) {
    const QString relative = repository_->relativePath(editor->filePath());
    if (!requireRepository() || relative.isEmpty()) {
        return;
    }
    const QPointer<CodeEditor> guard = editor;
    repository_->run({QStringLiteral("log"), QStringLiteral("-n"), QString::number(kHistoryLimit), QStringLiteral("--date=short"),
                      QStringLiteral("--format=%H%x00%h%x00%an%x00%ad%x00%s"), QStringLiteral("--"), relative},
                     GitRepository::Lane::Read, this, [this, guard](bool ok, const QByteArray& output, const QString&) {
                         if (!ok || guard == nullptr) {
                             return;
                         }
                         auto* dialog = new QuickOpenDialog(window_, tr("Compare with revision"));
                         QList<QuickItem> items;
                         for (const GitCommitInfo& commit : parseGitLog(output)) {
                             items.append({commit.shortHash + QStringLiteral("  ") + commit.subject,
                                           commit.author + QStringLiteral("  ") + commit.date, commit.hash});
                         }
                         dialog->setKeepOrder(true);
                         dialog->setItems(std::move(items));
                         connect(dialog, &QuickOpenDialog::chosen, this, [this, guard](const QVariant& value) {
                             if (guard != nullptr) {
                                 compareWithRef(guard, value.toString());
                             }
                         });
                         dialog->popup();
                     });
}

void GitExtras::showCommitDiff(const QString& hash, const QString& relative) {
    // 依序取「上一版」與「這一版」的內容，再加上統一格式差異；檔案在上一版不存在時左邊是空的
    // Fetch the parent's and this commit's content, then the unified diff; when the parent lacks the
    // file, the left side is empty.
    const QString shortHash = hash.left(kShortHashLength);
    const auto read = [](const QByteArray& output) { return QString::fromUtf8(output).replace(QStringLiteral("\r\n"), QStringLiteral("\n")); };
    repository_->run({QStringLiteral("show"), hash + QStringLiteral("^:") + relative}, GitRepository::Lane::Read, this,
                     [this, hash, relative, shortHash, read](bool, const QByteArray& before, const QString&) {
        repository_->run({QStringLiteral("show"), hash + u':' + relative}, GitRepository::Lane::Read, this,
                         [this, hash, relative, shortHash, read, before](bool, const QByteArray& after, const QString&) {
            repository_->run({QStringLiteral("show"), QStringLiteral("--format=%h %an %ad%n%n%s%n"), hash, QStringLiteral("--"), relative},
                             GitRepository::Lane::Read, this,
                             [this, relative, shortHash, read, before, after](bool, const QByteArray& unified, const QString&) {
                                 showSideBySideDiff(window_, tr("%1 at %2").arg(relative, shortHash), tr("Before %1").arg(shortHash),
                                                    read(before), shortHash, read(after), QString::fromUtf8(unified));
                             });
        });
    });
}

void GitExtras::showSideBySide(const QString& absolutePath, const QString& currentText, const QString& unifiedText) {
    const QString relative = repository_->relativePath(absolutePath);
    repository_->fetchHeadText(absolutePath, this, [this, relative, currentText, unifiedText](bool, const QString& headText) {
        showSideBySideDiff(window_, tr("Diff: %1").arg(relative), QStringLiteral("HEAD"), headText, tr("Your version"),
                           currentText, unifiedText);
    });
}

void GitExtras::jumpToChange(CodeEditor* editor, int direction) {
    const int caret = editor->textCursor().blockNumber();
    const QList<LineChange>& changes = editor->lineChanges();
    int target = -1;
    for (const LineChange& change : changes) {
        if (direction > 0 && change.line > caret) {
            target = change.line;
            break;
        }
        if (direction < 0 && change.line + std::max(change.count, 1) <= caret) {
            target = change.line;
        }
    }
    if (target < 0) {
        emit message(direction > 0 ? tr("No more changes below") : tr("No more changes above"));
        return;
    }
    editor->goTo({target, 0});
}

void GitExtras::rollbackLines(CodeEditor* editor, int line) {
    if (!requireRepository()) {
        return;
    }
    const QPointer<CodeEditor> target = editor;
    const QString path = editor->filePath();
    const int revision = editor->textRevision();
    const auto valid = [target, path, revision] {
        return target && !target->isReadOnly() && target->filePath() == path && target->textRevision() == revision;
    };
    repository_->fetchHeadText(path, this, [this, target, valid, line](bool ok, const QString& headText) {
        if (!valid()) {
            return;
        }
        if (!ok || headText.contains(QChar::Null) || headText.contains(QChar::ReplacementCharacter)) {
            emit message(tr("Unable to read HEAD safely. No changes were reverted."));
            return;
        }
        auto* watcher = new QFutureWatcher<TextComparison>(this);
        connect(watcher, &QFutureWatcher<TextComparison>::finished, this, [this, watcher, valid, target, line] {
            watcher->deleteLater();
            if (!valid()) {
                return;
            }
            // 整段替換只適用於預覽，不能把整段當成游標所在的一處變更來還原。
            // A coarse preview may cover multiple edits. Never revert it as one line change.
            const auto diff = watcher->result();
            if (diff.coarse) {
                emit message(tr("Too many changes to revert a single block safely."));
                return;
            }
            const auto hunk = hunkAtLine(diff.hunks, line);
            if (!hunk) {
                emit message(tr("There is no change on this line"));
                return;
            }
            const int end = hunk->currentStart + hunk->currentCount;
            QString text = diff.left.mid(hunk->baseStart, hunk->baseCount).join(u'\n');
            if (end < target->document()->blockCount() && hunk->baseCount > 0) {
                text += u'\n';
            }
            target->applyTextEdits({{{{hunk->currentStart, 0}, {end, 0}}, text}});
        });
        watcher->setFuture(QtConcurrent::run([headText, current = target->currentText()] { return compareText(headText, current); }));
    });
}

void GitExtras::stash() {
    if (!requireRepository() || !repository_->prepareWrite(this, saveAll_, [this] { stash(); })) {
        return;
    }
    bool accepted = false;
    const QString text = QInputDialog::getText(window_, tr("Stash Changes"), tr("Message (optional):"), QLineEdit::Normal,
                                               QString(), &accepted);
    if (!accepted) {
        return;
    }
    QStringList arguments = {QStringLiteral("stash"), QStringLiteral("push")};
    if (!text.trimmed().isEmpty()) {
        arguments << QStringLiteral("-m") << text.trimmed();
    }
    repository_->runCommand(tr("Stash"), arguments);
}

void GitExtras::unstash() {
    if (!requireRepository()) {
        return;
    }
    repository_->run({QStringLiteral("stash"), QStringLiteral("list"), QStringLiteral("--format=%gd%x00%s")},
                     GitRepository::Lane::Read, this, [this](bool ok, const QByteArray& output, const QString&) {
                         const QList<GitStash> stashes = ok ? parseStashList(output) : QList<GitStash>();
                         if (stashes.isEmpty()) {
                             emit message(tr("There are no stashes"));
                             return;
                         }
                         auto* dialog = new QuickOpenDialog(window_, tr("Unstash"));
                         QList<QuickItem> items;
                         for (const GitStash& stash : stashes) {
                             items.append({stash.description, stash.name, stash.name});
                         }
                         dialog->setKeepOrder(true);
                         dialog->setItems(std::move(items));
                         connect(dialog, &QuickOpenDialog::chosen, this, [this](const QVariant& value) { applyStash(value.toString()); });
                         dialog->popup();
                     });
}

void GitExtras::applyStash(const QString& name) {
    QMessageBox box(QMessageBox::Question, tr("Unstash"), tr("What should happen to %1?").arg(name), QMessageBox::Cancel, window_);
    QPushButton* pop = box.addButton(tr("Pop"), QMessageBox::AcceptRole);
    QPushButton* apply = box.addButton(tr("Apply"), QMessageBox::AcceptRole);
    QPushButton* drop = box.addButton(tr("Drop"), QMessageBox::DestructiveRole);
    box.setDefaultButton(pop);
    box.exec();
    if (box.clickedButton() == pop) {
        repository_->runCommand(tr("Unstash"), {QStringLiteral("stash"), QStringLiteral("pop"), name});
    } else if (box.clickedButton() == apply) {
        repository_->runCommand(tr("Unstash"), {QStringLiteral("stash"), QStringLiteral("apply"), name});
    } else if (box.clickedButton() == drop
               && QMessageBox::question(window_, tr("Drop Stash"), tr("Delete %1 for good?").arg(name)) == QMessageBox::Yes) {
        repository_->runCommand(tr("Drop Stash"), {QStringLiteral("stash"), QStringLiteral("drop"), name});
    }
}

void GitExtras::cloneRepository() {
    const QString url = QInputDialog::getText(window_, tr("Get from Version Control"), tr("Repository URL:")).trimmed();
    if (url.isEmpty()) {
        return;
    }
    const QString parent = QFileDialog::getExistingDirectory(window_, tr("Clone into Folder"), QDir::homePath());
    if (parent.isEmpty()) {
        return;
    }
    QString name = QUrl(url).fileName().isEmpty() ? url.section(u'/', -1) : QUrl(url).fileName();
    name.remove(QRegularExpression(QStringLiteral("\\.git$")));
    const QString target = QDir(parent).filePath(name.isEmpty() ? QStringLiteral("repository") : name);
    // 不在任何倉庫裡執行，認證交給使用者的 credential helper；要輸入密碼時直接失敗而不是卡住
    // Run outside any repository; credentials are left to the user's credential helper, and a password
    // prompt fails instead of hanging.
    auto* process = new QProcess(this);
    QProcessEnvironment environment = QProcessEnvironment::systemEnvironment();
    environment.insert(QStringLiteral("GIT_TERMINAL_PROMPT"), QStringLiteral("0"));
    process->setProcessEnvironment(environment);
    process->setProcessChannelMode(QProcess::MergedChannels);
    connect(process, &QProcess::readyReadStandardOutput, this, [this, process] { emit log(QString::fromUtf8(process->readAllStandardOutput())); });
    connect(process, &QProcess::finished, this, [this, process, target](int exitCode) {
        process->deleteLater();
        if (exitCode != 0) {
            QMessageBox::warning(window_, tr("Get from Version Control"), tr("Cloning failed. See the Log panel for details."));
            return;
        }
        if (QMessageBox::question(window_, tr("Get from Version Control"), tr("Cloned into %1.\nOpen it now?").arg(QDir::toNativeSeparators(target)))
                == QMessageBox::Yes
            && openProject_) {
            openProject_(target);
        }
    });
    emit message(tr("Cloning %1…").arg(url));
    process->start(gitExecutable(), {QStringLiteral("clone"), QStringLiteral("--"), url, target});
}

}  // namespace je
