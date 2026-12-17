#include "ui/DownloadPythonDialog.h"
#include "ui/PythonDiscovery.h"

#include <QComboBox>
#include <QListWidget>
#include <QPushButton>
#include <QSignalSpy>
#include <QtTest>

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
};

QTEST_MAIN(TestDownloadPython)
#include "test_download_python.moc"
