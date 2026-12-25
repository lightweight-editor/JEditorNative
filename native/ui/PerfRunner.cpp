#include "ui/PerfRunner.h"

#include "core/BackgroundTasks.h"
#include "core/ProcessStats.h"
#include "ui/CodeEditor.h"

#include <QAction>
#include <QCoreApplication>
#include <QDateTime>
#include <QDir>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QKeyEvent>
#include <QMainWindow>
#include <QTextBlock>
#include <QTimer>

namespace je {

namespace {

constexpr int kPollMs = 50;
constexpr int kKeyDelayMs = 10;

}  // namespace

PerfRunner::PerfRunner(QMainWindow* window, Hooks hooks, QObject* parent)
    : QObject(parent), window_(window), hooks_(std::move(hooks)) {}

void PerfRunner::run(const PerfScript& script) {
    steps_ = script.steps;
    results_.clear();
    index_ = 0;
    QTimer::singleShot(0, this, &PerfRunner::next);
}

void PerfRunner::next() {
    if (index_ >= steps_.size() || !window_) {
        emit finished(results_);
        return;
    }
    const PerfStep& step = steps_.at(index_);
    timer_.start();
    using Kind = PerfStep::Kind;
    switch (step.kind) {
    case Kind::OpenFile:
        openFile(step);
        return;
    case Kind::Goto:
        if (CodeEditor* editor = hooks_.currentEditor ? hooks_.currentEditor() : nullptr) {
            QTextCursor cursor(editor->document()->findBlockByNumber(step.first - 1));
            cursor.movePosition(QTextCursor::Right, QTextCursor::MoveAnchor, std::min(step.second - 1, cursor.block().length() - 1));
            editor->setTextCursor(cursor);
            complete();
        } else {
            complete(tr("No editor is open"));
        }
        return;
    case Kind::Type:
        typeText(step.text, 0);
        return;
    case Kind::Action:
        complete(trigger(step.text) ? QString() : tr("No action named %1").arg(step.text));
        return;
    case Kind::Wait:
        QTimer::singleShot(step.first, this, [this] { complete(); });
        return;
    case Kind::WaitForBackground:
        waitForBackground(step.first);
        return;
    case PerfStep::Kind::WaitForReview:
        waitForReview(step.first);
        return;
    }
}

// 每一步量牆鐘時間與完成時的記憶體，再排下一步（讓事件迴圈先處理完）
// Each step records wall time and the memory when it finished, then queues the next one so the event loop catches up.
void PerfRunner::complete(const QString& problem) {
    results_.append({describePerfStep(steps_.at(index_)), timer_.elapsed(), currentMemoryUsage(), budgetedMemoryUsage(), problem, QDateTime::currentMSecsSinceEpoch()});
    ++index_;
    QTimer::singleShot(0, this, &PerfRunner::next);
}

void PerfRunner::openFile(const PerfStep& step) {
    const QString path = QDir::isAbsolutePath(step.text) ? step.text : QDir(hooks_.projectRoot).filePath(step.text);
    CodeEditor* editor = hooks_.openFile ? hooks_.openFile(path) : nullptr;
    if (!editor) {
        complete(tr("Could not open %1").arg(path));
        return;
    }
    const auto finish = [this, editor = QPointer<CodeEditor>(editor), line = step.first] {
        if (editor && line > 0) {
            editor->setTextCursor(QTextCursor(editor->document()->findBlockByNumber(line - 1)));
        }
        complete();
    };
    if (editor->isLoading()) {
        connect(editor, &CodeEditor::fileLoaded, this, finish, Qt::SingleShotConnection);
    } else {
        finish();
    }
}

// 送真的按鍵事件，讓自動縮排、配對與補全都照平常一樣跑 / Real key events, so auto-indent, pairing and completion run as usual.
void PerfRunner::typeText(const QString& text, qsizetype index) {
    CodeEditor* editor = hooks_.currentEditor ? hooks_.currentEditor() : nullptr;
    if (!editor) {
        complete(tr("No editor is open"));
        return;
    }
    if (index >= text.size()) {
        complete();
        return;
    }
    const QChar character = text.at(index);
    const int key = character == u'\n' ? Qt::Key_Return : character.toUpper().unicode();
    const QString typed = character == u'\n' ? QStringLiteral("\r") : QString(character);
    QKeyEvent press(QEvent::KeyPress, key, Qt::NoModifier, typed);
    QKeyEvent release(QEvent::KeyRelease, key, Qt::NoModifier, typed);
    QCoreApplication::sendEvent(editor, &press);
    QCoreApplication::sendEvent(editor, &release);
    QTimer::singleShot(kKeyDelayMs, this, [this, text, index] { typeText(text, index + 1); });
}

void PerfRunner::waitForBackground(qint64 timeout) {
    if (BackgroundTasks::instance().active().isEmpty()) {
        complete();
    } else if (timer_.elapsed() > timeout) {
        complete(tr("Background jobs were still running"));
    } else {
        QTimer::singleShot(kPollMs, this, [this, timeout] { waitForBackground(timeout); });
    }
}

void PerfRunner::waitForReview(qint64 timeout) {
    if (hooks_.reviewShown && hooks_.reviewShown()) {
        complete();
    } else if (timer_.elapsed() > timeout) {
        complete(tr("The review window showed no difference"));
    } else {
        QTimer::singleShot(kKeyDelayMs, this, [this, timeout] { waitForReview(timeout); });
    }
}

bool PerfRunner::trigger(const QString& name) {
    for (QAction* action : window_->findChildren<QAction*>()) {
        if (action->objectName() == name || action->text().remove(u'&').remove(QStringLiteral("…")) == QString(name).remove(QStringLiteral("…"))) {
            if (action->isEnabled()) {
                action->trigger();
                return true;
            }
        }
    }
    return false;
}

QByteArray PerfRunner::jsonReport(const QList<PerfResult>& results) {
    QJsonArray steps;
    for (const PerfResult& result : results) {
        steps.append(QJsonObject{{"step", result.step},
                                 {"milliseconds", result.milliseconds},
                                 {"memory", result.budgetedBytes},
                                 {"finishedAt", result.finishedAt},
                                 {"problem", result.problem}});
    }
    return QJsonDocument(QJsonObject{{"steps", steps}}).toJson();
}

QString PerfRunner::report(const QList<PerfResult>& results) {
    QStringList lines{tr("Step\tTime (ms)\tMemory\tProblem")};
    qint64 total = 0;
    for (const PerfResult& result : results) {
        total += result.milliseconds;
        lines.append(QStringLiteral("%1\t%2\t%3\t%4").arg(result.step).arg(result.milliseconds).arg(formatMegabytes(result.memoryBytes), result.problem));
    }
    lines.append(tr("Total\t%1").arg(total));
    return lines.join(u'\n');
}

}  // namespace je
