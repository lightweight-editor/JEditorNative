// 主工具列左側小工具的純邏輯：專案縮寫與徽章顏色、分支分組與篩選、進出提交數。
// The pure logic of the main toolbar's left-hand widgets: project initials and badge colours, branch grouping and
// filtering, incoming and outgoing counts.

#include "core/MainToolbarModel.h"
#include "core/UiTones.h"

#include <QSet>
#include <QtTest>

namespace {

je::GitBranch branch(const QString& name, bool remote = false, bool current = false) {
    je::GitBranch result;
    result.name = name;
    result.remote = remote;
    result.current = current;
    return result;
}

QStringList names(const QList<je::GitBranch>& branches) {
    QStringList result;
    for (const je::GitBranch& entry : branches) {
        result.append(entry.name);
    }
    return result;
}

// WCAG AA 的一般文字門檻 / The WCAG AA threshold for normal text.
constexpr double kReadableContrast = 4.5;
// 大字與圖形的門檻；徽章上的縮寫是粗體 / The threshold for large text and graphics; the badge initials are bold.
constexpr double kBoldContrast = 3.0;

}  // namespace

class TestMainToolbar : public QObject {
    Q_OBJECT

private slots:
    void initialsTakeTheFirstLettersOfTwoWords() {
        QCOMPARE(je::projectInitials("my-project"), QString("MP"));
        QCOMPARE(je::projectInitials("data_tools"), QString("DT"));
        QCOMPARE(je::projectInitials("JEditorNative"), QString("JN"));
        QCOMPARE(je::projectInitials("hello world app"), QString("HW"));
    }

    void oneWordGivesItsFirstTwoLetters() {
        QCOMPARE(je::projectInitials("jeditor"), QString("JE"));
        QCOMPARE(je::projectInitials("a"), QString("A"));
        QCOMPARE(je::projectInitials("2048"), QString("20"));
    }

    void wideScriptsGiveOneCharacterAndEmptyNamesNone() {
        QCOMPARE(je::projectInitials(QString::fromUtf8("專案")), QString::fromUtf8("專"));
        QCOMPARE(je::projectInitials("---"), QString());
        QCOMPARE(je::projectInitials(QString()), QString());
    }

    void theHashIsStableAndSpreadsNames() {
        QCOMPARE(je::stableNameHash("JEditorNative"), je::stableNameHash("JEditorNative"));
        QVERIFY(je::stableNameHash("alpha") != je::stableNameHash("beta"));
        // FNV-1a 的空字串值是固定的偏移量 / FNV-1a of the empty string is its fixed offset basis.
        QCOMPARE(je::stableNameHash(QString()), quint32(2166136261U));
    }

    void badgeColoursAreDeterministicAndReadable() {
        QSet<quint32> backgrounds;
        for (const QString& name : {"alpha", "beta", "gamma", "delta", "epsilon", "zeta", "eta", "theta", "iota"}) {
            for (const bool dark : {false, true}) {
                const auto colours = je::projectBadgeColours(name, dark);
                QCOMPARE(colours.background, je::projectBadgeColours(name, dark).background);
                QVERIFY2(je::contrastRatio(colours.background, colours.foreground) >= kBoldContrast, qPrintable(name));
                backgrounds.insert(colours.background);
            }
        }
        // 不同名稱分到不同顏色 / Different names get different colours.
        QVERIFY(backgrounds.size() > 2);
    }

    void darkThemesDimTheBackground() {
        const auto light = je::projectBadgeColours("project", false);
        const auto dark = je::projectBadgeColours("project", true);
        QVERIFY(light.background != dark.background);
        QVERIFY(je::contrastRatio(dark.background, 0x000000) < je::contrastRatio(light.background, 0x000000));
    }

    void contrastRatioMatchesWcag() {
        QCOMPARE(je::contrastRatio(0xFFFFFF, 0x000000), 21.0);
        QCOMPARE(je::contrastRatio(0x777777, 0x777777), 1.0);
        QVERIFY(je::contrastRatio(0xFFFFFF, 0x767676) >= kReadableContrast);
    }

    void withoutAFilterTheCurrentBranchLeadsAndTheRestKeepTheirOrder() {
        const QList<je::GitBranch> branches{branch("recent"), branch("origin/main", true), branch("main", false, true),
                                            branch("old"), branch("origin/recent", true)};
        const auto groups = je::groupBranches(branches, QString());
        QCOMPARE(names(groups.local), (QStringList{"main", "recent", "old"}));
        QCOMPARE(names(groups.remote), (QStringList{"origin/main", "origin/recent"}));
    }

    void aFilterKeepsFuzzyMatchesBestFirst() {
        const QList<je::GitBranch> branches{branch("release/2.0"), branch("feature/login", false, true),
                                            branch("fix-logging"), branch("origin/feature/login", true)};
        const auto groups = je::groupBranches(branches, "  login ");
        QCOMPARE(names(groups.local), (QStringList{"feature/login", "fix-logging"}));
        QCOMPARE(names(groups.remote), QStringList{"origin/feature/login"});
        QVERIFY(je::groupBranches(branches, "zzz").local.isEmpty());
        QVERIFY(je::matchesFilter("upd", "Update Project…"));
        QVERIFY(!je::matchesFilter("push", "Commit…"));
        QVERIFY(je::matchesFilter(" ", "anything"));
    }

    void aheadBehindShowsIncomingThenOutgoing() {
        QCOMPARE(je::aheadBehindText(0, 0), QString());
        QCOMPARE(je::aheadBehindText(1, 2), QString::fromUtf8("↓2 ↑1"));
        QCOMPARE(je::aheadBehindText(3, 0), QString::fromUtf8("↑3"));
        QCOMPARE(je::aheadBehindText(0, 4), QString::fromUtf8("↓4"));
    }

    void aDetachedHeadShowsTheShortCommit() {
        QCOMPARE(je::vcsBranchLabel("main", "0123456789abcdef"), QString("main"));
        QCOMPARE(je::vcsBranchLabel(QString(), "0123456789abcdef"), QString("01234567"));
    }

    void recentProjectsAreUniqueAndLimited() {
        const QStringList recent{"C:/work/a", " ", "C:/work/b", "C:/work/a", "C:/work/c"};
        QCOMPARE(je::recentProjectsForMenu(recent, 10), (QStringList{"C:/work/a", "C:/work/b", "C:/work/c"}));
        QCOMPARE(je::recentProjectsForMenu(recent, 2), (QStringList{"C:/work/a", "C:/work/b"}));
    }
};

QTEST_APPLESS_MAIN(TestMainToolbar)
#include "test_main_toolbar.moc"
