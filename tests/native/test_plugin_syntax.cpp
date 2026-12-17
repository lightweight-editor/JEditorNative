#include "core/LanguageRegistry.h"
#include "core/PluginFiles.h"
#include "syntax/SyntaxTree.h"
#include "ui/CodeEditor.h"
#include "ui/Theme.h"

#include <QFile>
#include <QScopeGuard>
#include <QSemaphore>
#include <QTemporaryDir>
#include <QTextBlock>
#include <QTextLayout>
#include <QThreadPool>
#include <QtTest>

#include <algorithm>

namespace {

QByteArray markerContents(const QString& path) {
    QFile file(path);
    return file.open(QIODevice::ReadOnly) ? file.readAll() : QByteArray();
}

bool hasTree(const je::CodeEditor& editor) {
    return editor.syntaxTree() && editor.syntaxTree()->tree();
}

bool hasNumber(const je::CodeEditor& editor) {
    const auto expected = je::currentTheme().tokens.at(static_cast<std::size_t>(je::TokenStyle::Number));
    const auto ranges = editor.document()->firstBlock().layout()->formats();
    return std::any_of(ranges.cbegin(), ranges.cend(), [&](const auto& range) {
        return range.format.foreground() == expected.foreground();
    });
}

}  // namespace

class TestPluginSyntax : public QObject {
    Q_OBJECT

private slots:
    void loadingIsLazyCancellableAndRestrictedToMatchingFiles() {
        QTemporaryDir dir;
        const auto marker = dir.filePath("loads.txt");
        qputenv("JEDITOR_GRAMMAR_MARKER", marker.toUtf8());
        const auto reset = qScopeGuard([] { qunsetenv("JEDITOR_GRAMMAR_MARKER"); });
        const auto* plugin = je::PluginRegistry::instance().plugin("worker");
        QVERIFY(plugin && !plugin->builtIn);
        QVERIFY(je::LanguageRegistry::instance().byId("worker"));
        {
            je::CodeEditor unsaved;
            unsaved.setLanguage("worker");
            unsaved.setPlainText("value = 32");
            QTRY_VERIFY(hasNumber(unsaved));
            QVERIFY(!hasTree(unsaved));
        }
        QVERIFY(!QFile::exists(marker));
        const auto path = dir.filePath("sample.worker");
        QFile file(path);
        QVERIFY(file.open(QIODevice::WriteOnly));
        file.write("value = 32\n");
        file.close();
        auto gate = std::make_shared<QSemaphore>();
        je::pluginFilePool()->start([gate] { gate->acquire(); });
        const auto unblock = qScopeGuard([gate] { gate->release(); });
        {
            je::CodeEditor closed;
            QVERIFY(closed.loadFile(path, nullptr));
            QCoreApplication::processEvents();
            QVERIFY(!hasTree(closed));
        }
        je::CodeEditor editor;
        QVERIFY(editor.loadFile(path, nullptr));
        QCoreApplication::processEvents();
        QVERIFY(!hasTree(editor));
        QVERIFY(!QFile::exists(marker));
        gate->release();
        QTRY_VERIFY(hasTree(editor));
        QTRY_VERIFY(hasNumber(editor));
        QCOMPARE(markerContents(marker), QByteArray("worker\n"));
        editor.insertPlainText("x");
        QVERIFY(!hasTree(editor));
        QTRY_VERIFY(hasTree(editor));
        QCOMPARE(editor.syntaxTree()->text(), QString("xvalue = 32\n"));
        QCOMPARE(markerContents(marker), QByteArray("worker\n"));
    }

    void pendingGrammarIsNotLoadedAfterDisablingThePlugin() {
        QTemporaryDir dir;
        const auto marker = dir.filePath("never.txt");
        qputenv("JEDITOR_GRAMMAR_MARKER", marker.toUtf8());
        const auto reset = qScopeGuard([] {
            je::PluginRegistry::setDisabledIds({});
            qunsetenv("JEDITOR_GRAMMAR_MARKER");
        });
        const auto path = dir.filePath("disabled.worker");
        QFile file(path);
        QVERIFY(file.open(QIODevice::WriteOnly));
        file.write("x = 123\n");
        file.close();
        auto gate = std::make_shared<QSemaphore>();
        je::pluginFilePool()->start([gate] { gate->acquire(); });
        const auto unblock = qScopeGuard([gate] { gate->release(); });
        je::CodeEditor editor;
        QVERIFY(editor.loadFile(path, nullptr));
        QCoreApplication::processEvents();
        je::PluginRegistry::setDisabledIds({"worker"});
        gate->release();
        QTRY_VERIFY(hasNumber(editor));
        QVERIFY(!hasTree(editor));
        QVERIFY(!QFile::exists(marker));
    }

    void unusableQueriesNeverExecuteTheNativeProgram() {
        QTemporaryDir dir;
        const auto marker = dir.filePath("unexpected.txt");
        qputenv("JEDITOR_GRAMMAR_MARKER", marker.toUtf8());
        const auto reset = qScopeGuard([] { qunsetenv("JEDITOR_GRAMMAR_MARKER"); });
        const auto path = dir.filePath("sample.noquery");
        QFile file(path);
        QVERIFY(file.open(QIODevice::WriteOnly));
        file.write("value = 32\n");
        file.close();
        je::CodeEditor editor;
        QVERIFY(editor.loadFile(path, nullptr));
        QTRY_VERIFY(hasNumber(editor));
        QVERIFY(!hasTree(editor));
        QVERIFY(!QFile::exists(marker));
    }
};

QTEST_MAIN(TestPluginSyntax)
#include "test_plugin_syntax.moc"
