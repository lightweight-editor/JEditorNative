#pragma once

#include <QPointer>
#include <QWidget>

class QCheckBox;
class QLabel;
class QLineEdit;
class QToolButton;

namespace je {

class CodeEditor;

/// 編輯器下方的尋找與取代列（Ctrl+F、Ctrl+R）/ The find and replace bar under the editor (Ctrl+F, Ctrl+R).
class FindBar : public QWidget {
    Q_OBJECT

public:
    static constexpr int kMaxHighlights = 10000;

    explicit FindBar(QWidget* parent = nullptr);

    void setEditor(CodeEditor* editor);
    void showBar(bool withReplace);
    void findNext(bool backward);

protected:
    void keyPressEvent(QKeyEvent* event) override;

private:
    void refreshMatches();
    void replaceOne();
    void replaceAll();
    void closeBar();

    QPointer<CodeEditor> editor_;
    QLineEdit* find_;
    QLineEdit* replace_;
    QCheckBox* caseSensitive_;
    QCheckBox* wholeWord_;
    QCheckBox* regex_;
    QLabel* count_;
    QToolButton* replaceButton_;
    QToolButton* replaceAllButton_;
};

}  // namespace je
