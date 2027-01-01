#include "GitFixture.h"

#include "core/GitParse.h"
#include "core/GitRepository.h"
#include "core/GitWorktrees.h"
#include "core/IntegrationDraft.h"
#include "core/Review.h"
#include "core/WorktreeComparison.h"
#include "core/WorktreeFiles.h"
#include "core/WorktreeOverview.h"
#include "ui/CommitPanel.h"
#include "ui/AgentMonitor.h"
#include "ui/CodeEditor.h"
#include "ui/GitWorktreeDialogs.h"
#include "ui/WorktreeComparisonDialog.h"
#include "ui/WorktreePairs.h"

#include <QApplication>
#include <QCheckBox>
#include <QComboBox>
#include <QDir>
#include <QDialogButtonBox>
#include <QFileSystemWatcher>
#include <QFutureWatcher>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QMenu>
#include <QMessageBox>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QSignalSpy>
#include <QTableWidget>
#include <QTextDocumentFragment>
#include <QTimer>
#include <QTreeView>
#include <QTreeWidget>

#include <algorithm>
#include <utility>

namespace {

constexpr int kTimeoutMs = 20000;
// 總覽讀完後休息所花時間的二十倍，忙碌的電腦上一次要一秒以上
// After reading, the overview rests for twenty times as long, and one reading takes over a second on a busy computer.
constexpr int kRestMs = 90000;

bool readingWorktrees(const QObject& dialog) {
    const auto workers = dialog.findChildren<QFutureWatcherBase*>();
    return std::any_of(workers.cbegin(), workers.cend(), [](const auto* job) { return !job->isFinished(); });
}

QPushButton* button(const QWidget* window, const QString& text) {
    for (QPushButton* candidate : window->findChildren<QPushButton*>()) {
        if (candidate->text() == text) {
            return candidate;
        }
    }
    return nullptr;
}

/// 下一個強制回應視窗出現時處理它 / Deal with the next modal window when it appears.
void whenModal(QObject* context, const std::function<bool(QWidget*)>& handle) {
    auto* timer = new QTimer(context);
    QObject::connect(timer, &QTimer::timeout, context, [timer, handle] {
        QWidget* window = QApplication::activeModalWidget();
        if (window && handle(window)) {
            timer->stop();
        }
    });
    timer->start(20);
}

void answerQuestion(QObject* context, QString* text) {
    whenModal(context, [text](QWidget* window) {
        auto* box = qobject_cast<QMessageBox*>(window);
        if (box) {
            *text = box->text();
            box->button(QMessageBox::Yes)->click();
        }
        return box != nullptr;
    });
}

QTreeWidgetItem* rowOf(QTreeWidget* list, const QString& text, int column) {
    const auto found = list->findItems(text, Qt::MatchExactly, column);
    return found.isEmpty() ? nullptr : found.first();
}

QList<je::IntegrationSelection> changedSegments(const je::WorktreeComparison& comparison) {
    const auto files = je::analyzeOverlaps(comparison, {}, true);
    QList<je::IntegrationSelection> result;
    for (int i = 0; i < files.size(); ++i) {
        for (const auto& part : files.at(i).segments) {
            for (bool right : {false, true}) {
                if ((right ? part.right.text : part.left.text) != part.base.text) {
                    result.append({i, right, part});
                }
            }
        }
    }
    return result;
}

je::IntegrationDraftHooks editorHooks(const TestRepo& dest, const QPointer<je::CodeEditor>& editor) {
    using Access = je::IntegrationDraftHooks::Access;
    return {[root = dest.dir.path(), editor](const QString& project, const QString& path, Access) -> je::CodeEditor* {
                return project == root && editor && path == editor->filePath() ? editor.data() : nullptr;
            },
            [](const je::ChangeRef&) { return QStringLiteral("Task 2"); }};
}

struct DraftFixture {
    TestRepo a, b, dest;
    je::WorktreeComparison pair;
    je::IntegrationCheck check;
    QList<je::IntegrationSelection> selected;
    je::CodeEditor first, other;

    void init(const QString& checkpoints, bool conflicts = false) {
        a.init();
        a.git({"worktree", "add", "-b", "b", b.dir.path()});
        a.git({"worktree", "add", "-b", "dest", dest.dir.path()});
        a.write("example.txt", "one\ntwo\nAlpha\nfour\nfive\nsix\nApple\neight\nnine\nten\n");
        if (conflicts) {
            b.write("example.txt", "one\ntwo\nBeta\nfour\nfive\nsix\nBerry\neight\nnine\nten\n");
        }
        pair = je::compareWorktrees(a.dir.path(), b.dir.path(), checkpoints, {});
        selected = changedSegments(pair);
        check = je::checkIntegration(pair, selected, dest.dir.path(), checkpoints, {}, {});
        QVERIFY2(check.error.isEmpty(), qPrintable(check.error));
        QCOMPARE(check.report.items.size(), conflicts ? 5 : 3);
        QVERIFY(first.loadFile(dest.dir.filePath("example.txt"), nullptr));
        QVERIFY(other.loadFile(dest.dir.filePath("other.txt"), nullptr));
    }

    je::IntegrationDraftHooks hooks() {
        using Access = je::IntegrationDraftHooks::Access;
        return {[this](const QString& project, const QString& path, Access) -> je::CodeEditor* {
                    if (project != dest.dir.path()) {
                        return nullptr;
                    }
                    return path == first.filePath() ? &first : path == other.filePath() ? &other : nullptr;
                }, {}};
    }
};

/// 有一個 submodule 的倉庫 / A repository with one submodule.
struct WithSubmodule {
    TestRepo library;
    TestRepo repo;

    void init() const {
        library.init();
        repo.init();
        repo.git({"-c", "protocol.file.allow=always", "submodule", "--quiet", "add", QDir(library.dir.path()).absolutePath(), "libs/sub lib"});
        repo.git({"commit", "-am", "submodule"});
    }
    QString inside() const { return repo.dir.filePath("libs/sub lib"); }
    void commitInside() const {
        repo.git({"-C", inside(), "-c", "user.name=T", "-c", "user.email=t@example.invalid", "-c", "commit.gpgsign=false", "commit",
                  "--allow-empty", "-m", "moved"});
    }
};

}  // namespace

class TestGitWorktrees : public QObject {
    Q_OBJECT

    QTemporaryDir checkpoints_;

private slots:
    void manualResolutionsRequireAnOpenEditorAndSurvivePausing() {
        DraftFixture source;
        source.init(checkpoints_.path(), true);
        bool opened = false;
        je::IntegrationDraftHooks hooks;
        hooks.editor = [&](const QString&, const QString& path, je::IntegrationDraftHooks::Access access) -> je::CodeEditor* {
            if (path != source.first.filePath()) return nullptr;
            if (access == je::IntegrationDraftHooks::Access::Open) opened = true;
            return opened ? &source.first : nullptr;
        };
        je::IntegrationDraftDialog dialog(nullptr, source.pair, source.check, source.selected, checkpoints_.path(), hooks, 0);
        dialog.setAttribute(Qt::WA_DeleteOnClose, false);
        dialog.show();
        auto* manual = dialog.findChild<QPlainTextEdit*>("adoptionManual");
        auto* use = dialog.findChild<QPushButton*>("adoptionResolve");
        auto* open = dialog.findChild<QPushButton*>("adoptionOpen");
        auto* pause = dialog.findChild<QPushButton*>("adoptionPause");
        QTRY_VERIFY_WITH_TIMEOUT(open->isEnabled(), kTimeoutMs);
        QVERIFY(manual->isReadOnly());
        QVERIFY(!use->isEnabled());
        open->click();
        QTRY_VERIFY_WITH_TIMEOUT(use->isEnabled(), kTimeoutMs);
        QVERIFY(!manual->isReadOnly());
        manual->setPlainText("resolved\n");
        use->click();
        QTRY_VERIFY_WITH_TIMEOUT(use->isEnabled(), kTimeoutMs);
        pause->click();
        QVERIFY(!use->isEnabled());
        pause->click();
        QTRY_VERIFY_WITH_TIMEOUT(use->isEnabled(), kTimeoutMs);
        QCOMPARE(manual->toPlainText(), "resolved\n");
        auto* list = dialog.findChild<QTreeWidget*>("adoptionFiles");
        list->setCurrentItem(list->topLevelItem(1));
        list->setCurrentItem(list->topLevelItem(0));
        QTRY_VERIFY_WITH_TIMEOUT(use->isEnabled(), kTimeoutMs);
        QCOMPARE(manual->toPlainText(), "resolved\n");
    }

    void modalConfirmationPreventsAPendingApplyFromEditingSilently() {
        DraftFixture source;
        source.init(checkpoints_.path());
        je::IntegrationDraftDialog dialog(nullptr, source.pair, source.check, source.selected, checkpoints_.path(), source.hooks(), 0);
        dialog.setAttribute(Qt::WA_DeleteOnClose, false);
        dialog.show();
        auto* confirm = dialog.findChild<QCheckBox*>("adoptionConfirm");
        auto* recheck = dialog.findChild<QPushButton*>("adoptionRecheck");
        QTRY_VERIFY_WITH_TIMEOUT(confirm->isEnabled(), kTimeoutMs);
        const auto before = source.first.currentText();
        confirm->setChecked(true);
        dialog.findChild<QPushButton*>("adoptionApply")->click();
        QDialog modal;
        modal.setWindowModality(Qt::ApplicationModal);
        modal.show();
        QTRY_COMPARE_WITH_TIMEOUT(QApplication::activeModalWidget(), &modal, kTimeoutMs);
        QTRY_VERIFY_WITH_TIMEOUT(recheck->isEnabled(), kTimeoutMs);
        modal.close();
        QCOMPARE(source.first.currentText(), before);
        QVERIFY(!source.first.document()->isModified());
        QVERIFY(!confirm->isEnabled());
        QCOMPARE(source.dest.git({"diff"}), QByteArray());
    }

    void oversizeEditsAndClosedSavedTabsStayDistinctOnRecheck() {
        DraftFixture source;
        source.init(checkpoints_.path());
        auto hooks = source.hooks();
        bool closed = false;
        hooks.editor = [&, find = hooks.editor](const QString& project, const QString& path, je::IntegrationDraftHooks::Access access) {
            return closed && path == source.first.filePath() ? nullptr : find(project, path, access);
        };
        je::IntegrationDraftDialog dialog(nullptr, source.pair, source.check, source.selected, checkpoints_.path(), hooks, 0);
        dialog.setAttribute(Qt::WA_DeleteOnClose, false);
        dialog.show();
        auto* confirm = dialog.findChild<QCheckBox*>("adoptionConfirm");
        auto* recheck = dialog.findChild<QPushButton*>("adoptionRecheck");
        auto* back = dialog.findChild<QPushButton*>("adoptionIntegration");
        auto* list = dialog.findChild<QTreeWidget*>("adoptionFiles");
        QTRY_VERIFY_WITH_TIMEOUT(confirm->isEnabled(), kTimeoutMs);
        confirm->setChecked(true);
        dialog.findChild<QPushButton*>("adoptionApply")->click();
        QTRY_VERIFY_WITH_TIMEOUT(source.first.document()->isModified(), kTimeoutMs);
        QVERIFY(source.first.save(nullptr));
        source.first.insertPlainText(QString(je::kAdoptionBytes + 1, u'x'));
        recheck->click();
        QTRY_VERIFY_WITH_TIMEOUT(recheck->isEnabled(), kTimeoutMs);
        QVERIFY(!back->isEnabled());
        QVERIFY(!list->topLevelItem(0)->text(3).contains("Saved as previewed"));
        source.first.undo();
        QVERIFY(!source.first.document()->isModified());
        QVERIFY(list->topLevelItem(0)->text(3).contains("recheck"));
        closed = true;
        recheck->click();
        QTRY_VERIFY_WITH_TIMEOUT(back->isEnabled(), kTimeoutMs);
        QVERIFY(list->topLevelItem(0)->text(3).contains("Saved as previewed"));
        QString summary;
        answerQuestion(this, &summary);
        dialog.reject();
        QVERIFY(summary.contains("other.txt"));
        QVERIFY(!summary.contains("example.txt"));
    }

    void recheckingCannotReplaceNewerChangesInADifferentTab() {
        DraftFixture source;
        source.init(checkpoints_.path());
        je::IntegrationDraftDialog dialog(nullptr, source.pair, source.check, source.selected, checkpoints_.path(), source.hooks(), 2);
        dialog.setAttribute(Qt::WA_DeleteOnClose, false);
        dialog.show();
        auto* confirm = dialog.findChild<QCheckBox*>("adoptionConfirm");
        auto* recheck = dialog.findChild<QPushButton*>("adoptionRecheck");
        auto* files = dialog.findChild<QTreeWidget*>("adoptionFiles");
        auto* review = dialog.findChild<QPlainTextEdit*>("adoptionReview");
        auto* other = files->topLevelItem(1);
        QCOMPARE(other->text(0), "other.txt");
        QTRY_VERIFY_WITH_TIMEOUT(confirm->isEnabled(), kTimeoutMs);
        confirm->setChecked(true);
        dialog.findChild<QPushButton*>("adoptionApply")->click();
        QTRY_COMPARE_WITH_TIMEOUT(source.other.currentText(), "changed\n", kTimeoutMs);
        files->setCurrentItem(files->topLevelItem(0));
        QTRY_VERIFY_WITH_TIMEOUT(confirm->isEnabled(), kTimeoutMs);
        QVERIFY(source.other.save(nullptr));
        recheck->click();
        source.other.insertPlainText("later\n");
        QTRY_VERIFY_WITH_TIMEOUT(recheck->isEnabled(), kTimeoutMs);
        QVERIFY2(other->text(3).contains("Editor changed"), qPrintable(other->text(3)));
        source.other.undo();
        QCOMPARE(source.other.currentText(), "changed\n");
        QVERIFY(!source.other.document()->isModified());
        recheck->click();
        QTRY_VERIFY_WITH_TIMEOUT(recheck->isEnabled(), kTimeoutMs);
        QVERIFY2(other->text(3).contains("Saved as previewed"), qPrintable(other->text(3)));
        files->setCurrentItem(other);
        QTRY_VERIFY_WITH_TIMEOUT(recheck->isEnabled(), kTimeoutMs);
        QVERIFY2(review->toPlainText().contains("Saved as previewed"), qPrintable(review->toPlainText()));
        source.other.insertPlainText("unsaved\n");
        QVERIFY(!review->toPlainText().contains("Saved as previewed"));
    }

    void closingComparisonIncludesUnvisitedUnsavedTabsAndRespectsCancel() {
        DraftFixture source;
        source.init(checkpoints_.path());
        je::GitWorktree destination;
        destination.path = source.dest.dir.path();
        je::WorktreeComparisonDialog outer(nullptr, source.pair.left.source, {source.pair.right.source, destination},
                                          checkpoints_.path(), false, &source.pair);
        outer.setAttribute(Qt::WA_DeleteOnClose, false);
        outer.show();
        auto* inner = new je::WorktreeIntegrationDialog(&outer, source.pair, source.selected, {destination}, checkpoints_.path(),
                                                       destination.path, {}, source.hooks());
        inner->show();
        auto* preview = inner->findChild<QPushButton*>("previewAdoption");
        QTRY_VERIFY_WITH_TIMEOUT(preview->isEnabled(), kTimeoutMs);
        preview->click();
        auto* draft = inner->findChild<je::IntegrationDraftDialog*>();
        auto* list = draft->findChild<QTreeWidget*>("adoptionFiles");
        QCOMPARE(list->currentItem()->parent(), list->topLevelItem(0));
        source.other.insertPlainText("pending\n");
        const auto before = source.other.currentText();
        QString summary;
        whenModal(&outer, [&](QWidget* widget) {
            auto* question = qobject_cast<QMessageBox*>(widget);
            if (question) {
                summary = question->text();
                question->button(QMessageBox::Cancel)->click();
            }
            return question != nullptr;
        });
        QVERIFY(!outer.close());
        QVERIFY(outer.isVisible() && inner->isVisible() && draft->isVisible());
        QVERIFY2(summary.contains("Unsaved in the editor\nother.txt"), qPrintable(summary));
        QTRY_VERIFY_WITH_TIMEOUT(draft->findChild<QCheckBox*>("adoptionConfirm")->isEnabled(), kTimeoutMs);
        answerQuestion(&outer, &summary);
        QVERIFY(outer.close());
        QCOMPARE(source.other.currentText(), before);
        QVERIFY(source.other.document()->isModified());
        QCOMPARE(source.dest.git({"diff"}), QByteArray());
    }

    void manualTextMustBeReviewedBeforeItCanBeReplaced() {
        DraftFixture source;
        source.init(checkpoints_.path(), true);
        je::IntegrationDraftDialog dialog(nullptr, source.pair, source.check, source.selected, checkpoints_.path(), source.hooks(), 0);
        dialog.setAttribute(Qt::WA_DeleteOnClose, false);
        dialog.show();
        auto* use = dialog.findChild<QPushButton*>("adoptionResolve");
        auto* confirm = dialog.findChild<QCheckBox*>("adoptionConfirm");
        auto* conflict = dialog.findChild<QComboBox*>("adoptionRegion");
        auto* manual = dialog.findChild<QPlainTextEdit*>("adoptionManual");
        QTRY_VERIFY_WITH_TIMEOUT(use->isEnabled(), kTimeoutMs);
        QCOMPARE(conflict->count(), 2);
        for (int i = 0; i < 2; ++i) {
            conflict->setCurrentIndex(i);
            manual->setPlainText(QString("resolved %1\n").arg(i));
            use->click();
            QTRY_VERIFY_WITH_TIMEOUT(use->isEnabled(), kTimeoutMs);
        }
        QVERIFY(confirm->isEnabled());
        conflict->setCurrentIndex(0);
        manual->setPlainText("unfinished\n");
        QVERIFY(!confirm->isEnabled());
        QVERIFY(!conflict->isEnabled());
        for (const auto name : {"adoptionRecheck", "adoptionPause", "adoptionSkip", "adoptionOmit", "adoptionOpen"}) {
            QVERIFY2(!dialog.findChild<QPushButton*>(name)->isEnabled(), name);
        }
        QVERIFY(!dialog.findChild<QTreeWidget*>("adoptionFiles")->isEnabled());
        auto* discard = dialog.findChild<QPushButton*>("adoptionDiscard");
        QVERIFY(discard && discard->isEnabled());
        discard->click();
        QCOMPARE(manual->toPlainText(), "resolved 0\n");
        QVERIFY(confirm->isEnabled());
        conflict->setCurrentIndex(1);
        QCOMPARE(manual->toPlainText(), "resolved 1\n");
        manual->setPlainText("unfinished\n");
        source.first.insertPlainText("typing\n");
        QVERIFY(!use->isEnabled());
        QCOMPARE(manual->toPlainText(), "unfinished\n");
        QVERIFY(discard->isEnabled());
        discard->click();
        QVERIFY(!confirm->isEnabled());
        QVERIFY(dialog.findChild<QPushButton*>("adoptionOpen")->isEnabled());
    }

    void returningToIntegrationRequiresAnExplicitSavedCheckAndPublication() {
        DraftFixture source;
        source.init(checkpoints_.path());
        je::GitWorktree destination;
        destination.path = source.dest.dir.path();
        je::IntegrationReport published;
        je::WorktreeIntegrationDialog dialog(nullptr, source.pair, source.selected, {destination}, checkpoints_.path(),
                                             destination.path, [&](const auto& report) { published = report; }, source.hooks());
        dialog.setAttribute(Qt::WA_DeleteOnClose, false);
        dialog.show();
        auto* preview = dialog.findChild<QPushButton*>("previewAdoption");
        auto* publish = button(&dialog, "Use in Acceptance");
        QTRY_VERIFY_WITH_TIMEOUT(preview->isEnabled(), kTimeoutMs);
        preview->click();
        auto* back = dialog.findChild<QPushButton*>("adoptionIntegration");
        QVERIFY(back && !back->isEnabled());
        auto* confirm = dialog.findChild<QCheckBox*>("adoptionConfirm");
        auto* recheck = dialog.findChild<QPushButton*>("adoptionRecheck");
        QTRY_VERIFY_WITH_TIMEOUT(confirm->isEnabled(), kTimeoutMs);
        confirm->setChecked(true);
        dialog.findChild<QPushButton*>("adoptionApply")->click();
        QTRY_VERIFY_WITH_TIMEOUT(source.first.document()->isModified(), kTimeoutMs);
        recheck->click();
        QTRY_VERIFY_WITH_TIMEOUT(recheck->isEnabled(), kTimeoutMs);
        QVERIFY(!back->isEnabled());
        QVERIFY(source.first.save(nullptr));
        QVERIFY(!back->isEnabled());
        recheck->click();
        QTRY_VERIFY_WITH_TIMEOUT(back->isEnabled(), kTimeoutMs);
        QVERIFY(!publish->isEnabled() && published.items.isEmpty());
        QString summary;
        answerQuestion(this, &summary);
        back->click();
        QTRY_VERIFY_WITH_TIMEOUT(publish->isEnabled(), kTimeoutMs);
        QVERIFY(summary.contains("other.txt"));
        QVERIFY(published.items.isEmpty());
        publish->click();
        QCOMPARE(published.items.size(), 3);
        QVERIFY(published.tree != source.check.report.tree);
        QVERIFY(published.items.first().satisfied());
        QVERIFY(!published.items.last().satisfied());
        QTRY_VERIFY_WITH_TIMEOUT(!readingWorktrees(dialog), kTimeoutMs);
    }

    void previewGuardsTypingAndRechecksTheRemainingFilesAfterSaving() {
        TestRepo a, b, dest;
        a.init();
        a.git({"worktree", "add", "-b", "b", b.dir.path()});
        a.git({"worktree", "add", "-b", "dest", dest.dir.path()});
        a.write("example.txt", "one\ntwo\nA\nfour\nfive\nsix\nseven\neight\nnine\nten\n");
        b.write("example.txt", "one\ntwo\nthree\nfour\nfive\nsix\nB\neight\nnine\nten\n");
        const auto pair = je::compareWorktrees(a.dir.path(), b.dir.path(), checkpoints_.path(), {});
        const auto selected = changedSegments(pair);
        QCOMPARE(selected.size(), 3);
        je::CodeEditor editor;
        QVERIFY(editor.loadFile(dest.dir.filePath("example.txt"), nullptr));
        editor.insertPlainText("local\n");
        const auto before = editor.currentText();
        const auto expected = QString(before).replace("three", "A").replace("seven", "B");
        const auto index = dest.git({"ls-files", "--stage"});
        je::GitWorktree destination;
        destination.path = dest.dir.path();
        je::WorktreeIntegrationDialog dialog(nullptr, pair, selected, {destination}, checkpoints_.path(), destination.path,
                                             [](const auto&) {}, editorHooks(dest, &editor));
        dialog.setAttribute(Qt::WA_DeleteOnClose, false);
        dialog.show();
        auto* preview = dialog.findChild<QPushButton*>("previewAdoption");
        QTRY_VERIFY_WITH_TIMEOUT(preview->isEnabled(), kTimeoutMs);
        preview->click();
        auto* confirm = dialog.findChild<QCheckBox*>("adoptionConfirm");
        auto* apply = dialog.findChild<QPushButton*>("adoptionApply");
        auto* after = dialog.findChild<QPlainTextEdit*>("adoptionAfter");
        auto* list = dialog.findChild<QTreeWidget*>("adoptionFiles");
        QVERIFY(confirm && apply && after && list);
        QCOMPARE(list->topLevelItemCount(), 2);
        QCOMPARE(list->topLevelItem(0)->child(0)->text(2), "Task 2");
        QTRY_VERIFY_WITH_TIMEOUT(confirm->isEnabled(), kTimeoutMs);
        QCOMPARE(after->toPlainText(), expected);
        QVERIFY(!apply->isEnabled());
        confirm->setChecked(true);
        apply->click();
        editor.insertPlainText("later\n");
        QVERIFY(!apply->isEnabled());
        editor.undo();
        QCOMPARE(editor.currentText(), before);
        dialog.findChild<QPushButton*>("adoptionOpen")->click();
        QTRY_VERIFY_WITH_TIMEOUT(confirm->isEnabled(), kTimeoutMs);
        confirm->setChecked(true);
        apply->click();
        apply->click();
        QTRY_COMPARE_WITH_TIMEOUT(editor.currentText(), expected, kTimeoutMs);
        QCOMPARE(dest.git({"ls-files", "--stage"}), index);
        QCOMPARE(dest.git({"diff"}), QByteArray());
        QVERIFY(!button(&dialog, "Use in Acceptance")->isEnabled());
        editor.undo();
        QCOMPARE(editor.currentText(), before);
        editor.redo();
        QCOMPARE(editor.currentText(), expected);
        QVERIFY(editor.save(nullptr));
        dest.write("other.txt", "outside change\n");
        auto* recheck = dialog.findChild<QPushButton*>("adoptionRecheck");
        recheck->click();
        QTRY_VERIFY_WITH_TIMEOUT(recheck->isEnabled(), kTimeoutMs);
        QVERIFY(dialog.findChild<QPlainTextEdit*>("adoptionReview")->toPlainText().contains("Saved as previewed"));
        QCOMPARE(list->topLevelItem(1)->child(0)->text(3), "Original text or context missing");
        QString summary;
        answerQuestion(this, &summary);
        dialog.findChild<QPushButton*>("adoptionClose")->click();
        QVERIFY(summary.contains("other.txt"));
        QCOMPARE(editor.currentText(), expected);
    }

    void manualResolutionsExpireAndClosingTheEditorCancelsApply() {
        TestRepo a, b, dest;
        a.init();
        a.git({"checkout", "--", "."});
        a.git({"worktree", "add", "-b", "b", b.dir.path()});
        a.git({"worktree", "add", "-b", "dest", dest.dir.path()});
        a.write("other.txt", "left\nother\n");
        b.write("other.txt", "right\nother\n");
        const auto pair = je::compareWorktrees(a.dir.path(), b.dir.path(), checkpoints_.path(), {});
        const auto selected = changedSegments(pair);
        const auto check = je::checkIntegration(pair, selected, dest.dir.path(), checkpoints_.path(), {}, {});
        auto editor = std::make_unique<je::CodeEditor>();
        QVERIFY(editor->loadFile(dest.dir.filePath("other.txt"), nullptr));
        je::IntegrationDraftDialog dialog(nullptr, pair, check, selected, checkpoints_.path(), editorHooks(dest, editor.get()), 0);
        dialog.setAttribute(Qt::WA_DeleteOnClose, false);
        dialog.resize(660, 600);
        dialog.show();
        auto* use = dialog.findChild<QPushButton*>("adoptionResolve");
        auto* confirm = dialog.findChild<QCheckBox*>("adoptionConfirm");
        auto* apply = dialog.findChild<QPushButton*>("adoptionApply");
        auto* list = dialog.findChild<QTreeWidget*>("adoptionFiles");
        auto* status = dialog.findChild<QLabel*>("adoptionStatus");
        QTRY_VERIFY_WITH_TIMEOUT(use->isEnabled(), kTimeoutMs);
        QVERIFY(dialog.width() <= 660);
        QVERIFY(!confirm->isEnabled());
        dialog.findChild<QPlainTextEdit*>("adoptionManual")->setPlainText("combined\n");
        use->click();
        QTRY_VERIFY_WITH_TIMEOUT(confirm->isEnabled(), kTimeoutMs);
        QCOMPARE(dialog.findChild<QPlainTextEdit*>("adoptionAfter")->toPlainText(), "combined\nother\n");
        list->topLevelItem(0)->child(1)->setCheckState(0, Qt::Unchecked);
        QTRY_VERIFY_WITH_TIMEOUT(confirm->isEnabled(), kTimeoutMs);
        QVERIFY(status->text().contains("Review manual resolutions again"));
        QCOMPARE(dialog.findChild<QPlainTextEdit*>("adoptionAfter")->toPlainText(), "left\nother\n");
        confirm->setChecked(true);
        apply->click();
        editor.reset();
        QTRY_VERIFY_WITH_TIMEOUT(!apply->isEnabled() && status->text().contains("document changed"), kTimeoutMs);
        QCOMPARE(dest.git({"diff"}), QByteArray());
    }

    void adoptionBatchIsolatesInvalidFilesAndStopsOnCancellation() {
        DraftFixture source;
        source.init(checkpoints_.path());
        QList<je::ChangeRef> first, second;
        for (const auto& item : source.check.report.items) {
            (item.path == "example.txt" ? first : second).append(je::changeRef(source.check.report, item));
        }
        QCOMPARE(first.size(), 2);
        QCOMPARE(second.size(), 1);
        const auto token = std::make_shared<std::atomic_bool>(false);
        const auto batch = [&](const QList<QList<je::ChangeRef>>& groups) {
            return je::readAdoptionFiles(source.pair, source.check, source.selected, groups, token);
        };
        const QList<QList<je::ChangeRef>> files{second, first};
        const auto opened = batch(files);
        QCOMPARE(opened.size(), 2);
        QVERIFY2(opened.first().error.isEmpty(), qPrintable(opened.first().error));
        QVERIFY2(opened.last().error.isEmpty(), qPrintable(opened.last().error));
        QCOMPARE(opened.first().path, source.other.filePath());
        QCOMPARE(opened.last().inputs.parts.size(), 2);
        auto mixed = batch({first + second, second, {}});
        QCOMPARE(mixed.size(), 3);
        QVERIFY(!mixed.first().error.isEmpty() && !mixed.last().error.isEmpty());
        QCOMPARE(mixed.at(1).digests, opened.first().digests);
        source.dest.write("other.txt", "edited during recheck\n");
        const auto changed = batch(files);
        QCOMPARE(changed.size(), 2);
        QVERIFY(!changed.first().error.isEmpty());
        QCOMPARE(changed.last().digests, opened.last().digests);
        QVERIFY(batch(QList<QList<je::ChangeRef>>(je::kAdoptionFiles + 1, first)).isEmpty());
        QVERIFY(batch({QList<je::ChangeRef>(je::kAdoptionChanges + 1, first.first())}).isEmpty());
        token->store(true);
        QVERIFY(batch(files).isEmpty());
    }

    void adoptionReadsTheSelectedVersionsAndRebindsOnlyAfterASave() {
        TestRepo a, b, dest;
        a.init();
        a.git({"worktree", "add", "-b", "b", b.dir.path()});
        a.git({"worktree", "add", "-b", "dest", dest.dir.path()});
        a.write("other.txt", "added\nother\n");
        dest.write("other.txt", "other\r\n");
        const auto pair = je::compareWorktrees(a.dir.path(), b.dir.path(), checkpoints_.path(), {});
        const auto analysis = je::analyzeOverlaps(pair, {}, true);
        const int index = pair.rows.at(0).left->path == "other.txt" ? 0 : 1;
        QCOMPARE(analysis.at(index).segments.size(), 1);
        const QList<je::IntegrationSelection> selected{{index, false, analysis.at(index).segments.first()}};
        const auto sample = [&] { return je::checkIntegration(pair, selected, dest.dir.path(), checkpoints_.path(), {}, {}); };
        const auto initial = sample();
        QCOMPARE(initial.report.items.size(), 1);
        const auto ref = je::changeRef(initial.report, initial.report.items.first());
        const auto read = [&] { return je::readAdoptionFile(pair, initial, selected, {ref}, {}); };
        const auto file = read();
        QVERIFY2(file.error.isEmpty(), qPrintable(file.error));
        QCOMPARE(file.inputs.saved, "other\n");
        QCOMPARE(file.separator, "\r\n");
        const auto plan = je::planAdoption(file.inputs, file.inputs.saved);
        QCOMPARE(plan.preview, "added\nother\n");
        dest.write("other.txt", "added\r\nother\r\nlocal\r\n");
        QVERIFY(!read().error.isEmpty());
        const auto updated = sample();
        QCOMPARE(je::matchingChange(updated.report, ref), -1);
        QCOMPARE(je::matchingSourceRange(updated.report, ref), 0);
        QCOMPARE(je::replacementRange(updated.report, ref), 0);
        auto changed = je::reviewAdoption(file.inputs, plan, "added\nother\nlocal\n", updated.report);
        QVERIFY(!changed.exact);
        QVERIFY(changed.missing.isEmpty());
        QCOMPARE(changed.differences.size(), 1);
        b.write("other.txt", "new version\n");
        const auto different = sample().report;
        QCOMPARE(je::matchingSourceRange(different, ref), -1);
        QCOMPARE(je::replacementRange(different, ref), -1);
    }

    void adoptionRejectsModeChangesInvalidUtf8AndStaleSegments() {
        TestRepo a, b, dest;
        a.init();
        a.git({"worktree", "add", "-b", "b", b.dir.path()});
        a.git({"worktree", "add", "-b", "dest", dest.dir.path()});
        const auto pair = je::compareWorktrees(a.dir.path(), b.dir.path(), checkpoints_.path(), {});
        const auto analysis = je::analyzeOverlaps(pair, {}, true);
        const int index = pair.rows.at(0).left->path == "other.txt" ? 0 : 1;
        QList<je::IntegrationSelection> selected{{index, false, analysis.at(index).segments.first()}};
        const auto sample = [&] { return je::checkIntegration(pair, selected, dest.dir.path(), checkpoints_.path(), {}, {}); };
        auto check = sample();
        const auto read = [&] {
            const auto ref = je::changeRef(check.report, check.report.items.first());
            return je::readAdoptionFile(pair, check, selected, {ref}, {});
        };
        QVERIFY(read().error.isEmpty());
        selected.first().segment->left.text = "fabricated";
        QVERIFY(!read().error.isEmpty());
        selected.first().segment = analysis.at(index).segments.first();
        dest.write("other.txt", QByteArray::fromHex("ff0a"));
        check = sample();
        QVERIFY(!read().error.isEmpty());
        dest.write("other.txt", "other\n");
        dest.git({"config", "core.filemode", "false"});
        dest.git({"update-index", "--chmod=+x", "other.txt"});
        check = sample();
        QVERIFY(!read().error.isEmpty());
    }

    void integrationDialogPublishesOnlyExplainedDecisions() {
        TestRepo repo, b, dest;
        repo.init();
        repo.git({"worktree", "add", "-b", "b", b.dir.path()});
        repo.git({"worktree", "add", "-b", "dest", dest.dir.path()});
        b.write("other.txt", "alternative\n");
        dest.write("other.txt", "manual\n");
        je::GitRepository repository;
        repository.setProjectRoot(dest.dir.path());
        QTRY_VERIFY_WITH_TIMEOUT(repository.hasStatus(), kTimeoutMs);
        je::IntegrationReport report;
        je::GitWorktreesDialog::Hooks hooks{{}, {}, checkpoints_.path()};
        hooks.integration = [&](const je::IntegrationReport& value) { report = value; };
        je::GitWorktreesDialog dialog(nullptr, &repository, hooks);
        dialog.setAttribute(Qt::WA_DeleteOnClose, false);
        dialog.show();
        auto* list = dialog.findChild<QTreeWidget*>();
        QTRY_COMPARE_WITH_TIMEOUT(list->topLevelItemCount(), 3, kTimeoutMs);
        list->setCurrentItem(rowOf(list, "main", 1));
        button(&dialog, "Compare…")->click();
        auto* choices = dialog.findChild<QComboBox*>();
        QVERIFY(choices);
        choices->setCurrentIndex(choices->findData(b.dir.path()));
        auto* files = dialog.findChild<QTreeWidget*>("worktreeComparisonFiles");
        QVERIFY(files);
        QTRY_COMPARE_WITH_TIMEOUT(files->topLevelItemCount(), 3, kTimeoutMs);
        auto* file = files->topLevelItem(0)->child(0);
        QVERIFY(file && file->text(0) == "other.txt");
        file->setCheckState(1, Qt::Checked);
        button(files->window(), "Check Integration…")->click();
        auto* results = dialog.findChild<QTreeWidget*>("integrationItems");
        QVERIFY(results);
        auto* refresh = button(results->window(), "Cancel");
        QVERIFY(refresh);
        refresh->click();
        refresh->click();
        QTRY_COMPARE_WITH_TIMEOUT(results->topLevelItemCount(), 1, kTimeoutMs);
        auto* decision = dialog.findChild<QComboBox*>("integrationDecision");
        auto* reason = dialog.findChild<QLineEdit*>("integrationReason");
        auto* publish = button(results->window(), "Use in Acceptance");
        QVERIFY(decision && reason && publish);
        decision->setCurrentText("Equivalent");
        QVERIFY(!publish->isEnabled());
        reason->setText("verified manually");
        QVERIFY(publish->isEnabled());
        QTRY_VERIFY_WITH_TIMEOUT(!readingWorktrees(dialog), kTimeoutMs);
        publish->click();
        QCOMPARE(report.items.size(), 1);
        QCOMPARE(report.destination, dest.dir.path());
        QCOMPARE(report.items.first().status, je::IntegrationStatus::Different);
        QVERIFY(report.items.first().satisfied());
        QCOMPARE(report.items.first().reason, QString("verified manually"));
    }

    void matrixUsesEachPairsOwnBaseAndRefreshesOneTree() {
        TestRepo repo, b, c;
        repo.init();
        repo.git({"checkout", "--", "."});
        repo.git({"worktree", "add", "-b", "c", c.dir.path()});
        repo.write("total.py", "shared\n");
        repo.git({"add", "."});
        repo.git({"commit", "-m", "parent"});
        repo.git({"worktree", "add", "-b", "b", b.dir.path()});
        repo.write("price.py", "price\n");
        b.write("refund.py", "refund\n");
        c.write("total.py", "other\n");
        je::GitRepository repository;
        repository.setProjectRoot(repo.dir.path());
        QTRY_VERIFY_WITH_TIMEOUT(repository.hasStatus(), kTimeoutMs);
        je::GitWorktreesDialog dialog(nullptr, &repository, {{}, {}, checkpoints_.path()});
        dialog.setAttribute(Qt::WA_DeleteOnClose, false);
        dialog.show();
        auto* list = dialog.findChild<QTreeWidget*>();
        QTRY_COMPARE_WITH_TIMEOUT(list->topLevelItemCount(), 3, kTimeoutMs);
        for (int i = 0; i < 3; ++i) {
            list->topLevelItem(i)->setCheckState(0, Qt::Checked);
        }
        auto* open = button(&dialog, "Compare Pairs…");
        QVERIFY(open && open->isEnabled());
        open->click();
        auto* grid = dialog.findChild<QTableWidget*>("worktreePairs");
        QVERIFY(grid);
        auto* filter = dialog.findChild<QLineEdit*>("pairPath");
        auto* tree = dialog.findChild<QComboBox*>("refreshTree");
        QVERIFY(filter && tree);
        filter->setText("total.py");
        const int other = tree->findData(c.dir.path());
        QVERIFY(other == 1 || other == 2);
        const int sibling = 3 - other;
        auto* cell = grid->item(0, sibling);
        QTRY_VERIFY_WITH_TIMEOUT(cell->text().contains("Both 0"), kTimeoutMs);
        QTRY_VERIFY_WITH_TIMEOUT(grid->item(0, other)->text().contains("Both 1"), kTimeoutMs);
        QTRY_VERIFY_WITH_TIMEOUT(grid->item(1, 2)->text().contains("Both 1"), kTimeoutMs);
        QVERIFY(!(cell->flags() & Qt::ItemIsEnabled));
        QVERIFY(grid->item(0, other)->flags() & Qt::ItemIsEnabled);
        c.write("total.py", "shared\n");
        tree->setCurrentIndex(other);
        auto* reload = button(grid->window(), "Refresh Tree");
        reload->click();
        button(grid->window(), "Cancel Queue")->click();
        reload->click();
        QVERIFY(cell->text().contains("Both 0"));
        QTRY_VERIFY_WITH_TIMEOUT(grid->item(0, other)->text().contains("Same 1"), kTimeoutMs);
        QTRY_VERIFY_WITH_TIMEOUT(grid->item(1, 2)->text().contains("Same 1"), kTimeoutMs);
        grid->setCurrentCell(0, other);
        button(grid->window(), "Open Pair…")->click();
        auto* files = dialog.findChild<QTreeWidget*>("worktreeComparisonFiles");
        QVERIFY(files && files->topLevelItem(0)->childCount() == 1);
        QCOMPARE(files->topLevelItem(0)->child(0)->text(0), QString("total.py"));
    }

    void rejectMultipleBestBasesAndMissingTrees() {
        TestRepo repo, b;
        repo.init();
        repo.git({"worktree", "add", "-b", "b", b.dir.path()});
        repo.git({"commit", "-am", "left"});
        b.git({"commit", "--allow-empty", "-m", "right"});
        repo.git({"branch", "before"});
        repo.git({"merge", "--no-edit", "b"});
        b.git({"merge", "--no-edit", "before"});
        const auto compare = [&] { return je::compareWorktrees(repo.dir.path(), b.dir.path(), checkpoints_.path(), {}); };
        QVERIFY(compare().error.contains("more than one"));
        QVERIFY(b.dir.remove());
        QVERIFY(!compare().error.isEmpty());
    }

    void checkIntegrationByContentsAndRefreshDecisions() {
        using Status = je::IntegrationStatus;
        TestRepo repo, b, dest;
        repo.init();
        repo.git({"worktree", "add", "-b", "b", b.dir.path()});
        repo.git({"worktree", "add", "-b", "dest", dest.dir.path()});
        b.write("test.py", "assert cap\n");
        repo.git({"rm", "-f", "other.txt"});
        repo.write("bin", QByteArray("a\0b", 3));
        dest.write("bin", QByteArray("a\0c", 3));
        dest.write("example.txt", "manual\n");
        dest.git({"rm", "other.txt"});
        const auto pair = je::compareWorktrees(repo.dir.path(), b.dir.path(), checkpoints_.path(), {});
        QList<je::IntegrationSelection> selected;
        for (qsizetype i = 0; i < pair.rows.size(); ++i) {
            selected.append(je::IntegrationSelection{i, bool(pair.rows.at(i).right), {}});
        }
        const auto check = [&](const je::IntegrationReport& previous = {}) {
            return je::checkIntegration(pair, selected, dest.dir.path(), checkpoints_.path(), previous, {});
        };
        const auto before = dest.git({"ls-files", "--stage"});
        auto report = check().report;
        QCOMPARE(report.items.size(), 4);
        QVERIFY(je::integrationCurrent(report, checkpoints_.path()));
        QCOMPARE(dest.git({"ls-files", "--stage"}), before);
        for (auto& item : report.items) {
            const auto expected = item.path == "test.py" ? Status::Missing : item.path == "other.txt" ? Status::Same : Status::Different;
            QCOMPARE(item.status, expected);
            item.decision = je::IntegrationDecision::Equivalent;
            item.reason = "reviewed";
        }
        auto prior = report;
        prior.roots[2].branch += "-previous";
        const auto switched = check(prior).report;
        QCOMPARE(switched.items.size(), report.items.size());
        for (const auto& item : switched.items) {
            QVERIFY(item.changed && item.reason.isEmpty() && item.decision == je::IntegrationDecision::Pending);
        }
        dest.write("other.txt", "rebuilt\n");
        dest.write("bin", QByteArray("a\0b", 3));
        const auto afterWrite = je::checkIntegrationVersions(report, checkpoints_.path());
        QVERIFY(afterWrite.left && afterWrite.right && !afterWrite.destination && !afterWrite.current());
        auto refreshed = check(report).report;
        QCOMPARE(refreshed.items.size(), 4);
        for (const auto& item : std::as_const(refreshed.items)) {
            QCOMPARE(item.changed, item.path == "other.txt" || item.path == "bin");
            QCOMPARE(item.reason.isEmpty(), item.changed);
            if (item.path == "other.txt") {
                QCOMPARE(item.status, Status::Different);
            } else if (item.path == "bin") {
                QCOMPARE(item.status, Status::Same);
            }
        }
        repo.write("example.txt", "other revision\n");
        const auto afterEdit = je::checkIntegrationVersions(refreshed, checkpoints_.path());
        QVERIFY(!afterEdit.left && afterEdit.right && afterEdit.destination && !afterEdit.current());
        const auto stale = check(refreshed).report;
        for (const auto& item : stale.items) {
            if (item.path == "example.txt") {
                QVERIFY(item.changed && !item.satisfied() && item.reason.isEmpty());
                QCOMPARE(item.status, Status::Unknown);
            }
        }
    }

    void worktreeBatchesKeepEachDestinationAndSelectionInOrder() {
        TestRepo a, b, dest;
        a.init();
        constexpr int count = 18;
        const auto name = [](int n) { return QStringLiteral("series-%1.txt").arg(n); };
        for (int i = 0; i < count; ++i) a.write(name(i), "one\ntwo\nthree\nfour\nfive\n");
        a.git({"add", "."});
        a.git({"commit", "-m", "series"});
        a.git({"worktree", "add", "-b", "b", b.dir.path()});
        a.git({"worktree", "add", "-b", "dest", dest.dir.path()});
        for (int i = 0; i < count; ++i) {
            const auto text = "one\nchanged " + QByteArray::number(i) + "\nthree\nfour\nfive\n";
            (i % 2 ? b : a).write(name(i), text);
            if (i % 3 == 0) dest.write(name(i), text + "local\n");
        }
        const auto pair = je::compareWorktrees(a.dir.path(), b.dir.path(), checkpoints_.path(), {});
        QCOMPARE(pair.rows.size(), count);
        auto selected = changedSegments(pair);
        QCOMPARE(selected.size(), count);
        std::reverse(selected.begin(), selected.end());
        const auto check = je::checkIntegration(pair, selected, dest.dir.path(), checkpoints_.path(), {}, {});
        QVERIFY2(check.error.isEmpty(), qPrintable(check.error));
        QCOMPARE(check.report.items.size(), count);
        for (int row = 0; row < count; ++row) {
            const auto& item = check.report.items.at(row);
            const auto& selection = selected.at(row);
            const auto& origin = pair.rows.at(selection.row);
            QCOMPARE(item.path, (selection.right ? origin.right : origin.left)->path);
            const auto index = item.path.section('-', 1).section('.', 0, 0).toInt();
            QCOMPARE(item.status, index % 3 == 0 ? je::IntegrationStatus::Same : je::IntegrationStatus::Missing);
        }
        const auto stop = std::make_shared<std::atomic_bool>(true);
        QVERIFY(je::analyzeOverlaps(pair, stop, true).isEmpty());
        QVERIFY(je::checkIntegration(pair, selected, dest.dir.path(), checkpoints_.path(), {}, stop).report.items.isEmpty());
    }

    void integrationSegmentsRespectLocationRepetitionAndMode() {
        using Status = je::IntegrationStatus;
        TestRepo repo, b, dest;
        repo.init();
        repo.git({"worktree", "add", "-b", "b", b.dir.path()});
        repo.git({"worktree", "add", "-b", "dest", dest.dir.path()});
        repo.write("other.txt", "adopted\nother\n");
        b.write("other.txt", "different\nother\n");
        dest.write("other.txt", "adopted\nother\nmerged\n");
        const auto pair = je::compareWorktrees(repo.dir.path(), b.dir.path(), checkpoints_.path(), {});
        const auto analysis = je::analyzeOverlaps(pair, {});
        const auto index = pair.rows.at(0).right ? 0 : 1;
        QCOMPARE(analysis.at(index).segments.size(), 1);
        const QList<je::IntegrationSelection> selected{{index, false, analysis.at(index).segments.first()}};
        const auto check = [&] {
            return je::checkIntegration(pair, selected, dest.dir.path(), checkpoints_.path(), {}, {}).report.items.value(0).status;
        };
        QCOMPARE(check(), Status::Same);
        dest.write("other.txt", "adopted\nother\nadopted\n");
        QCOMPARE(check(), Status::Unknown);
        dest.write("other.txt", "other\n");
        QCOMPARE(check(), Status::Missing);
        dest.write("other.txt", "adopted\nother\n");
        dest.git({"config", "core.filemode", "false"});
        dest.git({"update-index", "--chmod=+x", "other.txt"});
        QCOMPARE(check(), Status::Different);
    }

    void overlapUsesAncestorCoordinates() {
        using Kind = je::OverlapSegment::Kind;
        QString base;
        for (int i = 1; i <= 20; ++i) {
            base += QString::number(i) + u'\n';
        }
        const QString left = "a\nb\n" + QString(base).replace("10\n", "L\n");
        const auto together = je::classifyOverlap(base, left, QString(base).replace("10\n", "R\n"));
        QCOMPARE(together.segments.size(), 2);
        const auto& edit = together.segments.last();
        QCOMPARE(edit.kind, Kind::Overlap);
        QCOMPARE(edit.base.start, 9);
        QCOMPARE(edit.left.start, 11);
        QCOMPARE(edit.right.start, 9);
        QCOMPARE(edit.left.text, QString("L\n"));
        const auto apart = je::classifyOverlap(base, left, QString(base).replace("12\n", "R\n"));
        QCOMPARE(apart.segments.size(), 3);
        for (const auto& segment : apart.segments) {
            QCOMPARE(segment.kind, Kind::Separate);
        }
        QVERIFY(!je::classifyOverlap(base, left, "new", 1).reason.isEmpty());
    }

    void overlapHandlesGapsAndSharedResults() {
        using Kind = je::OverlapSegment::Kind;
        const QString base = "a\nb\nc\n";
        auto result = je::classifyOverlap(base, "a\nx\nb\nc\n", "a\ny\nb\nc\n");
        QCOMPARE(result.segments.size(), 1);
        QCOMPARE(result.segments.first().kind, Kind::Overlap);
        QCOMPARE(result.segments.first().base.count, 0);
        QCOMPARE(result.segments.first().base.start, 1);
        result = je::classifyOverlap(base, "a\nx\nb\nc\n", "a\ny\nc\n");
        QCOMPARE(result.segments.size(), 2);
        QCOMPARE(result.segments.first().kind, Kind::Adjacent);
        QCOMPARE(result.segments.last().left.start, 2);
        result = je::classifyOverlap(base, "a\nx\nb\nc\n", "c\n");
        QCOMPARE(result.segments.first().kind, Kind::Overlap);
        QCOMPARE(result.segments.first().right.count, 0);
        QCOMPARE(result.segments.first().left.text, QString("a\nx\nb\n"));
        result = je::classifyOverlap(base, "A\nb\nC\n", "A\nb\nc\n");
        QCOMPARE(result.segments.first().kind, Kind::Same);
        QCOMPARE(result.segments.last().kind, Kind::Separate);
        QCOMPARE(je::classifyOverlap(base, "", "x\nb\ny\n").segments.size(), 1);
    }

    void coordinateSelectedOverlap() {
        TestRepo repo, linked;
        repo.init();
        repo.git({"worktree", "add", "-b", "topic", linked.dir.path()});
        linked.write("other.txt", "private text\n");
        je::GitRepository repository;
        repository.setProjectRoot(repo.dir.path());
        QTRY_VERIFY_WITH_TIMEOUT(repository.hasStatus(), kTimeoutMs);
        QList<je::Coordination> drafts;
        je::GitWorktreesDialog::Hooks hooks{{}, {}, checkpoints_.path()};
        hooks.coordinate = [&](const je::Coordination& value) { drafts.append(value); };
        je::GitWorktreesDialog dialog(nullptr, &repository, hooks);
        dialog.setAttribute(Qt::WA_DeleteOnClose, false);
        dialog.show();
        auto* list = dialog.findChild<QTreeWidget*>();
        QTRY_COMPARE_WITH_TIMEOUT(list->topLevelItemCount(), 2, kTimeoutMs);
        list->setCurrentItem(rowOf(list, "main", 1));
        button(&dialog, "Compare…")->click();
        auto* files = dialog.findChild<QTreeWidget*>("worktreeComparisonFiles");
        QVERIFY(files);
        QTRY_COMPARE_WITH_TIMEOUT(files->topLevelItemCount(), 3, kTimeoutMs);
        auto* analyze = button(files->window(), "Analyze Overlaps");
        QVERIFY(analyze);
        auto* pair = files->topLevelItem(0)->child(0);
        QCOMPARE(pair->childCount(), 0);
        analyze->click();
        analyze->click();
        QCOMPARE(pair->childCount(), 0);
        analyze->click();
        QTRY_COMPARE_WITH_TIMEOUT(pair->childCount(), 1, kTimeoutMs);
        files->setCurrentItem(pair->child(0));
        pair->child(0)->setCheckState(0, Qt::Checked);
        auto* note = files->window()->findChild<QLineEdit*>("coordinationNote");
        QVERIFY(note);
        note->setText("keep precision");
        auto* review = button(files->window(), "Review Coordination…");
        QVERIFY(review && review->isEnabled());
        review->click();
        QTRY_COMPARE(drafts.size(), 1);
        QVERIFY(!dialog.isVisible());
        const auto& draft = drafts.first();
        QCOMPARE(draft.items.size(), 1);
        QVERIFY(draft.items.first().contains("keep precision"));
        QVERIFY(draft.items.first().contains("other.txt"));
        QVERIFY(!draft.items.first().contains("private text"));
        QVERIFY(je::coordinationCurrent(draft, checkpoints_.path()));
        linked.write("other.txt", "later\n");
        QVERIFY(!je::coordinationCurrent(draft, checkpoints_.path()));
    }

    void compareCommittedAndLocalVersions() {
        TestRepo repo, linked;
        repo.init();
        const QString first = repo.dir.path(), second = linked.dir.path();
        const QString base = QString::fromLatin1(repo.git({"rev-parse", "HEAD"}).trimmed());
        repo.git({"worktree", "add", "-b", "topic", second});
        repo.git({"checkout", "--", "example.txt"});
        repo.git({"mv", "example.txt", "renamed.txt"});
        repo.git({"commit", "-am", "first"});
        repo.write("same.py", "identical");
        linked.write("same.py", "identical");
        repo.write("A.txt", "only A");
        linked.write("B.txt", "only B");
        linked.write("example.txt", "edited");
        linked.write("other.txt", "second");
        linked.git({"add", "other.txt"});
        const QByteArray before = repo.git({"status", "--porcelain"});
        const QByteArray staged = linked.git({"ls-files", "--stage"});
        const auto comparison = je::compareWorktrees(first, second, checkpoints_.path(), {});
        QVERIFY2(comparison.error.isEmpty(), qPrintable(comparison.error));
        QCOMPARE(comparison.base, base);
        QCOMPARE(comparison.rows.size(), 5);
        int paired = 0, identical = 0;
        for (const auto& row : comparison.rows) {
            if (row.left && row.right) {
                ++paired;
                if (row.sameResult()) {
                    ++identical;
                    QCOMPARE(row.left->path, QString("same.py"));
                    auto executable = row;
                    executable.right->newMode = "100755";
                    QVERIFY(!executable.sameResult());
                }
                if (row.right->path == "example.txt") {
                    QCOMPARE(row.left->path, QString("renamed.txt"));
                }
            }
        }
        QCOMPARE(paired, 3);
        QCOMPARE(identical, 1);
        QCOMPARE(repo.git({"status", "--porcelain"}), before);
        QCOMPARE(linked.git({"ls-files", "--stage"}), staged);
        QCOMPARE(linked.git({"rev-parse", "HEAD"}).trimmed(), base.toLatin1());
    }

    void distinguishDeletedEmptyAndSkippedFiles() {
        TestRepo repo, linked;
        repo.init();
        repo.git({"worktree", "add", "-b", "topic", linked.dir.path()});
        repo.git({"rm", "-f", "example.txt", "other.txt"});
        linked.write("example.txt", {});
        linked.git({"rm", "other.txt"});
        repo.write("big", QByteArray(5 * 1024 * 1024, 'x'));
        const auto comparison = je::compareWorktrees(repo.dir.path(), linked.dir.path(), checkpoints_.path(), {});
        QVERIFY2(comparison.error.isEmpty(), qPrintable(comparison.error));
        QVERIFY(comparison.incomplete);
        QCOMPARE(comparison.rows.size(), 2);
        const auto& row = comparison.rows.first();
        QVERIFY(row.left && row.right && !row.sameResult());
        QVERIFY(comparison.rows.last().sameResult());
        using Kind = je::WorktreeContent::Kind;
        QCOMPARE(je::worktreeContent(comparison.left, *row.left).kind, Kind::Deleted);
        QCOMPARE(je::worktreeContent(comparison.right, *row.right).kind, Kind::Empty);
        auto gone = *row.right;
        gone.newBlob = QByteArray(40, '0');
        QCOMPARE(je::worktreeContent(comparison.right, gone).kind, Kind::Unavailable);
    }

    void compareOnlyDifferentWorktreesOfOneRepository() {
        TestRepo a, b;
        a.init();
        b.init();
        const auto cancelled = std::make_shared<std::atomic_bool>(true);
        QVERIFY(!je::compareWorktrees(a.dir.path(), b.dir.path(), checkpoints_.path(), cancelled).error.isEmpty());
        QVERIFY(!je::compareWorktrees(a.dir.path(), b.dir.path(), checkpoints_.path(), {}).error.isEmpty());
        QVERIFY(!je::compareWorktrees(a.dir.path(), a.dir.path(), checkpoints_.path(), {}).error.isEmpty());
        TestRepo linked;
        a.git({"worktree", "add", "-b", "topic", linked.dir.path()});
        linked.git({"checkout", "--orphan", "unrelated"});
        const auto compare = [&] { return je::compareWorktrees(a.dir.path(), linked.dir.path(), checkpoints_.path(), {}); };
        QVERIFY(!compare().error.isEmpty());
        linked.git({"commit", "-m", "orphan"});
        QVERIFY(compare().error.contains("no common ancestor"));
    }

    void compareDialogUsesBothSnapshots() {
        TestRepo repo, linked;
        repo.init();
        repo.git({"worktree", "add", "-b", "topic", linked.dir.path()});
        linked.write("other.txt", "different");
        linked.write("example.txt", "temporary");
        je::GitRepository repository;
        repository.setProjectRoot(repo.dir.path());
        QTRY_VERIFY_WITH_TIMEOUT(repository.hasStatus(), kTimeoutMs);
        je::GitWorktreesDialog dialog(nullptr, &repository, {{}, {}, checkpoints_.path()});
        dialog.setAttribute(Qt::WA_DeleteOnClose, false);
        dialog.show();
        auto* list = dialog.findChild<QTreeWidget*>();
        QTRY_COMPARE_WITH_TIMEOUT(list->topLevelItemCount(), 2, kTimeoutMs);
        list->setCurrentItem(rowOf(list, "main", 1));
        auto* compare = button(&dialog, "Compare…");
        QVERIFY(compare && compare->isEnabled());
        compare->click();
        auto* files = dialog.findChild<QTreeWidget*>("worktreeComparisonFiles");
        QVERIFY(files);
        QTRY_COMPARE_WITH_TIMEOUT(files->topLevelItemCount(), 3, kTimeoutMs);
        QCOMPARE(files->topLevelItem(0)->childCount(), 2);
        files->setCurrentItem(files->topLevelItem(0)->child(0));
        files->setCurrentItem(files->topLevelItem(0)->child(1));
        QTRY_VERIFY_WITH_TIMEOUT(dialog.findChild<QPlainTextEdit*>("diffRight"), kTimeoutMs);
        const auto* left = dialog.findChild<QPlainTextEdit*>("diffLeft");
        const auto* right = dialog.findChild<QPlainTextEdit*>("diffRight");
        QVERIFY(left && left->isReadOnly() && right->isReadOnly());
        QTRY_VERIFY_WITH_TIMEOUT(left->toPlainText().contains("changed"), kTimeoutMs);
        QVERIFY(right->toPlainText().contains("different"));
        QCOMPARE(list->currentItem()->text(1), QString("main"));
        linked.git({"branch", "-m", "revised"});
        linked.write("other.txt", "refreshed");
        auto* refresh = button(files->window(), "Refresh");
        auto* choices = files->window()->findChild<QComboBox*>();
        QVERIFY(refresh && choices);
        refresh->click();
        QTRY_COMPARE_WITH_TIMEOUT(files->topLevelItemCount(), 3, kTimeoutMs);
        QVERIFY2(choices->currentText().startsWith("revised"), qPrintable(choices->currentText()));
        files->setCurrentItem(files->topLevelItem(0)->child(1));
        QTRY_VERIFY_WITH_TIMEOUT(dialog.findChild<QPlainTextEdit*>("diffRight"), kTimeoutMs);
        QTRY_VERIFY_WITH_TIMEOUT(dialog.findChild<QPlainTextEdit*>("diffRight")->toPlainText().contains("refreshed"), kTimeoutMs);
        files->window()->close();
    }

    void worktreesAreParsed() {
        const auto list = je::parseWorktrees("worktree C:/work/my repo\nHEAD aaaa\nbranch refs/heads/feature/x\n\n"
                                             "worktree C:/work/side\nHEAD bbbb\ndetached\nlocked on a disk\n\n"
                                             "worktree C:/work/gone\nHEAD cccc\nbranch refs/heads/old\nprunable gitdir file points to non-existent location\n\n");
        QCOMPARE(list.size(), 3);
        QCOMPARE(list[0].path, QString("C:/work/my repo"));
        QCOMPARE(list[0].branch, QString("feature/x"));
        QVERIFY(list[0].main && !list[1].main);
        QVERIFY(list[1].branch.isEmpty() && list[1].locked);
        QCOMPARE(list[1].lockReason, QString("on a disk"));
        QVERIFY(list[2].missing);
        QVERIFY(je::parseWorktrees("HEAD aaaa\n").isEmpty());
        QVERIFY(je::parseWorktrees("worktree C:/bare.git\nbare\n").first().bare);
    }

    void worktreeCommandsKeepValuesApartFromOptions() {
        QCOMPARE(je::addWorktreeArguments({"C:/a/-x", "topic", {}}), QStringList({"worktree", "add", "--", "C:/a/-x", "topic"}));
        QCOMPARE(je::addWorktreeArguments({"C:/a/b", "topic", "origin/main"}),
                 QStringList({"worktree", "add", "-b", "topic", "--", "C:/a/b", "origin/main"}));
        QVERIFY(je::addWorktreeArguments({"C:/a/b", "-f", {}}).isEmpty());
        QVERIFY(je::addWorktreeArguments({"C:/a/b", "topic", "--force"}).isEmpty());
        QVERIFY(je::addWorktreeArguments({" ", "topic", {}}).isEmpty());
        je::GitWorktree worktree;
        worktree.path = "C:/a/b";
        QCOMPARE(je::removeWorktreeArguments(worktree, false), QStringList({"worktree", "remove", "--", "C:/a/b"}));
        QCOMPARE(je::removeWorktreeArguments(worktree, true), QStringList({"worktree", "remove", "--force", "--", "C:/a/b"}));
        worktree.missing = true;
        QCOMPARE(je::removeWorktreeArguments(worktree, true), QStringList({"worktree", "prune"}));
        QCOMPARE(je::suggestedWorktreePath("C:/work/repo/", "feature/x y"), QString("C:/work/repo-feature-x-y"));
        QCOMPARE(je::suggestedWorktreePath("C:/work/repo", {}), QString("C:/work/repo"));
    }

    /// 規則和 git 的判斷相同：同一組檔案與規則，兩邊的答案要一樣 / The rules judge as git does: the same files and rules must get the same answers.
    void includePatternsMatchLikeGit() {
        TestRepo repo;
        repo.init();
        const QStringList files{".env", ".env.local", "sub/.env", "sub/deep/.env.test", "config/secrets.json", "config/other.json", "sub/config/secrets.json", "logs/a.log",
                                "logs/keep/b.log", "a b.txt", "trail ", "x[1].txt", "x1.txt", "Data/One.csv", "docs/a/b/c.md", "docs/c.md", "build/out.bin", "sub/build/out.bin", "!bang", "#hash"};
        QStringList made;
        for (const QString& path : files) {
            QVERIFY(QDir(repo.dir.path()).mkpath(QFileInfo(path).path()));
            QFile file(repo.dir.filePath(path));
            // Windows 的檔名不能以空格結尾 / A file name cannot end with a space on Windows.
            if (!path.endsWith(' ') && file.open(QIODevice::WriteOnly)) {
                made.append(path);
            }
        }
        const QStringList rules{".env", ".env*\n!.env.local", "config/secrets.json", "/config/", "config/", "build", "sub/build/", "logs/*\n!logs/keep/", "logs/**", "**/secrets.json", "docs/**/c.md",
                                "**/deep/*", "a\\ b.txt  ", "x[[]1].txt", "x[0-9].txt", "x[!a].txt", "*.csv", "data/*.csv", "\\!bang\n\\#hash\n#hash", "/*", "*", "sub/**/.env.*", "d?cs/*.md", "", "/", "docs/a\r\nlogs/\r\n"};
        // 建立倉庫時，Git 依檔案系統設定大小寫要不要緊 / When it creates a repository, Git sets by the file system whether case matters.
        const bool ignoresCase = repo.git({"config", "--type=bool", "--default=false", "--get", "core.ignorecase"}).trimmed() == "true";
        const Qt::CaseSensitivity letters = ignoresCase ? Qt::CaseInsensitive : Qt::CaseSensitive;
        for (const QString& rule : rules) {
            QFile file(repo.dir.filePath(".git/rules"));
            QVERIFY(file.open(QIODevice::WriteOnly));
            file.write(rule.toUtf8() + '\n');
            file.close();
            QStringList expected = QString::fromUtf8(repo.git({"ls-files", "--others", "--ignored", "--exclude-from=.git/rules", "-z"})).split(QChar(u'\0'), Qt::SkipEmptyParts);
            const je::IgnorePatterns patterns(rule, letters);
            QStringList actual;
            for (const QString& path : std::as_const(made)) {
                if (patterns.matches(path, false)) {
                    actual.append(path);
                }
            }
            expected.sort();
            actual.sort();
            QVERIFY2(actual == expected, qPrintable(rule + " | git: " + expected.join(", ") + " | here: " + actual.join(", ")));
        }
        const auto into = [](const char* rule, const char* folder) { return !je::IgnorePatterns(rule, Qt::CaseSensitive).reachingInto(folder).isEmpty(); };
        QVERIFY(into("vendor/**/config.json", "vendor") && into("**/.claude/skills/*.md", "tools/.claude") && into("a/b/c", "a/b") && into("a/**", "a/b/c"));
        QVERIFY(!into(".env", "node_modules") && !into("**/config.json", "node_modules") && !into("a/b", "a/b/c") && !into("a/c/d", "a/b") && !into("!a/b/c", "a/b"));
    }

    void onlyIgnoredFilesInsideTheProjectAreCopied() {
        TestRepo repo;
        repo.init();
        const auto make = [&repo](const QString& path, const QByteArray& text = "x") {
            QVERIFY(QDir(repo.dir.path()).mkpath(QFileInfo(path).path()));
            repo.write(path, text);
        };
        QTemporaryDir outside;
        QFile secret(outside.filePath("secret.txt"));
        QVERIFY(secret.open(QIODevice::WriteOnly));
        secret.close();
        make(".gitignore", ".env\n*.key\nnode_modules/\nlocal/\nlinked\n");
        make(".env", "TOKEN=1");
        make("sub/.env");
        make("not ignored.key.txt");
        make("local/a/b.txt");
        make("node_modules/pkg/.env");
        make("node_modules/pkg/config.json");
#ifdef Q_OS_WIN
        QProcess link;
        link.start("cmd", {"/c", "mklink", "/J", QDir::toNativeSeparators(repo.dir.filePath("linked")), QDir::toNativeSeparators(outside.path())});
        QVERIFY(link.waitForFinished() && link.exitCode() == 0);
#else
        QVERIFY(QFile::link(outside.path(), repo.dir.filePath("linked")));
#endif
        je::GitContext context = repo.context();
        QVERIFY(je::filesForNewWorktree(context).paths.isEmpty());
        // other.txt 有版本控制，*.key.txt 沒被忽略，linked 是連結 / other.txt is tracked, *.key.txt is not ignored and linked is a link.
        make(".worktreeinclude", ".env\nother.txt\n*.key.txt\nlocal/\nlinked/\nnode_modules/*/config.json\n");
        je::WorktreeFiles files = je::filesForNewWorktree(context);
        QVERIFY2(files.error.isEmpty(), qPrintable(files.error));
        files.paths.sort();
        QVERIFY2(files.paths == QStringList({".env", "local/a/b.txt", "node_modules/pkg/config.json", "sub/.env"}), qPrintable(files.paths.join(", ")));
        QCOMPARE(files.bytes, 10);

        QTemporaryDir target;
        QVERIFY(QDir(target.path()).mkpath("sub"));
        QFile existing(target.filePath("sub/.env"));
        QVERIFY(existing.open(QIODevice::WriteOnly) && existing.write("mine") == 4);
        existing.close();
        const std::atomic_bool go{false};
        je::CopiedFiles copied = je::copyWorktreeFiles(repo.dir.path(), target.path(), files.paths, go);
        QCOMPARE(copied.copied, 3);
        QVERIFY2(copied.failed.isEmpty(), qPrintable(copied.failed.join(", ")));
        QVERIFY(existing.open(QIODevice::ReadOnly));
        QCOMPARE(existing.readAll(), QByteArray("mine"));
        QFile env(target.filePath(".env"));
        QVERIFY(env.open(QIODevice::ReadOnly));
        QCOMPARE(env.readAll(), QByteArray("TOKEN=1"));
        // 清單被動了手腳也離不開兩邊的資料夾 / Even a tampered list leads out of neither folder.
        copied = je::copyWorktreeFiles(repo.dir.path(), target.path(), {"../escape.txt", "linked/secret.txt"}, go);
        QCOMPARE(copied.copied, 0);
        QCOMPARE(copied.failed.size(), 2);
        const std::atomic_bool stop{true};
        QTemporaryDir empty;
        QCOMPARE(je::copyWorktreeFiles(repo.dir.path(), empty.path(), files.paths, stop).copied, 0);
        QVERIFY(QDir(empty.path()).isEmpty());
    }

    void submodulesAreParsed() {
        const auto list = je::parseSubmodules(" aaaa libs/one (heads/main)\n+bbbb libs/two (x) (v1.0-2-gbbbb)\r\n-cccc libs/three\nUdddd libs/four (heads/x)\n\n");
        QCOMPARE(list.size(), 4);
        QVERIFY(list[0].state == je::SubmoduleState::Current && list[1].state == je::SubmoduleState::Moved);
        QVERIFY(list[2].state == je::SubmoduleState::NotCloned && list[3].state == je::SubmoduleState::Conflicted);
        QCOMPARE(list[1].path, QString("libs/two (x)"));
        QCOMPARE(list[1].description, QString("v1.0-2-gbbbb"));
        QCOMPARE(list[2].path, QString("libs/three"));
        QCOMPARE(je::updateSubmodulesArguments({}), QStringList({"submodule", "update", "--init", "--recursive"}));
        QCOMPARE(je::updateSubmodulesArguments({"-x"}), QStringList({"submodule", "update", "--init", "--recursive", "--", "-x"}));
    }

    void aWorktreeIsCreatedOpenedAndRemoved() {
        TestRepo repo;
        repo.init();
        repo.git({"branch", "ready"});
        repo.write(".gitignore", ".env\n");
        repo.write(".env", "TOKEN=1");
        repo.write(".worktreeinclude", ".env\n");
        je::GitRepository repository;
        repository.setProjectRoot(repo.dir.path());
        QTRY_VERIFY_WITH_TIMEOUT(repository.hasStatus(), kTimeoutMs);
        QStringList opened;
        auto* dialog = new je::GitWorktreesDialog(nullptr, &repository, {[&opened](const QString& path) { opened.append(path); }, {}, checkpoints_.path()});
        const QPointer<QDialog> guard(dialog);
        dialog->show();
        auto* list = dialog->findChild<QTreeWidget*>();
        QTRY_COMPARE_WITH_TIMEOUT(list->topLevelItemCount(), 1, kTimeoutMs);
        QVERIFY(!button(dialog, "Remove…")->isEnabled() && !button(dialog, "Open")->isEnabled());
        QTemporaryDir parent = temporaryGitDirectory();
        const QString folder = QDir(parent.path()).filePath("side tree");
        whenModal(dialog, [folder](QWidget* window) {
            if (window->objectName() != "newWorktreeDialog") {
                return false;
            }
            auto* branch = window->findChild<QComboBox*>("worktreeBranch");
            auto* path = window->findChild<QLineEdit*>("worktreePath");
            auto* ok = window->findChild<QDialogButtonBox*>()->button(QDialogButtonBox::Ok);
            // 先列出會複製什麼 / What will be copied is listed first.
            if (window->findChild<QListWidget*>("worktreeFiles")->count() == 0) {
                return false;
            }
            // main 已經簽出，不在清單裡；選既有分支時不用選起點 / main is checked out, so it is not offered; an existing
            // branch needs no starting point.
            if (branch->findText("main") < 0 && branch->findText("ready") >= 0 && !ok->isEnabled()) {
                branch->setCurrentText("ready");
                const bool existing = !window->findChild<QComboBox*>("worktreeStart")->isEnabled() && path->text().endsWith("-ready");
                branch->setCurrentText("topic/one");
                path->setText(folder);
                existing && ok->isEnabled() ? ok->click() : static_cast<QDialog*>(window)->reject();
            } else {
                static_cast<QDialog*>(window)->reject();
            }
            return true;
        });
        button(dialog, "New Worktree…")->click();
        QTRY_COMPARE_WITH_TIMEOUT(opened.size(), 1, kTimeoutMs);
        QCOMPARE(QDir::cleanPath(opened.first()), QDir::cleanPath(folder));
        // 開啟的時候檔案已經在了 / The files are there by the time it opens.
        QVERIFY(QFile::exists(QDir(folder).filePath(".env")));
        QTRY_COMPARE_WITH_TIMEOUT(list->topLevelItemCount(), 2, kTimeoutMs);
        worktreeWorksAsAProject(folder);
        QFile extra(QDir(folder).filePath("notes.txt"));
        QVERIFY(extra.open(QIODevice::WriteOnly));
        extra.close();
        list->setCurrentItem(rowOf(list, "topic/one", 1));
        QTRY_VERIFY(button(dialog, "Remove…")->isEnabled());
        QString question;
        answerQuestion(dialog, &question);
        button(dialog, "Remove…")->click();
        QTRY_COMPARE_WITH_TIMEOUT(list->topLevelItemCount(), 1, kTimeoutMs);
        QVERIFY2(question.contains("not committed"), qPrintable(question));
        QVERIFY(!QDir(folder).exists());
        QVERIFY(repo.git({"branch"}).contains("topic/one"));
        QTRY_VERIFY_WITH_TIMEOUT(!readingWorktrees(*dialog), kTimeoutMs);
        // 換專案時對話框自己關掉 / The dialog closes itself when the project changes.
        repository.setProjectRoot({});
        QTRY_VERIFY(!guard);
    }

    /// 代理在另一個工作樹裡工作：已提交的也算沒看過，看完之後只剩新的
    /// An agent works in another worktree: what it committed counts as unseen too, and after a review only new work is left.
    void theOverviewKnowsWhatIsLeftToReview() {
        TestRepo repo;
        repo.init();
        repo.git({"checkout", "--", "."});
        QTemporaryDir parent = temporaryGitDirectory();
        const QString linked = QDir(parent.path()).filePath("agent");
        repo.git({"worktree", "add", "-b", "topic", linked});
        const auto write = [&linked](const char* name, const QByteArray& text) {
            QFile file(QDir(linked).filePath(name));
            QVERIFY(file.open(QIODevice::WriteOnly));
            file.write(text);
        };
        const auto read = [this](const QString& folder) { return je::readWorktreeState(je::checkpointContext(folder), checkpoints_.path()); };
        QCOMPARE(read(linked).changes, 0);
        QCOMPARE(read(linked).tests, std::nullopt);
        write("one.py", "a = 1\n");
        repo.git({"-C", linked, "add", "."});
        repo.git({"-C", linked, "-c", "user.name=T", "-c", "user.email=t@example.invalid", "-c", "commit.gpgsign=false", "commit", "-m", "agent"});
        write("two.py", "b = 2\n");
        je::WorktreeState state = read(linked);
        QVERIFY2(state.error.isEmpty(), qPrintable(state.error));
        QCOMPARE(state.unseen, 2);
        QVERIFY(state.changed.isValid() && state.changed.secsTo(QDateTime::currentDateTimeUtc()) < 60);
        QCOMPARE(read(repo.dir.path()).changes, 0);

        const je::CheckpointStore store = je::openCheckpointStore(je::checkpointContext(linked), checkpoints_.path(), nullptr);
        const je::Review review = je::readReview(store, {});
        QCOMPARE(review.fork->branch, QString("main"));
        QVERIFY(je::finishReview(store, review.to));
        QCOMPARE(read(linked).unseen, 0);
        // 看完之後，還沒提交的檔案仍然算最後的變動 / After the review a file that is not committed still counts as the last change.
        QCOMPARE(read(linked).changed, state.changed);
        QVERIFY(je::saveTestRecord(store, {"pytest", 3, 1, state.changed.addSecs(5)}));
        state = read(linked);
        QVERIFY(state.tests && state.tests->failed == 1 && state.tests->passed == 3 && !state.testsAreOld());
        QVERIFY(je::saveTestRecord(store, {"pytest", 4, 0, state.changed.addSecs(-5)}));
        QVERIFY(read(linked).testsAreOld());
        QCOMPARE(read(linked).progress, std::nullopt);
        QVERIFY(je::saveProgressNote(store, {"Added two\n  modules", true, QDateTime::currentDateTimeUtc()}));
        // 都看過了，不用再請人審查 / Everything was seen, so nobody is asked to review.
        QVERIFY(!read(linked).waitsForReview());
        write("two.py", "b = 3\n");
        QCOMPARE(read(linked).unseen, 1);
        QVERIFY(read(linked).waitsForReview());

        je::GitRepository repository;
        repository.setProjectRoot(repo.dir.path());
        QTRY_VERIFY_WITH_TIMEOUT(repository.hasStatus(), kTimeoutMs);
        QStringList reviewed;
        QFileSystemWatcher watcher;
        je::AgentMonitor agents(checkpoints_.filePath("agents"), &watcher);
        je::GitWorktreesDialog dialog(nullptr, &repository, {{}, [&reviewed](const QString& path) { reviewed.append(path); }, checkpoints_.path(), &agents});
        dialog.setAttribute(Qt::WA_DeleteOnClose, false);
        dialog.show();
        auto* list = dialog.findChild<QTreeWidget*>();
        QTRY_COMPARE_WITH_TIMEOUT(list->topLevelItemCount(), 2, kTimeoutMs);
        QTreeWidgetItem* row = rowOf(list, "topic", 1);
        QVERIFY(row != nullptr);
        QTRY_COMPARE_WITH_TIMEOUT(row->text(4), QString("1"), kRestMs);
        QCOMPARE(row->text(5), QString("just now"));
        // 欄寬有限，文字可能省略，完整的在提示裡 / The column is narrow and may elide the text, but the tooltip has all of it.
        QVERIFY(row->text(3).startsWith("Ready: "));
        QCOMPARE(QTextDocumentFragment::fromHtml(row->toolTip(3)).toPlainText(), QString("Ready: Added two modules (just now)"));
        QCOMPARE(rowOf(list, "main", 1)->text(3), QString());
        QCOMPARE(row->text(6), QString("4 passed, before the last change"));
        QTRY_COMPARE_WITH_TIMEOUT(rowOf(list, "main", 1)->text(4), QString("0"), kTimeoutMs);
        QCOMPARE(rowOf(list, "main", 1)->text(6), QString("Not run"));
        // 代理的狀態一變就更新，不等下一輪 / An agent's state shows at once, not with the next round.
        QCOMPARE(row->text(2), QString());
        const QByteArray event = QStringLiteral(R"({"session_id":"a","cwd":"%1","hook_event_name":"PermissionRequest","tool_name":"Bash"})").arg(QDir(linked).absolutePath()).toUtf8();
        QVERIFY(je::recordAgentEvent(agents.folder(), event, "Claude Code", {}));
        QTRY_COMPARE(row->text(2), QString("Claude Code needs you"));
        QCOMPARE(rowOf(list, "main", 1)->text(2), QString());
        list->setCurrentItem(row);
        button(&dialog, "Review")->click();
        QCOMPARE(reviewed.size(), 1);
        QCOMPARE(QDir(reviewed.first()), QDir(linked));
    }

    void submodulesShowTheirStateAndUpdate() {
        WithSubmodule project;
        project.init();
        project.commitInside();
        je::GitRepository repository;
        repository.setProjectRoot(project.repo.dir.path());
        QTRY_VERIFY_WITH_TIMEOUT(repository.hasStatus(), kTimeoutMs);
        QStringList opened;
        je::GitSubmodulesDialog* dialog = new je::GitSubmodulesDialog(nullptr, &repository, [&opened](const QString& path) { opened.append(path); });
        dialog->show();
        auto* list = dialog->findChild<QTreeWidget*>();
        QTRY_COMPARE_WITH_TIMEOUT(list->topLevelItemCount(), 1, kTimeoutMs);
        QCOMPARE(list->topLevelItem(0)->text(0), QString("libs/sub lib"));
        QCOMPARE(list->topLevelItem(0)->text(2), QString("On another commit"));
        button(dialog, "Open")->click();
        QCOMPARE(opened, QStringList{repository.absolutePath("libs/sub lib")});
        // 對話框和儲存庫各自刷新。兩者都完成後才改檔或移除暫存工作樹。
        // The dialog and repository refresh separately. Wait for both before editing or removing the temporary worktree.
        QSignalSpy refreshed(&repository, &je::GitRepository::statusChanged);
        button(dialog, "Update")->click();
        QTRY_VERIFY_WITH_TIMEOUT(list->topLevelItemCount() == 1 && list->topLevelItem(0)->text(2) == "Up to date", kTimeoutMs);
        QTRY_VERIFY_WITH_TIMEOUT(!refreshed.isEmpty() && repository.hasStatus(), kTimeoutMs);
        refreshed.clear();
        QFile file(QDir(project.inside()).filePath("other.txt"));
        QVERIFY(file.open(QIODevice::Append));
        file.write("more\n");
        file.close();
        button(dialog, "Update All")->click();
        QTRY_VERIFY_WITH_TIMEOUT(list->topLevelItem(0) && list->topLevelItem(0)->text(2) == "Up to date, with uncommitted changes", kTimeoutMs);
        QTRY_VERIFY_WITH_TIMEOUT(!refreshed.isEmpty() && repository.hasStatus(), kTimeoutMs);
        delete dialog;
    }

    void theCommitListHasASubmoduleOnlyWhenItsCommitChanged() {
        WithSubmodule project;
        project.init();
        project.repo.git({"checkout", "--", "."});
        QFile file(QDir(project.inside()).filePath("other.txt"));
        QVERIFY(file.open(QIODevice::Append));
        file.write("more\n");
        file.close();
        QVERIFY(je::readGitSnapshot(project.repo.context()).status.files.isEmpty());
        project.commitInside();
        const auto files = je::readGitSnapshot(project.repo.context()).status.files;
        QCOMPARE(files.size(), 1);
        QVERIFY(files.first().submodule);
        QCOMPARE(files.first().path, QString("libs/sub lib"));
        QVERIFY(!je::parseGitStatus(QByteArray("1 .M N... 100644 100644 100644 a b src/main.py") + '\0').files.first().submodule);
    }

    // 還原 submodule 要連資料夾一起回到記錄的提交；裡面有沒提交的修改時留著
    // Rolling back a submodule also moves its folder to the recorded commit and keeps uncommitted edits inside it.
    void rollbackMovesTheSubmoduleBack() {
        WithSubmodule project;
        project.init();
        project.repo.git({"checkout", "--", "."});
        const QByteArray recorded = project.repo.git({"rev-parse", "HEAD:libs/sub lib"}).trimmed();
        project.commitInside();
        project.repo.write("libs/sub lib/example.txt", "edited\n");
        je::GitRepository repository;
        je::CommitPanel panel(&repository);
        panel.show();
        repository.setProjectRoot(project.repo.dir.path());
        auto* tree = panel.findChild<QTreeView*>("commitChanges");
        const auto row = [tree] {
            const auto found = tree->model()->match(tree->model()->index(0, 0), Qt::DisplayRole, "sub lib", 1, Qt::MatchContains | Qt::MatchRecursive);
            return found.value(0);
        };
        QTRY_VERIFY_WITH_TIMEOUT(repository.hasStatus() && row().isValid(), kTimeoutMs);
        tree->setCurrentIndex(row());
        QString question;
        answerQuestion(&panel, &question);
        QTimer popup;
        connect(&popup, &QTimer::timeout, &popup, [&popup] {
            if (auto* menu = qobject_cast<QMenu*>(QApplication::activePopupWidget())) {
                popup.stop();
                for (QAction* action : menu->actions()) {
                    if (action->text() == "Rollback…") {
                        menu->close();
                        action->trigger();
                        return;
                    }
                }
            }
        });
        popup.start(20);
        emit tree->customContextMenuRequested(tree->visualRect(row()).center());
        // 等還原後的狀態更新。Windows 上同步查詢 HEAD 可能剛好讀到 Git 正在替換的子模組設定檔。
        // Wait for the post-rollback status. On Windows a concurrent HEAD query can race Git replacing the submodule config.
        QTRY_VERIFY_WITH_TIMEOUT(repository.hasStatus() && repository.status().files.isEmpty(), kTimeoutMs);
        QVERIFY(!question.isEmpty());
        QCOMPARE(project.repo.git({"-C", project.inside(), "rev-parse", "HEAD"}).trimmed(), recorded);
        QFile edited(QDir(project.inside()).filePath("example.txt"));
        QVERIFY(edited.open(QIODevice::ReadOnly));
        QCOMPARE(edited.readAll(), QByteArray("edited\n"));
    }

private:
    // 連結的工作樹裡 .git 是檔案，狀態與進行中的操作都要讀得到
    // In a linked worktree .git is a file; the status and an operation in progress must still be read.
    void worktreeWorksAsAProject(const QString& folder) {
        je::GitRepository linked;
        linked.setProjectRoot(folder);
        QTRY_VERIFY_WITH_TIMEOUT(linked.hasStatus(), kTimeoutMs);
        QCOMPARE(linked.status().branch, QString("topic/one"));
        QVERIFY2(linked.gitDir().contains("/worktrees/"), qPrintable(linked.gitDir()));
        QFile marker(QDir(linked.gitDir()).filePath("MERGE_HEAD"));
        QVERIFY(marker.open(QIODevice::WriteOnly));
        marker.write(linked.status().headOid.toLatin1() + "\n");
        marker.close();
        linked.scheduleRefresh();
        QTRY_VERIFY_WITH_TIMEOUT(linked.operation() == je::GitOperation::Merge, kTimeoutMs);
        QVERIFY(marker.remove());
    }
};

QTEST_MAIN(TestGitWorktrees)
#include "test_git_worktrees.moc"
