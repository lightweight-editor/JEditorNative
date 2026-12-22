#include "core/ClosedTabs.h"
#include "core/Settings.h"
#include "ui/CodeEditor.h"
#include "ui/Icons.h"
#include "ui/MainWindow.h"
#include "ui/SettingsDialog.h"

#include <QClipboard>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QGuiApplication>
#include <QPlainTextEdit>
#include <QScopeGuard>
#include <QTabWidget>
#include <QTemporaryDir>
#include <QTextBlock>
#include <QTextCursor>
#include <QtTest>

namespace {

// 沒釘選的分頁顯示檔案種類的圖示 / An unpinned tab shows its file kind instead.
bool isPinIcon(const QIcon& icon) {
    return icon.name() == je::icon(je::IconId::Pin).name();
}

constexpr int kTimeoutMs = 10000;

// 開啟專案會變更程序工作目錄。在 Windows 上必須先離開目錄，暫存專案才能回收。
// Opening a project changes the process directory. Leave it before Windows retires the fixture.
auto restoreWorkingDirectory() {
    return qScopeGuard([previous = QDir::currentPath()] { QDir::setCurrent(previous); });
}

QString writeFile(const QTemporaryDir& dir, const QString& name, const QByteArray& data) {
    const QString path = dir.filePath(name);
    QFile file(path);
    if (!file.open(QIODevice::WriteOnly) || file.write(data) != data.size()) {
        return {};
    }
    return path;
}

QAction* action(je::MainWindow& window, const QString& title) {
    for (auto* item : window.findChildren<QAction*>()) {
        if (item->text().remove(u'&') == title) {
            return item;
        }
    }
    return nullptr;
}

QTabWidget* editorTabs(je::MainWindow& window) {
    return window.findChild<QTabWidget*>("EditorTabs");
}

// 分頁依序的檔名（提示文字是完整路徑）/ The tabs' file names in order (the tooltip holds the full path).
QStringList tabNames(const QTabWidget* tabs) {
    QStringList names;
    for (int index = 0; index < tabs->count(); ++index) {
        names.append(QFileInfo(tabs->tabToolTip(index)).fileName());
    }
    return names;
}

je::CodeEditor* openLoaded(je::MainWindow& window, const QString& path) {
    je::CodeEditor* editor = window.openFile(path);
    if (editor != nullptr && !QTest::qWaitFor([editor] { return !editor->isLoading(); }, kTimeoutMs)) {
        return nullptr;
    }
    return editor;
}

}  // namespace

class TestEditorTabs : public QObject {
    Q_OBJECT

private slots:
    void closedTabStackIsBoundedAndSkipsFilesThatCannotReopen() {
        je::ClosedTabStack stack;
        stack.push({QString(), {}});
        QVERIFY(stack.isEmpty());
        for (int index = 0; index < je::ClosedTabStack::kLimit + 5; ++index) {
            stack.push({QStringLiteral("C:/p/file%1.py").arg(index), {{QStringLiteral("line"), index}}});
        }
        QCOMPARE(stack.size(), je::ClosedTabStack::kLimit);
        // 同一個檔案再關一次只留最新那筆，排到最上面 / Closing a file again keeps one entry, now on top.
        stack.push({QStringLiteral("C:/p/file10.py"), {{QStringLiteral("line"), 99}}});
        QCOMPARE(stack.size(), je::ClosedTabStack::kLimit);
        const auto top = stack.pop({});
        QVERIFY(top);
        QCOMPARE(top->path, QStringLiteral("C:/p/file10.py"));
        QCOMPARE(top->state.value(QStringLiteral("line")).toInt(), 99);
        const auto reopened = stack.pop([](const QString& path) { return !path.endsWith(QStringLiteral("file24.py")); });
        QVERIFY(reopened);
        QCOMPARE(reopened->path, QStringLiteral("C:/p/file23.py"));
        QVERIFY(!stack.pop([](const QString&) { return false; }));
        QVERIFY(stack.isEmpty());
    }

    void pinnedTabsMoveLeftAndSurviveClosingOthers() {
        QTemporaryDir dir;
        je::MainWindow window;
        QTabWidget* tabs = editorTabs(window);
        QAction* pin = action(window, "Pin Active Tab");
        QAction* closeOthers = action(window, "Close Other Tabs");
        QAction* closeUnpinned = action(window, "Close All but Pinned");
        QVERIFY(tabs && pin && closeOthers && closeUnpinned);
        for (const char* name : {"a.txt", "b.txt", "c.txt"}) {
            QVERIFY(openLoaded(window, writeFile(dir, name, "text\n")));
        }
        pin->trigger();
        QVERIFY(pin->isChecked());
        QCOMPARE(tabNames(tabs), (QStringList{"c.txt", "a.txt", "b.txt"}));
        QVERIFY(isPinIcon(tabs->tabIcon(0)));
        QVERIFY(!isPinIcon(tabs->tabIcon(1)));
        tabs->setCurrentIndex(2);
        QVERIFY(!pin->isChecked());
        closeOthers->trigger();
        QCOMPARE(tabNames(tabs), (QStringList{"c.txt", "b.txt"}));
        closeUnpinned->trigger();
        QCOMPARE(tabNames(tabs), (QStringList{"c.txt"}));
        QVERIFY(pin->isChecked());
        pin->trigger();
        QVERIFY(!pin->isChecked());
        QVERIFY(!isPinIcon(tabs->tabIcon(0)));
        closeUnpinned->trigger();
        QCOMPARE(tabs->count(), 0);
    }

    void pinnedTabsAreNeverEvictedByTheTabLimit() {
        const int limit = je::openSettings()->value(QLatin1StringView(je::kTabLimitKey), je::kDefaultTabLimit).toInt();
        if (limit <= 0) {
            QSKIP("the tab limit is turned off in the test settings");
        }
        QTemporaryDir dir;
        je::MainWindow window;
        QTabWidget* tabs = editorTabs(window);
        QAction* pin = action(window, "Pin Active Tab");
        QVERIFY(tabs && pin);
        // 最先開、最久沒用的分頁釘起來；超過上限時被擠掉的是下一個 / The first, least recently used tab is pinned;
        // past the limit the next one is evicted instead.
        QVERIFY(openLoaded(window, writeFile(dir, "file0.txt", "0\n")));
        pin->trigger();
        for (int index = 1; index <= limit; ++index) {
            QVERIFY(openLoaded(window, writeFile(dir, QStringLiteral("file%1.txt").arg(index), "x\n")));
        }
        const QStringList names = tabNames(tabs);
        QCOMPARE(names.size(), limit);
        QCOMPARE(names.first(), QStringLiteral("file0.txt"));
        QVERIFY(!names.contains(QStringLiteral("file1.txt")));
    }

    void reopenClosedTabRestoresTheCaretAndSkipsDeletedFiles() {
        QTemporaryDir dir;
        je::MainWindow window;
        QTabWidget* tabs = editorTabs(window);
        QAction* reopen = action(window, "Reopen Closed Tab");
        QVERIFY(tabs && reopen);
        const QString first = writeFile(dir, "first.txt", "zero\none\ntwo words here\nthree\n");
        const QString gone = writeFile(dir, "gone.txt", "soon deleted\n");
        je::CodeEditor* editor = openLoaded(window, first);
        QVERIFY(editor);
        editor->goTo({2, 3});
        QVERIFY(openLoaded(window, gone));
        emit tabs->tabCloseRequested(0);
        emit tabs->tabCloseRequested(0);
        QCOMPARE(tabs->count(), 0);
        QVERIFY(QFile::remove(gone));
        reopen->trigger();
        QCOMPARE(tabNames(tabs), (QStringList{"first.txt"}));
        auto* reopened = qobject_cast<je::CodeEditor*>(tabs->currentWidget());
        QVERIFY(reopened);
        QTRY_VERIFY_WITH_TIMEOUT(!reopened->isLoading(), kTimeoutMs);
        const auto caret = reopened->lspPosition(reopened->textCursor().position());
        QCOMPARE(caret.line, 2);
        QCOMPARE(caret.character, 3);
        // 沒有可以重開的分頁時什麼都不做 / With nothing left to reopen, nothing happens.
        reopen->trigger();
        QCOMPARE(tabs->count(), 1);
    }

    void pinsComeBackWithTheProjectAndClosedTabsStayBehind() {
        QTemporaryDir project, other;
        const auto restore = restoreWorkingDirectory();
        je::MainWindow window;
        QTabWidget* tabs = editorTabs(window);
        QAction* pin = action(window, "Pin Active Tab");
        QAction* reopen = action(window, "Reopen Closed Tab");
        QVERIFY(tabs && pin && reopen);
        window.openProject(project.path());
        for (const char* name : {"a.txt", "b.txt", "c.txt"}) {
            QVERIFY(openLoaded(window, writeFile(project, name, "text\n")));
        }
        pin->trigger();
        window.openProject(other.path());
        QCOMPARE(tabs->count(), 0);
        reopen->trigger();
        QCOMPARE(tabs->count(), 0);
        window.openProject(project.path());
        QTRY_COMPARE_WITH_TIMEOUT(tabs->count(), 3, kTimeoutMs);
        QCOMPARE(tabNames(tabs), (QStringList{"c.txt", "a.txt", "b.txt"}));
        QVERIFY(isPinIcon(tabs->tabIcon(0)));
        QVERIFY(!isPinIcon(tabs->tabIcon(1)));
    }

    void compareWithClipboardShowsTheClipboardBesideTheSelectionOrFile() {
        QTemporaryDir dir;
        je::MainWindow window;
        QAction* compare = action(window, "Compare with Clipboard");
        QVERIFY(compare);
        je::CodeEditor* editor = openLoaded(window, writeFile(dir, "notes.txt", "alpha\nbeta\n"));
        QVERIFY(editor);
        QGuiApplication::clipboard()->setText(QStringLiteral("gamma\n"));
        compare->trigger();
        auto* left = window.findChild<QPlainTextEdit*>("diffLeft");
        auto* right = window.findChild<QPlainTextEdit*>("diffRight");
        QVERIFY(left && right);
        QTRY_VERIFY_WITH_TIMEOUT(left->toPlainText().contains(QStringLiteral("gamma")), kTimeoutMs);
        QTRY_VERIFY_WITH_TIMEOUT(right->toPlainText().contains(QStringLiteral("alpha")), kTimeoutMs);
        QVERIFY(right->toPlainText().contains(QStringLiteral("beta")));
        delete left->window();
        // 有選取時只比較選取的文字 / With a selection, only the selected text is compared.
        QTextCursor cursor(editor->document()->findBlockByNumber(1));
        cursor.movePosition(QTextCursor::EndOfBlock, QTextCursor::KeepAnchor);
        editor->setTextCursor(cursor);
        compare->trigger();
        right = window.findChild<QPlainTextEdit*>("diffRight");
        QVERIFY(right);
        QTRY_VERIFY_WITH_TIMEOUT(right->toPlainText().contains(QStringLiteral("beta")), kTimeoutMs);
        QVERIFY(!right->toPlainText().contains(QStringLiteral("alpha")));
    }
};

QTEST_MAIN(TestEditorTabs)
#include "test_editor_tabs.moc"
