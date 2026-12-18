#include "syntax/RuleHighlighter.h"

#include "core/BackgroundTasks.h"
#include "core/LanguageRegistry.h"
#include "core/PluginFiles.h"
#include "syntax/DocumentMirror.h"
#include "syntax/PluginSyntax.h"
#include "syntax/SyntaxTree.h"
#include "syntax/TextMate.h"

#include <QApplicationStatic>
#include <QCryptographicHash>
#include <QDateTime>
#include <QDeadlineTimer>
#include <QElapsedTimer>
#include <QFileInfo>
#include <QFutureWatcher>
#include <QPointer>
#include <QJsonDocument>
#include <QMutex>
#include <QTextBlock>
#include <QTextDocument>
#include <QThreadPool>
#include <QTimer>
#include <QtConcurrentRun>

#include <algorithm>
#include <variant>

namespace je {
namespace {

constexpr int kDelayMs = 65;
constexpr int kReportDelayMs = 300;
constexpr int kPaintMs = 4;
constexpr int kPaintBlocks = 192;

using TextMate = std::shared_ptr<const TextMateGrammar>;
using Native = std::shared_ptr<const HighlightRules>;
using TreeSitter = std::shared_ptr<const PluginSyntax>;
using Program = std::variant<TextMate, Native, TreeSitter>;
using SharedProgram = std::shared_ptr<const Program>;

struct ProgramCache {
    QMutex mutex;
    QHash<QByteArray, std::weak_ptr<const Program>> programs;
};

std::shared_ptr<ProgramCache> sharedCache() {
    static const auto cache = std::make_shared<ProgramCache>();
    return cache;
}

struct Source {
    TextMateGrammarSpec grammar;
    QJsonObject rules;
    std::optional<PluginSyntaxSource> plugin = {};
    std::shared_ptr<ProgramCache> cache = sharedCache();
};

struct Scan {
    SharedProgram program;
    LexicalStyles styles;
    std::shared_ptr<const TSTree> tree = {};
};

namespace {

// 隨 QApplication 一起銷毀，不是在行程結束時：那時工作執行緒已被系統終止，解構會永遠等下去。
// Destroyed with QApplication rather than at process exit, when Windows has already ended the worker
// threads and the destructor would wait for them forever.
struct SyntaxPool final : QThreadPool {
    SyntaxPool() {
        setMaxThreadCount(2);
        setThreadPriority(QThread::LowPriority);
    }
};

Q_APPLICATION_STATIC(SyntaxPool, syntaxWorkersInstance)

}  // namespace

QThreadPool* syntaxWorkers() {
    return syntaxWorkersInstance();
}

void addPluginKey(QCryptographicHash& hash, const PluginSyntaxSource& plugin) {
    const auto& grammar = plugin.grammar;
    const auto bytes = QJsonArray{plugin.pluginId, plugin.languageId, grammar.library, grammar.symbol, grammar.highlights,
                                  QFileInfo(grammar.highlights).lastModified().toMSecsSinceEpoch()};
    hash.addData(QJsonDocument(bytes).toJson(QJsonDocument::Compact));
}

SharedProgram compile(const Source& source, const std::atomic_bool& token) {
    QByteArray bytes;
    if (!source.grammar.file.isEmpty()) {
        const auto path = pluginChild(source.grammar.root, source.grammar.file);
        bytes = readPluginFile(path, kMaxTextMateBytes, nullptr);
    }
    if (token.load()) {
        return {};
    }
    QCryptographicHash hash(QCryptographicHash::Sha256);
    if (source.plugin) {
        addPluginKey(hash, *source.plugin);
    }
    hash.addData(bytes);
    hash.addData(QJsonDocument(source.rules).toJson(QJsonDocument::Compact));
    const auto digest = hash.result();

    // 分頁共享編譯結果，最後一個分頁關閉時釋放。檔案更新後雜湊會改變。
    // Tabs share compiled programs until the last tab closes. Updated files get a different digest.
    QMutexLocker guard(&source.cache->mutex);
    auto& programs = source.cache->programs;
    if (auto found = programs.value(digest).lock()) {
        return found;
    }
    if (token.load()) {
        return {};
    }
    programs.removeIf([](auto it) { return it.value().expired(); });
    guard.unlock();
    SharedProgram result;
    if (source.plugin) {
        if (auto grammar = PluginSyntax::load(*source.plugin, token)) {
            result = std::make_shared<Program>(std::move(grammar));
        }
    }
    if (!result && !bytes.isEmpty()) {
        if (auto grammar = TextMateGrammar::compile(bytes, nullptr, &token)) {
            result = std::make_shared<Program>(std::move(grammar));
        }
    }
    if (token.load()) {
        return {};
    }
    if (!result) {
        // 失敗時保留空規則，避免使用者每次輸入都再次呼叫錯誤的外掛入口。
        // Cache even an empty fallback so edits do not repeatedly invoke a failing native plugin.
        result = std::make_shared<Program>(HighlightRules::compile(source.rules, nullptr));
    }
    guard.relock();
    if (auto found = programs.value(digest).lock()) {
        return found;
    }
    programs.insert(digest, result);
    return result;
}

LexicalStyles colourRules(const HighlightRules& rules, const QString& text, const std::atomic_bool& token) {
    if (rules.isEmpty()) {
        return {};
    }
    const QDeadlineTimer deadline(kMaxLexicalMs);
    const auto stopped = [&] { return token.load() || deadline.hasExpired(); };
    LexicalStyles styles(text.size(), TokenStyle::None);
    int previous = -1;
    qsizetype offset = 0;
    while (offset < text.size() && !stopped()) {
        const auto newline = text.indexOf(u'\n', offset);
        const auto stop = newline < 0 ? text.size() : newline;
        if (stop - offset <= kMaxLexicalLine) {
            const auto paint = [&](int start, int length, TokenStyle style) {
                if (start >= 0 && length > 0 && offset + start + length <= stop) {
                    std::fill_n(styles.begin() + offset + start, length, style);
                }
            };
            previous = rules.highlightLine(text.mid(offset, stop - offset), previous, paint, stopped);
        }
        offset = stop + 1;
    }
    return styles;
}

Scan colour(SharedProgram program, const Source& source, const QString& text, const std::atomic_bool& token) {
    if (token.load() || text.size() > kMaxLexicalUnits) {
        return {std::move(program), {}};
    }
    if (!program) {
        program = compile(source, token);
    }
    if (!program || token.load()) {
        return {};
    }
    if (const auto* plugin = std::get_if<TreeSitter>(program.get())) {
        auto snapshot = (*plugin)->scan(text, token);
        return {program, std::move(snapshot.styles), std::move(snapshot.tree)};
    }
    if (const auto* grammar = std::get_if<TextMate>(program.get())) {
        return {program, (*grammar)->highlight(text, token)};
    }
    return {program, colourRules(*std::get<Native>(*program), text, token)};
}

}  // namespace

struct RuleHighlighter::State {
    State(DocumentMirror* snapshot, const LanguageDefinition& language, SyntaxTree* tree)
        : mirror(snapshot), pluginTree(tree), source{language.textMate, language.highlight} {
        if (tree) {
            const auto* plugin = PluginRegistry::instance().plugin(language.pluginId);
            if (plugin && !plugin->builtIn) {
                source.plugin = PluginSyntaxSource{plugin->id, plugin->directory, language.id, language.treeSitter};
            }
        }
        debounce.setSingleShot(true);
        paint.setSingleShot(true);
    }

    DocumentMirror* mirror;
    QPointer<SyntaxTree> pluginTree;
    Source source;
    QTimer debounce;
    QTimer paint;
    std::shared_ptr<std::atomic_bool> active;
    Scan result;
    int revision = -1;
    int nextBlock = 0;
};

RuleHighlighter::RuleHighlighter(QTextDocument* document, DocumentMirror* mirror, const LanguageDefinition& language,
                                 const TokenFormats& formats, SyntaxTree* pluginTree)
    : QSyntaxHighlighter(document), state_(std::make_unique<State>(mirror, language, pluginTree)), formats_(formats) {
    connect(mirror, &DocumentMirror::changed, this, &RuleHighlighter::edited);
    connect(mirror, &DocumentMirror::reset, this, &RuleHighlighter::edited);
    connect(&state_->debounce, &QTimer::timeout, this, &RuleHighlighter::scan);
    connect(&state_->paint, &QTimer::timeout, this, &RuleHighlighter::paintBatch);
    state_->debounce.start(0);
}

RuleHighlighter::~RuleHighlighter() {
    if (state_->active) {
        state_->active->store(true);
    }
}

void RuleHighlighter::edited() {
    if (state_->active) {
        state_->active->store(true);
    }
    state_->paint.stop();
    state_->debounce.start(kDelayMs);
}

void RuleHighlighter::scan() {
    if (state_->active) {
        return;
    }
    const auto token = std::make_shared<std::atomic_bool>(false);
    state_->active = token;
    const auto revision = state_->mirror->revision();
    auto* watcher = new QFutureWatcher<Scan>(this);
    QTimer::singleShot(kReportDelayMs, watcher, [watcher, token] {
        if (!watcher->isFinished() && !token->load()) {
            BackgroundTasks::instance().start(watcher, tr("Highlighting syntax…"), [token] { token->store(true); });
        }
    });
    connect(watcher, &QFutureWatcherBase::finished, this, [this, watcher, token, revision] {
        watcher->deleteLater();
        state_->active.reset();
        if (revision != state_->mirror->revision()) {
            if (!state_->debounce.isActive()) {
                state_->debounce.start(0);
            }
            return;
        }
        if (!token->load()) {
            state_->result = watcher->future().takeResult();
            state_->revision = revision;
            if (state_->pluginTree) {
                state_->pluginTree->publish(std::move(state_->result.tree), revision);
            }
            state_->nextBlock = 0;
            state_->paint.start(0);
        }
    });
    // 首次載入 DLL 與安裝、移除互斥。後續重新剖析走一般語法工作佇列。
    // Serialize first DLL access with plugin installation. Subsequent parses use the syntax workers.
    auto* pool = state_->source.plugin && !state_->result.program ? pluginFilePool() : syntaxWorkers();
    watcher->setFuture(QtConcurrent::run(pool, [program = state_->result.program, source = state_->source,
                                               text = state_->mirror->text(), token] {
        return colour(program, source, text, *token);
    }));
}

void RuleHighlighter::setFormats(const TokenFormats& formats) {
    formats_ = formats;
    state_->nextBlock = 0;
    state_->paint.start(0);
}

void RuleHighlighter::paintBatch() {
    if (state_->revision != state_->mirror->revision() || !document()) {
        return;
    }
    QElapsedTimer clock;
    clock.start();
    int remaining = kPaintBlocks;
    auto block = document()->findBlockByNumber(state_->nextBlock);
    while (block.isValid() && remaining-- > 0 && clock.elapsed() < kPaintMs) {
        rehighlightBlock(block);
        block = block.next();
        ++state_->nextBlock;
    }
    if (block.isValid()) {
        state_->paint.start(0);
    }
}

void RuleHighlighter::highlightBlock(const QString& text) {
    const auto& styles = state_->result.styles;
    const auto offset = currentBlock().position();
    if (state_->revision != state_->mirror->revision() || offset < 0 || offset + text.size() > styles.size()) {
        return;
    }
    for (int start = 0; start < text.size();) {
        const auto style = styles.at(offset + start);
        int end = start + 1;
        while (end < text.size() && styles.at(offset + end) == style) {
            ++end;
        }
        if (style != TokenStyle::None) {
            setFormat(start, end - start, formats_[static_cast<std::size_t>(style)]);
        }
        start = end;
    }
}

}  // namespace je
