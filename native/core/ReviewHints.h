#pragma once

#include "core/Coverage.h"
#include "core/GitParse.h"
#include "core/LspTypes.h"

#include <QList>
#include <QString>
#include <QStringList>

namespace je {

/// 審查時值得多看一眼的地方，每則都說明原因。沒有提示不代表沒有問題，所以不給分數。
/// Places worth a second look during a review, each with its reason. No hint does not mean no problem, so nothing is scored.
struct ReviewHint {
    enum class Kind {
        RemovedTest,
        SkippedTest,
        Dependencies,
        Automation,  ///< CI、提交前的檢查等會自動執行的設定 / CI, pre-commit checks and other settings that run by themselves.
        Problem,
        NotRun,  ///< 上次量覆蓋率時沒有執行到 / Not reached when coverage was last measured.
        SuppressedDiagnostic,
        OptionalImport,
        ExcludedTest,
    };

    Kind kind = Kind::Problem;
    /// 右邊檔案的行號，從 0 開始；-1 是整個檔案 / The line in the right file, from 0; -1 for the whole file.
    int line = -1;
    QString text;

    bool operator==(const ReviewHint&) const = default;
};

/// 只看路徑與文字的提示；太大或二進位的檔案只看路徑 / The hints that need only the path and the texts; files too large or binary use the
/// path alone.
QList<ReviewHint> textHints(const QString& path, const QString& before, const QString& after, const QList<DiffHunk>& changes);

/// 一個檔案少了與多了的 Python 測試。移到別的檔案的測試不算被刪除，所以要看完所有檔案才知道。
/// The Python tests that a file lost and gained. A test moved to another file was not removed, so that is known only after looking at
/// every file.
/// 改了檔名的檔案，兩個路徑不同 / The two paths differ for a renamed file.
struct TestChanges {
    struct Lost {
        QString name;  ///< 例如 TestX::test_y / Such as TestX::test_y.
        int line = 0;  ///< 右邊檔案裡它原本的位置，從 0 開始 / Where it used to be, as a line of the right file from 0.
        bool insideFunction = false;
    };
    QList<Lost> lost;
    QStringList gained;  ///< 含外層類別的名稱 / Names qualified by their enclosing classes.
};
TestChanges testChanges(const QString& oldPath, const QString& path, const QString& before, const QString& after, const QList<DiffHunk>& changes);
/// 先按完整名稱配對搬移，再比對函式名稱。提示順序與輸入的檔案一致。
/// Match moves by qualified name before allowing class renames. Return hints in input file order.
QList<QList<ReviewHint>> lostTestHints(QList<TestChanges> files);

/// 這次寫的行裡的問題。只是移動或改縮排的行不算，因為問題原本就在。
/// 不去分析修改前的檔案：語言伺服器找不到磁碟上沒有的檔案的相對匯入，比出來的「新問題」會是假的。
/// Problems on the lines this change wrote. A line that was only moved or indented does not count: its problem was there before.
/// The file before the change is not analysed, because servers cannot resolve the relative imports of a file that is not on disk, and
/// comparing with that would report problems as new that are not.
QList<ReviewHint> problemHints(const QList<Diagnostic>& problems, const QString& before, const QString& after, const QList<DiffHunk>& changes);

/// 改過而沒有執行到的行，連續的合成一則 / Changed lines that did not run, with neighbouring ones in one hint.
QList<ReviewHint> coverageHints(const QList<CoverageMark>& marks, const QList<DiffHunk>& changes);

}  // namespace je
