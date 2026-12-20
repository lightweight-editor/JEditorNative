#include "ui/InlineDebugValuesController.h"

#include "core/LspTypes.h"
#include "ui/CodeEditor.h"
#include "ui/DebugPanel.h"
#include "ui/InlayHintsController.h"
#include "ui/Theme.h"
#include "ui/UiMetrics.h"

#include <QPainter>
#include <QSignalBlocker>
#include <QTextBlock>
#include <QTextDocument>
#include <QTextLayout>

#include <algorithm>
#include <utility>

namespace je {

namespace {

// 每個編輯器只裝一次繪製函式 / Each editor gets the painter once.
constexpr char kPainterProperty[] = "jeInlineDebugValues";
// 以 16 像素行高設計，畫的時候經 scaled() 換算 / Designed at a 16-pixel line height and scaled when painting.
constexpr int kValueGap = 16;

QString frameKey(const QList<DebugFrame>& frames, int index) {
    // 從堆疊底部算的深度在逐步執行之間不變 / The depth from the bottom of the stack stays put between steps.
    const DebugFrame& frame = frames[index];
    return frame.path + u'\n' + frame.name + u'\n' + QString::number(frames.size() - 1 - index);
}

}  // namespace

InlineDebugValuesController::InlineDebugValuesController(DebugSession* session, DebugPanel* panel, EditorList editors,
                                                         QObject* parent)
    : QObject(parent), session_(session), panel_(panel), editors_(std::move(editors)) {
    connect(panel_, &DebugPanel::localsLoaded, this, &InlineDebugValuesController::onLocals);
    connect(panel_, &DebugPanel::showValuesInlineChanged, this, &InlineDebugValuesController::render);
    connect(session_, &DebugSession::stateChanged, this, &InlineDebugValuesController::onStateChanged);
    // 換了框架或重新載入範圍：舊的值不屬於新的框架，等新的區域變數 / Another frame or reloaded scopes: the old
    // values belong elsewhere, so wait for the new locals.
    connect(session_, &DebugSession::scopesChanged, this, [this] {
        locals_.clear();
        clear();
    });
}

QString InlineDebugValuesController::lineText(int line) const {
    return inline_debug::inlineText(lines_.value(line));
}

void InlineDebugValuesController::onLocals(const QList<DebugVariable>& variables) {
    locals_ = variables;
    {
        // 設定對話框可能改過這個選項；這裡只同步，馬上就會重畫 / The Settings dialog may have changed the option;
        // only sync here, since a repaint follows at once.
        const QSignalBlocker blocker(panel_);
        panel_->reloadSettings();
    }
    render();
}

void InlineDebugValuesController::onStateChanged(DebugSession::State state) {
    if (state == DebugSession::State::Paused) {
        return;
    }
    locals_.clear();
    clear();
    if (state == DebugSession::State::Running) {
        history_.advance();
    } else if (state == DebugSession::State::Idle) {
        history_.clear();
    }
}

void InlineDebugValuesController::render() {
    clear();
    const QList<DebugFrame> frames = session_->frames();
    const int index = session_->currentFrame();
    if (!panel_->showValuesInline() || locals_.isEmpty() || !session_->isPaused() || session_->isJavaScript() ||
        index < 0 || index >= frames.size()) {
        return;
    }
    const DebugFrame& frame = frames[index];
    CodeEditor* editor = editorFor(frame.path);
    if (editor == nullptr || editor->languageId() != "python" || frame.line >= editor->document()->blockCount()) {
        return;
    }
    // 只看停下那行往上一段，函式再長也不會掃整份文件 / Only a stretch above the stop is read, however long the function.
    const int first = std::max(0, frame.line - inline_debug::kMaxScopeLines);
    QStringList text;
    for (QTextBlock block = editor->document()->findBlockByNumber(first); block.isValid() && block.blockNumber() <= frame.line;
         block = block.next()) {
        text.append(block.text());
    }
    QHash<QString, QString> values;
    for (const DebugVariable& variable : std::as_const(locals_)) {
        values.insert(variable.name, variable.value);
    }
    const QSet<QString> changed = history_.record(frameKey(frames, index), values);
    lines_ = inline_debug::inlineValues(inline_debug::namesByLine(text, first), values, changed);
    if (lines_.isEmpty()) {
        return;
    }
    document_ = editor->document();
    editConnection_ = connect(document_, &QTextDocument::contentsChanged, this, &InlineDebugValuesController::clear);
    for (CodeEditor* view : viewsOf(document_)) {
        installPainter(view);
        view->viewport()->update();
    }
}

void InlineDebugValuesController::clear() {
    disconnect(editConnection_);
    if (lines_.isEmpty()) {
        return;
    }
    lines_.clear();
    for (CodeEditor* view : viewsOf(document_)) {
        view->viewport()->update();
    }
}

CodeEditor* InlineDebugValuesController::editorFor(const QString& path) const {
    const QString key = pathKey(path);
    for (CodeEditor* editor : editors_()) {
        if (pathKey(editor->filePath()) == key) {
            return editor;
        }
    }
    return nullptr;
}

QList<CodeEditor*> InlineDebugValuesController::viewsOf(const QTextDocument* document) const {
    QList<CodeEditor*> views;
    if (document == nullptr) {
        return views;
    }
    for (CodeEditor* editor : editors_()) {
        if (editor->document() == document) {
            views.append(editor);
            views.append(editor->secondaryViews());
        }
    }
    return views;
}

void InlineDebugValuesController::installPainter(CodeEditor* view) {
    if (view->property(kPainterProperty).toBool()) {
        return;
    }
    view->setProperty(kPainterProperty, true);
    const QPointer<InlineDebugValuesController> self(this);
    view->addViewportPainter(
        [self, view](QPainter& painter, const QRect&) {
            if (self != nullptr) {
                self->paint(painter, view);
            }
        },
        false);
}

void InlineDebugValuesController::paint(QPainter& painter, CodeEditor* view) const {
    if (lines_.isEmpty() || view->document() != document_) {
        return;
    }
    const Theme& theme = currentTheme();
    const QFont font = InlayHintsController::hintFont(view->font());
    painter.setFont(font);
    const QFontMetrics metrics(font);
    const auto* inlay = view->findChild<InlayHintsController*>(QString(), Qt::FindDirectChildrenOnly);
    const int height = view->viewport()->height();
    const int width = view->viewport()->width();
    for (QTextBlock block = view->firstVisibleBlock(); block.isValid(); block = block.next()) {
        const QRectF bounds = view->blockBoundingGeometry(block).translated(view->contentOffset());
        if (bounds.top() > height) {
            break;
        }
        const auto it = lines_.constFind(block.blockNumber());
        const int lineCount = block.layout()->lineCount();
        if (it == lines_.cend() || !block.isVisible() || lineCount == 0) {
            continue;
        }
        // 值接在文字（和嵌入提示）之後；折行時接在最後一段 / Values follow the text (and the inlay hint); a wrapped
        // line continues its last row.
        const QTextLine last = block.layout()->lineAt(lineCount - 1);
        const int hint = inlay != nullptr && lineCount == 1 ? inlay->lineEndWidth(block.blockNumber()) : 0;
        qreal x = bounds.left() + last.naturalTextWidth() + hint + scaled(kValueGap);
        const qreal y = bounds.top() + last.position().y();
        for (qsizetype i = 0; i < it->size() && x < width; ++i) {
            const inline_debug::InlineValue& value = it->at(i);
            const QString text = value.name + QStringLiteral(": ") + value.value + (i + 1 < it->size() ? QStringLiteral(", ") : QString());
            const QRectF box(x, y, metrics.horizontalAdvance(text), view->fontMetrics().height());
            painter.setPen(value.changed ? theme.vcsModified : theme.mutedForeground);
            painter.drawText(box, Qt::AlignLeft | Qt::AlignVCenter, text);
            x += box.width();
        }
    }
}

}  // namespace je
