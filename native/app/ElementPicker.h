#pragma once

#include <QJsonObject>
#include <QWidget>

#include <functional>

class QLabel;
class QLineEdit;
class QTimer;
class QToolButton;
class QWebEngineView;

namespace je {

/// 介面文字，由編輯器翻譯好送來 / The interface text, translated by the editor.
struct PickerLabels {
    QString hint;
    QString comment;
    QString send;
    QString cancel;
};

/// 在網頁上點一個元素、寫下意見，再交給編輯器。意見寫在網頁外面，網頁看不到。
/// Click an element on the page, write a comment and hand both to the editor. The comment is written outside the page, which cannot see it.
class ElementPicker final : public QWidget {
public:
    using Send = std::function<void(const QJsonObject& element)>;

    ElementPicker(QWebEngineView* view, const PickerLabels& labels, Send send, QWidget* parent);

    void start();
    void stop();
    bool isActive() const { return active_; }
    /// 開始或結束時呼叫 / Called when it starts or ends.
    void onChanged(std::function<void(bool active)> changed) { changed_ = std::move(changed); }

private:
    void look();
    void picked(const QString& answer);
    void send();

    QWebEngineView* view_;
    PickerLabels labels_;
    Send send_;
    std::function<void(bool)> changed_;
    QLabel* selector_;
    QLineEdit* comment_;
    QToolButton* sendButton_;
    QTimer* timer_;
    QJsonObject element_;
    bool active_ = false;
};

}  // namespace je
