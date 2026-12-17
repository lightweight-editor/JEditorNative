#pragma once

#include "syntax/EmbeddedCode.h"
#include "syntax/HighlightQuery.h"

#include <QDialog>
#include <QFutureWatcher>
#include <QTextEdit>
#include <QTimer>

class QComboBox;
class QLabel;
class QPlainTextEdit;
class QPushButton;

namespace je {

class CodeEditor;
class DocumentMirror;

QList<QTextEdit::ExtraSelection> tokenSelections(QTextDocument* document, const QList<HighlightSpan>& tokens);

class FragmentEditor final : public QDialog {
    Q_OBJECT

public:
    explicit FragmentEditor(CodeEditor* view, const EmbeddedCode& fragment);
    static QString actionTitle(const EmbeddedCode& fragment);

protected:
    void accept() override;

private:
    struct Preview {
        int revision;
        QString language;
        EmbeddedEdit edit;
        QList<HighlightSpan> tokens;
    };

    void populateLanguages();
    void schedule();
    void preview();
    void display();
    bool stale() const;
    void invalidate();

    CodeEditor* host_;
    int revision_;
    QString path_;
    QString language_;
    EmbeddedCode fragment_;
    QComboBox* languages_;
    QPlainTextEdit* editor_;
    DocumentMirror* mirror_;
    QLabel* status_;
    QPushButton* apply_;
    QTimer delay_;
    QFutureWatcher<Preview> worker_;
    Preview result_{};
};

}  // namespace je
