#pragma once

#include "core/LspTypes.h"
#include "core/ProjectLayout.h"

#include <QByteArray>
#include <QHash>
#include <QList>
#include <QObject>
#include <QString>
#include <QStringList>

#include <atomic>
#include <memory>
#include <optional>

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

struct InspectionDocument {
    QString path;
    QString text;
};

/// 沒有指定輸入文件時檢查專案。具名檢查忽略檔案設定，只執行使用者選取的規則。
/// A missing document selects the project. A named run explicitly requests just that rule.
struct InspectionRequest {
    QString root;
    QStringList files;
    QStringList excluded;
    QString python;
    QString ruff;
    QString pyright;
    QString rule;
    std::optional<InspectionDocument> document;
    std::optional<ProjectLayout> build;
    bool discoverTools = false;
};

/// 所有檔案存取、子程序與報告合併都在背景進行。
/// All file access, child processes and report merging run on a worker.
class InspectionRunner : public QObject {
    Q_OBJECT

public:
    explicit InspectionRunner(QObject* parent = nullptr);
    ~InspectionRunner() override;

    /// 開始檢查；還在跑的會先停掉。沒有任何工具時回傳 false。
    /// Start an inspection and stop the previous one. Optional tool discovery runs on the worker.
    bool start(const InspectionRequest& request);
    bool startBuild(const ProjectLayout& layout, const QString& python);
    bool isBuild() const { return build_; }
    void stop();
    bool isRunning() const { return cancel_ != nullptr; }

signals:
    void runningChanged(bool running);
    void finished(const je::ProblemsByFile& problems, const QStringList& errors);

private:
    quint64 generation_ = 0;
    bool build_ = false;
    std::shared_ptr<std::atomic_bool> cancel_;
};

}  // namespace je
