#include "core/JsonTranslator.h"

#include <QCoreApplication>
#include <QtTest>

class TestJsonTranslator : public QObject {
    Q_OBJECT

private slots:
    void contextEntriesWinOverPlainOnes() {
        je::JsonTranslator translator;
        QVERIFY(translator.loadJson(R"j({"Save": "儲存", "QPlatformTheme|Save": "存檔", "Empty": ""})j"));
        QCOMPARE(translator.translate("je::MainWindow", "Save"), QString("儲存"));
        QCOMPARE(translator.translate("QPlatformTheme", "Save"), QString("存檔"));
        QVERIFY(translator.loadJson(R"j({"MainWindow|Run": "執行程式"})j"));
        QCOMPARE(translator.translate("je::MainWindow", "Run"), QString("執行程式"));
        QVERIFY(translator.translate("x", "Empty").isEmpty());
        QVERIFY(translator.translate("x", "Missing").isEmpty());
        QVERIFY(!translator.loadJson("not json"));
    }

    void pluralsAreReplacedByQt() {
        je::JsonTranslator translator;
        QVERIFY(translator.loadJson(R"j({"%n file(s)": "%n 個檔案"})j"));
        QCoreApplication::installTranslator(&translator);
        QCOMPARE(QCoreApplication::translate("ctx", "%n file(s)", nullptr, 3), QString("3 個檔案"));
        QCoreApplication::removeTranslator(&translator);
    }

    void theSystemLocalePicksAChineseVariant() {
        QCOMPARE(je::resolveInterfaceLocale("", "zh_TW"), QString("zh_TW"));
        QCOMPARE(je::resolveInterfaceLocale("", "zh_Hant_HK"), QString("zh_TW"));
        QCOMPARE(je::resolveInterfaceLocale("", "zh_CN"), QString("zh_CN"));
        QCOMPARE(je::resolveInterfaceLocale("", "de_DE"), QString("en"));
        QCOMPARE(je::resolveInterfaceLocale("ja", "zh_TW"), QString("ja"));
        QCOMPARE(je::resolveInterfaceLocale("", "ja_JP"), QString("ja"));
    }
};

QTEST_GUILESS_MAIN(TestJsonTranslator)
#include "test_json_translator.moc"
