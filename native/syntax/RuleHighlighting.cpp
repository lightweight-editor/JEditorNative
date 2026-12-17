#include "syntax/RuleHighlighter.h"

#include "core/BackgroundTasks.h"
#include "core/LanguageRegistry.h"
#include "core/PluginFiles.h"
#include "syntax/DocumentMirror.h"
#include "syntax/TextMate.h"

#include <QCryptographicHash>
#include <QDeadlineTimer>
#include <QElapsedTimer>
#include <QFutureWatcher>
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
using Program = std::variant<TextMate, Native>;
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
    std::shared_ptr<ProgramCache> cache = sharedCache();
};

struct Scan {
    SharedProgram program;
    LexicalStyles styles;
};

QThreadPool* syntaxWorkers() {
    struct SyntaxPool final : QThreadPool {
        SyntaxPool() {
            setMaxThreadCount(2);
            setThreadPriority(QThread::LowPriority);
        }
    };
    static SyntaxPool pool;
    return &pool;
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
    SharedProgram result;
    if (!bytes.isEmpty()) {
        if (auto grammar = TextMateGrammar::compile(bytes, nullptr, &token)) {
            result = std::make_shared<Program>(std::move(grammar));
        }
    }
    if (!result && !source.rules.isEmpty() && !token.load()) {
        result = std::make_shared<Program>(HighlightRules::compile(source.rules, nullptr));
    }
    programs.insert(digest, result);
    return result;
}

LexicalStyles colourRules(const HighlightRules& rules, const QString& text, const std::atomic_bool& token) {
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
    if (const auto* grammar = std::get_if<TextMate>(program.get())) {
        return {program, (*grammar)->highlight(text, token)};
    }
    return {program, colourRules(*std::get<Native>(*program), text, token)};
}

}  // namespace

struct RuleHighlighter::State {
    State(DocumentMirror* snapshot, const LanguageDefinition& language)
        : mirror(snapshot), source{language.textMate, language.highlight} {
        debounce.setSingleShot(true);
        paint.setSingleShot(true);
    }

    DocumentMirror* mirror;
    Source source;
    QTimer debounce;
    QTimer paint;
    std::shared_ptr<std::atomic_bool> active;
    Scan result;
    int revision = -1;
    int nextBlock = 0;
};

RuleHighlighter::RuleHighlighter(QTextDocument* document, DocumentMirror* mirror, const LanguageDefinition& language,
                                 const TokenFormats& formats)
    : QSyntaxHighlighter(document), state_(std::make_unique<State>(mirror, language)), formats_(formats) {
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
            state_->nextBlock = 0;
            state_->paint.start(0);
        }
    });
    watcher->setFuture(QtConcurrent::run(syntaxWorkers(), [program = state_->result.program, source = state_->source,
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
