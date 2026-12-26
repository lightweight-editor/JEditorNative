#include "GitFixture.h"

#include "core/GitParse.h"
#include "core/GitRepository.h"
#include "core/GitWorktrees.h"
#include "core/Review.h"
#include "core/WorktreeComparison.h"
#include "core/WorktreeFiles.h"
#include "core/WorktreeOverview.h"
#include "ui/CommitPanel.h"
#include "ui/AgentMonitor.h"
#include "ui/GitWorktreeDialogs.h"

#include <QApplication>
#include <QCheckBox>
#include <QComboBox>
#include <QDir>
#include <QDialogButtonBox>
#include <QFileSystemWatcher>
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

#include <utility>

namespace {

constexpr int kTimeoutMs = 20000;
// 總覽讀完後休息所花時間的二十倍，忙碌的電腦上一次要一秒以上
// After reading, the overview rests for twenty times as long, and one reading takes over a second on a busy computer.
constexpr int kRestMs = 90000;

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
        dest.write("other.txt", "rebuilt\n");
        dest.write("bin", QByteArray("a\0b", 3));
        QVERIFY(!je::integrationCurrent(report, checkpoints_.path()));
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
        QVERIFY(!je::integrationCurrent(refreshed, checkpoints_.path()));
        const auto stale = check(refreshed).report;
        for (const auto& item : stale.items) {
            if (item.path == "example.txt") {
                QVERIFY(item.changed && !item.satisfied() && item.reason.isEmpty());
                QCOMPARE(item.status, Status::Unknown);
            }
        }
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
        QTemporaryDir parent;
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
        QTemporaryDir parent;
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
        button(dialog, "Update")->click();
        QTRY_VERIFY_WITH_TIMEOUT(list->topLevelItemCount() == 1 && list->topLevelItem(0)->text(2) == "Up to date", kTimeoutMs);
        QFile file(QDir(project.inside()).filePath("other.txt"));
        QVERIFY(file.open(QIODevice::Append));
        file.write("more\n");
        file.close();
        button(dialog, "Update All")->click();
        QTRY_VERIFY_WITH_TIMEOUT(list->topLevelItem(0) && list->topLevelItem(0)->text(2) == "Up to date, with uncommitted changes", kTimeoutMs);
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
        QTRY_COMPARE_WITH_TIMEOUT(project.repo.git({"-C", project.inside(), "rev-parse", "HEAD"}).trimmed(), recorded, kTimeoutMs);
        QVERIFY(!question.isEmpty());
        QTRY_VERIFY_WITH_TIMEOUT(repository.status().files.isEmpty(), kTimeoutMs);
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
