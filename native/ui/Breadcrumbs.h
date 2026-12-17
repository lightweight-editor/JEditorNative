#pragma once

#include "syntax/PythonScopes.h"

#include <QList>
#include <QRect>
#include <QWidget>

class QTimer;

namespace je {

class CodeEditor;

/// 編輯器底下的導覽列（PyCharm 的 Breadcrumbs）：游標所在的類別 › 函式…，點一下跳過去。
/// 游標停下來才重算，不會每打一個字就算一次。
/// The breadcrumbs bar under the editor (PyCharm's Breadcrumbs): the class › function … at the caret;
/// a click jumps there. Recomputed once the caret rests, not on every keystroke.
class Breadcrumbs : public QWidget {
    Q_OBJECT

public:
    explicit Breadcrumbs(CodeEditor* editor);

    QSize sizeHint() const override;
    const QList<ScopeHeader>& chain() const { return chain_; }
    void refreshNow();

protected:
    void paintEvent(QPaintEvent* event) override;
    void mousePressEvent(QMouseEvent* event) override;

private:
    CodeEditor* editor_;
    QTimer* timer_;
    QList<ScopeHeader> chain_;
    QList<QRect> boxes_;
};

}  // namespace je
