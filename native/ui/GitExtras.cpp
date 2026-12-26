#include "ui/GitExtras.h"
#include "ui/ItemViewKeys.h"

#include "core/Comparison.h"
#include "core/GitParse.h"
#include "core/GitHistory.h"
#include "core/GitPatch.h"
#include "core/Settings.h"
#include "core/GitRepository.h"
#include "ui/CodeEditor.h"
#include "ui/DiffView.h"
#include "ui/QuickOpenDialog.h"
#include "ui/UiMetrics.h"

#include <QAction>
#include <QDateTime>
#include <QDir>
#include <QFileDialog>
#include <QFileInfo>
#include <QFutureWatcher>
#include <QInputDialog>
#include <QLineEdit>
#include <QListView>
#include <QShortcut>
#include <QStringListModel>
#include <QVBoxLayout>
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
// 以 16 像素行高設計的大小，經 scaled() 跟著字型縮放 / Designed at a 16-pixel line height, scaled with the font.
constexpr int kAffectedDialogWidth = 620;
constexpr int kAffectedDialogHeight = 480;

void filterAffectedFiles(const std::shared_ptr<AffectedFiles>& files, const std::shared_ptr<QList<int>>& mapping,
                         QStringListModel* model, QLineEdit* search, const QString& text) {
    using Result = std::pair<QStringList, QList<int>>;
    auto* watcher = new QFutureWatcher<Result>(search);
    QObject::connect(watcher, &QFutureWatcher<Result>::finished, search, [watcher, model, mapping, search, text] {
        watcher->deleteLater();
        if (search->text() != text) {
            return;
        }
        const auto result = watcher->result();
        *mapping = result.second;
        model->setStringList(result.first);
    });
    watcher->setFuture(QtConcurrent::run([files, text] {
        Result result;
        for (int row = 0; row < files->labels.size(); ++row) {
            if (files->labels.at(row).contains(text, Qt::CaseInsensitive)) {
                result.first.append(files->labels.at(row));
                result.second.append(row);
            }
        }
        return result;
    }));
}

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
    auto* rollback = menu->addAction(tr("Rollback Lines at Caret"), this,
                    onEditor([this](CodeEditor* editor) { rollbackLines(editor, editor->textCursor().blockNumber()); }));
    rollback->setShortcut(QKeySequence(Qt::CTRL | Qt::ALT | Qt::Key_Z));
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
    struct Annotations {
        QList<BlameLine> lines;
        QStringList labels;
        QString error;
    };
    const QPointer<CodeEditor> target = editor;
    const auto text = target->currentText();
    auto annotations = std::make_shared<Annotations>();
    repository_->runTask(GitRepository::Lane::Read, this, [text, relative, annotations](const GitContext& ctx) {
        const auto output = runGitWorker(ctx, {"--literal-pathspecs", "blame", "--porcelain", "--contents", "-", "--", relative},
                                         text.toUtf8());
        if (!output.ok) {
            annotations->error = output.error;
            return;
        }
        annotations->lines = parseBlamePorcelain(output.data);
        for (const auto& line : std::as_const(annotations->lines)) {
            annotations->labels.append(annotationFor(line));
        }
    }, [this, target, relative, annotations, text] {
        if (!target || target->currentText() != text || repository_->relativePath(target->filePath()) != relative) {
            return;
        }
        if (!annotations->error.isEmpty()) {
            emit message(tr("Git blame failed: %1").arg(annotations->error));
            return;
        }
        delete target->findChild<QObject*>(QStringLiteral("jeBlame"), Qt::FindDirectChildrenOnly);
        auto* data = new BlameData(target, std::move(annotations->lines));
        connect(target, &CodeEditor::annotationClicked, data, [guard = QPointer(this), data](int line) {
            if (guard) {
                guard->showCommit(data->commitAt(line));
            }
        });
        target->setAnnotations(annotations->labels);
    });
}

void GitExtras::showCommit(const QString& hash) {
    if (hash.isEmpty() || hash.count(u'0') == hash.size()) {
        return;
    }
    auto preview = std::make_shared<QString>();
    repository_->runTask(GitRepository::Lane::Read, this, [preview, hash](const GitContext& ctx) {
        const auto result = runGitWorker(ctx, {"-c", "core.quotepath=false", "show", "--stat", "-p", hash},
                                         {}, kMaxGitPatchBytes);
        *preview = result.ok ? QString::fromUtf8(result.data) : result.error;
    }, [this, preview, hash] {
        showDiffWindow(window_, tr("Commit %1").arg(hash.left(kShortHashLength)), *preview);
    });
}

void GitExtras::showHistory(const QString& absolutePath) {
    const QString relative = repository_->relativePath(absolutePath);
    if (!requireRepository() || relative.isEmpty()) {
        return;
    }
    repository_->run({QStringLiteral("--literal-pathspecs"), QStringLiteral("log"), QStringLiteral("--follow"), QStringLiteral("-n"), QString::number(kHistoryLimit),
                      QStringLiteral("--date=short"), QStringLiteral("--format=%H%x00%h%x00%an%x00%ad%x00%s"),
                      QStringLiteral("--"), relative},
                     GitRepository::Lane::Read, this, [this, relative](bool ok, const QByteArray& output, const QString&) {
                         const QList<GitCommitInfo> commits = ok ? parseGitLog(output) : QList<GitCommitInfo>();
                         auto* dialog = new QuickOpenDialog(window_, tr("History of %1").arg(relative));
                         dialog->setObjectName("gitFileHistory");
                         connect(repository_, &GitRepository::rootChanged, dialog, &QDialog::reject);
                         auto* all = new QShortcut(QKeySequence(Qt::ALT | Qt::SHIFT | Qt::Key_A), dialog);
                         connect(all, &QShortcut::activated, dialog, [dialog] {
                             dialog->setProperty("allAffected", true);
                             static_cast<QDialog*>(dialog)->accept();
                         });
                         QList<QuickItem> items;
                         for (const GitCommitInfo& commit : commits) {
                             items.append({commit.shortHash + QStringLiteral("  ") + commit.subject,
                                           commit.author + QStringLiteral("  ") + commit.date, commit.hash});
                         }
                         dialog->setKeepOrder(true);
                         dialog->setItems(std::move(items));
                         connect(dialog, &QuickOpenDialog::chosen, this,
                                 [this, relative, dialog](const QVariant& value) {
                             if (dialog->property("allAffected").toBool()) {
                                 showAffectedFiles(value.toString());
                             } else {
                                 showCommitDiff(value.toString(), relative);
                             }
                         });
                         dialog->popup();
                     });
}

void GitExtras::compareWithRef(CodeEditor* editor, const QString& ref) {
    const QString relative = repository_->relativePath(editor->filePath());
    const QPointer<CodeEditor> guard = editor;
    auto other = std::make_shared<QString>();
    auto error = std::make_shared<QString>();
    repository_->runTask(GitRepository::Lane::Read, this, [relative, ref, other, error](const GitContext& ctx) {
        const auto result = runGitWorker(ctx, {"cat-file", "blob", ref + u':' + relative}, {}, kMaxGitPatchBytes);
        if (!result.ok) {
            *error = result.error;
            return;
        }
        *other = QString::fromUtf8(result.data).replace(QStringLiteral("\r\n"), QStringLiteral("\n"));
    }, [this, guard, relative, ref, other, error] {
        if (!guard || relative != repository_->relativePath(guard->filePath())) {
            return;
        }
        if (!error->isEmpty()) {
            emit message(*error);
            return;
        }
        showSideBySideDiff(window_, tr("%1 vs %2").arg(relative, ref), ref, *other, tr("Your version"), guard->currentText());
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

bool GitExtras::prepareWrite(QObject* context, std::function<void()> retry) {
    return repository_->prepareWrite(context, saveAll_, std::move(retry));
}

void GitExtras::showAffectedFiles(const QString& hash) {
    if (hash.isEmpty() || !requireRepository()) {
        return;
    }
    auto files = std::make_shared<AffectedFiles>();
    repository_->runTask(GitRepository::Lane::Read, this, [files, hash](const GitContext& ctx) {
        *files = readAffectedFiles(ctx, hash);
    }, [this, files, hash] {
        if (!files->error.isEmpty()) {
            emit message(files->error);
            return;
        }
        auto* dialog = new QDialog(window_);
        dialog->setObjectName("gitAffectedFiles");
        dialog->setAttribute(Qt::WA_DeleteOnClose);
        dialog->setWindowTitle(tr("All Affected Files — %1").arg(hash.left(kShortHashLength)));
        dialog->resize(scaled(kAffectedDialogWidth), scaled(kAffectedDialogHeight));
        auto* layout = new QVBoxLayout(dialog);
        auto* search = new QLineEdit(dialog);
        search->setPlaceholderText(tr("Filter affected files"));
        search->setClearButtonEnabled(true);
        auto* list = new QListView(dialog);
        list->setUniformItemSizes(true);
        auto* model = new QStringListModel(files->labels, list);
        list->setModel(model);
        list->setEditTriggers(QAbstractItemView::NoEditTriggers);
        layout->addWidget(search);
        layout->addWidget(list, 1);
        connect(repository_, &GitRepository::rootChanged, dialog, &QDialog::reject);
        auto mapping = std::make_shared<QList<int>>();
        connect(search, &QLineEdit::textChanged, dialog, [files, mapping, model, search](const QString& text) {
            filterAffectedFiles(files, mapping, model, search, text);
        });
        activateOnReturn(list);
        connect(list, &QListView::activated, this, [this, hash, files, mapping](const QModelIndex& index) {
            const int row = mapping->isEmpty() ? index.row() : mapping->value(index.row(), -1);
            if (row >= 0 && row < files->paths.size()) {
                showCommitDiff(hash, files->paths.at(row), files->oldPaths.at(row));
            }
        });
        dialog->show();
        search->setFocus();
    });
}

void GitExtras::showCommitDiff(const QString& hash, const QString& relative, const QString& original) {
    struct Content {
        QString before;
        QString after;
        QString unified;
        QString error;
    };
    auto content = std::make_shared<Content>();
    repository_->runTask(GitRepository::Lane::Read, this, [content, hash, relative, original](const GitContext& ctx) {
        const auto previous = original.isEmpty() ? relative : original;
        const auto read = [](const QByteArray& output) {
            return QString::fromUtf8(output).replace(QStringLiteral("\r\n"), QStringLiteral("\n"));
        };
        const auto before = runGitWorker(ctx, {"cat-file", "blob", hash + "^:" + previous}, {}, kMaxGitPatchBytes);
        const auto after = runGitWorker(ctx, {"cat-file", "blob", hash + u':' + relative}, {}, kMaxGitPatchBytes);
        QStringList args{"--literal-pathspecs", "show", "--diff-merges=first-parent", "--format=%h %an %ad%n%n%s%n",
                         hash, "--", relative};
        if (!original.isEmpty()) {
            args.append(original);
        }
        const auto unified = runGitWorker(ctx, args, {}, kMaxGitPatchBytes);
        if (!unified.ok || (!before.ok && !after.ok) || before.data.contains('\0') || after.data.contains('\0')) {
            content->error = tr("Unable to preview this file as text.");
            return;
        }
        content->before = read(before.data);
        content->after = read(after.data);
        content->unified = read(unified.data);
    }, [this, relative, hash, content] {
        if (!content->error.isEmpty()) {
            emit message(content->error);
            return;
        }
        const auto shortHash = hash.left(kShortHashLength);
        showSideBySideDiff(window_, tr("%1 at %2").arg(relative, shortHash), tr("Before %1").arg(shortHash),
                           content->before, shortHash, content->after, content->unified);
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
        return target && !target->isReadOnly() && !target->isSaving() && target->filePath() == path
               && target->textRevision() == revision;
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
            const int lines = target->document()->blockCount();
            auto hunk = hunkAtLine(diff.hunks, line);
            if (!hunk && line == lines - 1) {
                hunk = hunkAtLine(diff.hunks, lines);
            }
            if (!hunk) {
                emit message(tr("There is no change on this line"));
                return;
            }
            const int end = hunk->currentStart + hunk->currentCount;
            LspPosition start{hunk->currentStart, 0};
            QString text = diff.left.mid(hunk->baseStart, hunk->baseCount).join(u'\n');
            if (end < lines && hunk->baseCount > 0) {
                text += u'\n';
            } else if (end == lines && hunk->currentCount == 0) {
                text.prepend(u'\n');
            } else if (end == lines && hunk->baseCount == 0 && start.line > 0) {
                --start.line;
                start.character = target->document()->findBlockByNumber(start.line).length() - 1;
            }
            target->applyTextEdits({{{start, {end, 0}}, text}});
        });
        watcher->setFuture(QtConcurrent::run([headText, current = target->currentText()] { return compareText(headText, current); }));
    });
}

void GitExtras::stash() {
    if (!requireRepository() || !repository_->prepareWrite(this, saveAll_, [this] { stash(); })) {
        return;
    }
    bool accepted = false;
    const auto expected = repository_->checkpoint();
    const QString text = QInputDialog::getText(window_, tr("Stash Changes"), tr("Message (optional):"), QLineEdit::Normal,
                                               QString(), &accepted);
    if (!accepted || expected != repository_->checkpoint()) {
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
                         connect(repository_, &GitRepository::rootChanged, dialog, &QDialog::reject);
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
    if (!prepareWrite(this, [this, name] { applyStash(name); })) {
        return;
    }
    const auto expected = repository_->checkpoint();
    QMessageBox box(QMessageBox::Question, tr("Unstash"), tr("What should happen to %1?").arg(name), QMessageBox::Cancel, window_);
    QPushButton* pop = box.addButton(tr("Pop"), QMessageBox::AcceptRole);
    QPushButton* apply = box.addButton(tr("Apply"), QMessageBox::AcceptRole);
    QPushButton* drop = box.addButton(tr("Drop"), QMessageBox::DestructiveRole);
    box.setDefaultButton(pop);
    box.exec();
    if (expected != repository_->checkpoint()) {
        return;
    }
    if (box.clickedButton() == pop) {
        repository_->runCommand(tr("Unstash"), {QStringLiteral("stash"), QStringLiteral("pop"), name});
    } else if (box.clickedButton() == apply) {
        repository_->runCommand(tr("Unstash"), {QStringLiteral("stash"), QStringLiteral("apply"), name});
    } else if (box.clickedButton() == drop
               && QMessageBox::question(window_, tr("Drop Stash"), tr("Delete %1 for good?").arg(name)) == QMessageBox::Yes
               && expected == repository_->checkpoint()) {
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
    // 找不到 git 時不會有 finished：不處理的話行程物件留著、使用者也看不到任何結果
    // A missing git never emits finished: without this the process object lingers and the user sees nothing.
    connect(process, &QProcess::errorOccurred, this, [this, process](QProcess::ProcessError error) {
        if (error == QProcess::FailedToStart) {
            emit log(process->errorString());
            process->deleteLater();
            QMessageBox::warning(window_, tr("Get from Version Control"), tr("Cloning failed. See the Log panel for details."));
        }
    });
    connect(process, &QProcess::finished, this, [this, process, target](int exitCode, QProcess::ExitStatus status) {
        process->deleteLater();
        if (exitCode != 0 || status != QProcess::NormalExit) {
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
    process->start(gitExecutable(), {QStringLiteral("clone"), QStringLiteral("--recurse-submodules"), QStringLiteral("--"), url, target});
}

}  // namespace je
