#pragma once

#include "core/RunAnything.h"

#include <QElapsedTimer>
#include <QObject>

class QKeyEvent;
class QWidget;

namespace je {

class DoubleTapFilter : public QObject {
    Q_OBJECT

public:
    enum class Modifier { Shift, Control };

    DoubleTapFilter(QWidget* window, Modifier modifier);
    ~DoubleTapFilter() override;

signals:
    void triggered();

protected:
    bool eventFilter(QObject* watched, QEvent* event) override;

private:
    void onKey(const QKeyEvent& key);
    bool eligible() const;

    QWidget* window_;
    Qt::Key key_;
    Qt::KeyboardModifier modifier_;
    DoubleTapDetector detector_;
    QElapsedTimer clock_;
};

}  // namespace je
