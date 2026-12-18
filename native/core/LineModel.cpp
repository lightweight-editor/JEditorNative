#include "core/LineModel.h"

#include <QFile>
#include <QRegularExpression>
#include <QSet>

#include <algorithm>

namespace je {

namespace {

constexpr char kEndOfLine[] = "\n";
constexpr int kMinCount = 2;
constexpr double kMinShare = 0.4;
constexpr qint64 kMaxFileBytes = 512 * 1024;
constexpr qint64 kMaxTotalBytes = 16 * 1024 * 1024;
constexpr int kContextLines = 3;

bool word(const QString& token) {
    return !token.isEmpty() && (token.front().isLetterOrNumber() || token.front() == u'_' || token.front() == u'"' || token.front() == u'\'');
}

}  // namespace

QStringList LineModel::tokenize(const QString& line) {
    static const QRegularExpression pattern(QStringLiteral(
        R"re([A-Za-z_][A-Za-z0-9_]*|\d+(?:\.\d+)?|"[^"\n]*"|'[^'\n]*'|==|!=|<=|>=|->|\*\*|//|\+=|-=|\*=|/=|[-+*/%=<>()\[\]{}:,.@])re"));
    QStringList tokens;
    const qsizetype comment = line.indexOf(u'#');
    const QString code = comment >= 0 && !line.left(comment).contains(u'"') && !line.left(comment).contains(u'\'') ? line.left(comment) : line;
    for (auto it = pattern.globalMatch(code); it.hasNext();) {
        tokens.append(it.next().captured());
    }
    return tokens;
}

namespace {

bool keyword(const QString& token) {
    static const QSet<QString> words{"if", "elif", "while", "for", "in", "not", "and", "or", "return", "yield", "else", "assert", "del",
                                     "import", "from", "with", "as", "is", "lambda", "await", "raise", "print"};
    return words.contains(token) && token != QLatin1String("print");
}

// 詞元之間要不要空白：括號外的 = 與運算子前後加，關鍵字參數 f(x=1) 與一元運算子不加
// Whether two tokens need a space: around = and operators outside brackets, not for keyword arguments f(x=1) or
// unary operators.
bool spaceBetween(const QString& previous, const QString& token, int depth, bool unary) {
    static const QSet<QString> tightBefore{")", "]", "}", ",", ":", "."};
    static const QSet<QString> tightAfter{"(", "[", "{", ".", "@"};
    static const QSet<QString> spaced{"=", "==", "!=", "<=", ">=", "<", ">", "+", "-", "*", "/", "//", "%", "**", "->", "+=", "-=", "*=", "/="};
    if (previous.isEmpty() || tightAfter.contains(previous) || unary) {
        return false;
    }
    if (token == QLatin1String("(") || token == QLatin1String("[")) {
        const bool callee = (word(previous) && !keyword(previous)) || previous == QLatin1String(")") || previous == QLatin1String("]");
        return !callee;
    }
    if (tightBefore.contains(token)) {
        return false;
    }
    if (token == QLatin1String("=") || previous == QLatin1String("=")) {
        return depth == 0;
    }
    return true;
}

}  // namespace

QString LineModel::join(const QStringList& tokens, int depth) {
    static const QSet<QString> unaryOperators{"-", "*", "**"};
    QString text;
    QString previous;
    bool unary = false;
    for (const QString& token : tokens) {
        text += (spaceBetween(previous, token, depth, unary) ? QStringLiteral(" ") : QString()) + token;
        const bool closing = previous == QLatin1String(")") || previous == QLatin1String("]") || previous == QLatin1String("}");
        unary = unaryOperators.contains(token) && (previous.isEmpty() || keyword(previous) || (!word(previous) && !closing));
        depth += (token == QLatin1String("(") || token == QLatin1String("[") || token == QLatin1String("{")) ? 1
                 : (token == QLatin1String(")") || token == QLatin1String("]") || token == QLatin1String("}")) ? -1
                                                                                                              : 0;
        previous = token;
    }
    return text;
}

quint32 LineModel::idOf(const QString& token) {
    if (const auto it = ids_.constFind(token); it != ids_.cend()) {
        return *it;
    }
    if (vocabulary_.size() >= kMaxVocabulary) {
        return 0;
    }
    const auto id = static_cast<quint32>(vocabulary_.size());
    ids_.insert(token, id);
    vocabulary_.append(token);
    return id;
}

quint32 LineModel::findId(const QString& token) const {
    return ids_.value(token, 0);
}

quint64 LineModel::contextKey(const quint32* ids, int order) {
    constexpr quint64 kOffset = 1469598103934665603ULL;
    constexpr quint64 kPrime = 1099511628211ULL;
    quint64 hash = kOffset ^ static_cast<quint64>(order);
    for (int i = 0; i < order; ++i) {
        hash = (hash ^ ids[i]) * kPrime;
    }
    return hash;
}

// Misra–Gries：出現比例超過 1/(格數+1) 的詞元一定留得住 / Misra–Gries: any token above a 1/(slots+1) share is kept.
void LineModel::count(quint64 context, quint32 token) {
    auto it = next_.find(context);
    if (it == next_.end()) {
        if (next_.size() >= kMaxContexts) {
            return;
        }
        it = next_.insert(context, Next{});
    }
    Next& next = *it;
    ++next.total;
    for (int i = 0; i < kSlots; ++i) {
        if (next.counts[i] > 0 && next.ids[i] == token) {
            next.counts[i] = static_cast<quint16>(std::min<int>(next.counts[i] + 1, 0xFFFF));
            return;
        }
    }
    for (int i = 0; i < kSlots; ++i) {
        if (next.counts[i] == 0) {
            next.ids[i] = token;
            next.counts[i] = 1;
            return;
        }
    }
    for (auto& value : next.counts) {
        --value;
    }
}

void LineModel::learn(const QString& source) {
    QList<quint32> stream;
    const quint32 endOfLine = idOf(QLatin1String(kEndOfLine));
    for (const QString& line : source.split(u'\n')) {
        const QStringList tokens = tokenize(line);
        for (const QString& token : tokens) {
            stream.append(idOf(token));
        }
        if (!tokens.isEmpty()) {
            stream.append(endOfLine);
        }
    }
    for (qsizetype i = 1; i < stream.size(); ++i) {
        for (int order = 1; order <= kOrder && order <= i; ++order) {
            count(contextKey(stream.constData() + i - order, order), stream.at(i));
        }
    }
}

// 由長到短退回：用最長、而且看過夠多次的前文，最常見的下一個詞元要占夠大的比例；有兩個以上的前文時不退回只看一個
// Back off from long to short: use the longest context seen often enough, and require the top next token to hold
// a large enough share. With two or more tokens of context, never back off to a single one.
quint32 LineModel::predict(const QList<quint32>& context) const {
    const int shortest = context.size() >= 2 ? 2 : 1;
    for (int order = std::min<int>(kOrder, static_cast<int>(context.size())); order >= shortest; --order) {
        const auto it = next_.constFind(contextKey(context.constData() + context.size() - order, order));
        if (it == next_.cend() || it->total < kMinCount) {
            continue;
        }
        const auto best = std::max_element(it->counts.cbegin(), it->counts.cend()) - it->counts.cbegin();
        return static_cast<double>(it->counts[best]) / it->total >= kMinShare ? it->ids[best] : 0;
    }
    return 0;
}

QString LineModel::complete(const QString& textBeforeCaret) const {
    const QStringList lines = textBeforeCaret.split(u'\n');
    QList<quint32> context;
    for (qsizetype i = std::max<qsizetype>(0, lines.size() - kContextLines); i < lines.size(); ++i) {
        const QStringList tokens = tokenize(lines.at(i));
        for (const QString& token : tokens) {
            context.append(findId(token));
        }
        if (i + 1 < lines.size() && !tokens.isEmpty()) {
            context.append(findId(QLatin1String(kEndOfLine)));
        }
    }
    const quint32 endOfLine = findId(QLatin1String(kEndOfLine));
    QStringList added;
    while (added.size() < kMaxTokens) {
        const quint32 token = predict(context);
        if (token == 0 || token == endOfLine) {
            break;
        }
        added.append(vocabulary_.at(token));
        context.append(token);
    }
    if (added.isEmpty()) {
        return {};
    }
    // 依目前這行已有的詞元決定括號深度與第一個詞元前要不要空白 / The current line's tokens decide the bracket depth and
    // whether the first new token needs a space.
    const QStringList current = tokenize(lines.last());
    const QString full = join(current + added);
    const QString existing = join(current);
    QString suffix = full.startsWith(existing) ? full.mid(existing.size()) : join(added);
    if (lines.last().endsWith(u' ') && suffix.startsWith(u' ')) {
        suffix.remove(0, 1);
    }
    return suffix;
}

LineModel LineModel::train(const QStringList& files, const std::atomic_bool& cancel) {
    LineModel model;
    qint64 total = 0;
    for (const QString& path : files) {
        if (cancel.load() || total > kMaxTotalBytes) {
            break;
        }
        QFile file(path);
        if (file.size() > kMaxFileBytes || !file.open(QIODevice::ReadOnly)) {
            continue;
        }
        const QByteArray bytes = file.readAll();
        total += bytes.size();
        model.learn(QString::fromUtf8(bytes));
    }
    return model;
}

}  // namespace je
