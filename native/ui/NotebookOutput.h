#pragma once

#include <QSharedPointer>
#include <QTextBrowser>

#include <atomic>
#include <memory>

namespace je {

struct NotebookCell;

class NotebookOutput final : public QTextBrowser {
public:
    explicit NotebookOutput(QWidget* parent = nullptr);
    void display(const NotebookCell& cell);
    void resetOutput();

private:
    QSharedPointer<QTextDocument> rendered_;
    std::shared_ptr<std::atomic_bool> cancel_;
    std::shared_ptr<NotebookCell> pending_;
};

}  // namespace je
