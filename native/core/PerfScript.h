#pragma once

#include <QList>
#include <QString>
#include <QStringList>

namespace je {

/// 效能腳本（對應 JetBrains 的 Performance Testing 外掛）：一行一個步驟，執行時量每一步的時間與記憶體。
/// A performance script, the counterpart of JetBrains' Performance Testing plugin: one step per line, each timed and
/// its memory measured when it runs.
///
///   %openFile <path> [line]      開檔（相對於專案）/ open a file (relative to the project)
///   %goto <line> <column>        移動游標（從 1 起算）/ move the caret (1-based)
///   %type <text>                 一個字一個字輸入，\n 是 Enter / type the text character by character; \n is Enter
///   %action <name>               觸發動作（選單文字或動作名稱）/ trigger an action (menu text or action name)
///   %wait <ms>                   等待 / wait
///   %waitForBackground [ms]      等背景工作做完 / wait until background jobs finish
///   %waitForReview [ms]          等審查視窗畫出第一個差異 / wait until the review window shows its first difference
///   # 註解 / comment
struct PerfStep {
    enum class Kind { OpenFile, Goto, Type, Action, Wait, WaitForBackground, WaitForReview };
    Kind kind = Kind::Wait;
    QString text;
    int first = 0;
    int second = 0;
    int line = 0;
};

struct PerfScript {
    QList<PerfStep> steps;
    /// 「第幾行：原因」/ "line: reason".
    QStringList errors;
};

PerfScript parsePerfScript(const QString& source);
QString describePerfStep(const PerfStep& step);

}  // namespace je
