#pragma once

#include "ui/LocationsPanel.h"

namespace je {

class CodeEditor;
class EditorLsp;
class FileIndex;
struct PytestFixture;

/// 只分享編輯器鏡像中的字串，不把元件傳往背景。
/// Share text from document mirrors without passing widgets to workers.
QHash<QString, QString> usageBuffers(const QList<CodeEditor*>& editors);

class UsagePanel final : public LocationsPanel {
    Q_OBJECT

public:
    UsagePanel(FileIndex* index, std::function<QList<CodeEditor*>()> editors, QWidget* parent);
    void find(CodeEditor* editor, EditorLsp* lsp, bool configure);
    void findReferences(CodeEditor* editor, EditorLsp* lsp);
    void display(const QString& title, const QList<LspLocation>& locations);

signals:
    void resultsReady();
    void message(const QString& text);

private:
    void requestUsages(CodeEditor* editor, EditorLsp* lsp, bool declarations, UsageRequest::Scope scope);
    /// pytest fixture：語言伺服器的參照加上用到它的測試參數 / A pytest fixture: the server's references plus the test
    /// parameters that use it.
    void requestFixtureUsages(const PytestFixture& fixture, CodeEditor* editor, EditorLsp* lsp, bool declarations,
                              const QString& title, UsageRequest::Scope scope, const std::function<bool()>& current);
    void load(const QString& title, UsageRequest request, std::function<bool()> current = {});
    bool configureSearch();

    FileIndex* index_;
    std::function<QList<CodeEditor*>()> editors_;
    UsageSearch search_;
    UsageRequest::Scope scope_ = UsageRequest::Scope::Everywhere;
    bool declarations_ = true;
    quint64 generation_ = 0;
};

}  // namespace je
