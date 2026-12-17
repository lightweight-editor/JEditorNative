#include "syntax/PythonRelations.h"

#include "core/LspTypes.h"

#include <QDir>
#include <QFile>
#include <QTemporaryDir>
#include <QtTest>

namespace {

class Project {
public:
    Project() {
        request.root = dir_.path();
        request.source.path = dir_.filePath("pkg/focus.py");
        request.source.line = 3;
        QDir(dir_.path()).mkpath("pkg");
    }

    void file(const QString& name, const QString& text, bool unsaved = false) {
        const auto path = dir_.filePath(name);
        request.files.append(name);
        if (unsaved) {
            request.buffers.insert(je::pathKey(path), text);
        } else {
            QFile file(path);
            QVERIFY(file.open(QIODevice::WriteOnly));
            file.write(text.toUtf8());
        }
    }

    QTemporaryDir dir_;
    je::RelationRequest request;
    std::atomic_bool cancel = false;
};

}  // namespace

class TestPythonRelations : public QObject {
    Q_OBJECT

private slots:
    void followsAliasesMergesDiamondsAndUsesUnsavedSource() {
        Project p;
        p.file("pkg/core.py", "class Parent:\n    def calc(self): pass\n");
        p.file("pkg/base.py", "from .core import Parent\nclass Left(Parent): pass\nclass Right(Parent): pass\n");
        p.file("pkg/other.py", "class Parent:\n    def calc(self): return 0\n");
        p.file("pkg/focus.py", "from .base import Left as L, Right\nclass Choice(L[int], Right):\n"
                               "    @classmethod\n    async def calc(cls): return 42\n", true);
        p.file("pkg/next.py", "import pkg.focus as f\nclass Child(f.Choice):\n    def calc(self): return 3\n");
        auto result = je::pythonRelations(p.request, p.cancel);
        QVERIFY(!result.limited);
        QVERIFY(result.root >= 0);
        const auto& root = result.methods.at(result.root);
        QCOMPARE(root.target.label, QString("pkg.focus.Choice.calc"));
        QCOMPARE(result.firstBase.line, 1);
        QCOMPARE(result.firstBase.column, 13);
        QCOMPARE(result.method, QString("calc"));
        QCOMPARE(root.target.point.line, 3);
        QCOMPARE(root.target.point.column, 14);
        QCOMPARE(root.parents.size(), 1);
        QCOMPARE(root.overrides.size(), 1);
        const auto& parent = result.methods.at(root.parents.first());
        QCOMPARE(parent.target.label, QString("pkg.core.Parent.calc"));
        QCOMPARE(parent.target.point.line, 1);
        QCOMPARE(parent.target.point.column, 8);
        QCOMPARE(parent.overrides, QList<int>{result.root});
        QCOMPARE(result.methods.at(root.overrides.first()).target.label, QString("pkg.next.Child.calc"));
        QCOMPARE(result.related.size(), 2);
    }

    void nearestDeclarationWinsAndAnUnimportedNamesakeDoesNotMatch() {
        Project p;
        p.file("pkg/focus.py", "class A:\n    def run(self): pass\nclass B(A):\n    def run(self): pass\n"
                               "class C(B):\n    def run(self): pass\n");
        p.file("pkg/other.py", "class D(B):\n    def run(self): pass\n");
        auto result = je::pythonRelations(p.request, p.cancel);
        QVERIFY(result.root >= 0);
        const auto& root = result.methods.at(result.root);
        QCOMPARE(root.parents.size(), 1);
        QCOMPARE(root.overrides.size(), 1);
        QCOMPARE(result.methods.at(root.overrides.first()).target.label, QString("pkg.focus.C.run"));
        QVERIFY(result.methods.at(root.overrides.first()).overrides.isEmpty());
        p.request.source.line = 8;
        QCOMPARE(je::pythonRelations(p.request, p.cancel).root, -1);
    }

    void relatedTargetsFindTestsAndStubsInBothDirections() {
        Project p;
        p.file("pkg/focus.py", "def total(n):\n    return n\n");
        p.file("pkg/focus.pyi", "def total(n: int) -> int: ...\n");
        p.file("test_focus.py", "def test_other(): pass\ndef test_total(): pass\n");
        p.file("test_wrong.py", "def test_total(): pass\n");
        p.request.source.line = 1;
        auto result = je::pythonRelations(p.request, p.cancel);
        QCOMPARE(result.root, -1);
        QCOMPARE(result.related.size(), 2);
        QList<QString> paths;
        for (const auto& target : std::as_const(result.related)) {
            paths.append(QFileInfo(target.point.path).fileName());
        }
        QVERIFY(paths.contains("test_focus.py"));
        QVERIFY(paths.contains("focus.pyi"));
        p.request.source.path = p.dir_.filePath("test_focus.py");
        result = je::pythonRelations(p.request, p.cancel);
        QVERIFY(!result.related.isEmpty());
        QCOMPARE(result.related.first().label, QString("pkg.focus.total"));
    }

    void implementationWinsOverStubAndStubsBelongToTheirModule() {
        Project p;
        p.file("pkg/base.pyi", "class Base:\n    def run(self) -> int: ...\n");
        p.file("pkg/base.py", "class\tBase:\n    def run(self): return 1\n");
        p.file("pkg/focus.py", "from .base import Base\n\nclass Leaf(Base):\n    def run(self): return 2\n");
        p.file("focus.pyi", "class Leaf:\n    def run(self) -> int: ...\n");
        const auto result = je::pythonRelations(p.request, p.cancel);
        QVERIFY(result.root >= 0);
        const auto& parents = result.methods.at(result.root).parents;
        QCOMPARE(parents.size(), 1);
        QVERIFY(result.methods.at(parents.first()).target.point.path.endsWith("base.py"));
        QCOMPARE(result.related.size(), 1);
    }

    void cancellationAndInvalidGraphsDoNotLoopOrReturnPartialResults() {
        Project p;
        p.file("pkg/focus.py", "class A(B):\n    def run(self): pass\nclass B(A):\n    def run(self): pass\n");
        const auto result = je::pythonRelations(p.request, p.cancel);
        QVERIFY(result.root >= 0);
        QVERIFY(result.methods.at(result.root).parents.isEmpty() || result.methods.at(result.root).overrides.isEmpty());
        p.cancel.store(true);
        const auto cancelled = je::pythonRelations(p.request, p.cancel);
        QVERIFY(cancelled.methods.isEmpty());
        QVERIFY(cancelled.related.isEmpty());
    }
};

QTEST_GUILESS_MAIN(TestPythonRelations)
#include "test_python_relations.moc"
