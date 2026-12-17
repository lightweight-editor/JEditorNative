#include "core/NavigationHistory.h"
#include "core/NavigationPreview.h"
#include "core/PathReference.h"
#include "core/Settings.h"

#include <QtTest>

namespace {

je::SymbolEntry symbol(const QString& name, int kind, int depth, int line) {
    je::SymbolEntry entry;
    entry.name = name;
    entry.kind = kind;
    entry.depth = depth;
    entry.position = {line, 0};
    return entry;
}

constexpr int kClass = 5;
constexpr int kMethod = 6;
constexpr int kFunction = 12;
constexpr int kVariable = 13;

}  // namespace

class TestNavigation : public QObject {
    Q_OBJECT

private slots:
    void quickDefinitionOnlyIncludesTheRequestedBlock() {
        const QString text = "one\r\nclass A:\r\n    def run(self):\r\n        text = 1\r\n\r\n        return text\r\n\r\n    def other(self):\r\n        pass\r\n";
        QCOMPARE(je::definitionExcerpt(text, 2), QString("    def run(self):\n        text = 1\n\n        return text"));
        QVERIFY(je::definitionExcerpt(text, -1).isEmpty());
        QVERIFY(je::definitionExcerpt(text, 400).isEmpty());
        QVERIFY(je::definitionExcerpt(QString(80000, 'x'), 0).size() < 600);
    }

    void backAndForwardRetraceJumps() {
        je::NavigationHistory history;
        QVERIFY(!history.canGoBack());
        history.record({"C:/p/a.py", 10, 0});
        history.record({"C:/p/b.py", 50, 4});
        const auto back = history.back({"C:/p/c.py", 3, 0});
        QVERIFY(back.has_value());
        QCOMPARE(back->path, QString("C:/p/b.py"));
        QCOMPARE(back->line, 50);
        QVERIFY(history.canGoForward());
        const auto forward = history.forward(*back);
        QCOMPARE(forward->path, QString("C:/p/c.py"));
        // 新的跳轉清掉 Forward / A new jump clears Forward.
        history.back(*forward);
        history.record({"C:/p/d.py", 1, 0});
        QVERIFY(!history.canGoForward());
    }

    void nearbyPlacesInOneFileAreMerged() {
        je::NavigationHistory history;
        history.record({"C:/p/a.py", 10, 0});
        history.record({"C:/p/a.py", 12, 0});
        history.record({"C:/p/a.py", 100, 0});
        QCOMPARE(history.back({"C:/p/b.py", 0, 0})->line, 100);
        QCOMPARE(history.back({"C:/p/a.py", 100, 0})->line, 12);
        QVERIFY(!history.canGoBack());
    }

    void backSkipsTheCurrentPlace() {
        je::NavigationHistory history;
        history.record({"C:/p/a.py", 10, 0});
        history.record({"C:/p/b.py", 5, 0});
        QCOMPARE(history.back({"C:/p/b.py", 6, 0})->path, QString("C:/p/a.py"));
    }

    void renamedAndDeletedFilesAreFollowed() {
        je::NavigationHistory history;
        history.record({"C:/p/pkg/a.py", 1, 0});
        history.record({"C:/p/b.py", 1, 0});
        history.renamePath("C:/p/pkg", "C:/p/lib");
        history.renamePath("C:/p/b.py", QString());
        QCOMPARE(history.back({})->path, QString("C:/p/lib/a.py"));
        QVERIFY(!history.canGoBack());
    }

    void pythonModuleNamesFollowPackagesAndTheSrcLayout() {
        QCOMPARE(je::pythonModuleName("C:/p", "C:/p/pkg/mod.py"), QString("pkg.mod"));
        QCOMPARE(je::pythonModuleName("C:/p", "C:/p/src/pkg/__init__.py"), QString("pkg"));
        QCOMPARE(je::pythonModuleName("C:/p", "C:/p/main.py"), QString("main"));
        QCOMPARE(je::pythonModuleName("C:/p", "D:/elsewhere/tool.py"), QString("tool"));
    }

    void theReferenceNamesTheEnclosingDefinition() {
        const QList<je::SymbolEntry> symbols = {
            symbol("CONSTANT", kVariable, 0, 0), symbol("Outer", kClass, 0, 2), symbol("field", kVariable, 1, 3),
            symbol("method", kMethod, 1, 5),     symbol("helper", kFunction, 0, 20),
        };
        QCOMPARE(je::enclosingSymbolPath(symbols, 1), QString());
        QCOMPARE(je::enclosingSymbolPath(symbols, 3), QString("Outer"));
        QCOMPARE(je::enclosingSymbolPath(symbols, 7), QString("Outer.method"));
        QCOMPARE(je::enclosingSymbolPath(symbols, 25), QString("helper"));
        QCOMPARE(je::copyReference("C:/p", "C:/p/pkg/m.py", symbols, 7), QString("pkg.m.Outer.method"));
        QCOMPARE(je::copyReference("C:/p", "C:/p/pkg/m.py", symbols, 0), QString("pkg.m"));
        QCOMPARE(je::copyReference("C:/p", "C:/p/docs/a.md", {}, 4), QString("docs/a.md:5"));
    }

    void actionNamesAndProjectGroupsAreStable() {
        QCOMPARE(je::actionSettingsName(QString::fromUtf8("Go to &File…")), QString("GoToFile"));
        QCOMPARE(je::actionSettingsName("Basic Completion\tCtrl+Space"), QString("BasicCompletion"));
        QCOMPARE(je::projectGroup("C:/Code/Proj"), je::projectGroup("C:/Code/Proj/"));
        QVERIFY(je::projectGroup("C:/Code/Proj").startsWith("project-"));
        QVERIFY(je::projectGroup("C:/Code/Proj") != je::projectGroup("C:/Code/Other"));
    }
};

QTEST_GUILESS_MAIN(TestNavigation)
#include "test_navigation.moc"
