#include "ui/SharedDebug.h"

#include "core/LspTypes.h"
#include "core/Once.h"
#include "ui/UiMetrics.h"

#include <QDir>
#include <QHBoxLayout>
#include <QLabel>
#include <QPushButton>
#include <QTimer>
#include <QVBoxLayout>

#include <algorithm>
#include <utility>

namespace je {

namespace {

constexpr qsizetype kMaxOutputChars = 8000;
constexpr qsizetype kMaxErrorChars = 2000;
constexpr qsizetype kMaxValueChars = 300;
constexpr int kMaxFrames = 30;
constexpr int kMaxVariables = 60;
constexpr int kVariablesMs = 15000;

QString placeOf(const DebugFrame& frame, const QString& root) {
    const bool inside = !root.isEmpty() && pathKey(frame.path).startsWith(pathKey(root) + u'/');
    return QStringLiteral("%1:%2").arg(inside ? QDir(root).relativeFilePath(frame.path) : frame.path).arg(frame.line + 1);
}

DebugFrame failureSource(const DebugSession* session, int frame) {
    const auto& step = session->pytestStep();
    if (!step.failurePath.isEmpty()) {
        return {0, {}, step.failurePath, step.failureLine};
    }
    // pytest 要等例外離開測試後才會回報失敗。暫停時只能確定例外的位置。
    // A pytest failure report follows unwinding. At this stop only the exception location is known.
    if (step.number > 0 && !step.target && session->stopReason().startsWith("exception")) {
        return session->frames().value(frame);
    }
    return {};
}

QString variablesText(const QList<DebugVariable>& variables) {
    QStringList lines;
    for (const DebugVariable& variable : variables) {
        // debugpy 把「特殊變數」之類的分組也當成變數，值是空的 / debugpy lists groups such as "special variables" as variables without a value.
        if (variable.value.isEmpty()) {
            continue;
        }
        if (lines.size() == kMaxVariables) {
            lines.append(QStringLiteral("…"));
            break;
        }
        const QString value = variable.value.size() > kMaxValueChars ? variable.value.left(kMaxValueChars) + u'…' : variable.value;
        lines.append(QStringLiteral("%1 = %2").arg(variable.name, value) + (variable.type.isEmpty() ? QString() : QStringLiteral("  (%1)").arg(variable.type)));
    }
    return lines.isEmpty() ? QStringLiteral("none") : lines.join(u'\n');
}

}  // namespace

SharedDebug::SharedDebug(DebugSession* session, QObject* parent) : QObject(parent), session_(session) {
    // 轉接器會重用框架編號，切換程序或執行緒也要作廢舊快照。
    // Adapters reuse frame IDs. Switching process or thread must also retire a snapshot.
    connect(session_, &DebugSession::framesChanged, this, [this] {
        if (session_->state() == DebugSession::State::Paused && session_->frames().isEmpty()) {
            ++stopRevision_;
            emit stopExpired(false);
        }
    });
    connect(session_, &DebugSession::output, this, [this](const QString& text, const QString&) { output_ = (output_ + text).right(kMaxOutputChars); });
    connect(session_, &DebugSession::stateChanged, this, [this](DebugSession::State state) {
        if (state == DebugSession::State::Idle || state == DebugSession::State::Running) {
            ++stopRevision_;
            if (state == DebugSession::State::Idle) {
                clearComparison();
            }
            emit stopExpired(state == DebugSession::State::Idle);
        }
        if (state == DebugSession::State::Starting) {
            // 沒有預告就開始的是使用者自己的 / A start that was not announced is the user's own.
            startedByClient_ = std::exchange(preparing_, false);
            ending_.clear();
            output_.clear();
            taken_ = startedByClient_ && !client_;
            setControl(client_ && startedByClient_);
        }
    });
    connect(session_, &DebugSession::finished, this, [this](bool failed) {
        ending_ = failed ? QStringLiteral("The debugger could not start. ") + session_->errorOutput().trimmed().right(kMaxErrorChars)
                         : QStringLiteral("The program has ended.");
        taken_ = false;
        setControl(false);
    });
}

void SharedDebug::begin() {
    preparing_ = true;
    startedByClient_ = true;
    taken_ = false;
    ending_.clear();
    output_.clear();
    setControl(true);
}

void SharedDebug::abandon(const QString& reason) {
    if (std::exchange(preparing_, false)) {
        ending_ = QStringLiteral("The debugger could not start. ") + reason;
        setControl(false);
    }
}

void SharedDebug::setControl(bool client) {
    client_ = client;
    emit controlChanged();
}

void SharedDebug::takeOver() {
    if (client_) {
        taken_ = true;
        setControl(false);
    }
}

void SharedDebug::handBack() {
    if (!client_ && session_->isActive()) {
        taken_ = false;
        setControl(true);
    }
}

void SharedDebug::setClientAvailable(bool available) {
    if (!available) {
        // 沒有人能控制時不能讓工作階段沒有主人 / Never leave a session in the hands of a client that is gone or may no longer run code.
        takeOver();
    }
    if (std::exchange(available_, available) != available) {
        emit controlChanged();
    }
}

QString SharedDebug::refusal() const {
    if (!isActive()) {
        return QStringLiteral("There is no debug session. Start one with start_debugging.");
    }
    if (client_) {
        return {};
    }
    return taken_ ? QStringLiteral("The user has taken over the debugger. You can still look with get_debug_state. Call it with wait_seconds to wait until "
                                   "the user hands the session back.")
                  : QStringLiteral("The user started this session and controls it. They can hand it to you in the Debug window. You can look with "
                                   "get_debug_state.");
}

bool SharedDebug::isSettled() const {
    return !isActive() || (client_ && session_->isPaused() && !session_->frames().isEmpty());
}

void SharedDebug::wait(int milliseconds, QObject* context, std::function<void()> done) {
    if (isSettled() || milliseconds <= 0) {
        done();
        return;
    }
    auto* waiting = new QObject(context);
    const auto settle = once(std::function<void()>([waiting, done = std::move(done)] {
        waiting->deleteLater();
        done();
    }));
    // 沒有任何一層有原始碼時 frames 可能是空的，所以停下來就算 / frames can be empty when no frame has a source, so a stop is enough here.
    connect(session_, &DebugSession::scopesChanged, waiting, [this, settle] {
        if (client_ && session_->isPaused()) {
            settle();
        }
    });
    connect(session_, &DebugSession::finished, waiting, [settle] { settle(); });
    connect(this, &SharedDebug::controlChanged, waiting, [this, settle, before = client_] {
        if (client_ != before || !isActive()) {
            settle();
        }
    });
    QTimer::singleShot(milliseconds, waiting, [settle] { settle(); });
}

int SharedDebug::topFrame() const {
    const QList<DebugFrame> frames = session_->frames();
    const auto it = std::find_if(frames.cbegin(), frames.cend(), [](const DebugFrame& frame) { return !frame.path.isEmpty(); });
    return it == frames.cend() ? 0 : static_cast<int>(it - frames.cbegin());
}

QString SharedDebug::stateText() const {
    if (!isActive()) {
        return ending_.isEmpty() ? QStringLiteral("There is no debug session.") : ending_;
    }
    QString text = QStringLiteral("The program is running.");
    if (preparing_ || session_->state() == DebugSession::State::Starting) {
        text = QStringLiteral("The session is starting.");
    } else if (session_->isPaused()) {
        text = QStringLiteral("The program is stopped: %1.").arg(session_->stopReason());
    }
    return client_ ? text : text + u' ' + refusal();
}

QString SharedDebug::stackText(int frame, const QString& root) const {
    QStringList lines;
    const QList<DebugFrame> frames = session_->frames();
    for (int i = 0; i < frames.size() && i < kMaxFrames; ++i) {
        lines.append(QStringLiteral("%1 %2 %3  %4").arg(i == frame ? u'*' : u' ').arg(i).arg(frames[i].name, placeOf(frames[i], root)));
    }
    if (frames.size() > kMaxFrames) {
        lines.append(QStringLiteral("  … and %1 more").arg(frames.size() - kMaxFrames));
    }
    return lines.join(u'\n');
}

void SharedDebug::describe(int frame, const QString& root, QObject* context, std::function<void(const QString&)> done) {
    QString text = stateText();
    const QString printed = std::exchange(output_, {}).trimmed();
    const QString output = printed.isEmpty() ? QString() : QStringLiteral("\n\nOutput since the last answer:\n") + printed;
    if (!session_->isPaused() || session_->frames().isEmpty()) {
        done(text + output);
        return;
    }
    const int shown = frame >= 0 && frame < session_->frames().size() ? frame : topFrame();
    describeFrame(shown, root, context, [text, output, done = std::move(done)](const QString& frameText) { done(text + frameText + output); });
}

void SharedDebug::describeStop(const QString& root, QObject* context, std::function<void(const QString&)> done) {
    if (!session_->isPaused() || session_->frames().isEmpty()) {
        return;
    }
    const QString reason = QStringLiteral("My program is stopped in the debugger: %1.").arg(session_->stopReason());
    describeFrame(topFrame(), root, context, [reason, done = std::move(done)](const QString& frameText) { done(reason + frameText + u'\n'); });
}

void SharedDebug::describeFrame(int frame, const QString& root, QObject* context, std::function<void(const QString&)> done) {
    const QString text = QStringLiteral("\n\nCall stack, innermost first:\n") + stackText(frame, root) + QStringLiteral("\n\nVariables of frame %1:\n").arg(frame);
    const auto settle = once<const QString&>([text, done = std::move(done)](const QString& variables) { done(text + variables); });
    session_->inspectFrame(frame, context, [settle](const QList<DebugVariable>& variables) { settle(variablesText(variables)); });
    QTimer::singleShot(kVariablesMs, context, [settle] { settle(QStringLiteral("not available in time")); });
}

QString SharedDebug::stepText(const PytestDebugStep& step) {
    if (step.number <= 0) {
        return tr("The current pytest step is unavailable.");
    }
    QString label = tr("Step %1/%2 · Hit %3 · Occurrence %4")
                        .arg(step.number).arg(step.total).arg(step.hits).arg(step.occurrence);
    if (step.target) {
        label += QStringLiteral(" · ") + tr("Target");
    }
    if (step.reordered) {
        label += QStringLiteral(" · ") + tr("Order changed");
    }
    return label + u'\n' + step.node;
}

QWidget* SharedDebug::createStepBar(QWidget* parent) {
    auto* row = new QWidget(parent);
    auto* text = new QLabel(row);
    text->setObjectName("pytestStep");
    text->setTextFormat(Qt::PlainText);
    text->setWordWrap(true);
    text->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
    text->setTextInteractionFlags(Qt::TextSelectableByKeyboard | Qt::TextSelectableByMouse);
    auto* failure = new QPushButton(row);
    failure->setObjectName("firstFailedStep");
    auto* layout = new QHBoxLayout(row);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->addWidget(text, 1);
    layout->addWidget(failure);
    const auto update = [this, row, text, failure] {
        const bool visible = session_->isDebuggingSequence() && session_->isPaused();
        const auto& step = session_->pytestStep();
        row->setVisible(visible);
        text->setText(visible ? stepText(step) : QString());
        failure->setVisible(visible && !failureSource(session_, topFrame()).path.isEmpty());
        failure->setEnabled(!client_);
        failure->setText(step.failureNumber ? tr("Open failure at step %1").arg(step.failureNumber)
                                            : tr("Open exception at step %1").arg(step.number));
    };
    connect(failure, &QPushButton::clicked, this, [this] {
        const auto source = failureSource(session_, topFrame());
        if (!client_ && session_->isPaused() && !source.path.isEmpty()) {
            emit failureActivated(source.path, source.line);
        }
    });
    connect(this, &SharedDebug::controlChanged, row, update);
    connect(session_, &DebugSession::stateChanged, row, update);
    connect(session_, &DebugSession::framesChanged, row, update);
    connect(session_, &DebugSession::pytestStepChanged, row, update);
    update();
    return row;
}

QWidget* SharedDebug::createBar(QWidget* parent) {
    auto* bar = new QWidget(parent);
    bar->setObjectName(QStringLiteral("SharedDebugBar"));
    auto* text = new QLabel(bar);
    text->setWordWrap(true);
    auto* button = new QPushButton(bar);
    auto* layout = new QVBoxLayout(bar);
    layout->setContentsMargins(toolBarMargins());
    auto* controls = new QHBoxLayout;
    controls->addWidget(text, 1);
    controls->addWidget(button);
    layout->addLayout(controls);
    layout->addWidget(createStepBar(bar));
    connect(button, &QPushButton::clicked, this, [this] { client_ ? takeOver() : handBack(); });
    const auto update = [this, bar, text, button] {
        const bool control = isActive() && (client_ || (available_ && session_->isActive()));
        bar->setVisible(control || (session_->isDebuggingSequence() && session_->isPaused()));
        text->setVisible(control);
        button->setVisible(control);
        if (client_) {
            text->setText(tr("An AI client controls this session."));
            button->setText(tr("Take Over"));
        } else {
            text->setText(taken_ ? tr("You have control. The AI client can look, but waits for you to hand the session back.")
                                 : tr("An AI client is connected and can look at this session."));
            button->setText(taken_ ? tr("Hand Back") : tr("Hand to AI Client"));
        }
    };
    connect(this, &SharedDebug::controlChanged, bar, update);
    connect(session_, &DebugSession::stateChanged, bar, update);
    update();
    return bar;
}

}  // namespace je
