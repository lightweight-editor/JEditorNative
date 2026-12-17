#pragma once

#include "ui/PreviewDocument.h"

#include <QWidget>

class QButtonGroup;
class QSplitter;
class QTextBrowser;
class QTimer;
class QUrl;

namespace je {

class CodeEditor;

/// Markdown 分頁：編輯器旁邊的預覽，像 PyCharm 的「只有編輯器 / 編輯器與預覽 / 只有預覽」。
/// 預覽用 QTextDocument 的 Markdown（QtGui，不用 WebEngine），需要時才建立，只在看得到時更新。
/// A Markdown tab: a preview beside the editor with PyCharm's "editor only / editor and preview /
/// preview only" layouts. The preview is QTextDocument's Markdown (QtGui, no WebEngine), created only
/// when needed and updated only while visible.
class MarkdownPane : public QWidget {
    Q_OBJECT

public:
    enum class ViewLayout { EditorOnly, Split, PreviewOnly };

    /// 把編輯器放進這個窗格（會改變它的父元件）/ Take the editor into this pane, reparenting it.
    explicit MarkdownPane(CodeEditor* editor, QWidget* parent = nullptr);

    CodeEditor* editor() const { return editor_; }
    ViewLayout viewLayout() const { return layout_; }
    void togglePreview();
    void setViewLayout(ViewLayout layout);

    /// 分頁裡放的元件：Markdown 是這個窗格，其他就是編輯器本身。
    /// The widget a tab holds for an editor: this pane for Markdown, the editor itself otherwise.
    static QWidget* pageFor(CodeEditor* editor);
    /// 分頁元件裡的編輯器，沒有時回傳空指標 / The editor inside a tab's widget, or null.
    static CodeEditor* editorIn(QWidget* page);

    /// 新開 Markdown 分頁用的版面（記住上次選的）/ The layout new Markdown tabs open with, the last one chosen.
    static ViewLayout defaultLayout();

signals:
    /// 預覽裡點了指向本機檔案的連結 / A link to a local file was clicked in the preview.
    void fileLinkActivated(const QString& path);

protected:
    bool eventFilter(QObject* watched, QEvent* event) override;

private:
    QWidget* createHeader();
    void ensurePreview();
    void scheduleRefresh();
    void refreshPreview();
    void clearPreview();
    void showDocument(const RenderedDocument& document);
    void syncScroll();
    void openLink(const QUrl& url);

    CodeEditor* editor_;
    QSplitter* splitter_;
    QTextBrowser* preview_ = nullptr;
    QTimer* refreshTimer_;
    QTimer* releaseTimer_ = nullptr;
    std::shared_ptr<std::atomic_bool> cancel_;
    RenderedDocument rendered_;
    int renderedRevision_ = -1;
    QButtonGroup* buttons_ = nullptr;
    ViewLayout layout_ = ViewLayout::EditorOnly;
    ViewLayout previousLayout_ = ViewLayout::EditorOnly;
    bool previewStale_ = true;
};

}  // namespace je
