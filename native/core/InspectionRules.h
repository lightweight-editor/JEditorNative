#pragma once

#include <QHash>
#include <QList>
#include <QString>
#include <QStringList>

namespace je {

enum class InspectionTool { Builtin, Ruff, Pyright };
enum class InspectionTarget { Python, Dependencies, Notebook, Documentation, Unsupported };

struct InspectionRule {
    QString code;
    QString title;
    InspectionTarget target;
    bool enabledByDefault;
    InspectionTool tool = InspectionTool::Builtin;
    bool preview = false;

    bool supports(InspectionTarget file) const;
};

const QList<InspectionRule>& inspectionRules();
const QList<InspectionRule>& namedInspections();
const InspectionRule* findInspectionRule(const QString& code);
InspectionTarget inspectionTarget(const QString& path);
QStringList defaultInspections(InspectionTarget target);
QStringList fileInspections(const QString& root, const QString& path);
void saveFileInspections(const QString& root, const QString& path, const QStringList& codes);

/// 正規化檔名到使用者勾選的規則，未設定過的檔案不在此表。
/// Normalized file names with explicit choices. Files using the defaults have no entry.
using InspectionProfiles = QHash<QString, QStringList>;
InspectionProfiles inspectionProfiles(const QString& root);

}  // namespace je
