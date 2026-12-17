#pragma once

#include "syntax/EditorAnalysis.h"

#include <QHash>
#include <QObject>
#include <QPointer>
#include <QTimer>

#include <optional>

class QMenu;
class QPainter;

namespace je {

class CodeEditor;
class EditorLsp;

class CodeVision final : public QObject {
    Q_OBJECT

public:
    CodeVision(CodeEditor* primary, EditorLsp* lsp, QObject* parent);
    ~CodeVision() override;

    void setViews(const QList<QPointer<CodeEditor>>& views);
    void setDefinitions(const QList<DefinitionSite>& definitions);
    void clear(bool keepSpace);
    void addActions(QMenu& menu, CodeEditor* view, int position);

    std::optional<int> count(int line) const;
    QRect linkRect(CodeEditor* view, int line) const;

signals:
    void findUsagesRequested(je::CodeEditor* view);

protected:
    bool eventFilter(QObject* watched, QEvent* event) override;

private:
    struct Version {
        int revision;
        int documentVersion;
        quint64 generation;

        bool operator==(const Version&) const = default;
    };
    struct Request {
        int id;
        int line;
        Version version;
    };

    Version version() const;
    void attach(CodeEditor* view);
    void reconnect();
    void schedule();
    void cancel();
    void collect();
    void requestNext();
    void received(int line, const Version& source, std::optional<int> count);
    QList<DefinitionSite> inView(CodeEditor* view) const;
    const DefinitionSite* definition(int line) const;
    void paint(CodeEditor* view, QPainter& painter, const QRect& exposed) const;
    void activate(CodeEditor* view, int line);
    int hit(CodeEditor* view, const QPoint& point) const;
    void unhover();

    QPointer<CodeEditor> primary_;
    QPointer<EditorLsp> lsp_;
    QList<QPointer<CodeEditor>> views_;
    QList<QPointer<CodeEditor>> attached_;
    QList<DefinitionSite> definitions_;
    QList<DefinitionSite> queue_;
    QHash<int, std::optional<int>> counts_;
    std::optional<Request> request_;
    QTimer scroll_;
    QTimer timeout_;
    QPointer<CodeEditor> hovered_;
    int pressedLine_ = -1;
};

}  // namespace je
