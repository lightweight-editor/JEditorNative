#include "PythonProjectFixture.h"

namespace {

const je::PythonEntity* find(const QList<je::PythonEntity>& entities, const QString& name) {
    for (const auto& entity : entities) {
        if (entity.name == name) {
            return &entity;
        }
    }
    return nullptr;
}

QStringList targets(const QList<je::PythonEntity>& entities, const je::PythonEntity& source) {
    QStringList names;
    for (const auto& edge : source.dependencies) {
        names.append(entities.value(edge.target).name);
    }
    return names;
}

}  // namespace

class TestPythonProject : public QObject {
    Q_OBJECT

private slots:
    void aliasesMixinsAndUnsavedMembers() {
        PythonProjectFixture p;
        p.file("pkg/core.py", "class Parent: pass\nclass Left: pass\n");
        p.file("pkg/wrong.py", "class Parent: pass\n");
        p.file("pkg/view.py", "class OnDisk: pass\n");
        p.file("pkg/view.py", "from .core import Parent as P\nimport pkg.core as c\n"
                              "@register\nclass View(P[int], c.Left, External, metaclass=Meta):\n"
                              "    count: int = 3\n    title: str\n    @property\n    def label(self):\n"
                              "        self._name = 'new'\n        self._name = 'changed'\n"
                              "    async def run(self): pass\n"
                              "def helper(): pass\n", true);
        const auto graph = p.index();
        QVERIFY(!graph.limited);
        QCOMPARE(graph.modules.size(), 3);
        QCOMPARE(graph.classes.size(), 4);
        const auto* view = find(graph.classes, "pkg.view.View");
        QVERIFY(view);
        QCOMPARE(view->point.path, p.dir.filePath("pkg/view.py"));
        QCOMPARE(view->point.line, 3);
        QCOMPARE(view->point.column, 6);
        QCOMPARE(targets(graph.classes, *view), QStringList({"pkg.core.Parent", "pkg.core.Left"}));
        QCOMPARE(view->dependencies.first().point.column, 11);
        QCOMPARE(view->members.size(), 5);
        QCOMPARE(view->members.at(0).kind, je::PythonMember::Field);
        QCOMPARE(view->members.at(1).name, QString("title"));
        QCOMPARE(view->members.at(2).kind, je::PythonMember::Method);
        QCOMPARE(view->members.at(2).point.line, 7);
        QCOMPARE(view->members.at(3).name, QString("_name"));
        QCOMPARE(view->members.at(3).point.column, 13);
        QCOMPARE(view->members.at(4).name, QString("run"));
        const auto* module = find(graph.modules, "pkg.view");
        QVERIFY(module);
        QCOMPARE(targets(graph.modules, *module), QStringList{"pkg.core"});
        QCOMPARE(module->members.size(), 2);
        QCOMPARE(module->members.first().kind, je::PythonMember::Class);
        QCOMPARE(module->members.last().kind, je::PythonMember::Function);
    }

    void localImportsPreserveCyclesAndQualifiedNames() {
        PythonProjectFixture p;
        p.file("src/pkg/__init__.py", "from .model import Base\n");
        p.file("src/pkg/model.py", "from . import sub\nclass Base: pass\n");
        p.file("src/pkg/sub.py", "from . import model as m\nimport pkg.model\nimport json\n"
                                 "class A(m.Base):\n    class Child(pkg.model.Base): pass\n");
        const auto graph = p.index();
        QCOMPARE(graph.modules.size(), 3);
        const auto* init = find(graph.modules, "pkg");
        const auto* model = find(graph.modules, "pkg.model");
        const auto* sub = find(graph.modules, "pkg.sub");
        QVERIFY(init && model && sub);
        QCOMPARE(targets(graph.modules, *init), QStringList{"pkg.model"});
        QCOMPARE(targets(graph.modules, *model), QStringList{"pkg.sub"});
        QCOMPARE(targets(graph.modules, *sub), QStringList{"pkg.model"});
        QCOMPARE(sub->dependencies.first().point.column, 14);
        const auto* child = find(graph.classes, "pkg.sub.A.Child");
        const auto* outer = find(graph.classes, "pkg.sub.A");
        QVERIFY(child && outer);
        QCOMPARE(targets(graph.classes, *child), QStringList{"pkg.model.Base"});
        QCOMPARE(targets(graph.classes, *outer), QStringList{"pkg.model.Base"});
        QCOMPARE(outer->members.first().kind, je::PythonMember::Class);
    }

    void neverGuessesAcrossRootsOrIgnoresProjectBoundaries() {
        PythonProjectFixture p;
        p.file("first/core.py", "class Base: pass");
        p.file("second/core.py", "class Base: pass");
        QVERIFY(p.request.layout.mark(p.dir.filePath("first"), je::FolderRole::Sources));
        QVERIFY(p.request.layout.mark(p.dir.filePath("second"), je::FolderRole::Sources));
        p.file("consumer.py", "from core import Base\nclass Viewer(Base): pass");
        p.file("third/extra.py", "class Excluded: pass");
        QVERIFY(p.request.layout.mark(p.dir.filePath("third"), je::FolderRole::Excluded));
        p.file("build/helpers.py", "class Generated: pass");
        p.file(".venv/tool.py", "class Ignored: pass", true);
        p.file("script.txt", "class Text: pass");
        p.file("../outside.py", "class Outside: pass", true);
        p.file("live.py", "class NewFile: pass", true);
        const auto graph = p.index();
        QCOMPARE(graph.modules.size(), 4);
        const auto* view = find(graph.classes, "consumer.Viewer");
        QVERIFY(view && view->dependencies.isEmpty());
        QVERIFY(find(graph.classes, "live.NewFile"));
        QVERIFY(!find(graph.classes, "outside.Outside"));
        for (const auto& module : graph.modules) {
            QVERIFY(module.dependencies.isEmpty());
        }
    }

    void honoursExplicitSourceRootsInsideIgnoredFolders() {
        PythonProjectFixture p;
        p.file("build/generated/service.py", "class Handler: pass");
        p.file("build/ignored.py", "class Other: pass");
        QVERIFY(p.request.layout.mark(p.dir.filePath("build/generated"), je::FolderRole::Sources));
        const auto graph = p.index();
        QCOMPARE(graph.classes.size(), 1);
        QCOMPARE(graph.classes.first().name, QString("service.Handler"));
    }

    void keepsUtf16PositionsAndUsablePartialDefinitions() {
        PythonProjectFixture p;
        p.file("unicode.py", "class Parent: pass\nclass 𐐀(Parent):\n    def method(self):\n"
                             "        if True:\n            self.名稱 = 'value'\n"
                             "\ndef unfinished(\n");
        const auto graph = p.index();
        const auto* child = find(graph.classes, "unicode.𐐀");
        QVERIFY(child);
        QCOMPARE(child->dependencies.size(), 1);
        QCOMPARE(child->dependencies.first().point.column, 9);
        QCOMPARE(child->members.size(), 2);
        QCOMPARE(child->members.last().name, QString("名稱"));
        QCOMPARE(child->members.last().point.line, 4);
        QCOMPARE(child->members.last().point.column, 17);
    }

    void ignoresInvalidBytesAndStopsOnOversizedImports() {
        PythonProjectFixture p;
        p.file("invalid.py", QString("class Decoy: pass") + QChar::Null);
        for (int i = 0; i < 13; ++i) {
            p.file(QStringLiteral("large%1.py").arg(i), QString("import os\n").repeated(2000));
        }
        const auto graph = p.index();
        QVERIFY(graph.limited);
        QCOMPARE(graph.skipped, 1);
        QVERIFY(graph.classes.isEmpty());
        QVERIFY(graph.modules.size() < 13);
    }

    void limitsCorruptOrHugeInputAndHonoursCancellation() {
        PythonProjectFixture p;
        p.file("small.py", "class Good: pass\n");
        p.file("large.py", QString(1024 * 1024, u'a'));
        p.file("large_buffer.py", QString(1024 * 1024, u'b'), true);
        p.file("stale.py", "class Stale: pass");
        p.file("stale.py", QString(), true);
        p.request.files.append("missing.py");
        const auto graph = p.index();
        QVERIFY(graph.limited);
        QCOMPARE(graph.skipped, 3);
        QCOMPARE(graph.classes.size(), 1);
        QCOMPARE(graph.classes.first().name, QString("small.Good"));
        p.cancel = true;
        auto cancelled = p.index();
        QVERIFY(cancelled.cancelled);
        QVERIFY(cancelled.modules.isEmpty());
        QVERIFY(cancelled.classes.isEmpty());
    }
};

QTEST_GUILESS_MAIN(TestPythonProject)
#include "test_python_project.moc"
