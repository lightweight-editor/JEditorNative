#pragma once

#include "core/JsonPath.h"

#include <QPointer>
#include <QWidget>

#include <functional>
#include <memory>

class QFutureWatcherBase;
class QLabel;
class QLineEdit;
class QPushButton;
class QTableView;
class QTabWidget;

namespace je {

class CodeEditor;
class EditorSplitGroups;
class JsonPathTable;

class JsonPathPanel final : public QWidget {
    Q_OBJECT

public:
    explicit JsonPathPanel(QWidget* parent = nullptr);
    ~JsonPathPanel() override;

    void followEditors(QTabWidget* tabs, EditorSplitGroups* split, std::function<CodeEditor*()> active);
    void setEditor(CodeEditor* editor);
    void focusQuery();

signals:
    void revealRequested(je::CodeEditor* editor);

private:
    struct Input;
    void configureTable();
    void connectActions();
    bool available() const;
    bool current() const;
    void invalidate();
    void updateActions();
    void evaluate();
    void display(JsonPathResult result);
    void showError();
    void navigate(int start, int end);
    void jump(int row);
    void copy(bool path);
    const JsonPathMatch* selected() const;

    template<class Result, class Work, class Receive>
    void start(const QString& title, Work work, Receive receive);

    QPointer<CodeEditor> editor_;
    QList<QMetaObject::Connection> subscriptions_;
    std::shared_ptr<Input> input_;
    QFutureWatcherBase* task_ = nullptr;
    JsonPathError error_;
    JsonPathTable* model_;
    QLineEdit* query_;
    QTableView* table_;
    QLabel* status_;
    QPushButton* run_;
    QPushButton* stop_;
    QPushButton* copyPath_;
    QPushButton* copyValue_;
    QPushButton* errorButton_;
};

}  // namespace je
