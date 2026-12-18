#include "syntax/DocumentMirror.h"
#include "ui/CodeEditor.h"
#include "ui/ShareSession.h"

#include <QSignalSpy>
#include <QTextCursor>
#include <QtTest>

#include <memory>

namespace {

void insertAt(je::CodeEditor& editor, int position, const QString& text) {
    QTextCursor cursor(editor.document());
    cursor.setPosition(position);
    cursor.insertText(text);
}

void removeAt(je::CodeEditor& editor, int position, int length) {
    QTextCursor cursor(editor.document());
    cursor.setPosition(position);
    cursor.setPosition(position + length, QTextCursor::KeepAnchor);
    cursor.removeSelectedText();
}

}  // namespace

class TestShareSession : public QObject {
    Q_OBJECT

private slots:
    void hostAndGuestEditTogether() {
        je::CodeEditor hostEditor;
        hostEditor.setPlainText("def main():\n    return 1\n");
        QString error;
        std::unique_ptr<je::ShareSession> host(je::ShareSession::host(&hostEditor, "Ann", &error, nullptr));
        QVERIFY2(host, qPrintable(error));
        QSignalSpy ready(host.get(), &je::ShareSession::ready);
        QVERIFY(ready.wait(10000));
        auto invitation = je::parseShareInvitation(host->invitation());
        QVERIFY(invitation);
        invitation->host = "127.0.0.1";

        std::unique_ptr<je::ShareSession> guest(je::ShareSession::join(*invitation, "Bob", &error, nullptr));
        QVERIFY2(guest, qPrintable(error));
        QSignalSpy snapshot(guest.get(), &je::ShareSession::snapshotReceived);
        QVERIFY(snapshot.wait(10000));
        QCOMPARE(snapshot.first().at(1).toString(), hostEditor.mirror()->text());
        je::CodeEditor guestEditor;
        guestEditor.setPlainText("stale");
        guest->attach(&guestEditor);
        QCOMPARE(guestEditor.mirror()->text(), hostEditor.mirror()->text());
        QTRY_COMPARE_WITH_TIMEOUT(host->participants(), (QStringList{"Ann", "Bob"}), 10000);
        QTRY_COMPARE_WITH_TIMEOUT(guest->participants(), (QStringList{"Ann", "Bob"}), 10000);

        // 兩邊同時編輯：主持人改函式名稱，參與者改回傳值並加一行
        // Both edit at once: the host renames the function, the guest changes the return value and adds a line.
        removeAt(hostEditor, 4, 4);
        insertAt(hostEditor, 4, "start");
        removeAt(guestEditor, 23, 1);
        insertAt(guestEditor, 23, "42");
        insertAt(guestEditor, guestEditor.mirror()->text().size(), "# 完成\n");
        const QString expected = "def start():\n    return 42\n# 完成\n";
        QTRY_COMPARE_WITH_TIMEOUT(hostEditor.mirror()->text(), expected, 10000);
        QTRY_COMPARE_WITH_TIMEOUT(guestEditor.mirror()->text(), expected, 10000);

        QSignalSpy guestEnded(guest.get(), &je::ShareSession::ended);
        host->end();
        QVERIFY(guestEnded.wait(10000));
    }

    void wrongSecretIsRejected() {
        je::CodeEditor hostEditor;
        hostEditor.setPlainText("secret text");
        QString error;
        std::unique_ptr<je::ShareSession> host(je::ShareSession::host(&hostEditor, "Ann", &error, nullptr));
        QVERIFY2(host, qPrintable(error));
        QSignalSpy ready(host.get(), &je::ShareSession::ready);
        QVERIFY(ready.wait(10000));
        auto invitation = je::parseShareInvitation(host->invitation());
        invitation->host = "127.0.0.1";
        invitation->secret[0] = static_cast<char>(invitation->secret[0] ^ 1);
        std::unique_ptr<je::ShareSession> intruder(je::ShareSession::join(*invitation, "Eve", &error, nullptr));
        QSignalSpy snapshot(intruder.get(), &je::ShareSession::snapshotReceived);
        QSignalSpy ended(intruder.get(), &je::ShareSession::ended);
        QVERIFY(ended.wait(10000));
        QCOMPARE(snapshot.count(), 0);
        QCOMPARE(host->participants(), QStringList{"Ann"});
    }

    void unsuitableEditorsAreRefused() {
        QString error;
        QVERIFY(!je::ShareSession::host(nullptr, "Ann", &error, nullptr));
        je::CodeEditor editor;
        editor.setReadOnly(true);
        QVERIFY(!je::ShareSession::host(&editor, "Ann", &error, nullptr));
        QVERIFY(!error.isEmpty());
    }
};

QTEST_MAIN(TestShareSession)
#include "test_share_session.moc"
