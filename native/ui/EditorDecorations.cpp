#include "ui/EditorDecorations.h"

#include "core/EditorGuides.h"
#include "core/Settings.h"
#include "ui/Breadcrumbs.h"
#include "ui/CodeEditor.h"
#include "ui/EditorAssist.h"
#include "ui/InlayHintsController.h"
#include "ui/Minimap.h"
#include "ui/SemanticColors.h"
#include "ui/StickyLines.h"
#include "ui/Theme.h"

#include <QPainter>
#include <QTextBlock>
#include <QTextOption>
#include <algorithm>

namespace je {

namespace {

// 空白行的參考線深度要看前後的行：可見範圍外多帶這麼多行 / Blank-line guides look at neighbours this far outside the view.
constexpr int kGuideContext = 50;
constexpr int kGuideAlpha = 70;
constexpr int kMarginAlpha = 110;

}  // namespace

EditorDecor::EditorDecor(CodeEditor* editor, EditorLsp* lsp, const RunGutter::Hooks& hooks)
    : QObject(editor), editor_(editor), breadcrumbs_(new Breadcrumbs(editor)),
      sticky_(new StickyLines(editor, EditorViewOptions::kDefaultStickyLines)), assist_(EditorAssist::forView(editor)) {
    editor_->setBottomPanel(breadcrumbs_);
    editor_->addViewportPainter([this](QPainter& painter, const QRect& exposed) { paintGuides(painter, exposed); }, true);
    if (lsp != nullptr) {
        inlay_ = new InlayHintsController(editor_, lsp);
        editor_->addViewportPainter([this](QPainter& painter, const QRect&) { inlay_->paint(painter); }, false);
        // 分割檢視共用主要編輯器的上色 / A split view shares the primary editor's colouring.
        if (!editor_->isSecondaryView()) {
            semantic_ = new SemanticColors(editor_, lsp);
        }
    }
    if (editor_->languageId() == "python") {
        runGutter_ = new RunGutter(editor_, hooks);
    }
}

void EditorDecor::apply(const EditorViewOptions& options) {
    options_ = options;
    // 空白字元是文件層級的選項，分割檢視跟著主要編輯器 / Whitespace is a document option; split views follow the primary.
    if (!editor_->isSecondaryView()) {
        QTextOption textOption = editor_->document()->defaultTextOption();
        QTextOption::Flags flags = textOption.flags();
        flags.setFlag(QTextOption::ShowTabsAndSpaces, options.showWhitespace);
        textOption.setFlags(flags);
        editor_->document()->setDefaultTextOption(textOption);
    }
    editor_->setLineNumbersVisible(options.showLineNumbers);
    breadcrumbs_->setVisible(options.breadcrumbs);
    editor_->refreshViewportMargins();
    if (options.breadcrumbs) {
        breadcrumbs_->refreshNow();
    }
    sticky_->setLimit(options.stickyLines ? options.stickyLineLimit : 0);
    if (inlay_ != nullptr) {
        inlay_->setOptions(options.inlayHints, options.inlayTypes, options.inlayParameters);
    }
    if (semantic_ != nullptr) {
        semantic_->setEnabled(options.semanticColors);
    }
    if (runGutter_ != nullptr) {
        runGutter_->setEnabled(options.runGutter);
    }
    // 關掉時整個刪除，不留任何東西 / Turned off, the minimap is deleted outright.
    if (options.minimap && minimap_ == nullptr) {
        minimap_ = new Minimap(editor_);
    } else if (!options.minimap && minimap_ != nullptr) {
        editor_->setRightPanel(nullptr);
        delete minimap_;
    }
    editor_->viewport()->update();
}

const QList<int>& EditorDecor::separatorLines() const {
    static const QList<int> none;
    return options_.methodSeparators && assist_ && editor_->isVisible() ? assist_->separatorLines() : none;
}

void EditorDecor::paintGuides(QPainter& painter, const QRect& exposed) const {
    const Theme& theme = currentTheme();
    const qreal space = editor_->fontMetrics().horizontalAdvance(u' ');
    const qreal left = editor_->contentOffset().x() + editor_->document()->documentMargin();
    QColor margin = theme.lineNumber;
    margin.setAlpha(kMarginAlpha);
    painter.setPen(margin);
    // .editorconfig 的 max_line_length 蓋過設定裡的右邊界 / .editorconfig's max_line_length wins over the setting.
    const QVariant configured = editor_->property("jeRightMargin");
    const int rightMargin = configured.isValid() ? configured.toInt() : options_.rightMargin;
    if (rightMargin > 0) {
        const qreal x = left + rightMargin * space;
        painter.drawLine(QPointF(x, exposed.top()), QPointF(x, exposed.bottom()));
    }
    painter.setPen(QPen(margin, 1, Qt::DashLine));
    for (const int column : options_.visualGuides) {
        const qreal x = left + column * space;
        painter.drawLine(QPointF(x, exposed.top()), QPointF(x, exposed.bottom()));
    }
    if (options_.indentGuides) {
        paintIndentGuides(painter, left, space);
    }
    if (!separatorLines().isEmpty()) {
        paintSeparators(painter);
    }
}

void EditorDecor::paintIndentGuides(QPainter& painter, qreal left, qreal space) const {
    const QTextBlock firstVisible = editor_->firstVisibleBlock();
    const int height = editor_->viewport()->height();
    // 取可見的幾行，再往前後多帶一些，空白行才知道該接哪一層
    // Take the visible lines plus some context, so blank lines know which depth to continue.
    const int firstLine = std::max(0, firstVisible.blockNumber() - kGuideContext);
    QStringList lines;
    QList<QRectF> bounds;
    QTextBlock block = editor_->document()->findBlockByNumber(firstLine);
    int afterView = 0;
    for (; block.isValid() && afterView < kGuideContext; block = block.next()) {
        lines.append(block.text());
        const QRectF rect = editor_->blockBoundingGeometry(block).translated(editor_->contentOffset());
        bounds.append(block.isVisible() ? rect : QRectF());
        if (rect.top() > height) {
            ++afterView;
        }
    }
    const QList<int> depths = indentGuideDepths(lines, CodeEditor::kIndentWidth);
    QColor colour = currentTheme().lineNumber;
    colour.setAlpha(kGuideAlpha);
    painter.setPen(colour);
    for (qsizetype i = 0; i < lines.size(); ++i) {
        if (bounds[i].isNull() || bounds[i].bottom() < 0 || bounds[i].top() > height) {
            continue;
        }
        for (int level = 0; level < depths[i]; ++level) {
            const qreal x = left + level * CodeEditor::kIndentWidth * space + 1;
            painter.drawLine(QPointF(x, bounds[i].top()), QPointF(x, bounds[i].bottom()));
        }
    }
}

void EditorDecor::paintSeparators(QPainter& painter) const {
    painter.setPen(currentTheme().lineNumber);
    const int width = editor_->viewport()->width();
    const auto& lines = separatorLines();
    const int first = editor_->firstVisibleBlock().blockNumber();
    const int last = editor_->cursorForPosition(editor_->viewport()->rect().bottomLeft()).blockNumber();
    for (auto it = std::lower_bound(lines.cbegin(), lines.cend(), first); it != lines.cend() && *it <= last; ++it) {
        const int line = *it;
        const QTextBlock block = editor_->document()->findBlockByNumber(line);
        if (line == 0 || !block.isValid() || !block.isVisible()) {
            continue;
        }
        const qreal y = editor_->blockBoundingGeometry(block).translated(editor_->contentOffset()).top();
        if (y >= 0 && y <= editor_->viewport()->height()) {
            painter.drawLine(QPointF(0, y), QPointF(width, y));
        }
    }
}

EditorDecorations::EditorDecorations(RunGutter::Hooks hooks, QObject* parent) : QObject(parent), hooks_(std::move(hooks)) {
    reload();
}

EditorDecor* EditorDecorations::attach(CodeEditor* editor, EditorLsp* lsp) {
    auto* assist = EditorAssist::forView(editor);
    if (!assist) {
        assist = new EditorAssist(editor->isSecondaryView() ? editor->primaryEditor() : editor);
        connect(assist, &EditorAssist::findUsagesRequested, this, &EditorDecorations::findUsagesRequested);
        connect(this, &EditorDecorations::optionsChanged, assist, [this, assist] { assist->configure(options_); });
        connect(assist, &EditorAssist::wordAccepted, this, [this](const QString& word) {
            if (!options_.acceptedWords.contains(word)) {
                options_.acceptedWords.append(word);
                saveEditorViewOptions(*settings_, options_);
                emit optionsChanged();
            }
        });
        assist->configure(options_);
    }
    assist->attach(editor);
    auto* decor = new EditorDecor(editor, lsp, hooks_);
    decor->apply(options_);
    decors_.append(decor);
    return decor;
}

void EditorDecorations::reload() {
    settings_ = openSettings();
    options_ = loadEditorViewOptions(*settings_);
}

void EditorDecorations::setOptions(const EditorViewOptions& options) {
    options_ = options;
    saveEditorViewOptions(*settings_, options_);
    settings_->sync();
    decors_.removeAll(nullptr);
    for (const QPointer<EditorDecor>& decor : std::as_const(decors_)) {
        decor->apply(options_);
    }
    emit optionsChanged();
}

}  // namespace je
