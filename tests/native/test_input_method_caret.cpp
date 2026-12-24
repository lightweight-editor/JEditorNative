// 輸入法送出中文的事件可能還帶著組字時的游標位置，或要求隱藏游標；以前游標會從此消失，移動、打字、點擊都不會回來。
// The event that commits Chinese text may still carry the composition's caret position, or ask to hide the caret. The caret
// then used to vanish for good: moving, typing and clicking did not bring it back.
#include "ui/CodeEditor.h"
#include "ui/InputMethodCaret.h"

#include <QImage>
#include <QInputMethodEvent>
#include <QLineEdit>
#include <QPlainTextEdit>
#include <QTemporaryDir>
#include <QTextEdit>
#include <QtTest>

#include <memory>

namespace {

struct Commit {
    const char* name;
    int cursor;
    int length;
};
constexpr Commit kCommits[] = {{"the composition ends at the start", 0, 1},
                               {"the composition leaves its caret position", 1, 1},
                               {"the composition leaves the caret hidden", 0, 0}};
constexpr const char* kFields[] = {"code editor", "plain text", "rich text", "line edit"};

std::unique_ptr<QWidget> makeField(const QString& kind) {
    if (kind == "code editor") {
        return std::make_unique<je::CodeEditor>();
    }
    if (kind == "plain text") {
        return std::make_unique<QPlainTextEdit>();
    }
    if (kind == "rich text") {
        return std::make_unique<QTextEdit>();
    }
    return std::make_unique<QLineEdit>();
}

QString textOf(const QWidget* field) {
    const char* name = qobject_cast<const QLineEdit*>(field) != nullptr ? "text" : "plainText";
    return field->property(name).toString();
}

bool isCaretPainted(QWidget* field) {
    constexpr int kClear = 3;
    auto* area = qobject_cast<QAbstractScrollArea*>(field);
    const QImage image = (area != nullptr ? area->viewport() : field)->grab().toImage();
    const QRect caret = field->inputMethodQuery(Qt::ImCursorRectangle).toRect();
    // QLineEdit 的矩形比游標寬，所以看整段 / QLineEdit's rectangle is wider than its caret, so all of it is searched.
    const int y = caret.center().y();
    const QColor paper = image.pixelColor(caret.right() + kClear, y);
    for (int x = std::max(0, caret.left() - 1); x <= caret.right(); ++x) {
        if (image.pixelColor(x, y) != paper) {
            return true;
        }
    }
    return false;
}

void sendInputMethod(QWidget* field, const QString& composing, const QString& committed, int cursor, int length) {
    QInputMethodEvent event(composing, {{QInputMethodEvent::Cursor, cursor, length, QVariant()}});
    event.setCommitString(committed);
    QCoreApplication::sendEvent(field, &event);
}

}  // namespace

class TestInputMethodCaret : public QObject {
    Q_OBJECT

private slots:
    void initTestCase() {
        QVERIFY(config_.isValid());
        qputenv("JEDITOR_CONFIG_DIR", config_.path().toUtf8());
        // 不閃爍，畫面才固定 / No blinking, so that every picture shows the same state.
        QApplication::setCursorFlashTime(0);
        new je::InputMethodCaret(*qApp);
    }

    void theCaretStaysVisible_data() {
        QTest::addColumn<QString>("kind");
        QTest::addColumn<int>("cursor");
        QTest::addColumn<int>("length");
        for (const char* kind : kFields) {
            for (const Commit& commit : kCommits) {
                QTest::addRow("%s, %s", kind, commit.name) << QString(kind) << commit.cursor << commit.length;
            }
        }
    }

    void theCaretStaysVisible() {
        QFETCH(QString, kind);
        QFETCH(int, cursor);
        QFETCH(int, length);
        const auto field = makeField(kind);
        field->resize(600, 200);
        field->show();
        field->activateWindow();
        field->setFocus();
        QVERIFY(QTest::qWaitForWindowActive(field.get()));
        QVERIFY(isCaretPainted(field.get()));
        sendInputMethod(field.get(), QStringLiteral("中"), {}, 1, length);
        QVERIFY(isCaretPainted(field.get()));
        sendInputMethod(field.get(), {}, QStringLiteral("中"), cursor, length);
        QCOMPARE(textOf(field.get()), QStringLiteral("中"));
        QVERIFY(isCaretPainted(field.get()));
        QTest::keyClick(field.get(), Qt::Key_A);
        QCOMPARE(textOf(field.get()), QStringLiteral("中a"));
        QVERIFY(isCaretPainted(field.get()));
    }

    // 取代選取範圍的資訊不能在修正時遺失 / The replacement range must survive the correction.
    void theReplacementRangeIsKept() {
        QLineEdit field;
        field.setText("abc");
        QInputMethodEvent event({}, {{QInputMethodEvent::Cursor, 1, 0, QVariant()}});
        event.setCommitString("X", -2, 2);
        QCoreApplication::sendEvent(&field, &event);
        QCOMPARE(field.text(), QString("aX"));
        QVERIFY(event.isAccepted());
    }

private:
    QTemporaryDir config_;
};

QTEST_MAIN(TestInputMethodCaret)
#include "test_input_method_caret.moc"
