#include "core/LspTypes.h"
#include "syntax/PythonDiagram.h"
#include "ui/DiagramPanel.h"

#include <QComboBox>
#include <QDir>
#include <QFile>
#include <QLabel>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QtConcurrentRun>
#include <QtTest>

namespace {

using je::ClassDiagram;

void write(const QString& path, const QByteArray& content) {
    QFile file(path);
    QVERIFY(file.open(QIODevice::WriteOnly));
    file.write(content);
}

int indexOf(const ClassDiagram& diagram, const QString& name) {
    for (int i = 0; i < diagram.classes.size(); ++i) {
        if (diagram.classes.at(i).name == name) {
            return i;
        }
    }
    return -1;
}

QStringList edgeNames(const ClassDiagram& diagram) {
    QStringList edges;
    for (const auto& [child, parent] : diagram.edges) {
        edges.append(diagram.classes.at(child).name + " -> " + diagram.classes.at(parent).name);
    }
    return edges;
}

// 依選項文字找下拉選單：面板上有「種類」與「範圍」兩個 / Find a combo box by an item, since the panel has kind and scope boxes.
QComboBox* comboWith(QWidget& panel, const QString& item) {
    for (auto* combo : panel.findChildren<QComboBox*>()) {
        if (combo->findText(item) >= 0) {
            return combo;
        }
    }
    return nullptr;
}

ClassDiagram diagramOf(const QString& path, const QString& text) {
    std::atomic_bool cancel = false;
    return je::pythonClassDiagram({path}, {{je::pathKey(path), text}}, cancel);
}

const char* const kModels = "from django.db import models\n"
                            "class Base:\n"
                            "    kind = 'base'\n"
                            "    size: int\n"
                            "    def __init__(self, name):\n"
                            "        self.name = name\n"
                            "        if name:\n"
                            "            self.label = name.title()\n"
                            "    @property\n"
                            "    def title(self): ...\n"
                            "    @classmethod\n"
                            "    def build(cls, *args, **kwargs): ...\n"
                            "class Mixin: pass\n"
                            "class Child(Base): pass\n"
                            "@dataclass\n"
                            "class Grand(Child, Mixin, metaclass=Meta):\n"
                            "    class Inner(object): pass\n"
                            "class Record(models.Model): pass\n"
                            "def factory():\n"
                            "    class Hidden: pass\n";

}  // namespace

class TestClassDiagram : public QObject {
    Q_OBJECT

private slots:
    void classesMembersAndBasesComeFromTheSource() {
        const auto diagram = diagramOf("models.py", kModels);
        QStringList names;
        for (const auto& entry : diagram.classes) {
            names.append(entry.name);
        }
        QCOMPARE(names, QStringList({"Base", "Mixin", "Child", "Grand", "Grand.Inner", "Record", "models.Model"}));
        const auto& base = diagram.classes.at(0);
        QCOMPARE(base.fields, QStringList({"kind", "size", "name", "label"}));
        QCOMPARE(base.methods, QStringList({"__init__(name)", "title()", "build(*args, **kwargs)"}));
        QCOMPARE(base.line, 1);
        QCOMPARE(base.column, 6);
        QCOMPARE(edgeNames(diagram), QStringList({"Child -> Base", "Grand -> Child", "Grand -> Mixin",
                                                  "Record -> models.Model"}));
        QVERIFY(diagram.classes.last().file.isEmpty());
        QVERIFY(!diagram.limited);
    }

    void namesakesPreferTheSameFile() {
        QTemporaryDir dir;
        write(dir.filePath("a.py"), "class Base: pass\nclass A(Base): pass\n");
        write(dir.filePath("b.py"), "class Base: pass\nclass B(pkg.Base): pass\n");
        std::atomic_bool cancel = false;
        const auto diagram = je::pythonClassDiagram({dir.filePath("a.py"), dir.filePath("b.py")}, {}, cancel);
        QCOMPARE(diagram.edges.size(), 2);
        for (const auto& [child, parent] : diagram.edges) {
            QCOMPARE(diagram.classes.at(child).file, diagram.classes.at(parent).file);
        }
        cancel = true;
        QVERIFY(je::pythonClassDiagram({dir.filePath("a.py")}, {}, cancel).classes.isEmpty());
    }

    void layersPutParentsAboveAndSurviveCycles() {
        const auto diagram = diagramOf("models.py", kModels);
        const auto layers = je::diagramLayers(diagram);
        QCOMPARE(layers.size(), 3);
        const auto layerOf = [&layers, &diagram](const QString& name) {
            for (int i = 0; i < layers.size(); ++i) {
                if (layers[i].contains(indexOf(diagram, name))) {
                    return i;
                }
            }
            return -1;
        };
        QCOMPARE(layerOf("Base"), 0);
        QCOMPARE(layerOf("models.Model"), 0);
        QCOMPARE(layerOf("Child"), 1);
        QCOMPARE(layerOf("Record"), 1);
        QCOMPARE(layerOf("Grand"), 2);
        const auto cycle = diagramOf("cycle.py", "class A(B): pass\nclass B(A): pass\n");
        QCOMPARE(cycle.edges.size(), 2);
        int total = 0;
        for (const auto& row : je::diagramLayers(cycle)) {
            total += static_cast<int>(row.size());
        }
        QCOMPARE(total, 2);
    }

    void canvasPlacesBoxesAndOpensProjectClasses() {
        je::DiagramCanvas canvas;
        auto diagram = diagramOf("models.py", kModels);
        const int base = indexOf(diagram, "Base");
        const int child = indexOf(diagram, "Child");
        const int external = indexOf(diagram, "models.Model");
        canvas.setDiagram(diagram);
        canvas.show();
        QVERIFY(canvas.boxOf(base).bottom() < canvas.boxOf(child).top());
        for (int i = 0; i < diagram.classes.size(); ++i) {
            for (int j = i + 1; j < diagram.classes.size(); ++j) {
                QVERIFY(!canvas.boxOf(i).intersects(canvas.boxOf(j)));
            }
        }
        QSignalSpy opened(&canvas, &je::DiagramCanvas::classActivated);
        canvas.setZoom(2.0);
        QTest::mouseDClick(&canvas, Qt::LeftButton, {}, (canvas.boxOf(child).center() * 2).toPoint());
        QCOMPARE(opened.size(), 1);
        QCOMPARE(opened.at(0).at(1).toInt(), 13);
        QTest::mouseDClick(&canvas, Qt::LeftButton, {}, (canvas.boxOf(external).center() * 2).toPoint());
        QCOMPARE(opened.size(), 1);
        QVERIFY(!canvas.render().isNull());
    }

    void moduleDiagramLinksImportsAndFocusesOnNeighbours() {
        QTemporaryDir dir;
        write(dir.filePath("a.py"), "import b\nfrom . import c\nclass A: pass\n@cache\ndef run(): pass\n");
        write(dir.filePath("b.py"), "from .c import thing\ndef helper():\n    import a\n");
        write(dir.filePath("c.py"), "import os\n");
        write(dir.filePath("d.py"), "import json\n");
        const QStringList files{dir.filePath("a.py"), dir.filePath("b.py"), dir.filePath("c.py"), dir.filePath("d.py")};
        std::atomic_bool cancel = false;
        const auto all = je::pythonModuleDiagram(files, {}, {}, cancel);
        QCOMPARE(all.kind, ClassDiagram::Kind::Modules);
        QCOMPARE(all.classes.size(), 4);
        QCOMPARE(edgeNames(all), QStringList({"a -> b", "a -> c", "b -> a", "b -> c"}));
        QCOMPARE(all.classes.at(0).fields, QStringList{"A"});
        QCOMPARE(all.classes.at(0).methods, QStringList{"run()"});
        const auto focused = je::pythonModuleDiagram(files, dir.filePath("c.py"), {}, cancel);
        QStringList names;
        for (const auto& module : focused.classes) {
            names.append(module.name);
        }
        QCOMPARE(names, QStringList({"a", "b", "c"}));
        QCOMPARE(edgeNames(focused), QStringList({"a -> b", "a -> c", "b -> a", "b -> c"}));
        QCOMPARE(je::pythonModuleDiagram(files, dir.filePath("d.py"), {}, cancel).classes.size(), 1);
        je::DiagramCanvas canvas;
        canvas.setDiagram(all);
        QVERIFY(!canvas.render().isNull());
        je::DiagramPanel panel;
        panel.showFor(dir.filePath("d.py"), {});
        comboWith(panel, "Module imports")->setCurrentIndex(1);
        comboWith(panel, "Current folder")->setCurrentIndex(1);
        QTRY_COMPARE(panel.findChild<QLabel*>()->text(), QString("4 module(s)"));
    }

    void panelScopesToTheFileOrItsFolder() {
        QTemporaryDir dir;
        write(dir.filePath("one.py"), "class One: pass\n");
        write(dir.filePath("two.py"), "class Two(One): pass\n");
        je::DiagramPanel panel;
        panel.showFor(dir.filePath("two.py"), {});
        auto* summary = panel.findChild<QLabel*>();
        QTRY_COMPARE(summary->text(), QString("1 class(es)"));
        comboWith(panel, "Current folder")->setCurrentIndex(1);
        QTRY_COMPARE(summary->text(), QString("2 class(es)"));
        QVERIFY(panel.canvas()->boxOf(0).bottom() < panel.canvas()->boxOf(1).top());
    }

    void exportPaintsOnAWorkerFromACopy() {
        ClassDiagram diagram;
        diagram.classes = {{"Base", "a.py", 0, 0, {"x"}, {"run"}, {}}, {"Child", "a.py", 3, 0, {}, {"go"}, {"Base"}}};
        diagram.edges = {{1, 0}};
        je::DiagramCanvas canvas;
        canvas.setDiagram(diagram);
        const QImage onUiThread = canvas.render();
        QVERIFY(!onUiThread.isNull());
        // 複製的資料在工作執行緒畫出同樣大小的圖 / The copied drawing paints a picture of the same size on a worker.
        const QImage onWorker = QtConcurrent::run([drawing = canvas.drawing()] { return drawing.toImage(); }).result();
        QCOMPARE(onWorker.size(), onUiThread.size());
        QImage blank(onWorker.size(), onWorker.format());
        blank.fill(canvas.palette().color(QPalette::Base));
        QVERIFY(onWorker != blank);
        QVERIFY(je::DiagramDrawing().exportSize().isEmpty());
        QVERIFY(je::DiagramDrawing().toImage().isNull());
    }
};

QTEST_MAIN(TestClassDiagram)
#include "test_class_diagram.moc"
