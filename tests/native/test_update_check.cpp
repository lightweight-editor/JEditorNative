#include "core/Settings.h"
#include "core/UpdateCheck.h"
#include "ui/NotificationCenter.h"
#include "ui/UpdateChecker.h"

#include <QJsonDocument>
#include <QJsonObject>
#include <QMainWindow>
#include <QTemporaryDir>
#include <QtTest>

namespace {

QByteArray release(const QString& tag, bool prerelease = false,
                   const QString& page = "https://github.com/lightweight-editor/JEditorNative/releases/tag/x") {
    return QJsonDocument(QJsonObject{{"tag_name", tag}, {"html_url", page}, {"prerelease", prerelease}, {"draft", false}}).toJson();
}

}  // namespace

class TestUpdateCheck : public QObject {
    Q_OBJECT

private slots:
    void initTestCase() {
        QVERIFY(config_.isValid());
        qputenv("JEDITOR_CONFIG_DIR", config_.path().toUtf8());
    }

    void versionsCompareByNumber() {
        QVERIFY(je::isNewerVersion("0.1.0.100", "0.1.0.73"));
        QVERIFY(!je::isNewerVersion("0.1.0.73", "0.1.0.73"));
        QVERIFY(!je::isNewerVersion("0.1.0.9", "0.1.0.73"));
        QVERIFY(!je::isNewerVersion("nonsense", "0.1.0.73"));
        QVERIFY(je::isReleaseVersion("0.1.0.73"));
        QVERIFY(!je::isReleaseVersion("0.1.0"));
        QVERIFY(!je::isReleaseVersion("0.1.0.73-beta"));
    }

    void onlyRealReleasesOfThisRepositoryCount() {
        const auto found = je::parseLatestRelease(release("v0.1.0.80"));
        QVERIFY(found);
        QCOMPARE(found->version, QString("0.1.0.80"));
        QVERIFY(!je::parseLatestRelease(release("v0.1.0.80", true)));
        QVERIFY(!je::parseLatestRelease(release("v0.1.0.80", false, "https://example.com/releases/")));
        QVERIFY(!je::parseLatestRelease(release("latest")));
        QVERIFY(!je::parseLatestRelease("not json"));
    }

    void theRequestIsHttpsAndCarriesNoPersonalData() {
        const QStringList arguments = je::updateCheckArguments();
        QVERIFY(arguments.last().startsWith("https://api.github.com/repos/lightweight-editor/JEditorNative/"));
        QCOMPARE(arguments.at(arguments.indexOf("--proto") + 1), QString("=https"));
        QCOMPARE(arguments.at(arguments.indexOf("--user-agent") + 1), QString("JEditorNative"));
    }

    void aNewVersionBecomesANotificationThatCanBeSkipped() {
        const QString python = qEnvironmentVariable("JEDITOR_TEST_PYTHON");
        if (!QFile::exists(python)) {
            QSKIP("no test interpreter (JEDITOR_TEST_PYTHON)");
        }
        QFile script(config_.filePath("answer.py"));
        QVERIFY(script.open(QIODevice::WriteOnly));
        script.write("import sys\nsys.stdout.write(open(sys.argv[1]).read())\n");
        script.close();
        QFile answer(config_.filePath("answer.json"));
        QVERIFY(answer.open(QIODevice::WriteOnly));
        answer.write(release("v0.1.0.80"));
        answer.close();
        QMainWindow window;
        auto* center = new je::NotificationCenter(&window);
        je::UpdateChecker checker("0.1.0.73", &window, {python, script.fileName(), answer.fileName()});
        checker.checkNow();
        QTRY_COMPARE_WITH_TIMEOUT(center->log().entries().size(), 1, 30000);
        const auto entry = center->log().entries().first();
        QVERIFY(entry.title.contains("0.1.0.80"));
        QCOMPARE(entry.actions.size(), 2);
        center->runAction(entry.id, 1);
        QCOMPARE(je::openSettings()->value(QLatin1StringView(je::UpdateChecker::kSkippedKey)).toString(), QString("0.1.0.80"));
        QVERIFY(je::openSettings()->value(QLatin1StringView(je::UpdateChecker::kLastCheckKey)).toDateTime().isValid());

        // 已是最新版時，使用者自己按的檢查也要有回答 / A check the user asked for answers even when nothing is new.
        center->clear();
        je::UpdateChecker current("0.1.0.80", &window, {python, script.fileName(), answer.fileName()});
        current.checkNow();
        QTRY_COMPARE_WITH_TIMEOUT(center->log().entries().size(), 1, 30000);
        QVERIFY(center->log().entries().first().content.contains("0.1.0.80"));
    }

private:
    QTemporaryDir config_;
};

QTEST_MAIN(TestUpdateCheck)
#include "test_update_check.moc"
