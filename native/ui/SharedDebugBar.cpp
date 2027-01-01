#include "ui/SharedDebug.h"

#include "ui/UiMetrics.h"

#include <QHBoxLayout>
#include <QLabel>
#include <QPushButton>
#include <QVBoxLayout>

namespace je {

namespace {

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

}  // namespace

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
