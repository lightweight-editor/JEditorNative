#pragma once

#include "core/McpWorkflow.h"

#include <QDialog>

class QComboBox;
class QLabel;
class QListWidget;
class QPlainTextEdit;
class QPushButton;
class QTabWidget;
class QTimer;
class QVBoxLayout;

namespace je {

class WorkflowShareDialog final : public QDialog {
    Q_OBJECT

public:
    // 只傳入固定版次、尚未代入輸入的步驟。步驟或嘗試變動時由擁有者關閉視窗。
    // Supply the pinned step before substituting inputs. Close the dialog when the step or attempt changes.
    WorkflowShareDialog(const QString& projectRoot, const QString& runId, const QString& version, const QString& attemptId,
                        const WorkflowStep& step, QWidget* parent = nullptr);
    ~WorkflowShareDialog() override;

protected:
    void hideEvent(QHideEvent* event) override;

private:
    void addFields(QVBoxLayout* layout, const WorkflowStep& step);
    void addButtons(QVBoxLayout* layout);
    void addField(const QString& id, const QString& text);
    void preview();
    void start();
    void end(const QString& reason);
    void refresh();
    QString itemName(const QString& id) const;

    QString project_;
    QString runId_;
    WorkflowSummary summary_;
    quint64 generation_ = 0;
    std::shared_ptr<WorkflowShare> share_;
    QTimer* expiry_;
    QListWidget* fields_;
    QComboBox* duration_;
    QTabWidget* tabs_;
    QPlainTextEdit* preview_;
    QPlainTextEdit* progress_;
    QLabel* status_;
    QPushButton* start_;
    QPushButton* revoke_;
    QPushButton* refresh_;
};

}  // namespace je
