#pragma once

#include "core/JsonTranslator.h"
#include "core/ReviewComments.h"
#include "core/WorkflowLibrary.h"
#include "ui/AgentHandoffDialog.h"
#include "ui/AgentMonitor.h"
#include "ui/AgentWorkflows.h"
#include "ui/TerminalPanel.h"
#include "ui/TestsPanel.h"
#include "ui/WorkflowShareDialog.h"
#include "ui/WorkflowShelf.h"

#include <QAction>
#include <QComboBox>
#include <QDialogButtonBox>
#include <QFileSystemWatcher>
#include <QFileDialog>
#include <QInputDialog>
#include <QFontDatabase>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QMessageBox>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QScopeGuard>
#include <QTabWidget>
#include <QTreeWidget>
#include <QtTest>

namespace workflow_fixture {

using namespace je;

constexpr int kWait = 60000;

inline void write(const QString& path, const QByteArray& bytes) {
    QSaveFile output(path);
    QVERIFY(output.open(QIODevice::WriteOnly));
    QCOMPARE(output.write(bytes), bytes.size());
    QVERIFY(output.commit());
}

inline void whenModal(QObject* owner, const QString& name, std::function<void(QDialog*)> action) {
    auto* poll = new QTimer(owner);
    auto remaining = std::make_shared<QDeadlineTimer>(kWait);
    QObject::connect(poll, &QTimer::timeout, owner, [poll, name, action, remaining] {
        auto* dialog = qobject_cast<QDialog*>(QApplication::activeModalWidget());
        const bool match = dialog && (name.isEmpty() ? qobject_cast<QMessageBox*>(dialog) != nullptr
                                      : name == "file" ? qobject_cast<QFileDialog*>(dialog) != nullptr
                                      : name == "choice" ? qobject_cast<QInputDialog*>(dialog) != nullptr
                                      : dialog->objectName() == name || dialog->findChild<QWidget*>(name));
        if (match) {
            poll->stop();
            poll->deleteLater();
            const auto cleanup = qScopeGuard([guard = QPointer(dialog)] {
                if (guard && guard->isVisible()) guard->reject();
            });
            action(dialog);
        } else if (remaining->hasExpired()) {
            poll->stop();
            if (dialog) dialog->reject();
            QFAIL("Workflow confirmation did not appear");
        }
    });
    poll->start(10);
}

inline void approve(QObject* owner, std::function<void()> before = {}) {
    whenModal(owner, {}, [before](QDialog* dialog) {
        if (before) before();
        auto* box = qobject_cast<QMessageBox*>(dialog);
        box->button(QMessageBox::Ok)->click();
    });
}

inline void confirmStep(QObject* owner) {
    whenModal(owner, "workflowConfirmation", [](QDialog* dialog) {
        auto* list = dialog->findChild<QListWidget*>("workflowCriteria");
        auto* ok = dialog->findChild<QDialogButtonBox*>()->button(QDialogButtonBox::Ok);
        QVERIFY(!ok->isEnabled());
        for (int i = 0; i < list->count(); ++i) list->item(i)->setCheckState(Qt::Checked);
        QVERIFY(ok->isEnabled());
        ok->click();
    });
}

struct Window {
    QTemporaryDir root;
    QTemporaryDir config;
    QString project;
    QFileSystemWatcher watcher;
    AgentMonitor monitor{config.filePath("agents"), &watcher};
    TerminalPanel terminals;
    CheckpointQueue queue{config.path()};
    ReviewCommentStore comments{&queue};
    TestsPanel tests;
    WorkflowCheckContext context{ProjectLayout(project), {}, qEnvironmentVariable("JEDITOR_TEST_PYTHON")};
    std::unique_ptr<AgentHandoffDialog> handoff;
    std::unique_ptr<AgentWorkflows> board;
    WorkflowLibrary library{config.path()};
    WorkflowSession* session = nullptr;
    WorkflowShelf* shelf = nullptr;
    QTreeWidget* steps = nullptr;
    QPushButton* primary = nullptr;
    QPushButton* accept = nullptr;

    explicit Window(const QString& folder = {}) : project(folder.isEmpty() ? root.path() : folder) {
        queue.setProject(project);
        monitor.setProject(project);
        tests.setHandoffChecks(&queue, [this] { return context.unsaved; });
        tests.setIntegrationContext([this] { return project; }, [] { return QString(); }, [] { return QString(); });
        handoff = std::make_unique<AgentHandoffDialog>(&monitor, &terminals, &queue, &comments, &tests, nullptr);
        handoff->setUnsavedCheck([this] { return context.unsaved; });
        board = std::make_unique<AgentWorkflows>(project, config.path(), handoff.get(), &tests, [this] { return context; }, nullptr);
        session = board->findChild<WorkflowSession*>();
        shelf = board->findChild<WorkflowShelf*>();
        steps = board->findChild<QTreeWidget*>("workflowSteps");
        primary = button("workflowPrimary");
        accept = button("workflowAccept");
    }

    QPushButton* button(const char* name) const { return board->findChild<QPushButton*>(QLatin1StringView(name)); }
    QAction* action(const char* name) const { return board->findChild<QAction*>(QLatin1StringView(name)); }
    QString status() const { return board->findChild<QLabel*>("workflowStatus")->text(); }
    const WorkflowRun& run() const { return session->run(); }

    void preview(const WorkflowDefinition& plan) {
        const auto error = library.save(plan, {});
        QVERIFY2(error.isEmpty(), qPrintable(error));
        board->display();
        QTRY_VERIFY_WITH_TIMEOUT(button("workflowUse")->isEnabled(), kWait);
        button("workflowUse")->click();
        QCOMPARE(steps->topLevelItemCount(), plan.steps.size());
        QVERIFY(WorkflowRunFile::list(config.path(), project).isEmpty());
    }

    void start() {
        approve(board.get());
        primary->click();
        QTRY_VERIFY_WITH_TIMEOUT(session->active(), kWait);
        QTRY_VERIFY_WITH_TIMEOUT(button("workflowResample")->isEnabled(), kWait);
    }
};

inline void chooseStep(Window& w, int index) {
    QTRY_VERIFY_WITH_TIMEOUT(w.steps->isEnabled(), kWait);
    w.steps->setCurrentItem(w.steps->topLevelItem(index));
}

inline void resample(Window& w) {
    auto* refresh = w.button("workflowResample");
    QTRY_VERIFY_WITH_TIMEOUT(refresh->isEnabled(), kWait);
    refresh->click();
    QTRY_VERIFY_WITH_TIMEOUT(refresh->isEnabled(), kWait);
}

inline void confirmOwner(Window& w, bool takeover) {
    QSignalSpy changed(w.handoff.get(), &AgentHandoffDialog::receiptsChanged);
    bool saved = false;
    whenModal(w.board.get(), "teamName", [&saved](QDialog* plan) {
        auto* confirm = plan->findChild<QPushButton*>("teamConfirm");
        QVERIFY(confirm->isEnabled());
        QVERIFY(!confirm->text().contains("Withdraw"));
        confirm->click();
        plan->findChild<QDialogButtonBox*>()->button(QDialogButtonBox::Save)->click();
        saved = true;
    });
    if (takeover) approve(w.board.get());
    w.action(takeover ? "workflowTake" : "workflowPlan")->trigger();
    QTRY_VERIFY_WITH_TIMEOUT(saved && changed.size() >= (takeover ? 2 : 1) && !w.session->busy(), kWait);
    w.handoff->reject();
    resample(w);
}

inline void inspectReport(Window& w, const IntegrationReport& report) {
    bool inspected = false;
    whenModal(w.board.get(), "integrationRows", [&](QDialog* dialog) { inspected = true; dialog->reject(); });
    w.handoff->setIntegration(report);
    QTRY_VERIFY_WITH_TIMEOUT(inspected, kWait);
    w.handoff->reject();
    resample(w);
}

inline void confirm(Window& w, int index) {
    chooseStep(w, index);
    const auto count = w.run().attempts.size();
    QVERIFY2(w.primary->isEnabled(), qPrintable(w.steps->currentItem()->text(1)));
    confirmStep(w.board.get());
    w.primary->click();
    QTRY_VERIFY_WITH_TIMEOUT(w.button("workflowResample")->isEnabled(), kWait);
    QVERIFY2(w.run().attempts.size() == count + 1, qPrintable(w.status()));
    QCOMPARE(w.run().attempts.last().action, WorkflowAction::Confirm);
}

}  // namespace workflow_fixture
