#pragma once

#include "core/RopeBridge.h"
#include "syntax/PythonClassInfo.h"

#include <QDialog>
#include <QFrame>
#include <QList>

class QCheckBox;
class QLineEdit;
class QListWidget;
class QPushButton;
class QTableWidget;

namespace je {

class CodeEditor;

class TypeMigrationDialog : public QDialog {
    Q_OBJECT

public:
    TypeMigrationDialog(const QString& name, const QString& type, QWidget* parent);
    QString replacement() const;
    bool updateRelated() const;

private:
    QLineEdit* type_;
    QCheckBox* related_;
};

/// 名稱及選項留在原本的編輯器。/ Keep the name and options in the originating editor.
class ExtractionBar : public QFrame {
    Q_OBJECT

public:
    ExtractionBar(CodeEditor* editor, const QString& title, const QString& suggestion, bool supportsSimilar);
    void toggleOptions();
    void requirePreview();

signals:
    void applyRequested(const QString& name, bool similar, bool preview);

private:
    void reposition();
    void submit();
    CodeEditor* editor_;
    QLineEdit* name_;
    QPushButton* options_;
    QWidget* choices_;
    QCheckBox* similar_;
    QCheckBox* preview_;
};

/// 多檔案重構前的預覽：列出要改、搬、刪的檔案，雙擊看並排差異，像 PyCharm 的 Refactoring Preview。
/// The preview before a multi-file refactoring: the files to change, move or delete, with a
/// side-by-side diff on double-click, like PyCharm's Refactoring Preview.
class RefactorPreviewDialog : public QDialog {
    Q_OBJECT

public:
    RefactorPreviewDialog(const RefactorResult& result, const QString& projectRoot, QWidget* parent = nullptr);

private:
    void showDiff(int row);

    RefactorResult result_;
    QListWidget* list_;
};

/// PyCharm 的 Change Signature：參數可改順序、刪除、新增（含預設值與呼叫處要傳的值）。
/// PyCharm's Change Signature: parameters can be reordered, removed or added, with a default and
/// the value passed at call sites.
class ChangeSignatureDialog : public QDialog {
    Q_OBJECT

public:
    ChangeSignatureDialog(const QString& function, const QList<SignatureParameter>& parameters, QWidget* parent = nullptr);

    QList<SignatureParameter> parameters() const;

private:
    void addRow(const SignatureParameter& parameter);
    void moveRow(int direction);

    QTableWidget* table_;
};

/// 選擇要覆寫或實作的方法 / Choose the methods to override or implement.
class MethodChooserDialog : public QDialog {
    Q_OBJECT

public:
    MethodChooserDialog(const QString& title, const QList<std::pair<QString, MethodInfo>>& methods, bool checkAll,
                        QWidget* parent = nullptr);

    QList<MethodInfo> chosen() const;

private:
    QList<std::pair<QString, MethodInfo>> methods_;
    QListWidget* list_;
};

}  // namespace je
