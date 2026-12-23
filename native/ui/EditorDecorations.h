#pragma once

#include "core/EditorViewOptions.h"
#include "ui/RunGutter.h"

#include <QList>
#include <QObject>
#include <QPointer>

#include <memory>

class QPainter;

namespace je {

class Breadcrumbs;
class CodeEditor;
class EditorAssist;
class EditorLsp;
class InlayHintsController;
class SemanticColors;
class StickyLines;

/// 一個編輯器的視覺輔助：右邊界與參考線、縮排參考線、方法分隔線、空白字元、行號、導覽列、固定行、
/// 嵌入提示與執行標記。全部在繪製時讀主題顏色，計算都在停下來之後。
/// One editor's visual aids: the right margin and guides, indent guides, method separators,
/// whitespace, line numbers, breadcrumbs, sticky lines, inlay hints and run markers. Colours are read
/// from the theme at paint time; anything computed waits until typing or scrolling pauses.
class EditorDecor : public QObject {
    Q_OBJECT

public:
    EditorDecor(CodeEditor* editor, EditorLsp* lsp, const RunGutter::Hooks& hooks);

    void apply(const EditorViewOptions& options);
    Breadcrumbs* breadcrumbs() const { return breadcrumbs_; }
    StickyLines* stickyLines() const { return sticky_; }
    InlayHintsController* inlayHints() const { return inlay_; }
    RunGutter* runGutter() const { return runGutter_; }
    /// 開著時是 Minimap，關著時為空 / The minimap while it is on, null otherwise.
    QWidget* minimap() const { return minimap_; }
    const QList<int>& separatorLines() const;

private:
    void paintGuides(QPainter& painter, const QRect& exposed) const;
    void paintIndentGuides(QPainter& painter, qreal left, qreal space) const;
    void paintSeparators(QPainter& painter) const;

    CodeEditor* editor_;
    EditorViewOptions options_;
    Breadcrumbs* breadcrumbs_;
    StickyLines* sticky_;
    InlayHintsController* inlay_ = nullptr;
    SemanticColors* semantic_ = nullptr;
    RunGutter* runGutter_ = nullptr;
    QPointer<QWidget> minimap_;
    EditorAssist* assist_;
};

/// 所有編輯器的視覺輔助與它們共用的選項（Settings › Editor 與 View 選單）。
/// The visual aids of every editor and the options they share (Settings › Editor and the View menu).
class EditorDecorations : public QObject {
    Q_OBJECT

public:
    EditorDecorations(RunGutter::Hooks hooks, QObject* parent = nullptr);

    EditorDecor* attach(CodeEditor* editor, EditorLsp* lsp);
    const EditorViewOptions& options() const { return options_; }
    /// 存進設定並套用到所有編輯器 / Save to the settings and apply to every editor.
    void setOptions(const EditorViewOptions& options);
    void reload();

signals:
    void optionsChanged();
    void findUsagesRequested(je::CodeEditor* view);

private:
    RunGutter::Hooks hooks_;
    std::unique_ptr<QSettings> settings_;
    EditorViewOptions options_;
    QList<QPointer<EditorDecor>> decors_;
};

}  // namespace je
