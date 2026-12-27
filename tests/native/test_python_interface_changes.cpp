#include "GitFixture.h"
#include "syntax/PythonInterfaceChanges.h"
#include "ui/WorktreeComparisonDialog.h"

#include <QComboBox>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QTreeWidget>

namespace {

const je::InterfaceFile refunds{false, "pay/refund.py", "def refund(limit=0): pass\n", "def refund(cap, /, *, user): pass\n"};

}  // namespace

class TestPythonInterfaceChanges : public QObject {
    Q_OBJECT

private slots:
    void checkAliasAgainstOtherSideOnly() {
        const auto result = je::pythonInterfaceChanges({
            refunds,
            {false, "other.py", "def refund(): pass", "def refund(limit): pass"},
            {true, "report.py", "from pay.refund import refund as r\nr(limit=1)",
             "from pay.refund import refund as r\nr(limit=1)\nr(limit=2)\nraise Exception('never import me')"}
        });
        QCOMPARE(result.changes.size(), 2);
        QCOMPARE(result.calls.size(), 1);
        const auto issue = result.calls.first().issue;
        QVERIFY(!issue.uncertain);
        QCOMPARE(issue.name, "pay.refund.refund");
        QCOMPARE(issue.callLine, 3);
        QVERIFY(issue.reason.contains("limit"));
        QVERIFY(issue.reason.contains("cap"));
        QVERIFY(issue.reason.contains("user"));
    }

    void unknownBindingsStayUnknown() {
        for (const auto& text : QStringList{"def f(r): return r(limit=3)", "r = other\nr(limit=3)", "r(*args)", "r(**kwargs)",
                                            "for r in values: r(limit=3)"}) {
            const auto result = je::pythonInterfaceChanges({refunds, {true, "b.py", {}, "from pay.refund import refund as r\n" + text}});
            QCOMPARE(result.calls.size(), 1);
            QVERIFY(result.calls.first().issue.uncertain);
        }
    }

    void bothDirectionsAndIntegration() {
        auto api = refunds;
        api.right = true;
        api.integrated = api.current;
        const QString text = "import pay.refund as r\nr.refund(cap=2, user=3)";
        const auto result = je::pythonInterfaceChanges({api, {false, "b.py", {}, text, "\n" + text}});
        QCOMPARE(result.calls.size(), 1);
        const auto call = result.calls.first();
        QVERIFY(call.issue.definitionRight);
        QVERIFY(!call.issue.uncertain);
        QVERIFY(call.issue.reason.contains("positional"));
        QCOMPARE(call.integratedLine, 3);
        QVERIFY(call.integratedReason.contains("positional"));
    }

    void changesAndLimits() {
        const auto result = je::pythonInterfaceChanges({
            {false, "a.py", "def a(): pass\ndef b(): pass\ndef d(): pass",
             "def a(): return 1\ndef c(): pass\n@decorator\ndef d(): pass"},
            {true, "b.py", {}, "from a import d\nd(3)"},
            {true, "bad.py", {}, "def ("}
        });
        QCOMPARE(result.changes.size(), 4);
        QVERIFY(!result.skipped.isEmpty());
        QCOMPARE(result.calls.size(), 1);
        QVERIFY(result.calls.first().issue.uncertain);
        QVERIFY(je::pythonInterfaceChanges({refunds}, std::make_shared<std::atomic_bool>(true)).changes.isEmpty());
    }

    void positionsKeywordsAndDefaults() {
        const auto result = je::pythonInterfaceChanges({
            {false, "pkg/api.py", "def f(x, y=0): pass", "def f(y: int, /, *, x=2): pass"},
            {true, "pkg/use.py", {}, "from .api import f\nf(0, 1)"}
        });
        QCOMPARE(result.changes.size(), 1);
        const auto parameters = result.changes.first().parameters;
        QCOMPARE(parameters.size(), 2);
        QVERIFY(parameters.at(0).contains("positional only"));
        QVERIFY(parameters.at(1).contains("keyword only"));
        QVERIFY(parameters.at(1).contains("x=2"));
        QVERIFY(parameters.at(1).contains("y=0"));
        QCOMPARE(result.calls.size(), 1);
        QVERIFY(result.calls.first().issue.reason.contains("Too many positional"));
    }

    void reviewAcrossDisjointWorktrees() {
        TestRepo repo, b, destination;
        QTemporaryDir checkpoints;
        repo.init();
        repo.write("api.py", "def refund(limit): pass\n");
        repo.git({"add", "api.py"});
        repo.git({"commit", "-m", "api"});
        repo.git({"worktree", "add", "-b", "report", b.dir.path()});
        repo.git({"worktree", "add", "-b", "combined", destination.dir.path()});
        for (auto* tree : {&repo, &destination}) {
            tree->write("api.py", "def refund(cap): pass\n");
        }
        for (auto* tree : {&b, &destination}) {
            tree->write("report.py", "from api import refund\nrefund(limit=1)\n");
        }
        const auto pair = je::compareWorktrees(repo.dir.path(), b.dir.path(), checkpoints.path(), {});
        QVERIFY2(pair.error.isEmpty(), qPrintable(pair.error));
        QCOMPARE(je::summarizePair(pair).both, 0);
        je::GitWorktree dest;
        dest.path = destination.dir.path();
        je::WorktreeComparisonDialog dialog(nullptr, pair.left.source, {pair.left.source, pair.right.source, dest},
                                            checkpoints.path(), true, &pair);
        dialog.setAttribute(Qt::WA_DeleteOnClose, false);
        dialog.show();
        auto* inspect = dialog.findChild<QPushButton*>("checkInterfaces");
        QVERIFY(inspect && inspect->isEnabled());
        inspect->click();
        auto* target = dialog.findChild<QComboBox*>("interfaceDestination");
        auto* rows = dialog.findChild<QTreeWidget*>("interfaceResults");
        auto* run = dialog.findChild<QPushButton*>("runInterfaces");
        QVERIFY(target && rows && run);
        run->click();
        run->click();
        QCOMPARE(rows->topLevelItemCount(), 0);
        target->setCurrentIndex(1);
        run->click();
        constexpr int kTimeout = 20000;
        QTRY_COMPARE_WITH_TIMEOUT(rows->topLevelItemCount(), 2, kTimeout);
        auto* call = rows->topLevelItem(1);
        rows->setCurrentItem(call);
        QVERIFY(call->text(2).contains("limit"));
        QVERIFY(rows->window()->findChild<QPlainTextEdit*>("interfaceTarget")->toPlainText().contains("report.py:2"));
        call->setCheckState(0, Qt::Checked);
        auto* add = dialog.findChild<QPushButton*>("addInterfaceIssues");
        QVERIFY(add && add->isEnabled());
        add->click();
        const auto selection = dialog.coordination();
        QCOMPARE(selection.issues.size(), 1);
        QVERIFY(je::coordinationCurrent(selection, checkpoints.path()));
        destination.write("report.py", "# changed\n");
        QVERIFY(!je::coordinationCurrent(selection, checkpoints.path()));
        auto withoutDestination = selection;
        withoutDestination.destination.reset();
        QVERIFY(je::coordinationCurrent(withoutDestination, checkpoints.path()));
        b.write("report.py", "# changed\n");
        QVERIFY(!je::coordinationCurrent(withoutDestination, checkpoints.path()));
    }
};

QTEST_MAIN(TestPythonInterfaceChanges)
#include "test_python_interface_changes.moc"
