#pragma once

#include <QList>
#include <QString>

#include <functional>

class QWidget;

namespace je {

class CodeEditor;

struct ComparisonHooks {
    std::function<CodeEditor*(const QString&)> openEditor;
    std::function<QList<CodeEditor*>()> editors;
};

enum class ComparisonKind { Files, Folders };

void chooseComparison(QWidget* parent, ComparisonKind kind, const QString& initial, const ComparisonHooks& hooks);
void showComparison(QWidget* parent, ComparisonKind kind, const QString& left, const QString& right, const ComparisonHooks& hooks);

}  // namespace je
