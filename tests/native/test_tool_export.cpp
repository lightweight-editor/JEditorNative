#include "core/BackgroundTasks.h"
#include "ui/ToolExport.h"

#include <QAbstractTableModel>
#include <QFile>
#include <QPlainTextEdit>
#include <QTableView>
#include <QTemporaryDir>
#include <QTreeWidget>
#include <QtTest>

#include <optional>

namespace {

QByteArray readFile(const QString& path) {
    QFile file(path);
    return file.open(QIODevice::ReadOnly) ? file.readAll() : QByteArray();
}

class Rows final : public QAbstractTableModel {
public:
    mutable int reads = 0;
    std::function<void()> afterFirstBatch;
    mutable bool wrongThread = false;
    int rowCount(const QModelIndex& parent = {}) const override { return parent.isValid() ? 0 : 50000; }
    int columnCount(const QModelIndex& = {}) const override { return 2; }
    QVariant data(const QModelIndex& item, int role = Qt::DisplayRole) const override {
        if (role != Qt::DisplayRole) {
            return {};
        }
        ++reads;
        if (reads == 513 && afterFirstBatch) {
            QTimer::singleShot(0, this, afterFirstBatch);
        }
        wrongThread |= QThread::currentThread() != thread();
        return item.column() == 0 ? QString::number(item.row()) : QStringLiteral("中文");
    }
    void mutate() { emit dataChanged(index(0, 0), index(0, 0)); }
};

}  // namespace

class TestToolExport : public QObject {
    Q_OBJECT

private slots:
    void exportsLongTableInSlicesWithoutAccessingWidgetsFromWorkers() {
        QTemporaryDir dir;
        const auto path = dir.filePath("out.tsv");
        Rows model;
        QTableView view;
        view.setModel(&model);
        model.reads = 0;
        bool sawIntermediateState = false;
        QTimer probe;
        connect(&probe, &QTimer::timeout, &view, [&] {
            sawIntermediateState |= model.reads > 0 && model.reads < 100000;
        });
        probe.start(1);
        std::optional<QString> result;
        je::exportToolText(&view, path, &view, [&](const QString& error) { result = error; });
        QVERIFY(!result);
        QCOMPARE(model.reads, 0);
        QTRY_VERIFY_WITH_TIMEOUT(result.has_value(), 15000);
        QVERIFY2(result->isEmpty(), qPrintable(*result));
        QVERIFY(sawIntermediateState);
        QVERIFY(!model.wrongThread);
        QCOMPARE(model.reads, 100000);
        const auto bytes = readFile(path);
        QVERIFY(bytes.startsWith("0\t中文\n1\t中文\n"));
        QVERIFY(bytes.endsWith("49999\t中文\n"));
        QCOMPARE(bytes.count('\n'), 50000);
    }

    void closingOwnerCancelsPendingWritesAndRemovesTask() {
        QTemporaryDir dir;
        auto owner = std::make_unique<QObject>();
        Rows model;
        QTableView view;
        view.setModel(&model);
        const auto path = dir.filePath("cancelled.tsv");
        bool published = false;
        model.reads = 0;
        model.afterFirstBatch = [&] { owner.reset(); };
        je::exportToolText(&view, path, owner.get(), [&](const QString&) { published = true; });
        QTRY_VERIFY(!owner);
        QTRY_VERIFY(je::BackgroundTasks::instance().active().isEmpty());
        QTRY_VERIFY(QDir(dir.path()).entryList(QDir::Files | QDir::Hidden).isEmpty());
        QVERIFY(!published);
        QVERIFY(!QFileInfo::exists(path));
    }

    void hierarchyAndMultibyteTextSurviveChunkBoundaries() {
        QTemporaryDir dir;
        const auto path = dir.filePath("out.txt");
        QTreeWidget tree;
        tree.setColumnCount(2);
        auto* first = new QTreeWidgetItem(&tree, {"group", "one"});
        new QTreeWidgetItem(first, {"child", "two"});
        new QTreeWidgetItem(&tree, {"tail", "three"});
        std::optional<QString> result;
        auto receive = [&](const QString& error) { result = error; };
        je::exportToolText(&tree, path, &tree, receive);
        QTRY_VERIFY(result.has_value());
        QVERIFY2(result->isEmpty(), qPrintable(*result));
        QCOMPARE(readFile(path), QByteArray("group\tone\n  child\ttwo\ntail\tthree\n"));
        result.reset();
        QPlainTextEdit output;
        const auto text = QString(32767, u'x') + QStringLiteral("🌿影\n第二行\n").repeated(14000);
        output.setLineWrapMode(QPlainTextEdit::NoWrap);
        output.setPlainText(text);
        je::exportToolText(&output, path, &output, receive);
        QTRY_VERIFY(result.has_value());
        QVERIFY2(result->isEmpty(), qPrintable(*result));
        QCOMPARE(readFile(path), text.toUtf8());
    }

    void cancellationChangesAndClosingTheSourceKeepExistingFile() {
        QTemporaryDir dir;
        const auto path = dir.filePath("keep.txt");
        QFile file(path);
        QVERIFY(file.open(QIODevice::WriteOnly));
        file.write("keep");
        file.close();
        auto& jobs = je::BackgroundTasks::instance();
        for (int reason = 0; reason < 4; ++reason) {
            Rows model;
            auto view = std::make_unique<QTableView>();
            view->setModel(&model);
            std::optional<QString> result;
            je::exportToolText(view.get(), path, this, [&](const QString& error) { result = error; });
            QCOMPARE(jobs.active().size(), 1);
            const auto id = jobs.active().first().id;
            model.reads = 0;
            model.afterFirstBatch = [&, id, reason] {
                if (reason == 0) {
                    jobs.cancel(id);
                } else if (reason == 1) {
                    model.mutate();
                } else if (reason == 2) {
                    view.reset();
                } else {
                    view->setModel(nullptr);
                }
            };
            QTRY_VERIFY(result.has_value());
            QVERIFY(model.reads >= 513 && model.reads < 100000);
            QVERIFY(!result->isEmpty());
            QCOMPARE(readFile(path), QByteArray("keep"));
            QTRY_VERIFY(jobs.active().isEmpty());
        }
    }
};

QTEST_MAIN(TestToolExport)
#include "test_tool_export.moc"
