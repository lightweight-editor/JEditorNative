#pragma once

#include "core/LspTypes.h"

#include <QByteArray>
#include <QHash>
#include <QList>
#include <QObject>
#include <QString>
#include <QStringList>

class QProcess;

namespace je {

/// 依檔案分組的問題（鍵是原本的路徑）/ Problems grouped by file, keyed by the original path.
using ProblemsByFile = QHash<QString, QList<Diagnostic>>;

/// 解析 `ruff check --output-format json` / Parse `ruff check --output-format json`.
ProblemsByFile parseRuffJson(const QByteArray& json);

/// 解析 `basedpyright --outputjson`（pyright 相同）/ Parse `basedpyright --outputjson` (pyright prints the same).
ProblemsByFile parsePyrightJson(const QByteArray& json);

/// 把一批結果併進另一批 / Merge one set of results into another.
void mergeProblems(ProblemsByFile& into, const ProblemsByFile& from);

/// 去掉排除資料夾底下的結果（relative 是相對於 root 的資料夾）/ Drop results under excluded folders.
ProblemsByFile withoutExcluded(const ProblemsByFile& problems, const QString& root, const QStringList& excluded);

/// PyCharm 的 Inspect Code：對整個專案同時跑 ruff 與 basedpyright（有哪個跑哪個），結果合併。
/// PyCharm's Inspect Code: ruff and basedpyright run over the whole project at the same time
/// (whichever are installed), and their results are merged.
class InspectionRunner : public QObject {
    Q_OBJECT

public:
    explicit InspectionRunner(QObject* parent = nullptr);
    ~InspectionRunner() override;

    /// 開始檢查；還在跑的會先停掉。沒有任何工具時回傳 false。
    /// Start an inspection, stopping one still running; false when no tool is available.
    bool start(const QString& root, const QStringList& excluded, const QString& ruff, const QString& pyright);
    void stop();
    bool isRunning() const { return pending_ > 0; }

signals:
    void finished(const je::ProblemsByFile& problems, const QStringList& errors);

private:
    void launch(const QString& program, const QStringList& arguments, bool isRuff);
    void onProcessDone();

    QList<QProcess*> processes_;
    ProblemsByFile results_;
    QStringList errors_;
    QString root_;
    QStringList excluded_;
    int pending_ = 0;
};

}  // namespace je
