#include "core/Interpreter.h"
#include "ui/DownloadPythonDialog.h"
#include "ui/InterpreterPage.h"
#include "ui/PythonDiscovery.h"

#include <QApplication>
#include <QComboBox>
#include <QLineEdit>
#include <QMessageBox>
#include <QPlainTextEdit>
#include <QTimer>
#include <QToolButton>
#include <QTreeWidget>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QScopeGuard>
#include <cstdio>
#include <QListWidget>
#include <QPushButton>
#include <QSignalSpy>
#include <QtTest>

namespace {

// 讓測試本身回應查詢，可以驗證逾時與錯誤退出，不必安裝任何工具。
// Run the test executable as the listing tool so timeouts and failures need no installed utility.
int listPython() {
    const auto mode = qgetenv("JEDITOR_DISCOVERY_CASE");
    if (mode == "slow") QThread::sleep(15);
    if (mode == "input") std::getchar();
    const auto python = qEnvironmentVariable("JEDITOR_DISCOVERY_PYTHON");
    QJsonArray found{QJsonObject{{"implementation", "cpython"}, {"path", python}}};
    auto data = QJsonDocument(found).toJson();
    if (mode == "large") data += QByteArray(2 * 1024 * 1024, ' ');
    std::fwrite(data.data(), 1, static_cast<size_t>(data.size()), stdout);
    return mode == "error" ? 1 : 0;
}

int listPackages() {
    const auto program = QCoreApplication::applicationFilePath();
    QFile marker(program + ".called");
    if (!marker.open(QIODevice::WriteOnly)) return 1;
    const bool second = program.contains("/.venv/");
    const auto name = second ? QStringLiteral("second") : QStringLiteral("first");
    const QJsonArray packages{QJsonObject{{"name", name}, {"version", "1.0"}}};
    const auto data = QJsonDocument(packages).toJson();
    std::fwrite(data.data(), 1, static_cast<size_t>(data.size()), stdout);
    return 0;
}

bool copyInterpreter(const QString& python) {
    return QDir().mkpath(QFileInfo(python).absolutePath()) && QFile::copy(QCoreApplication::applicationFilePath(), python);
}

QComboBox* editableChoice(je::InterpreterPage& page) {
    for (auto* combo : page.findChildren<QComboBox*>()) {
        if (combo->isEditable()) return combo;
    }
    return nullptr;
}

}  // namespace

// 只檢查對話框的內容與按鈕，不按「安裝」，所以不會真的下載或安裝任何東西
// Only the dialog's contents and buttons are checked; Install is never pressed, so nothing is downloaded or installed.
class TestDownloadPython : public QObject {
    Q_OBJECT

private slots:
    void theDialogOffersVersionsAndStrategies() {
        je::DownloadPythonDialog dialog;
        auto* versions = dialog.findChild<QListWidget*>();
        auto* strategy = dialog.findChild<QComboBox*>();
        QVERIFY(versions != nullptr && strategy != nullptr);
        QVERIFY(versions->count() >= 2);
        QVERIFY(versions->item(0)->text().contains("recommended"));
        const je::InstallTools tools = je::PythonDiscovery::instance().tools();
        const int expected = static_cast<int>(je::availableStrategies(tools, 14).size());
        // 選了最新版：可用方式的數量和工具探測的結果一致 / The newest version: as many strategies as the tools allow.
        if (versions->item(0)->text().contains("3.14")) {
            QCOMPARE(strategy->count(), expected);
        }
        // 換版本時，可用方式跟著那個版本變 / Choosing another version recomputes its strategies.
        versions->setCurrentRow(versions->count() - 1);
        const int minor = je::pythonMinorFromVersionText(versions->currentItem()->text());
        QCOMPARE(strategy->count(), static_cast<int>(je::availableStrategies(tools, minor).size()));
        QVERIFY(dialog.installedInterpreter().isEmpty());
    }

    void discoveryFindsThisMachinesPythonAndCachesIt() {
        je::PythonDiscovery& discovery = je::PythonDiscovery::instance();
        QSignalSpy updated(&discovery, &je::PythonDiscovery::updated);
        discovery.ensureScanned();
        if (discovery.isScanning()) {
            QVERIFY(updated.wait(60000));
        }
        QVERIFY(discovery.hasScanned());
        const int scans = static_cast<int>(updated.size());
        // 第二次不再掃描 / A second call does not scan again.
        discovery.ensureScanned();
        QCOMPARE(static_cast<int>(updated.size()), scans);
        // 這台機器有 Python（專案的 .venv 用它建立）/ This machine has Python (the project's .venv was made with it).
        QVERIFY(!discovery.interpreters().isEmpty());
    }

    void switchingInterpretersDiscardsTheOldPackageList() {
        QTemporaryDir root;
        QVERIFY(root.isValid());
        const auto first = je::venvPython(root.filePath("venv"));
        const auto second = je::venvPython(root.filePath(".venv"));
        QVERIFY(copyInterpreter(first) && copyInterpreter(second));
        const auto previous = je::savedPackageTool();
        const auto restore = qScopeGuard([previous] { je::savePackageTool(previous); });
        je::savePackageTool(je::PackageTool::Pip);
        je::InterpreterPage page(root.path(), first);
        auto* choice = editableChoice(page);
        auto* packages = page.findChild<QTreeWidget*>();
        QVERIFY(choice && packages);
        const auto index = choice->findText(QDir::toNativeSeparators(second));
        QVERIFY(index >= 0);
        choice->setCurrentIndex(index);
        emit choice->activated(index);
        QTRY_COMPARE_WITH_TIMEOUT(packages->topLevelItemCount(), 1, 10000);
        QCOMPARE(packages->topLevelItem(0)->text(0), QString("second"));
        packages->setCurrentItem(packages->topLevelItem(0));
        choice->setEditText("still typing");
        QCOMPARE(packages->topLevelItemCount(), 0);
        QVERIFY(!packages->currentItem());
    }

    void rebuildingTheVenvDuringConfirmationCancelsTheUninstall() {
        QTemporaryDir root;
        QVERIFY(root.isValid());
        const auto python = je::venvPython(root.filePath(".venv"));
        QVERIFY(copyInterpreter(python));
        const auto previous = je::savedPackageTool();
        const auto restore = qScopeGuard([previous] { je::savePackageTool(previous); });
        je::savePackageTool(je::PackageTool::Pip);
        je::InterpreterPage page(root.path(), python);
        auto* packages = page.findChild<QTreeWidget*>();
        QTRY_COMPARE_WITH_TIMEOUT(packages->topLevelItemCount(), 1, 10000);
        packages->setCurrentItem(packages->topLevelItem(0));
        QPushButton* uninstall = nullptr;
        for (auto* button : page.findChildren<QPushButton*>()) {
            if (button->text() == "Uninstall") uninstall = button;
        }
        QVERIFY(uninstall && uninstall->isEnabled());
        bool confirmed = false;
        QTimer::singleShot(0, &page, [&] {
            auto* question = qobject_cast<QMessageBox*>(QApplication::activeModalWidget());
            if (!question) return;
            QFile config(root.filePath(".venv/pyvenv.cfg"));
            confirmed = config.open(QIODevice::WriteOnly) && config.write("home = changed") > 0
                && question->text().contains(QDir::toNativeSeparators(python))
                && question->defaultButton() == question->button(QMessageBox::No);
            question->button(QMessageBox::Yes)->click();
        });
        uninstall->click();
        QVERIFY(confirmed);
        QCOMPARE(packages->topLevelItemCount(), 0);
        const auto log = page.findChild<QPlainTextEdit*>()->toPlainText();
        QVERIFY(log.contains("Refresh the package list"));
        QVERIFY(!log.contains("pip uninstall"));
    }

    void rescanFindsANewProjectEnvironmentWithoutRunningIt() {
        QTemporaryDir root;
        QVERIFY(root.isValid());
        je::InterpreterPage page(root.path(), {});
        auto* choice = editableChoice(page);
        auto* refresh = page.findChild<QToolButton*>("rescanInterpreters");
        QVERIFY(choice && refresh && !refresh->accessibleName().isEmpty());
        const auto second = je::venvPython(root.filePath(".venv"));
        const auto native = QDir::toNativeSeparators(second);
        QCOMPARE(choice->findText(native), -1);
        QVERIFY(copyInterpreter(second));
        choice->setEditText("my unfinished path");
        choice->lineEdit()->setSelection(3, 10);
        QSignalSpy changed(choice, &QComboBox::currentTextChanged);
        QTRY_VERIFY(refresh->isEnabled());
        refresh->click();
        QTRY_VERIFY_WITH_TIMEOUT(refresh->isEnabled() && choice->findText(native) >= 0, 15000);
        QCOMPARE(choice->currentText(), QString("my unfinished path"));
        QCOMPARE(choice->lineEdit()->selectedText(), QString("unfinished"));
        QVERIFY(changed.isEmpty());
        QVERIFY(!QFileInfo::exists(second + ".called"));
        QVERIFY(QFile::rename(second, second + ".old"));
        refresh->click();
        QTRY_VERIFY_WITH_TIMEOUT(refresh->isEnabled() && choice->findText(native) < 0, 15000);
        QCOMPARE(choice->currentText(), QString("my unfinished path"));
        QVERIFY(changed.isEmpty());
    }

    void discoveryIgnoresBadOutputAndKeepsTheLastRefresh() {
        QTemporaryDir bin;
        QVERIFY(bin.isValid());
#ifdef Q_OS_WIN
        const auto uv = bin.filePath("uv.exe");
#else
        const auto uv = bin.filePath("uv");
#endif
        QVERIFY(QFile::copy(QCoreApplication::applicationFilePath(), uv));
        const auto path = qgetenv("PATH");
        const auto guard = qScopeGuard([path] {
            qputenv("PATH", path);
            qunsetenv("JEDITOR_DISCOVERY_CASE");
            qunsetenv("JEDITOR_DISCOVERY_PYTHON");
        });
        qputenv("PATH", QFile::encodeName(bin.path()) + QDir::listSeparator().toLatin1() + path);
        auto& discovery = je::PythonDiscovery::instance();
        QCOMPARE(discovery.tools().uv, uv);
        QSignalSpy updated(&discovery, &je::PythonDiscovery::updated);
        qputenv("JEDITOR_DISCOVERY_PYTHON", uv.toUtf8());
        for (const auto& mode : {"error", "large", "slow", "input"}) {
            updated.clear();
            qputenv("JEDITOR_DISCOVERY_CASE", mode);
            discovery.refresh();
            QVERIFY(updated.wait(12000));
            QVERIFY(!discovery.isScanning());
            QCOMPARE(discovery.interpreters().contains(uv), QByteArray(mode) == "input");
        }
        updated.clear();
        qputenv("JEDITOR_DISCOVERY_CASE", "ok");
        discovery.refresh();
        const auto latest = bin.filePath("installed");
        QVERIFY(QFile::copy(uv, latest));
        qputenv("JEDITOR_DISCOVERY_PYTHON", latest.toUtf8());
        discovery.refresh();
        discovery.refresh();
        QVERIFY(updated.wait(12000));
        QVERIFY(!discovery.isScanning());
        QVERIFY(discovery.interpreters().contains(latest));
        QVERIFY(!discovery.interpreters().contains(uv));
        QCOMPARE(updated.size(), 1);
    }
};

int main(int argc, char* argv[]) {
    if (argc > 2 && QByteArray(argv[1]) == "python" && QByteArray(argv[2]) == "list" && qEnvironmentVariableIsSet("JEDITOR_DISCOVERY_CASE"))
        return listPython();
    if (argc > 3 && QByteArray(argv[1]) == "-m" && QByteArray(argv[2]) == "pip") {
        if (QByteArray(argv[3]) != "list") return 1;
        QCoreApplication app(argc, argv);
        return listPackages();
    }
    QApplication app(argc, argv);
    TestDownloadPython test;
    return QTest::qExec(&test, argc, argv);
}
#include "test_download_python.moc"
