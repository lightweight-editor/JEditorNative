#include "core/LineModel.h"

#include <QTemporaryDir>
#include <QtTest>

class TestLineModel : public QObject {
    Q_OBJECT

private slots:
    void tokensJoinBackWithPythonSpacing() {
        QCOMPARE(je::LineModel::tokenize("x = foo(a, b=1)  # note"), (QStringList{"x", "=", "foo", "(", "a", ",", "b", "=", "1", ")"}));
        QCOMPARE(je::LineModel::tokenize("s = 'a # b'"), (QStringList{"s", "=", "'a # b'"}));
        const QStringList lines{"x = foo(a, b=1)", "return [item.name for item in items if item]", "def f(self, *args, **kw) -> None:",
                                "total += values[0] * -1", "if not (a and b):"};
        for (const QString& line : lines) {
            QCOMPARE(je::LineModel::join(je::LineModel::tokenize(line)), line);
        }
    }

    void completesLinesSeenInTheProject() {
        je::LineModel model;
        const QString source = "class Test(unittest.TestCase):\n"
                               "    def test_a(self):\n"
                               "        self.assertEqual(result.status_code, 200)\n"
                               "    def test_b(self):\n"
                               "        self.assertEqual(result.status_code, 200)\n"
                               "    def test_c(self):\n"
                               "        self.assertEqual(result.status_code, 404)\n";
        model.learn(source);
        model.learn(source);
        QCOMPARE(model.complete("    def test_d(self):\n        self.assertEqual("), QString("result.status_code, 200)"));
        QCOMPARE(model.complete("        self."), QString("assertEqual(result.status_code, 200)"));
        // 沒看過的前文不猜 / No guess for a context never seen.
        QVERIFY(model.complete("zzz = qqq.").isEmpty());
        QVERIFY(model.contexts() > 0);
    }

    void trainsFromFilesAndStopsOnCancel() {
        QTemporaryDir dir;
        QFile file(dir.filePath("a.py"));
        QVERIFY(file.open(QIODevice::WriteOnly));
        file.write("import os\nimport os\npath = os.path.join(root, name)\npath = os.path.join(root, name)\n");
        file.close();
        std::atomic_bool cancel = false;
        const je::LineModel model = je::LineModel::train({file.fileName(), dir.filePath("missing.py")}, cancel);
        QCOMPARE(model.complete("path = os."), QString("path.join(root, name)"));
        cancel = true;
        QCOMPARE(je::LineModel::train({file.fileName()}, cancel).contexts(), 0);
    }
};

QTEST_GUILESS_MAIN(TestLineModel)
#include "test_line_model.moc"
