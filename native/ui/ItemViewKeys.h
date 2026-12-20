#pragma once

#include <QAbstractItemView>
#include <QEvent>
#include <QKeyEvent>

namespace je {

/// macOS 的項目檢視按 Return 不會發出 activated（Qt 在 macOS 改用 Cmd+O，Return 留給改名）。
/// 編輯器的清單、結果表格與樹都靠 activated 開啟項目，所以在 macOS 讓沒有修飾鍵的 Return／Enter
/// 也開啟目前的項目，和 Windows、Linux 一致；其他平台不安裝任何東西。
/// On macOS an item view does not emit activated on Return (Qt uses Cmd+O there and keeps Return for
/// renaming). The editor's lists, result tables and trees open items on activated, so on macOS a plain
/// Return or Enter opens the current item as on Windows and Linux. Nothing is installed elsewhere.
class ReturnActivatesItem final : public QObject {
public:
    explicit ReturnActivatesItem(QAbstractItemView* view) : QObject(view), view_(view) {
        view->installEventFilter(this);
    }

protected:
    bool eventFilter(QObject* watched, QEvent* event) override {
        if (watched != view_ || event->type() != QEvent::KeyPress) {
            return QObject::eventFilter(watched, event);
        }
        const auto* key = static_cast<QKeyEvent*>(event);
        const bool enter = key->key() == Qt::Key_Return || key->key() == Qt::Key_Enter;
        // 有修飾鍵的 Return（例如 Shift+Enter 在旁邊開檔）仍交給檢視自己處理
        // A modified Return, such as Shift+Enter to open beside, still goes to the view itself.
        if (!enter || (key->modifiers() & ~Qt::KeypadModifier) != Qt::NoModifier || !view_->currentIndex().isValid()) {
            return QObject::eventFilter(watched, event);
        }
        emit view_->activated(view_->currentIndex());
        return true;
    }

private:
    QAbstractItemView* view_;
};

/// 讓 Return／Enter 在每個平台都開啟目前的項目 / Make Return and Enter open the current item on every platform.
inline void activateOnReturn(QAbstractItemView* view) {
#ifdef Q_OS_MACOS
    new ReturnActivatesItem(view);
#else
    Q_UNUSED(view)
#endif
}

}  // namespace je
