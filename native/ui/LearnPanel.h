#pragma once

#include "core/Lessons.h"

#include <QPointer>
#include <QWidget>

class QAction;
class QLabel;
class QListWidget;

namespace je {

/// Help › Learn IDE Features：PyCharm Features Trainer 的對應。選一課、打開練習檔，實際觸發每一步的動作就會前進；
/// 不論是用快捷鍵、選單還是 Find Action 都算。完成的課程記在設定裡。
/// Help › Learn IDE Features, the counterpart of PyCharm's Features Trainer. Pick a lesson, open its practice
/// file and perform each step's action for real, by shortcut, menu or Find Action. Completed lessons are
/// remembered in settings.
class LearnPanel final : public QWidget {
    Q_OBJECT

public:
    explicit LearnPanel(QWidget* parent = nullptr);
    /// 觀察這些動作；步驟依動作的預設快捷鍵比對，所以換了快捷鍵或介面語言也一樣。
    /// Watch these actions. Steps match an action's default shortcut, so custom keys or another UI language
    /// still count.
    void watch(const QList<QAction*>& actions);
    int currentStep() const { return step_; }

signals:
    void practiceReady(const QString& path);
    void message(const QString& text);

private:
    void selectLesson(int row);
    void observe(const QAction* action);
    void showSteps();
    void openPractice();
    void refreshLessons();
    QString currentKeys(const char* portable) const;

    QListWidget* lessons_;
    QListWidget* steps_;
    QLabel* summary_;
    QList<Lesson> catalog_;
    QList<QPointer<QAction>> actions_;
    QStringList completed_;
    int lesson_ = 0;
    int step_ = 0;
};

}  // namespace je
