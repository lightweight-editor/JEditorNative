#pragma once

#include "syntax/EditorAnalysis.h"

#include <QFutureWatcher>
#include <QObject>
#include <QPointer>
#include <QTimer>

#include <functional>

class QMenu;

namespace je {

class CodeEditor;
class CodeVision;
struct EditorViewOptions;

// 每份文件共用一個分析工作，結果只套用到仍然可見的檢視。
// A document shares one analysis job across its views. Only visible views consume results.
class EditorAssist : public QObject {
    Q_OBJECT

public:
    explicit EditorAssist(CodeEditor* primary);
    ~EditorAssist() override;
    static EditorAssist* forView(CodeEditor* view);
    void attach(CodeEditor* view);
    void configure(const EditorViewOptions& options);
    const QList<int>& separatorLines() const { return result_.separators; }
    void addActions(QMenu& menu, CodeEditor* view, int position);
    void nextTypo(CodeEditor* view, std::function<void(const QString&)> showStatus);
    void editFragment(CodeEditor* view, int position, std::function<void(const QString&)> showStatus);
    bool requestNow();

signals:
    void updated();
    void findUsagesRequested(je::CodeEditor* view);
    void wordAccepted(const QString& word);

protected:
    bool eventFilter(QObject* watched, QEvent* event) override;

private:
    enum class Phase { Idle, Waiting, Running, Ready };
    struct Stamp {
        int revision;
        QString language;
        QString path;

        bool operator==(const Stamp&) const = default;
    };

    Stamp stamp() const;
    bool available() const;
    void visibilityChanged(CodeEditor* view, bool visible);
    void invalidate();
    void schedule();
    bool deferUntilReady(CodeEditor* view, std::function<void()> command);
    void start();
    void finished();
    void updateVision();
    void apply(CodeEditor* view) const;
    void applyAll() const;
    bool contextMenu(CodeEditor* view, QEvent* event);
    void correct(CodeEditor* view, const SpellingIssue& issue, const QString& choice);
    const EmbeddedCode* fragmentAt(int position) const;

    CodeEditor* primary_;
    QList<QPointer<CodeEditor>> visible_;
    QSet<QString> accepted_;
    QSet<QString> ignored_;
    bool spelling_ = false;
    bool injections_ = false;
    bool separators_ = false;
    bool codeVision_ = false;
    CodeVision* vision_ = nullptr;
    Phase phase_ = Phase::Idle;
    QMetaObject::Connection command_;
    QPointer<CodeEditor> commandView_;
    QTimer delay_;
    QFutureWatcher<EditorAnalysis> worker_;
    std::stop_source cancel_;
    Stamp requested_{};
    EditorAnalysis result_;
};

}  // namespace je
