#include "ui/CodeVision.h"

#include "ui/CodeEditor.h"
#include "ui/CodeVisionLayout.h"
#include "ui/EditorLsp.h"
#include "ui/Theme.h"

#include <QHelpEvent>
#include <QMenu>
#include <QMouseEvent>
#include <QPainter>
#include <QScrollBar>
#include <QTextBlock>
#include <QToolTip>

#include <algorithm>

namespace je {

namespace {

constexpr int kScrollDelayMs = 160;
constexpr int kServerTimeoutMs = 5000;
constexpr int kVisibleLimit = 48;
constexpr int kMinFontSize = 8;
constexpr int kFontReduction = 2;
constexpr int kLinkPadding = 4;

QFont labelFont(CodeEditor* view) {
    auto font = view->font();
    if (font.pointSize() > 0) {
        font.setPointSize(std::max(kMinFontSize, font.pointSize() - kFontReduction));
    } else {
        font.setPixelSize(std::max(kMinFontSize, font.pixelSize() - kFontReduction));
    }
    return font;
}

QString usageText(int count) {
    return count == 1 ? CodeVision::tr("1 usage") : CodeVision::tr("%1 usages").arg(count);
}

bool byLine(const DefinitionSite& site, int line) {
    return site.line < line;
}

}  // namespace

CodeVision::CodeVision(CodeEditor* primary, EditorLsp* lsp, QObject* parent) : QObject(parent), primary_(primary), lsp_(lsp) {
    scroll_.setInterval(kScrollDelayMs);
    scroll_.setSingleShot(true);
    timeout_.setInterval(kServerTimeoutMs);
    timeout_.setSingleShot(true);
    connect(&scroll_, &QTimer::timeout, this, &CodeVision::collect);
    connect(&timeout_, &QTimer::timeout, this, [this] {
        if (request_ && lsp_) {
            lsp_->cancelUsageCount(request_->id, request_->version.generation);
            received(request_->line, request_->version, std::nullopt);
        }
    });
    connect(lsp, &EditorLsp::sessionChanged, this, &CodeVision::reconnect);
    connect(lsp, &QObject::destroyed, this, &CodeVision::reconnect);
    connect(&ThemeManager::instance(), &ThemeManager::editorFontChanged, this, &CodeVision::reconnect);
}

CodeVision::~CodeVision() {
    cancel();
}

CodeVision::Version CodeVision::version() const {
    return {primary_->textRevision(), lsp_->documentVersion(), lsp_->sessionGeneration()};
}

void CodeVision::attach(CodeEditor* view) {
    attached_.append(view);
    view->viewport()->installEventFilter(this);
    connect(view->verticalScrollBar(), &QScrollBar::valueChanged, this, &CodeVision::schedule);
    view->addViewportPainter([this, view](QPainter& painter, const QRect& exposed) { paint(view, painter, exposed); }, false);
}

void CodeVision::setViews(const QList<QPointer<CodeEditor>>& views) {
    views_ = views;
    attached_.removeAll(nullptr);
    for (const auto& view : views_) {
        if (view && !attached_.contains(view)) {
            attach(view);
        }
    }
    schedule();
}

void CodeVision::setDefinitions(const QList<DefinitionSite>& definitions) {
    definitions_ = definitions;
    reconnect();
}

void CodeVision::clear(bool keepSpace) {
    cancel();
    counts_.clear();
    definitions_.clear();
    unhover();
    pressedLine_ = -1;
    if (!keepSpace && primary_) {
        static_cast<CodeVisionLayout*>(primary_->document()->documentLayout())->setHeaders({}, 0);
    }
    for (const auto& view : std::as_const(views_)) {
        if (view) {
            view->viewport()->update();
        }
    }
}

void CodeVision::reconnect() {
    cancel();
    counts_.clear();
    if (!primary_) {
        return;
    }
    QSet<int> lines;
    if (!views_.isEmpty() && lsp_ && lsp_->supports(QStringLiteral("referencesProvider"))) {
        for (const auto& site : std::as_const(definitions_)) {
            lines.insert(site.line);
        }
    }
    const int height = lines.isEmpty() ? 0 : QFontMetrics(labelFont(primary_)).height() + kLinkPadding;
    static_cast<CodeVisionLayout*>(primary_->document()->documentLayout())->setHeaders(lines, height);
    if (!lines.isEmpty()) {
        schedule();
    }
}

void CodeVision::schedule() {
    cancel();
    if (!views_.isEmpty() && !definitions_.isEmpty() && lsp_ && lsp_->supports(QStringLiteral("referencesProvider"))) {
        scroll_.start();
    }
}

void CodeVision::cancel() {
    scroll_.stop();
    timeout_.stop();
    if (request_ && lsp_) {
        lsp_->cancelUsageCount(request_->id, request_->version.generation);
    }
    request_.reset();
    queue_.clear();
}

QList<DefinitionSite> CodeVision::inView(CodeEditor* view) const {
    QList<DefinitionSite> visible;
    const int first = view->firstVisibleBlock().blockNumber();
    const int last = view->cursorForPosition(view->viewport()->rect().bottomLeft()).blockNumber();
    auto it = std::lower_bound(definitions_.cbegin(), definitions_.cend(), first, byLine);
    while (it != definitions_.cend() && it->line <= last && visible.size() < kVisibleLimit) {
        if (view->document()->findBlockByNumber(it->line).isVisible()) {
            visible.append(*it);
        }
        ++it;
    }
    return visible;
}

void CodeVision::collect() {
    QSet<int> queued;
    for (const auto& view : std::as_const(views_)) {
        if (view && view->isVisible()) {
            for (const auto& site : inView(view)) {
                if (!counts_.contains(site.line) && !queued.contains(site.line)) {
                    queued.insert(site.line);
                    queue_.append(site);
                }
            }
        }
    }
    requestNext();
}

void CodeVision::requestNext() {
    if (!lsp_ || queue_.isEmpty()) {
        return;
    }
    // 分割檢視共用佇列，任何時間至多一個參照請求，避免同時掃描整個專案。
    // Split views share one queue. One outstanding reference request avoids concurrent project scans.
    const auto site = queue_.takeFirst();
    const auto source = version();
    const int id = lsp_->requestUsageCount(site.position, this, [this, source, line = site.line](std::optional<int> n) {
        received(line, source, n);
    });
    if (id >= 0) {
        request_ = Request{id, site.line, source};
        timeout_.start();
    }
}

void CodeVision::received(int line, const Version& source, std::optional<int> count) {
    if (!lsp_ || !request_ || request_->line != line || source != request_->version || source != version()) {
        return;
    }
    timeout_.stop();
    request_.reset();
    counts_.insert(line, count);
    for (const auto& view : std::as_const(views_)) {
        if (view) {
            view->viewport()->update();
        }
    }
    requestNext();
}

const DefinitionSite* CodeVision::definition(int line) const {
    const auto it = std::lower_bound(definitions_.cbegin(), definitions_.cend(), line, byLine);
    return it == definitions_.cend() || it->line != line ? nullptr : &*it;
}

std::optional<int> CodeVision::count(int line) const {
    return counts_.value(line);
}

QRect CodeVision::linkRect(CodeEditor* view, int line) const {
    const auto* site = definition(line);
    const auto n = count(line);
    if (!site || !n) {
        return {};
    }
    const auto block = view->document()->findBlockByNumber(line);
    if (!block.isValid() || !block.isVisible()) {
        return {};
    }
    const auto rect = view->blockBoundingGeometry(block).translated(view->contentOffset());
    if (block.layout()->lineCount() == 0) {
        return {};
    }
    const auto row = block.layout()->lineAt(0);
    const int width = QFontMetrics(labelFont(view)).horizontalAdvance(usageText(*n)) + 2 * kLinkPadding;
    return {qRound(rect.left() + row.cursorToX(site->column)), qRound(rect.top()), width, qRound(row.position().y())};
}

void CodeVision::paint(CodeEditor* view, QPainter& painter, const QRect& exposed) const {
    if (counts_.isEmpty()) {
        return;
    }
    painter.save();
    painter.setFont(labelFont(view));
    painter.setPen(currentTheme().mutedForeground);
    for (const auto& site : inView(view)) {
        const auto link = linkRect(view, site.line);
        if (exposed.intersects(link)) {
            painter.drawText(link, Qt::AlignLeft | Qt::AlignVCenter, usageText(*count(site.line)));
        }
    }
    painter.restore();
}

int CodeVision::hit(CodeEditor* view, const QPoint& point) const {
    const int line = view->cursorForPosition(point).blockNumber();
    return linkRect(view, line).contains(point) ? line : -1;
}

void CodeVision::unhover() {
    if (hovered_) {
        hovered_->viewport()->setCursor(Qt::IBeamCursor);
        hovered_.clear();
    }
}

bool CodeVision::eventFilter(QObject* watched, QEvent* event) {
    if (event->type() == QEvent::Resize) {
        schedule();
    }
    if (counts_.isEmpty()) {
        return false;
    }
    auto* view = qobject_cast<CodeEditor*>(watched->parent());
    if (!view) {
        return false;
    }
    if (event->type() == QEvent::Leave) {
        unhover();
        pressedLine_ = -1;
    } else if (event->type() == QEvent::MouseMove) {
        if (hit(view, static_cast<QMouseEvent*>(event)->pos()) >= 0) {
            hovered_ = view;
            view->viewport()->setCursor(Qt::PointingHandCursor);
        } else {
            unhover();
        }
    } else if (event->type() == QEvent::ToolTip) {
        auto* help = static_cast<QHelpEvent*>(event);
        if (hit(view, help->pos()) >= 0) {
            QToolTip::showText(help->globalPos(), tr("Find Usages (Alt+F7)"), view);
            return true;
        }
    } else if (event->type() == QEvent::MouseButtonPress || event->type() == QEvent::MouseButtonRelease) {
        auto* mouse = static_cast<QMouseEvent*>(event);
        if (mouse->button() == Qt::LeftButton) {
            const int line = hit(view, mouse->pos());
            if (event->type() == QEvent::MouseButtonPress) {
                pressedLine_ = line;
                return line >= 0;
            }
            if (pressedLine_ >= 0) {
                if (std::exchange(pressedLine_, -1) == line) {
                    activate(view, line);
                }
                return true;
            }
        }
    }
    return false;
}

void CodeVision::activate(CodeEditor* view, int line) {
    const auto* site = definition(line);
    if (site && count(line)) {
        QTextCursor cursor(view->document());
        cursor.setPosition(site->position);
        view->setTextCursor(cursor);
        view->setFocus();
        emit findUsagesRequested(view);
    }
}

void CodeVision::addActions(QMenu& menu, CodeEditor* view, int position) {
    if (!lsp_) {
        return;
    }
    const int line = view->document()->findBlock(position).blockNumber();
    for (const auto& site : inView(view)) {
        const auto n = count(site.line);
        if (n && (site.line == line || view->document()->findBlock(site.position).blockNumber() == line)) {
            auto* action = menu.addAction(tr("Find Usages (%1)").arg(*n));
            connect(action, &QAction::triggered, view, [this, view, source = version(), header = site.line] {
                if (lsp_ && source == version()) {
                    activate(view, header);
                }
            });
            return;
        }
    }
}

}  // namespace je
