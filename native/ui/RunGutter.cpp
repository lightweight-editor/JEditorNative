#include "ui/RunGutter.h"

#include "core/Settings.h"
#include "syntax/SyntaxTree.h"
#include "ui/CodeEditor.h"
#include "ui/Theme.h"

#include <QFileInfo>
#include <QMenu>
#include <QPainter>
#include <QTimer>

namespace je {

namespace {

constexpr int kRefreshDelayMs = 400;
constexpr double kTriangleRatio = 0.55;
const QColor kRunColour(0x5f, 0xb8, 0x65);

bool isTestFileName(const QString& path) {
    const QString name = QFileInfo(path).fileName();
    return (name.startsWith(QStringLiteral("test_")) || name.endsWith(QStringLiteral("_test.py")))
           && name.endsWith(QStringLiteral(".py"));
}

// 綠色三角形；測試類別畫兩個疊在一起 / A green triangle; a test class gets two, overlapping.
void paintMarker(QPainter& painter, const QRect& cell, bool isClass) {
    const qreal size = cell.height() * kTriangleRatio;
    const qreal left = cell.left() + (cell.width() - size) / 2;
    const qreal top = cell.top() + (cell.height() - size) / 2;
    painter.setRenderHint(QPainter::Antialiasing);
    painter.setPen(Qt::NoPen);
    painter.setBrush(kRunColour);
    const auto triangle = [&painter, size, top](qreal x) {
        painter.drawPolygon(QPolygonF({QPointF(x, top), QPointF(x + size, top + size / 2), QPointF(x, top + size)}));
    };
    triangle(isClass ? left - size / 4 : left);
    if (isClass) {
        triangle(left + size / 4);
    }
}

}  // namespace

RunGutter::RunGutter(CodeEditor* editor, Hooks hooks)
    : QObject(editor), editor_(editor), hooks_(std::move(hooks)), timer_(new QTimer(this)) {
    timer_->setSingleShot(true);
    timer_->setInterval(kRefreshDelayMs);
    connect(timer_, &QTimer::timeout, this, [this] {
        const SyntaxTree* tree = editor_->syntaxTree();
        if (tree != nullptr && tree->isParsing()) {
            timer_->start();  // 舊的標記先留著，剖析做完再換 / Keep the old markers until the parser is done.
        } else {
            refreshNow();
        }
    });
    connect(editor_->document(), &QTextDocument::contentsChanged, timer_, qOverload<>(&QTimer::start));
    editor_->addGutterPainter([this](QPainter& painter, int line, const QRect& row) {
        const auto it = byLine_.constFind(line);
        if (!enabled_ || it == byLine_.cend()) {
            return;
        }
        const QRect cell(editor_->runColumnLeft(), row.top(), editor_->runColumnWidth(), editor_->fontMetrics().height());
        paintMarker(painter, cell, markers_[it.value()].kind == RunMarker::Kind::TestClass);
    });
    editor_->setRunColumnClickHandler([this](int line, const QPoint& globalPos) { return onClick(line, globalPos); });
    setEnabled(true);
}

void RunGutter::setEnabled(bool enabled) {
    enabled_ = enabled;
    editor_->setRunColumnWidth(enabled_ ? editor_->fontMetrics().height() : 0);
    refreshNow();
}

void RunGutter::refreshNow() {
    markers_.clear();
    byLine_.clear();
    const SyntaxTree* tree = editor_->syntaxTree();
    if (enabled_ && tree != nullptr && tree->tree() != nullptr && editor_->languageId() == "python") {
        markers_ = pythonRunMarkers(tree->tree(), editor_->currentText(), isTestFileName(editor_->filePath()));
    }
    for (qsizetype i = 0; i < markers_.size(); ++i) {
        byLine_.insert(markers_[i].line, static_cast<int>(i));
    }
    editor_->gutter()->update();
}

RunConfig RunGutter::configFor(const RunMarker& marker) const {
    RunConfig config;
    const QString path = editor_->filePath();
    if (marker.kind == RunMarker::Kind::Main) {
        config.name = QFileInfo(path).completeBaseName();
        config.kind = RunConfig::Kind::Script;
        config.target = path;
        return config;
    }
    // 測試用 pytest 的節點 id：檔案::類別::函式（pytest 也能跑 unittest 的 TestCase，內建的 unittest 執行器也接受）。
    // 設定裡選了 unittest 為預設執行器時照著用；自動偵測維持 pytest。
    // Tests use pytest node ids, file::Class::function (pytest runs unittest TestCases too, and the
    // built-in unittest runner accepts them). Settings' default runner unittest is honoured; autodetect keeps pytest.
    const QString runner = openSettings()
                               ->value(settings_keys::kDefaultTestRunner, QString::fromLatin1(settings_defaults::kTestRunner))
                               .toString();
    const bool unittest = runner == runKindName(RunConfig::Kind::Unittest);
    config.kind = unittest ? RunConfig::Kind::Unittest : RunConfig::Kind::Pytest;
    config.name = QStringLiteral("%1: %2").arg(runKindName(config.kind), marker.nodePath);
    config.target = path + QStringLiteral("::") + marker.nodePath;
    return config;
}

bool RunGutter::onClick(int line, const QPoint& globalPos) {
    const auto it = byLine_.constFind(line);
    if (!enabled_ || it == byLine_.cend() || !hooks_.run) {
        return false;
    }
    const RunConfig config = configFor(markers_[it.value()]);
    QMenu menu(editor_);
    menu.addAction(tr("Run '%1'").arg(config.name), this, [this, config] { hooks_.run(config, false); });
    menu.addAction(tr("Debug '%1'").arg(config.name), this, [this, config] { hooks_.run(config, true); });
    if (hooks_.runWithCoverage) {
        menu.addAction(tr("Run '%1' with Coverage").arg(config.name), this, [this, config] { hooks_.runWithCoverage(config); });
    }
    menu.exec(globalPos);
    return true;
}

}  // namespace je
