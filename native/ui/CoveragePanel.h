#pragma once

#include "core/Coverage.h"

#include <QWidget>

#include <functional>

class QComboBox;
class QLabel;
class QTreeView;

namespace je {

class CoverageRun;
class CoverageTreeModel;
class RunPanel;

/// 依執行設定切換統計與編輯器行號標記。只有目前的報表接到檢視模型。
/// Switch tree summaries and editor gutters together. Only the selected report is attached to the view.
class CoveragePanel final : public QWidget {
    Q_OBJECT

public:
    explicit CoveragePanel(QWidget* parent = nullptr);
    ~CoveragePanel() override;

    /// rerun 取代預設的「同一指令再跑一次」（遠端專案要先上傳改過的檔案）。
    /// rerun replaces the default of running the same command again; a remote project uploads changed files first.
    void run(RunPanel* runs, const RunConfig& config, const RunCommand& command, const QString& projectRoot,
             std::function<void()> rerun = {}, CaseCoverage source = {});
    const CoverageSnapshot* caseReport(const CaseCoverage& source) const;
    const QHash<QString, QList<CoverageMark>>& marks() const;
    /// 目前這份報表開始執行的時間 / When the run behind the selected report began.
    QDateTime measured() const;
    void clear();

signals:
    void fileActivated(const QString& path);
    void selectionChanged();
    void reportReady();
    void reportFailed(const QString& detail);

private:
    friend class CoverageRun;
    void cancelRuns();
    void publish(const QString& name, CoverageSnapshot snapshot);
    void selectReport(const QString& name);

    QComboBox* configs_;
    QLabel* summary_;
    QTreeView* tree_;
    CoverageTreeModel* model_;
    QHash<QString, CoverageSnapshot> reports_;
    QHash<QString, CoverageRun*> jobs_;
    quint64 generation_ = 0;
};

}  // namespace je
