#pragma once

#include <QSharedPointer>
#include <QTextBrowser>

namespace je {

struct NotebookCell;

class NotebookOutput final : public QTextBrowser {
public:
    explicit NotebookOutput(QWidget* parent = nullptr);
    void display(const NotebookCell& cell);
    void resetOutput();

private:
    QSharedPointer<QTextDocument> rendered_;
    quint64 generation_ = 0;
};

}  // namespace je
