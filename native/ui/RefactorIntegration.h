#pragma once

#include "core/CodeInspection.h"
#include "core/LspTypes.h"
#include "core/RopeBridge.h"
#include "syntax/PythonClassInfo.h"

#include <QHash>
#include <QList>
#include <QObject>
#include <QPointer>
#include <QSet>
#include <QString>

#include <functional>
#include <memory>

class QMenu;
class QWidget;

namespace je {

class CodeEditor;
class EditorLsp;
class FileIndex;
class InspectionRunner;
struct RefactorCommit;
struct RefactorItem;

/// PyCharm 的 Refactor 選單與程式碼整理：rope 做的抽出、內聯、改簽名、搬移、模組改名，安全刪除、
/// 整理 import、排版對話框、Inspect Code，以及 Generate 的覆寫／實作方法。和主視窗之間只透過 Hooks。
/// PyCharm's Refactor menu and code clean-up: extract, inline, change signature, move and module
/// rename done by rope, Safe Delete, Optimize Imports, the Reformat File dialog, Inspect Code and
/// Generate's Override / Implement Methods. It reaches the main window only through Hooks.
class RefactorIntegration : public QObject {
    Q_OBJECT

public:
    struct Hooks {
        std::function<CodeEditor*()> currentEditor;
        std::function<EditorLsp*(CodeEditor*)> lspFor;
        std::function<CodeEditor*(const QString&)> editorForPath;
        std::function<void(const QHash<QString, QList<LspTextEdit>>&)> applyEdits;
        std::function<bool(std::function<void()>)> saveAll;
        std::function<QList<CodeEditor*>()> editors;
        std::function<QString()> interpreter;
        std::function<QString()> projectRoot;
        FileIndex* fileIndex = nullptr;
        std::function<QStringList()> excludedFolders;
        std::function<void(const QString&, const QString&)> pathRenamed;
        std::function<void(const QString&)> pathDeleted;
        std::function<void(const QString&)> openFile;
        std::function<void(const QString&, const QList<LspLocation>&)> showUsages;
        std::function<void(const ProblemsByFile&, const QStringList&)> showInspection;
    };

    RefactorIntegration(QWidget* window, Hooks hooks);
    ~RefactorIntegration() override;

    void addRefactorActions(QMenu* refactor);
    void addCodeActions(QMenu* code);

    /// 從專案樹來的要求："to_module"、"to_package"、"rename_module"、"move_module"、"safe_delete"、"copy" / Requests from the project tree.
    void onProjectTreeRequest(const QString& kind, const QString& path);

    void optimizeImports(CodeEditor* editor, const std::function<void()>& done = {});
    void inspectCode();
    void buildProject();
    void cancelInspection();
    void openingFile(const QString& path) { emit fileOpening(path); }

signals:
    void message(const QString& text);
    void log(const QString& text);
    void inspectionRunning(bool running);
    void fileOpening(const QString& path);

private:
    // 以 rope 做的重構（RefactorIntegration.cpp）/ Refactorings done by rope (RefactorIntegration.cpp).
    void extract(const QString& kind, const QString& title, const QString& suggestion);
    void introduceParameter();
    void inlineSymbol();
    void changeSignature();
    void moveSymbol();
    void renameModule(const QString& path);
    void moveModule(const QString& path);
    void runRope(RefactorRequest request, const QString& title, bool alwaysPreview);
    struct Refactoring;
    using Job = std::shared_ptr<Refactoring>;
    Job capture(RefactorRequest request, const QString& title, bool alwaysPreview);
    bool current(const Job& job) const;
    void dispatch(const Job& job);
    void onRopeResult(const Job& job, const RefactorResult& result);
    void showSignature(const Job& job);
    void showMigration(const Job& job);
    void showOptions();
    void applyResult(const Job& job);
    void finishRefactoring(const Job& job, const RefactorCommit& commit);
    void offerRopeInstall(const Job& job);
    RefactorRequest requestAtCaret(const QString& kind) const;
    QString currentText(const QString& path) const;

    // 安全刪除與複製（RefactorFiles.cpp）/ Safe Delete and Copy (RefactorFiles.cpp).
    void safeDelete();
    void confirmDefinition(CodeEditor* editor, int position, const DefinitionSpan& span);
    void deleteDefinition(CodeEditor* editor, const DefinitionSpan& span);
    void searchImports(const RefactorItem& item);
    void trashItem(const RefactorItem& item);
    void safeDeleteFile(const QString& path);
    void convertModule(const QString& path, bool toPackage);
    void copyPath(const QString& path);

    // 整理、排版、檢查與產生（RefactorCleanup.cpp）/ Clean-up, formatting, inspection and generation (RefactorCleanup.cpp).
    void optimizeWithRuff(CodeEditor* editor, const std::function<void()>& done);
    void reformatDialog();
    void formatSelection(CodeEditor* editor);
    void pickInspection(bool configure);
    void startInspection(InspectionRequest request, CodeEditor* editor);
    void generateMethods(bool implement);
    using BaseMethods = QList<std::pair<QString, MethodInfo>>;
    void collectBaseMethods(CodeEditor* editor, bool implement);
    void requestBaseMethods(CodeEditor* editor, int classLine, const QString& base, const std::shared_ptr<BaseMethods>& found,
                            const std::function<void()>& done);
    static BaseMethods filterMethods(const BaseMethods& found, QSet<QString> seen, bool implement);
    void chooseMethods(CodeEditor* editor, int classLine, const BaseMethods& offered, bool implement);
    void insertMethods(CodeEditor* editor, int classLine, const QList<MethodInfo>& methods, bool implement);

    QWidget* window_;
    Hooks hooks_;
    RefactorRunner* runner_;
    InspectionRunner* inspection_;
    QMetaObject::Connection inspectionEdited_;
    QMetaObject::Connection inspectionClosed_;
};

}  // namespace je
