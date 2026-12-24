// 語言伺服器還在送診斷時關閉編輯器：關分頁、關分割檢視、關專案與關視窗。連線在編輯器解構到一半才結束，任何一條路徑回頭
// 碰到那個編輯器，AddressSanitizer 的建置就會指出來。
// Closing editors while a language server is still sending diagnostics: a tab, a split view, the project and the window.
// The link ends halfway through the editor's destruction; whichever path reaches back into that editor is pointed out by
// the AddressSanitizer build.
#include "core/LspTypes.h"
#include "core/Settings.h"
#include "ui/CodeEditor.h"
#include "ui/EditorLsp.h"
#include "ui/LspManager.h"
#include "ui/MainWindow.h"

#include <QAction>
#include <QJsonArray>
#include <QJsonDocument>
#include <QPointer>
#include <QTemporaryDir>
#include <QtTest>

#include <memory>

namespace {

constexpr int kServerTimeoutMs = 30000;
constexpr int kLateMessagesMs = 200;

bool trigger(je::MainWindow& window, const QString& text) {
    for (QAction* action : window.findChildren<QAction*>()) {
        if (action->text().remove(u'&') == text) {
            action->trigger();
            return true;
        }
    }
    return false;
}

je::CodeEditor* splitViewOf(const je::MainWindow& window, const je::CodeEditor* primary) {
    for (auto* editor : window.findChildren<je::CodeEditor*>()) {
        if (editor != primary && editor->primaryEditor() == primary) {
            return editor;
        }
    }
    return nullptr;
}

}  // namespace

class TestClosingEditors : public QObject {
    Q_OBJECT

private slots:
    void initTestCase() {
        QVERIFY(config_.isValid());
        qputenv("JEDITOR_CONFIG_DIR", config_.path().toUtf8());
        if (!QFile::exists(qEnvironmentVariable("JEDITOR_TEST_PYTHON"))) {
            QSKIP("no test interpreter (JEDITOR_TEST_PYTHON)");
        }
    }

    void init() {
        project_ = std::make_unique<QTemporaryDir>();
        const QJsonObject problem{{"message", "wrong"}, {"severity", 1}, {"range", je::toJson(je::LspRange{{0, 0}, {0, 5}})}};
        const QJsonObject answers{{"capabilities", QJsonObject{{"textDocumentSync", 1}}}, {"publish", QJsonArray{problem}}};
        const QString file = write("answers.json", QJsonDocument(answers).toJson());
        auto settings = je::openSettings();
        settings->clear();
        settings->setValue("lsp/python", QStringLiteral("\"%1\" \"%2\" \"%3\"")
                                             .arg(qEnvironmentVariable("JEDITOR_TEST_PYTHON"), QString::fromUtf8(JEDITOR_LSP_FIXTURE), file));
        settings->sync();
        window_ = std::make_unique<je::MainWindow>();
        window_->show();
        window_->openProject(project_->path());
        first_ = window_->openFile(write("first.py", "value = 1\n"));
        second_ = window_->openFile(write("second.py", "other = 2\n"));
        QVERIFY(first_ && second_);
        QTRY_VERIFY_WITH_TIMEOUT(!first_->diagnostics().isEmpty() && !second_->diagnostics().isEmpty(), kServerTimeoutMs);
    }

    // 開啟專案會變更程序工作目錄；離開它，暫存專案才能刪除 / Opening a project changes the working directory; leaving it lets the
    // temporary project be removed.
    void cleanup() {
        window_.reset();
        QDir::setCurrent(QDir::rootPath());
        project_.reset();
    }

    void closingATab() {
        keepDiagnosticsComing(second_);
        QVERIFY(trigger(*window_, "Close Tab"));
        QTRY_VERIFY(second_.isNull());
        QTest::qWait(kLateMessagesMs);
        // 另一個分頁照常收到診斷 / The other tab still receives its diagnostics.
        first_->setDiagnostics({});
        keepDiagnosticsComing(first_);
        QTRY_VERIFY_WITH_TIMEOUT(!first_->diagnostics().isEmpty(), kServerTimeoutMs);
    }

    void closingASplitView() {
        QVERIFY(trigger(*window_, "Split Right"));
        QPointer<je::CodeEditor> view = splitViewOf(*window_, second_);
        QVERIFY(view);
        keepDiagnosticsComing(second_);
        QVERIFY(trigger(*window_, "Unsplit All"));
        QTRY_VERIFY(view.isNull());
        QTest::qWait(kLateMessagesMs);
        QVERIFY(second_ && !second_->diagnostics().isEmpty());
    }

    void closingATabWithASplitView() {
        QVERIFY(trigger(*window_, "Split Right"));
        QPointer<je::CodeEditor> view = splitViewOf(*window_, second_);
        QVERIFY(view);
        keepDiagnosticsComing(second_);
        window_->openFile(second_->filePath());
        QVERIFY(trigger(*window_, "Close All but Pinned"));
        QTRY_VERIFY(second_.isNull() && view.isNull() && first_.isNull());
        QTest::qWait(kLateMessagesMs);
    }

    void closingTheProject() {
        keepDiagnosticsComing(first_);
        keepDiagnosticsComing(second_);
        QVERIFY(trigger(*window_, "Close Project"));
        QTRY_VERIFY(first_.isNull() && second_.isNull());
        QTest::qWait(kLateMessagesMs);
    }

    void closingTheWindow() {
        keepDiagnosticsComing(first_);
        keepDiagnosticsComing(second_);
        QVERIFY(window_->close());
        window_.reset();
        QVERIFY(first_.isNull() && second_.isNull());
        QTest::qWait(kLateMessagesMs);
    }

private:
    QString write(const QString& name, const QByteArray& text) const {
        QFile file(project_->filePath(name));
        if (!file.open(QIODevice::WriteOnly) || file.write(text) != text.size()) {
            qFatal("cannot write the test file");
        }
        return file.fileName();
    }

    // 一次編輯讓伺服器再送一串診斷；存檔狀態還原，關閉時才不會問要不要存 / One edit makes the server send another run of
    // diagnostics. The saved state is restored so closing asks nothing.
    static void keepDiagnosticsComing(je::CodeEditor* editor) {
        editor->appendPlainText("# note");
        editor->document()->setModified(false);
    }

    QTemporaryDir config_;
    std::unique_ptr<QTemporaryDir> project_;
    std::unique_ptr<je::MainWindow> window_;
    QPointer<je::CodeEditor> first_;
    QPointer<je::CodeEditor> second_;
};

QTEST_MAIN(TestClosingEditors)
#include "test_closing_editors.moc"
