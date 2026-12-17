#include "core/ColorScheme.h"
#include "core/Settings.h"

#include <QFile>
#include <QTemporaryDir>
#include <QtTest>

namespace {

constexpr int kKeyword = 1;
constexpr int kComment = 4;
constexpr int kNumber = 5;

// 以 Darcula 為底，只改幾個顏色的 .icls，和 PyCharm 匯出的格式相同
// An .icls built on Darcula that changes a few colours, in the format PyCharm exports.
const char kIcls[] = R"j(<scheme name="My Darcula" version="142" parent_scheme="Darcula">
  <colors>
    <option name="CARET_ROW_COLOR" value="303030" />
    <option name="LINE_NUMBERS_COLOR" value="" />
  </colors>
  <attributes>
    <option name="TEXT">
      <value>
        <option name="FOREGROUND" value="eeeeee" />
        <option name="BACKGROUND" value="202020" />
      </value>
    </option>
    <option name="DEFAULT_KEYWORD">
      <value>
        <option name="FOREGROUND" value="ff8800" />
        <option name="FONT_TYPE" value="1" />
      </value>
    </option>
    <option name="PY.LINE_COMMENT" baseAttributes="MY_COMMENT" />
    <option name="MY_COMMENT">
      <value>
        <option name="FOREGROUND" value="80" />
        <option name="FONT_TYPE" value="2" />
      </value>
    </option>
  </attributes>
</scheme>)j";

}  // namespace

class TestColorScheme : public QObject {
    Q_OBJECT

private slots:
    void hexColoursAcceptJetBrainsShortForms() {
        QCOMPARE(je::parseHexColor(QStringLiteral("80")), 0x000080u);
        QCOMPARE(je::parseHexColor(QStringLiteral("#1E1F22")), 0x1e1f22u);
        QCOMPARE(je::parseHexColor(QStringLiteral("FFFFFF3B")), 0xffffffu);
        QCOMPARE(je::parseHexColor(QStringLiteral("")), je::kNoColor);
        QCOMPARE(je::hexColorName(0x0a0b0c), QString("#0a0b0c"));
    }

    void builtinsCoverPyCharmsSchemes() {
        QVERIFY(je::findBuiltinScheme("Islands Dark") != nullptr);
        QVERIFY(je::findBuiltinScheme("intellij-light") != nullptr);
        QVERIFY(!je::findBuiltinScheme("light")->dark);
        QCOMPARE(je::findBuiltinScheme("darcula")->color(je::SchemeColor::EditorBackground), 0x2b2b2bu);
        QCOMPARE(je::schemeTokenNames().size(), je::kSchemeTokenCount);
        QCOMPARE(je::schemeColorNames().size(), static_cast<qsizetype>(je::SchemeColor::Count));
    }

    void anIclsFileLayersOntoItsParent() {
        QString error;
        const std::optional<je::ColorScheme> scheme = je::parseIclsScheme(kIcls, &error);
        QVERIFY2(scheme.has_value(), qPrintable(error));
        QCOMPARE(scheme->name, QString("My Darcula"));
        QCOMPARE(scheme->color(je::SchemeColor::EditorBackground), 0x202020u);
        QCOMPARE(scheme->color(je::SchemeColor::CurrentLine), 0x303030u);
        // 空值不覆蓋，沿用 Darcula / An empty value does not override; Darcula's stays.
        QCOMPARE(scheme->color(je::SchemeColor::LineNumber), 0x606366u);
        QCOMPARE(scheme->tokens[kKeyword].foreground, 0xff8800u);
        QVERIFY(scheme->tokens[kKeyword].bold);
        QCOMPARE(scheme->tokens[kComment].foreground, 0x000080u);
        QVERIFY(scheme->tokens[kComment].italic);
        QCOMPARE(scheme->tokens[kNumber].foreground, 0x6897bbu);
        QVERIFY(scheme->dark);
        QVERIFY(!je::parseIclsScheme("<notascheme/>", &error).has_value());
    }

    void jsonSchemesNameColoursAndTokens() {
        const QByteArray json = R"j({"name": "Paper", "parent": "light",
            "colors": {"editorBackground": "#fdf6e3", "currentLine": "#eee8d5"},
            "tokens": {"keyword": "#859900", "comment": {"foreground": "#93a1a1", "italic": true}}})j";
        QString error;
        const std::optional<je::ColorScheme> scheme = je::parseJsonScheme(json, &error);
        QVERIFY2(scheme.has_value(), qPrintable(error));
        QCOMPARE(scheme->name, QString("Paper"));
        QVERIFY(!scheme->dark);
        QCOMPARE(scheme->color(je::SchemeColor::EditorBackground), 0xfdf6e3u);
        QCOMPARE(scheme->tokens[kKeyword].foreground, 0x859900u);
        QVERIFY(scheme->tokens[kComment].italic);
        QCOMPARE(scheme->tokens[kNumber].foreground, 0x1750ebu);
    }

    void filesGetAnIdFromTheirName() {
        QTemporaryDir dir;
        QFile file(dir.filePath("Fancy.icls"));
        QVERIFY(file.open(QIODevice::WriteOnly));
        file.write(kIcls);
        file.close();
        const std::optional<je::ColorScheme> scheme = je::loadColorSchemeFile(file.fileName(), nullptr);
        QVERIFY(scheme.has_value());
        QCOMPARE(scheme->id, QString("file:fancy"));
        QVERIFY(!je::loadColorSchemeFile(dir.filePath("missing.json"), nullptr).has_value());
    }

    void uiScaleAcceptsFactorsAndPercentages() {
        QVERIFY(!je::parseUiScale("auto").has_value());
        QVERIFY(!je::parseUiScale("").has_value());
        QCOMPARE(*je::parseUiScale("1.25"), 1.25);
        QCOMPARE(*je::parseUiScale("150%"), 1.5);
        QVERIFY(!je::parseUiScale("9").has_value());
        QVERIFY(!je::parseUiScale("big").has_value());
    }
};

QTEST_GUILESS_MAIN(TestColorScheme)
#include "test_color_scheme.moc"
