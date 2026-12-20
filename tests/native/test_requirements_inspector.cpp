#include "core/LspTypes.h"
#include "ui/CodeEditor.h"
#include "ui/RequirementsInspector.h"

#include <QApplication>
#include <QDialog>
#include <QDir>
#include <QFile>
#include <QLabel>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QTimer>
#include <QtTest>

#include <algorithm>

namespace {

constexpr int kCheckTimeoutMs = 60000;
constexpr char kMissing[] = "jeditor-missing-package-xyz";

QString testPython() {
    const QString python = qEnvironmentVariable("JEDITOR_TEST_PYTHON");
    return QFile::exists(python) ? python : QString();
}

bool writeFile(const QString& path, const QByteArray& bytes) {
    QFile file(path);
    return file.open(QIODevice::WriteOnly) && file.write(bytes) == bytes.size();
}

QList<je::Diagnostic> withSource(const QList<je::Diagnostic>& diagnostics, const QString& source) {
    QList<je::Diagnostic> matching;
    for (const je::Diagnostic& diagnostic : diagnostics) {
        if (diagnostic.source == source) {
            matching.append(diagnostic);
        }
    }
    return matching;
}

}  // namespace

class TestRequirementsInspector : public QObject {
    Q_OBJECT

private slots:
    void bannerAndDiagnosticsFollowTheFile() {
        const QString python = testPython();
        if (python.isEmpty()) {
            QSKIP("no test interpreter (JEDITOR_TEST_PYTHON)");
        }
        QTemporaryDir root;
        QVERIFY(root.isValid());
        const QString path = QDir(root.path()).filePath("requirements.txt");
        // coverage 是測試直譯器一定有的套件 / coverage is always installed in the test interpreter.
        QVERIFY(writeFile(path, QByteArray("coverage\n") + kMissing + ">=1.0\n"));
        je::CodeEditor editor;
        QString error;
        QVERIFY(editor.loadFile(path, &error));
        je::Diagnostic foreign;
        foreign.range = {{0, 0}, {0, 1}};
        foreign.source = "server";
        foreign.message = "from a language server";
        editor.setDiagnostics({foreign});

        QWidget host;
        je::RequirementsInspector::Hooks hooks;
        hooks.projectRoot = [&root] { return root.path(); };
        hooks.interpreter = [python] { return python; };
        hooks.currentEditor = [&editor] { return &editor; };
        hooks.editorForPath = [&editor](const QString& file) {
            return je::pathKey(file) == je::pathKey(editor.filePath()) ? &editor : nullptr;
        };
        hooks.openFile = [](const QString&) {};
        hooks.log = [](const QString&) {};
        hooks.status = [](const QString&) {};
        je::RequirementsInspector inspector(hooks, nullptr, &host);
        QSignalSpy checked(&inspector, &je::RequirementsInspector::checked);
        inspector.editorChanged();
        QVERIFY(checked.wait(kCheckTimeoutMs));

        // 橫幅列出缺的套件；警告只在那一行，語言伺服器的診斷還在
        // The banner names the missing package; the warning is on that line only and the server's diagnostic stays.
        QVERIFY(!inspector.banner()->isHidden());
        const auto labels = inspector.banner()->findChildren<QLabel*>();
        QVERIFY(std::any_of(labels.cbegin(), labels.cend(),
                            [](const QLabel* label) { return label->text().contains(QLatin1String(kMissing)); }));
        const auto mine = withSource(editor.diagnostics(), je::RequirementsInspector::kDiagnosticSource);
        QCOMPARE(mine.size(), 1);
        QCOMPARE(mine.first().range.start.line, 1);
        QCOMPARE(mine.first().severity, je::DiagnosticSeverity::Warning);
        QCOMPARE(withSource(editor.diagnostics(), "server").size(), 1);

        // 刪掉那一行：橫幅收起，警告消失 / Deleting the line hides the banner and clears the warning.
        editor.replaceAllText("coverage\n");
        QVERIFY(checked.wait(kCheckTimeoutMs));
        QVERIFY(inspector.banner()->isHidden());
        QVERIFY(withSource(editor.diagnostics(), je::RequirementsInspector::kDiagnosticSource).isEmpty());
        QCOMPARE(withSource(editor.diagnostics(), "server").size(), 1);
    }

    void syncWritesTheImportedPackages() {
        const QString python = testPython();
        if (python.isEmpty() || qEnvironmentVariable("JEDITOR_CONFIG_DIR").isEmpty()) {
            QSKIP("no test interpreter or private settings folder");
        }
        QTemporaryDir root;
        QVERIFY(root.isValid());
        const QDir folder(root.path());
        QVERIFY(writeFile(folder.filePath("main.py"), "import os\nimport coverage\nfrom main import thing\n"));
        QVERIFY(writeFile(folder.filePath("requirements.txt"), QByteArray("# pinned\n") + kMissing + "==1.0\n"));
        QWidget host;
        QString opened;
        je::RequirementsInspector::Hooks hooks;
        hooks.projectRoot = [&root] { return root.path(); };
        hooks.interpreter = [python] { return python; };
        hooks.currentEditor = [] { return nullptr; };
        hooks.editorForPath = [](const QString&) { return nullptr; };
        hooks.openFile = [&opened](const QString& file) { opened = file; };
        hooks.log = [](const QString&) {};
        hooks.status = [](const QString&) {};
        je::RequirementsInspector inspector(hooks, nullptr, &host);
        // 對話框照預設值按 OK / Accept the dialog with its defaults.
        QTimer::singleShot(0, [] {
            if (auto* dialog = qobject_cast<QDialog*>(QApplication::activeModalWidget())) {
                dialog->accept();
            }
        });
        inspector.syncRequirements(&host);
        QTRY_VERIFY_WITH_TIMEOUT(!opened.isEmpty(), kCheckTimeoutMs);
        QFile written(folder.filePath("requirements.txt"));
        QVERIFY(written.open(QIODevice::ReadOnly));
        const QString text = QString::fromUtf8(written.readAll());
        QVERIFY2(text.startsWith(QString("# pinned\n") + kMissing + "==1.0\ncoverage=="), qPrintable(text));
        QVERIFY(!text.contains("\nos"));
    }

    void otherFilesAreIgnored() {
        QTemporaryDir root;
        const QString path = QDir(root.path()).filePath("notes.txt");
        QVERIFY(writeFile(path, "requests\n"));
        je::CodeEditor editor;
        QString error;
        QVERIFY(editor.loadFile(path, &error));
        QWidget host;
        je::RequirementsInspector::Hooks hooks;
        hooks.projectRoot = [&root] { return root.path(); };
        hooks.interpreter = [] { return QString(); };
        hooks.currentEditor = [&editor] { return &editor; };
        je::RequirementsInspector inspector(hooks, nullptr, &host);
        inspector.editorChanged();
        QTest::qWait(1);
        QVERIFY(inspector.banner()->isHidden());
        QVERIFY(editor.diagnostics().isEmpty());
    }
};

QTEST_MAIN(TestRequirementsInspector)
#include "test_requirements_inspector.moc"
