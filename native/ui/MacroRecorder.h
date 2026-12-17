#pragma once

#include <QList>
#include <QObject>
#include <QPointer>
#include <QString>

namespace je {

class CodeEditor;

/// 錄下編輯器裡的按鍵與輸入法文字，再原樣播放（PyCharm 的 Edit › Macros）。
/// Records the key presses and input-method text typed into editors and plays them back
/// (PyCharm's Edit › Macros).
class MacroRecorder : public QObject {
    Q_OBJECT

public:
    explicit MacroRecorder(QObject* parent = nullptr);

    /// 開始錄製這些編輯器（之後開的分頁用 watch 加入）/ Start recording these editors (watch adds later tabs).
    void start(const QList<CodeEditor*>& editors);
    void watch(CodeEditor* editor);
    void stop();
    void play(CodeEditor* editor) const;
    bool isRecording() const { return recording_; }
    bool hasMacro() const { return !steps_.isEmpty(); }
    int stepCount() const { return static_cast<int>(steps_.size()); }

signals:
    void recordingChanged(bool recording);

protected:
    bool eventFilter(QObject* watched, QEvent* event) override;

private:
    struct Step {
        int key = 0;
        Qt::KeyboardModifiers modifiers;
        QString text;
        /// 輸入法送出的字（中文等），播放時直接插入 / Text committed by an input method, inserted directly on playback.
        bool committed = false;
    };

    QList<Step> steps_;
    QList<QPointer<CodeEditor>> watched_;
    bool recording_ = false;
};

}  // namespace je
