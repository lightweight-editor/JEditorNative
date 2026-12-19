// 需求的解析與比對：PEP 508 需求、PEP 440 版本條件與環境標記。
// Parsing and checking requirements: PEP 508 requirements, PEP 440 version clauses and environment markers.

#include "core/Requirements.h"

#include "core/PythonPackages.h"

#include <QDir>
#include <QFileInfo>
#include <QRegularExpression>

#include <algorithm>
#include <utility>

namespace je {

namespace {

constexpr int kMinimumCompatibleParts = 2;

const QRegularExpression& namePattern() {
    // 名稱、可有可無的 [extras]；後面是版本條件、@ 網址或標記 / The name and optional [extras]; the version
    // clauses, an @ URL or the marker follow.
    static thread_local const QRegularExpression pattern(
        QStringLiteral(R"re(^\s*([A-Za-z0-9](?:[A-Za-z0-9._-]*[A-Za-z0-9])?)\s*(?:\[([^\]]*)\])?\s*)re"));
    return pattern;
}

QStringList splitExtras(const QString& text) {
    QStringList extras;
    for (const QString& part : text.split(u',', Qt::SkipEmptyParts)) {
        if (!part.trimmed().isEmpty()) {
            extras.append(part.trimmed());
        }
    }
    return extras;
}

std::optional<Requirement> withDirectReference(Requirement requirement, const QString& rest) {
    // PEP 508：網址後面要先有空白才能接「;」標記 / PEP 508: the URL needs whitespace before a ';' marker.
    static thread_local const QRegularExpression markerStart(QStringLiteral(R"re(\s;)re"));
    const QRegularExpressionMatch match = markerStart.match(rest);
    const qsizetype end = match.hasMatch() ? match.capturedStart() : rest.size();
    requirement.url = rest.left(end).trimmed();
    if (match.hasMatch()) {
        requirement.marker = rest.mid(match.capturedEnd()).trimmed();
    }
    if (requirement.url.isEmpty() || requirement.url.contains(u' ')) {
        return std::nullopt;
    }
    return requirement;
}

struct Release {
    bool valid = false;
    qint64 epoch = 0;
    QList<qint64> parts;
};

Release releaseOf(const QString& version) {
    static thread_local const QRegularExpression pattern(QStringLiteral(R"re(^\s*v?(?:(\d+)!)?(\d+(?:\.\d+)*))re"),
                                                         QRegularExpression::CaseInsensitiveOption);
    Release release;
    const QRegularExpressionMatch match = pattern.match(version);
    if (!match.hasMatch()) {
        return release;
    }
    release.valid = true;
    release.epoch = match.captured(1).toLongLong();
    for (const QString& part : match.captured(2).split(u'.')) {
        release.parts.append(part.toLongLong());
    }
    return release;
}

QString withoutLocal(const QString& version) {
    const qsizetype plus = version.indexOf(u'+');
    return plus < 0 ? version.trimmed() : version.left(plus).trimmed();
}

/// 發行段的前綴是否相同（較短的一方補 0）/ Whether the release starts with the prefix, padding the shorter with zeros.
bool prefixMatches(const QString& version, const QString& prefix) {
    const Release candidate = releaseOf(version);
    const Release wanted = releaseOf(prefix);
    if (!candidate.valid || !wanted.valid || candidate.epoch != wanted.epoch) {
        return false;
    }
    for (qsizetype i = 0; i < wanted.parts.size(); ++i) {
        if (candidate.parts.value(i) != wanted.parts.at(i)) {
            return false;
        }
    }
    return true;
}

bool sameRelease(const QString& left, const QString& right) {
    const Release a = releaseOf(left);
    const Release b = releaseOf(right);
    const qsizetype length = std::max(a.parts.size(), b.parts.size());
    for (qsizetype i = 0; i < length; ++i) {
        if (a.parts.value(i) != b.parts.value(i)) {
            return false;
        }
    }
    return a.epoch == b.epoch;
}

bool isPostRelease(const QString& version) {
    static thread_local const QRegularExpression post(QStringLiteral(R"re((?:post|rev|r)\d*$|-\d+$|\.post)re"),
                                                      QRegularExpression::CaseInsensitiveOption);
    return post.match(withoutLocal(version)).hasMatch();
}

bool compatibleSatisfied(const QString& candidate, const QString& target) {
    const Release release = releaseOf(target);
    if (release.parts.size() < kMinimumCompatibleParts) {
        return false;
    }
    QStringList prefix;
    for (qsizetype i = 0; i + 1 < release.parts.size(); ++i) {
        prefix.append(QString::number(release.parts.at(i)));
    }
    const QString epoch = release.epoch != 0 ? QString::number(release.epoch) + u'!' : QString();
    return comparePythonVersions(candidate, target) >= 0 && prefixMatches(candidate, epoch + prefix.join(u'.'));
}

bool orderedSatisfied(const QString& op, const QString& candidate, const QString& target) {
    const int order = comparePythonVersions(candidate, target);
    if (op == QLatin1String("==")) {
        return order == 0;
    }
    if (op == QLatin1String("!=")) {
        return order != 0;
    }
    if (op == QLatin1String(">=")) {
        return order >= 0;
    }
    if (op == QLatin1String("<=")) {
        return order <= 0;
    }
    // PEP 440：>V 不含 V 的 post 版，<V 不含 V 的預覽版 / PEP 440: >V excludes V's post-releases, <V its pre-releases.
    if (op == QLatin1String(">")) {
        return order > 0 && !(isPostRelease(candidate) && !isPostRelease(target) && sameRelease(candidate, target));
    }
    if (op == QLatin1String("<")) {
        return order < 0
               && !(isPreReleaseVersion(candidate) && !isPreReleaseVersion(target) && sameRelease(candidate, target));
    }
    return op == QLatin1String("~=") && compatibleSatisfied(candidate, target);
}

bool clauseSatisfied(const QString& version, const VersionClause& clause) {
    const QString target = clause.version.trimmed();
    if (clause.op == QLatin1String("===")) {
        return version.trimmed().compare(target, Qt::CaseInsensitive) == 0;
    }
    // 無法解析的已安裝版本（舊式版本號）不報錯，免得誤報 / An installed version that cannot be parsed (a legacy
    // version) is never reported, to avoid false warnings.
    if (!releaseOf(version).valid) {
        return true;
    }
    const QString candidate = target.contains(u'+') ? version.trimmed() : withoutLocal(version);
    if (target.endsWith(QLatin1String(".*"))) {
        const bool matches = prefixMatches(candidate, target.chopped(2));
        return clause.op == QLatin1String("==") ? matches : (clause.op == QLatin1String("!=") && !matches);
    }
    return orderedSatisfied(clause.op, candidate, target);
}

// ---- 環境標記 / Environment markers ----

struct MarkerToken {
    enum class Kind { Name, String, Op, Open, Close, And, Or };
    Kind kind;
    QString text;
};

std::optional<MarkerToken> wordToken(const QString& word, const QString& rest) {
    if (word == QLatin1String("and")) {
        return MarkerToken{MarkerToken::Kind::And, word};
    }
    if (word == QLatin1String("or")) {
        return MarkerToken{MarkerToken::Kind::Or, word};
    }
    if (word == QLatin1String("in")) {
        return MarkerToken{MarkerToken::Kind::Op, word};
    }
    if (word == QLatin1String("not")) {
        static thread_local const QRegularExpression in(QStringLiteral(R"re(^\s+in\b)re"));
        return in.match(rest).hasMatch() ? std::optional(MarkerToken{MarkerToken::Kind::Op, QStringLiteral("not in")})
                                         : std::nullopt;
    }
    // 舊式的點號名稱（os.name、sys.platform）/ Legacy dotted names (os.name, sys.platform).
    return MarkerToken{MarkerToken::Kind::Name, QString(word).replace(u'.', u'_')};
}

std::optional<QList<MarkerToken>> tokenizeMarker(const QString& text) {
    static thread_local const QRegularExpression token(
        QStringLiteral(R"re(\G\s*(?:(\()|(\))|'([^']*)'|"([^"]*)"|(===|==|!=|<=|>=|~=|<|>)|([A-Za-z_][A-Za-z0-9_.]*)))re"));
    static thread_local const QRegularExpression notIn(QStringLiteral(R"re(\G\s+in\b)re"));
    QList<MarkerToken> tokens;
    qsizetype position = 0;
    while (!text.mid(position).trimmed().isEmpty()) {
        const QRegularExpressionMatch match = token.match(text, position);
        if (!match.hasMatch()) {
            return std::nullopt;
        }
        position = match.capturedEnd();
        if (match.hasCaptured(1) || match.hasCaptured(2)) {
            tokens.append({match.hasCaptured(1) ? MarkerToken::Kind::Open : MarkerToken::Kind::Close, {}});
        } else if (match.hasCaptured(3) || match.hasCaptured(4)) {
            tokens.append({MarkerToken::Kind::String, match.hasCaptured(3) ? match.captured(3) : match.captured(4)});
        } else if (match.hasCaptured(5)) {
            tokens.append({MarkerToken::Kind::Op, match.captured(5)});
        } else {
            const auto word = wordToken(match.captured(6), text.mid(position));
            if (!word) {
                return std::nullopt;
            }
            if (word->text == QLatin1String("not in")) {
                position = notIn.match(text, position).capturedEnd();
            }
            tokens.append(*word);
        }
    }
    return tokens;
}

/// 遞迴下降：or 由 and 組成，and 由比較或括號組成；未知的變數視為符合。
/// Recursive descent: an or of ands of comparisons or parentheses; an unknown variable counts as satisfied.
class MarkerParser {
public:
    MarkerParser(QList<MarkerToken> tokens, const MarkerEnvironment& environment)
        : tokens_(std::move(tokens)), environment_(&environment) {}

    std::optional<bool> parse() {
        const auto result = parseOr();
        return result && position_ == tokens_.size() ? result : std::nullopt;
    }

private:
    bool at(MarkerToken::Kind kind) const { return position_ < tokens_.size() && tokens_.at(position_).kind == kind; }

    std::optional<bool> parseOr() {
        auto result = parseAnd();
        while (result && at(MarkerToken::Kind::Or)) {
            ++position_;
            const auto right = parseAnd();
            result = right ? std::optional(*result || *right) : std::nullopt;
        }
        return result;
    }

    std::optional<bool> parseAnd() {
        auto result = parseAtom();
        while (result && at(MarkerToken::Kind::And)) {
            ++position_;
            const auto right = parseAtom();
            result = right ? std::optional(*result && *right) : std::nullopt;
        }
        return result;
    }

    std::optional<bool> parseAtom() {
        if (at(MarkerToken::Kind::Open)) {
            ++position_;
            const auto inner = parseOr();
            if (!inner || !at(MarkerToken::Kind::Close)) {
                return std::nullopt;
            }
            ++position_;
            return inner;
        }
        const auto left = operand();
        if (!left || !at(MarkerToken::Kind::Op)) {
            return std::nullopt;
        }
        const QString op = tokens_.at(position_++).text;
        const auto right = operand();
        if (!right) {
            return std::nullopt;
        }
        return !left->second || !right->second || compare(left->first, op, right->first);
    }

    /// 值與它是否已知 / The value and whether it is known.
    std::optional<std::pair<QString, bool>> operand() {
        if (at(MarkerToken::Kind::String)) {
            return std::pair{tokens_.at(position_++).text, true};
        }
        if (at(MarkerToken::Kind::Name)) {
            const QString name = tokens_.at(position_++).text;
            return std::pair{environment_->value(name), environment_->contains(name)};
        }
        return std::nullopt;
    }

    static bool compare(const QString& left, const QString& op, const QString& right) {
        if (op == QLatin1String("in")) {
            return right.contains(left);
        }
        if (op == QLatin1String("not in")) {
            return !right.contains(left);
        }
        if (op != QLatin1String("===") && releaseOf(left).valid && releaseOf(right).valid) {
            return clauseSatisfied(left, {op, right});
        }
        if (op == QLatin1String("==") || op == QLatin1String("===")) {
            return left == right;
        }
        // 非版本值只定義相等與不等；其他比較當作符合 / Non-version values only define equality; anything else passes.
        return op != QLatin1String("!=") || left != right;
    }

    QList<MarkerToken> tokens_;
    const MarkerEnvironment* environment_;
    qsizetype position_ = 0;
};

}  // namespace

RequirementsKind requirementsKindForPath(const QString& path) {
    const QFileInfo info(path);
    const QString name = info.fileName().toLower();
    if (name == QLatin1String("pyproject.toml")) {
        return RequirementsKind::Pyproject;
    }
    const bool inRequirementsFolder = info.dir().dirName().toLower() == QLatin1String("requirements");
    const bool named = name.contains(QLatin1String("requirements")) || inRequirementsFolder;
    // MANIFEST.in 也是 .in，但不是需求檔 / MANIFEST.in is a .in file too, but not a requirements file.
    if ((name.endsWith(QLatin1String(".txt")) || name.endsWith(QLatin1String(".in"))) && named
        && name != QLatin1String("manifest.in")) {
        return RequirementsKind::Text;
    }
    return RequirementsKind::None;
}

QString Requirement::installSpec() const {
    QString spec = name;
    if (!extras.isEmpty()) {
        spec += u'[' + extras.join(u',') + u']';
    }
    return url.isEmpty() ? spec + specifier : spec + QStringLiteral(" @ ") + url;
}

std::optional<Requirement> parseRequirement(const QString& text) {
    const QRegularExpressionMatch match = namePattern().match(text);
    if (!match.hasMatch()) {
        return std::nullopt;
    }
    Requirement requirement;
    requirement.name = match.captured(1);
    requirement.key = normalizedPackageName(requirement.name);
    requirement.extras = splitExtras(match.captured(2));
    QString rest = text.mid(match.capturedEnd());
    if (rest.startsWith(u'@')) {
        return withDirectReference(std::move(requirement), rest.mid(1));
    }
    const qsizetype semicolon = rest.indexOf(u';');
    if (semicolon >= 0) {
        requirement.marker = rest.mid(semicolon + 1).trimmed();
        rest.truncate(semicolon);
    }
    QString specifier = rest.trimmed();
    if (specifier.startsWith(u'(') && specifier.endsWith(u')')) {
        specifier = specifier.mid(1, specifier.size() - 2).trimmed();
    }
    bool ok = false;
    requirement.clauses = parseVersionSpecifiers(specifier, &ok);
    if (!ok) {
        return std::nullopt;
    }
    QStringList clauses;
    for (const VersionClause& clause : std::as_const(requirement.clauses)) {
        clauses.append(clause.op + clause.version);
    }
    requirement.specifier = clauses.join(u',');
    return requirement;
}

QList<VersionClause> parseVersionSpecifiers(const QString& text, bool* ok) {
    static thread_local const QRegularExpression pattern(
        QStringLiteral(R"re(^\s*(~=|===|==|!=|<=|>=|<|>)\s*([A-Za-z0-9_.*+!-]+)\s*$)re"));
    QList<VersionClause> clauses;
    bool valid = true;
    if (!text.trimmed().isEmpty()) {
        for (const QString& part : text.split(u',')) {
            const QRegularExpressionMatch match = pattern.match(part);
            if (!match.hasMatch()) {
                valid = false;
                break;
            }
            clauses.append({match.captured(1), match.captured(2)});
        }
    }
    if (ok != nullptr) {
        *ok = valid;
    }
    return valid ? clauses : QList<VersionClause>();
}

bool versionSatisfies(const QString& version, const QList<VersionClause>& clauses) {
    return std::all_of(clauses.cbegin(), clauses.cend(),
                       [&version](const VersionClause& clause) { return clauseSatisfied(version, clause); });
}

bool evaluateMarker(const QString& marker, const MarkerEnvironment& environment) {
    if (marker.trimmed().isEmpty()) {
        return true;
    }
    const auto tokens = tokenizeMarker(marker);
    if (!tokens) {
        return true;
    }
    return MarkerParser(*tokens, environment).parse().value_or(true);
}

QList<RequirementProblem> unsatisfiedRequirements(const QList<Requirement>& requirements, const InstalledPackages& installed,
                                                  const QSet<QString>& ignored) {
    QList<RequirementProblem> problems;
    for (const Requirement& requirement : requirements) {
        if (ignored.contains(requirement.key) || !evaluateMarker(requirement.marker, installed.environment)) {
            continue;
        }
        const QString version = installed.versions.value(requirement.key);
        if (!installed.versions.contains(requirement.key)) {
            problems.append({requirement, {}});
        } else if (requirement.url.isEmpty() && !versionSatisfies(version, requirement.clauses)) {
            problems.append({requirement, version});
        }
    }
    return problems;
}

QString requirementLine(const QString& name, const QString& version, VersionPolicy policy) {
    if (policy == VersionPolicy::None || version.trimmed().isEmpty()) {
        return name;
    }
    if (policy == VersionPolicy::Exact) {
        return name + QStringLiteral("==") + version.trimmed();
    }
    // 本機版本段（+cu118）只有 == 能用 / A local segment (+cu118) is valid only with ==.
    const QString base = withoutLocal(version);
    const bool compatible = policy == VersionPolicy::Compatible && releaseOf(base).parts.size() >= kMinimumCompatibleParts;
    return name + (compatible ? QStringLiteral("~=") : QStringLiteral(">=")) + base;
}

}  // namespace je
