#pragma once

#include "core/RunConfig.h"
#include "syntax/PythonScopes.h"

#include <QHash>
#include <QObject>

#include <functional>

class QTimer;

namespace je {

class CodeEditor;

/// 行號區的執行標記（PyCharm 的綠色三角形）：main 區塊、測試函式與測試類別；點一下選執行或除錯。
/// 編輯停下來才重新找；標記欄只在 Python 檔出現，寬度固定，文字不會跟著左右跳。
/// The gutter's run markers (PyCharm's green triangles): the main block, test functions and test
/// classes; a click offers Run or Debug. Found again once typing pauses; the column appears only for
/// Python files and keeps a fixed width, so the text never jumps sideways.
class RunGutter : public QObject {
    Q_OBJECT

public:
    struct Hooks {
        std::function<void(const RunConfig& config, bool debug)> run;
        /// 有覆蓋率執行時才設定 / Set only when a coverage run exists.
        std::function<void(const RunConfig& config)> runWithCoverage;
    };

    RunGutter(CodeEditor* editor, Hooks hooks);

    void setEnabled(bool enabled);
    const QList<RunMarker>& markers() const { return markers_; }
    /// 這個標記對應的暫時執行設定 / The temporary run configuration a marker stands for.
    RunConfig configFor(const RunMarker& marker) const;
    void refreshNow();

private:
    bool onClick(int line, const QPoint& globalPos);

    CodeEditor* editor_;
    Hooks hooks_;
    QTimer* timer_;
    QList<RunMarker> markers_;
    QHash<int, int> byLine_;
    bool enabled_ = true;
};

}  // namespace je
