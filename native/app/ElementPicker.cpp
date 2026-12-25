#include "app/ElementPicker.h"

#include <QFile>
#include <QHBoxLayout>
#include <QJsonDocument>
#include <QKeyEvent>
#include <QLabel>
#include <QLineEdit>
#include <QPointer>
#include <QShortcut>
#include <QTimer>
#include <QToolButton>
#include <QWebEnginePage>
#include <QWebEngineScript>
#include <QWebEngineView>

namespace je {

namespace {

/// 等使用者點選時多久看一次；只在挑選時才看 / How often to look for the click, only while one is awaited.
constexpr int kLookMs = 100;
constexpr int kShownSelector = 60;

QString pickerScript() {
    QFile file(QStringLiteral(":/browser/picker.js"));
    return file.open(QIODevice::ReadOnly) ? QString::fromUtf8(file.readAll()) : QString();
}

}  // namespace

ElementPicker::ElementPicker(QWebEngineView* view, const PickerLabels& labels, Send send, QWidget* parent)
    : QWidget(parent), view_(view), labels_(labels), send_(std::move(send)), selector_(new QLabel(this)), comment_(new QLineEdit(this)), sendButton_(new QToolButton(this)), timer_(new QTimer(this)) {
    setObjectName(QStringLiteral("elementPicker"));
    selector_->setTextFormat(Qt::PlainText);
    comment_->setObjectName(QStringLiteral("elementComment"));
    comment_->setPlaceholderText(labels_.comment);
    sendButton_->setObjectName(QStringLiteral("elementSend"));
    sendButton_->setText(labels_.send);
    auto* cancel = new QToolButton(this);
    cancel->setText(labels_.cancel);
    auto* row = new QHBoxLayout(this);
    row->addWidget(selector_);
    row->addWidget(comment_, 1);
    row->addWidget(sendButton_);
    row->addWidget(cancel);
    timer_->setInterval(kLookMs);
    connect(timer_, &QTimer::timeout, this, &ElementPicker::look);
    connect(comment_, &QLineEdit::returnPressed, this, &ElementPicker::send);
    connect(sendButton_, &QToolButton::clicked, this, &ElementPicker::send);
    connect(cancel, &QToolButton::clicked, this, &ElementPicker::stop);
    auto* escape = new QShortcut(QKeySequence(Qt::Key_Escape), this);
    escape->setContext(Qt::WidgetWithChildrenShortcut);
    connect(escape, &QShortcut::activated, this, &ElementPicker::stop);
    // 換頁之後元素就不在了 / After leaving the page the element is gone.
    connect(view_, &QWebEngineView::loadStarted, this, &ElementPicker::stop);
    hide();
}

void ElementPicker::start() {
    active_ = true;
    element_ = {};
    selector_->setText(labels_.hint);
    comment_->clear();
    comment_->hide();
    sendButton_->hide();
    show();
    view_->page()->runJavaScript(pickerScript(), QWebEngineScript::ApplicationWorld);
    view_->setFocus();
    timer_->start();
    if (changed_) {
        changed_(true);
    }
}

void ElementPicker::stop() {
    if (!active_) {
        return;
    }
    active_ = false;
    timer_->stop();
    hide();
    view_->page()->runJavaScript(QStringLiteral("window.jePicker && window.jePicker.stop()"), QWebEngineScript::ApplicationWorld);
    if (changed_) {
        changed_(false);
    }
}

void ElementPicker::look() {
    view_->page()->runJavaScript(QStringLiteral("window.jePicker ? window.jePicker.take() : ''"), QWebEngineScript::ApplicationWorld, [guard = QPointer(this)](const QVariant& answer) {
        if (guard && guard->timer_->isActive() && !answer.toString().isEmpty()) {
            guard->picked(answer.toString());
        }
    });
}

void ElementPicker::picked(const QString& answer) {
    element_ = QJsonDocument::fromJson(answer.toUtf8()).object().value(QLatin1String("element")).toObject();
    if (element_.isEmpty()) {
        stop();
        return;
    }
    timer_->stop();
    const QString selector = element_.value(QLatin1String("selector")).toString();
    selector_->setText(selector.size() > kShownSelector ? u'…' + selector.right(kShownSelector) : selector);
    selector_->setToolTip(Qt::convertFromPlainText(selector));
    comment_->show();
    sendButton_->show();
    comment_->setFocus();
}

void ElementPicker::send() {
    if (element_.isEmpty()) {
        return;
    }
    element_.insert(QStringLiteral("comment"), comment_->text());
    const QJsonObject element = std::exchange(element_, {});
    stop();
    send_(element);
}

}  // namespace je
