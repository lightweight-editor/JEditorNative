#pragma once

#include <QObject>
#include <QPointer>
#include <QString>


class QTimer;

namespace je {

class CodeEditor;
class GitRepository;

/// 把一個編輯器接上 Git：取得 HEAD 版本，打字後（稍等一下）重算行號區的變更標記。
/// Connects one editor to Git: fetches the HEAD version and, shortly after typing, recomputes the
/// change markers in the gutter.
///
/// The comparison runs against the editor's text, not the file on disk, so markers follow unsaved
/// edits as they do in PyCharm. Only open editors ever ask Git for anything.
class EditorGit : public QObject {
    Q_OBJECT

public:
    static constexpr int kDiffDelayMs = 250;
    /// 差異超過這麼多行就不畫標記，避免整檔改寫時算太久 / Past this many differences no markers are drawn.
    static constexpr int kMaxDifferences = 2000;

    EditorGit(CodeEditor* editor, GitRepository* repository);

private:
    void fetchBase();
    void recompute();

    CodeEditor* editor_;
    QPointer<GitRepository> repository_;
    QTimer* diffTimer_;
    QString baseText_;
    QString basePath_;
    bool hasBase_ = false;
    int fetchGeneration_ = 0;
    quint64 textVersion_ = 0;
    bool comparing_ = false;
    bool rerun_ = false;
};

}  // namespace je
