#include "core/PullRequests.h"

#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QRegularExpression>

#include <algorithm>
#include <utility>

namespace je {

namespace {

constexpr qsizetype kMaxTitleChars = 1000;
constexpr qsizetype kMaxBodyChars = 200000;
constexpr qsizetype kMaxNameChars = 255;
constexpr int kOctalDigits = 3;
constexpr int kOctalBase = 8;
const QString kHunkGap = QStringLiteral("⋯");

QString login(const QJsonObject& object) {
    return object.value(QLatin1String("author")).toObject().value(QLatin1String("login")).toString().left(kMaxNameChars);
}

QDateTime timestamp(const QJsonObject& object, const char* key) {
    return QDateTime::fromString(object.value(QLatin1String(key)).toString(), Qt::ISODate);
}

// 編號必須是正數、網址必須是 https，否則整份輸出都不可信 / The number must be positive and the URL https; otherwise
// the whole output is untrustworthy.
std::optional<PullRequest> readSummary(const QJsonValue& value) {
    const QJsonObject object = value.toObject();
    PullRequest request;
    request.number = object.value(QLatin1String("number")).toInt();
    request.url = object.value(QLatin1String("url")).toString();
    if (!value.isObject() || request.number <= 0 || !request.url.startsWith(QLatin1String("https://"))) {
        return std::nullopt;
    }
    request.title = object.value(QLatin1String("title")).toString().left(kMaxTitleChars).simplified();
    request.author = login(object);
    request.headRef = object.value(QLatin1String("headRefName")).toString().left(kMaxNameChars);
    request.baseRef = object.value(QLatin1String("baseRefName")).toString().left(kMaxNameChars);
    request.draft = object.value(QLatin1String("isDraft")).toBool();
    request.reviewDecision = object.value(QLatin1String("reviewDecision")).toString().left(kMaxNameChars);
    request.updated = timestamp(object, "updatedAt");
    request.state = object.value(QLatin1String("state")).toString().left(kMaxNameChars);
    return request;
}

std::optional<QJsonDocument> readJson(const QByteArray& output) {
    QJsonParseError error;
    QJsonDocument document = QJsonDocument::fromJson(output, &error);
    if (output.size() > kMaxPullRequestOutput || error.error != QJsonParseError::NoError) {
        return std::nullopt;
    }
    return document;
}

/// 同一個分支很少有這麼多 / One branch rarely has this many.
constexpr int kBranchRequests = 10;

QString httpsLink(const QJsonObject& object, const char* key) {
    const QString link = object.value(QLatin1String(key)).toString();
    return link.startsWith(QLatin1String("https://")) ? link : QString();
}

// statusCheckRollup 混有 CheckRun（Actions）與 StatusContext（舊式狀態）兩種 / statusCheckRollup mixes CheckRun
// (Actions) and StatusContext (classic statuses) entries.
PullRequestCheck readCheck(const QJsonObject& object) {
    if (object.value(QLatin1String("__typename")).toString() == QLatin1String("StatusContext")) {
        const QString state = object.value(QLatin1String("state")).toString();
        const CheckOutcome outcome = state == QLatin1String("SUCCESS") ? CheckOutcome::Passed
                                     : state == QLatin1String("FAILURE") || state == QLatin1String("ERROR") ? CheckOutcome::Failed
                                                                                                            : CheckOutcome::Pending;
        return {object.value(QLatin1String("context")).toString().left(kMaxNameChars), outcome, httpsLink(object, "targetUrl")};
    }
    const QString workflow = object.value(QLatin1String("workflowName")).toString();
    const QString name = object.value(QLatin1String("name")).toString();
    const QString status = object.value(QLatin1String("status")).toString();
    const QString conclusion = object.value(QLatin1String("conclusion")).toString();
    CheckOutcome outcome = CheckOutcome::Failed;
    if ((!status.isEmpty() && status != QLatin1String("COMPLETED")) || conclusion.isEmpty()) {
        outcome = CheckOutcome::Pending;
    } else if (conclusion == QLatin1String("SUCCESS")) {
        outcome = CheckOutcome::Passed;
    } else if (conclusion == QLatin1String("NEUTRAL") || conclusion == QLatin1String("SKIPPED") || conclusion == QLatin1String("STALE")) {
        outcome = CheckOutcome::Skipped;
    }
    const QString label = workflow.isEmpty() ? name : workflow + QStringLiteral(" / ") + name;
    const QString link = httpsLink(object, "detailsUrl");
    return {label.left(kMaxNameChars), outcome, link, actionsJob(link)};
}

QList<PullRequestComment> readComments(const QJsonObject& object) {
    QList<PullRequestComment> comments;
    for (const auto& value : object.value(QLatin1String("comments")).toArray()) {
        const QJsonObject comment = value.toObject();
        comments.append({login(comment), comment.value(QLatin1String("body")).toString().left(kMaxBodyChars), {},
                         timestamp(comment, "createdAt")});
    }
    for (const auto& value : object.value(QLatin1String("reviews")).toArray()) {
        const QJsonObject review = value.toObject();
        const QString state = review.value(QLatin1String("state")).toString().left(kMaxNameChars);
        const QString body = review.value(QLatin1String("body")).toString().left(kMaxBodyChars);
        // 只有行內留言的「Commented」審查與尚未送出的審查沒有可顯示的內容
        // A "Commented" review holding only inline comments, and an unsent review, have nothing to show.
        if (state == QLatin1String("PENDING") || (state == QLatin1String("COMMENTED") && body.trimmed().isEmpty())) {
            continue;
        }
        comments.append({login(review), body, state, timestamp(review, "submittedAt")});
    }
    std::stable_sort(comments.begin(), comments.end(),
                     [](const PullRequestComment& a, const PullRequestComment& b) { return a.created < b.created; });
    return comments.mid(0, kMaxPullRequestComments);
}

// git 以 C 字串的寫法引用特殊檔名，八進位跳脫是 UTF-8 位元組 / git quotes unusual names C-style; octal escapes are
// UTF-8 bytes.
QString unquotePath(const QString& text) {
    if (text.size() < 2 || !text.startsWith(u'"') || !text.endsWith(u'"')) {
        return text;
    }
    const QByteArray raw = text.mid(1, text.size() - 2).toUtf8();
    QByteArray bytes;
    for (qsizetype i = 0; i < raw.size(); ++i) {
        if (raw[i] != '\\' || i + 1 >= raw.size()) {
            bytes.append(raw[i]);
            continue;
        }
        const char next = raw[++i];
        if (next >= '0' && next <= '7' && i + kOctalDigits - 1 < raw.size()) {
            bytes.append(static_cast<char>(raw.mid(i, kOctalDigits).toInt(nullptr, kOctalBase)));
            i += kOctalDigits - 1;
            continue;
        }
        static const QByteArray from = "tnr\"\\abfv";
        static const QByteArray to = "\t\n\r\"\\\a\b\f\v";
        const qsizetype index = from.indexOf(next);
        bytes.append(index >= 0 ? to[index] : next);
    }
    return QString::fromUtf8(bytes);
}

// "--- a/x" 或 "+++ b/x" 的路徑；名稱含空白時 git 在尾端加 Tab / The path of "--- a/x" or "+++ b/x"; git appends a
// tab when the name contains a space.
QString headerPath(const QString& rest) {
    const QString name = unquotePath(rest.section(u'\t', 0, 0));
    if (name == QLatin1String("/dev/null")) {
        return {};
    }
    return name.startsWith(QLatin1String("a/")) || name.startsWith(QLatin1String("b/")) ? name.mid(2) : name;
}

// 沒有 ---/+++ 行（二進位檔或純改名）時，從對稱的 "diff --git a/P b/P" 取出 P
// Without ---/+++ lines (binary files or pure renames), take P from a symmetric "diff --git a/P b/P".
QString gitHeaderPath(const QString& rest) {
    if (rest.startsWith(u'"')) {
        const qsizetype end = rest.indexOf(QLatin1String("\" "));
        return end > 0 ? headerPath(rest.left(end + 1)) : QString();
    }
    // "a/" + P + " b/" + P 的長度是 2 × |P| + 5 / "a/" + P + " b/" + P is 2 × |P| + 5 characters long.
    constexpr qsizetype kFixedChars = 5;
    if (rest.size() <= kFixedChars || (rest.size() - kFixedChars) % 2 != 0) {
        return {};
    }
    const QString candidate = rest.mid(2, (rest.size() - kFixedChars) / 2);
    return rest == QStringLiteral("a/") + candidate + QStringLiteral(" b/") + candidate ? candidate : QString();
}

void readFileHeader(FileDiff& file, const QString& line) {
    if (line.startsWith(QLatin1String("--- "))) {
        file.oldPath = headerPath(line.mid(4));
    } else if (line.startsWith(QLatin1String("+++ "))) {
        const QString path = headerPath(line.mid(4));
        file.path = path.isEmpty() ? file.oldPath : path;
    } else if (line.startsWith(QLatin1String("rename from ")) || line.startsWith(QLatin1String("copy from "))) {
        file.oldPath = unquotePath(line.section(u' ', 2));
    } else if (line.startsWith(QLatin1String("rename to ")) || line.startsWith(QLatin1String("copy to "))) {
        file.path = unquotePath(line.section(u' ', 2));
    }
}

void finishFile(QList<FileDiff>& files, FileDiff& file, QStringList& lines, const QString& header) {
    if (lines.isEmpty()) {
        return;
    }
    if (file.path.isEmpty()) {
        file.path = file.oldPath.isEmpty() ? gitHeaderPath(header) : file.oldPath;
    }
    file.text = lines.join(u'\n');
    if (!file.path.isEmpty() && files.size() < kMaxPullRequestFiles) {
        files.append(file);
    }
    file = {};
    lines.clear();
}

QString stateArgument(PullRequestState state) {
    switch (state) {
    case PullRequestState::Open: break;
    case PullRequestState::Closed: return QStringLiteral("closed");
    case PullRequestState::Merged: return QStringLiteral("merged");
    case PullRequestState::All: return QStringLiteral("all");
    }
    return QStringLiteral("open");
}

}  // namespace

QStringList ghAuthStatusArguments() {
    return {QStringLiteral("auth"), QStringLiteral("status")};
}

QStringList pullRequestListArguments(PullRequestState state, PullRequestScope scope) {
    QStringList arguments{QStringLiteral("pr"), QStringLiteral("list"), QStringLiteral("--state"), stateArgument(state),
                          QStringLiteral("--limit"), QString::number(kMaxPullRequests), QStringLiteral("--json"),
                          QStringLiteral("number,title,author,headRefName,baseRefName,isDraft,reviewDecision,updatedAt,url,state")};
    if (scope == PullRequestScope::Mine) {
        arguments << QStringLiteral("--author") << QStringLiteral("@me");
    } else if (scope == PullRequestScope::ReviewRequested) {
        arguments << QStringLiteral("--search") << QStringLiteral("review-requested:@me");
    }
    return arguments;
}

std::optional<QList<PullRequest>> parsePullRequests(const QByteArray& output) {
    const auto document = readJson(output);
    if (!document || !document->isArray()) {
        return std::nullopt;
    }
    QList<PullRequest> requests;
    for (const auto& value : document->array()) {
        const auto request = readSummary(value);
        if (!request) {
            return std::nullopt;
        }
        if (requests.size() < kMaxPullRequests) {
            requests.append(*request);
        }
    }
    return requests;
}

bool pullRequestMatches(const PullRequest& request, const QString& filter) {
    const QStringList words = filter.split(u' ', Qt::SkipEmptyParts);
    return std::all_of(words.begin(), words.end(), [&request](const QString& word) {
        if (word.startsWith(u'#') || word.startsWith(u'!')) {
            return QString::number(request.number).startsWith(word.mid(1));
        }
        for (const QString* field : {&request.title, &request.author, &request.headRef, &request.baseRef}) {
            if (field->contains(word, Qt::CaseInsensitive)) {
                return true;
            }
        }
        return QString::number(request.number) == word;
    });
}

QProcessEnvironment forgeEnvironment(QProcessEnvironment environment) {
    environment.insert(QStringLiteral("GH_PROMPT_DISABLED"), QStringLiteral("1"));
    environment.insert(QStringLiteral("GH_NO_UPDATE_NOTIFIER"), QStringLiteral("1"));
    environment.insert(QStringLiteral("GH_SPINNER_DISABLED"), QStringLiteral("1"));
    environment.insert(QStringLiteral("NO_PROMPT"), QStringLiteral("true"));
    environment.insert(QStringLiteral("GLAB_NO_PROMPT"), QStringLiteral("true"));
    environment.insert(QStringLiteral("GLAB_CHECK_UPDATE"), QStringLiteral("false"));
    environment.insert(QStringLiteral("NO_COLOR"), QStringLiteral("1"));
    environment.insert(QStringLiteral("GIT_TERMINAL_PROMPT"), QStringLiteral("0"));
    return environment;
}

QStringList branchPullRequestsArguments(const QString& branch) {
    if (!validBranchName(branch)) {
        return {};
    }
    return {QStringLiteral("pr"), QStringLiteral("list"), QStringLiteral("--head"), branch, QStringLiteral("--state"), QStringLiteral("all"), QStringLiteral("--limit"),
            QString::number(kBranchRequests), QStringLiteral("--json"), QStringLiteral("number,state,headRefOid,url,isCrossRepository,statusCheckRollup")};
}

QList<BranchRequest> parseBranchPullRequests(const QByteArray& output) {
    const auto document = readJson(output);
    QList<BranchRequest> requests;
    for (const auto& value : document ? document->array() : QJsonArray()) {
        const QJsonObject object = value.toObject();
        BranchRequest request{object.value(QLatin1String("number")).toInt(), object.value(QLatin1String("state")).toString().left(kMaxNameChars),
                              object.value(QLatin1String("headRefOid")).toString().left(kMaxNameChars), httpsLink(object, "url"),
                              object.value(QLatin1String("isCrossRepository")).toBool(), {}};
        QList<PullRequestCheck> checks;
        for (const auto& check : object.value(QLatin1String("statusCheckRollup")).toArray()) {
            checks.append(readCheck(check.toObject()));
        }
        request.checks = countChecks(checks);
        if (request.number > 0 && isCommitId(request.commit)) {
            requests.append(request);
        }
    }
    return requests;
}

QStringList pullRequestViewArguments(int number) {
    return {QStringLiteral("pr"), QStringLiteral("view"), QString::number(number), QStringLiteral("--json"),
            QStringLiteral("number,title,body,author,headRefName,baseRefName,isDraft,state,url,updatedAt,reviewDecision,"
                           "additions,deletions,statusCheckRollup,comments,reviews")};
}

std::optional<PullRequestDetails> parsePullRequestDetails(const QByteArray& output) {
    const auto document = readJson(output);
    if (!document || !document->isObject()) {
        return std::nullopt;
    }
    const QJsonObject object = document->object();
    const auto summary = readSummary(object);
    if (!summary) {
        return std::nullopt;
    }
    PullRequestDetails details;
    details.summary = *summary;
    details.body = object.value(QLatin1String("body")).toString().left(kMaxBodyChars);
    details.additions = object.value(QLatin1String("additions")).toInt();
    details.deletions = object.value(QLatin1String("deletions")).toInt();
    for (const auto& value : object.value(QLatin1String("statusCheckRollup")).toArray()) {
        if (value.isObject() && details.checks.size() < kMaxPullRequestChecks) {
            details.checks.append(readCheck(value.toObject()));
        }
    }
    details.comments = readComments(object);
    return details;
}

qint64 actionsJob(const QString& link) {
    static const QRegularExpression pattern(QStringLiteral("^https://[^/]+/[^/]+/[^/]+/actions/runs/\\d+/job/(\\d+)(?:[?#].*)?$"));
    return pattern.match(link).captured(1).toLongLong();
}

CheckCounts countChecks(const QList<PullRequestCheck>& checks) {
    CheckCounts counts;
    for (const auto& check : checks) {
        switch (check.outcome) {
        case CheckOutcome::Passed: ++counts.passed; break;
        case CheckOutcome::Failed: ++counts.failed; break;
        case CheckOutcome::Pending: ++counts.pending; break;
        case CheckOutcome::Skipped: ++counts.skipped; break;
        }
    }
    return counts;
}

QStringList pullRequestFilesArguments(int number) {
    return {QStringLiteral("pr"), QStringLiteral("diff"), QString::number(number), QStringLiteral("--name-only")};
}

QStringList parseChangedFiles(const QByteArray& output) {
    QStringList files;
    for (const QByteArray& line : output.split('\n')) {
        const QString path = QString::fromUtf8(line).trimmed();
        if (!path.isEmpty() && !files.contains(path) && files.size() < kMaxPullRequestFiles) {
            files.append(path);
        }
    }
    return files;
}

QStringList pullRequestDiffArguments(int number) {
    return {QStringLiteral("pr"), QStringLiteral("diff"), QString::number(number), QStringLiteral("--color=never")};
}

QList<FileDiff> splitUnifiedDiff(const QString& diff) {
    QList<FileDiff> files;
    FileDiff file;
    QStringList lines;
    QString header;
    bool inHunks = false;
    for (const QString& line : diff.split(u'\n')) {
        if (line.startsWith(QLatin1String("diff --git "))) {
            finishFile(files, file, lines, header);
            header = line.mid(QStringLiteral("diff --git ").size());
            inHunks = false;
        } else if (lines.isEmpty()) {
            continue;
        } else if (line.startsWith(QLatin1String("@@"))) {
            inHunks = true;
        } else if (!inHunks) {
            readFileHeader(file, line.endsWith(u'\r') ? line.chopped(1) : line);
        }
        lines.append(line);
    }
    finishFile(files, file, lines, header);
    return files;
}

DiffSides diffSides(const QString& fileDiff) {
    QStringList before;
    QStringList after;
    bool hasHunks = false;
    QStringList lines = fileDiff.split(u'\n');
    // 差異結尾的換行不是一行內容 / The newline that ends a diff is not a line of content.
    if (!lines.isEmpty() && lines.constLast().isEmpty()) {
        lines.removeLast();
    }
    for (QString line : std::as_const(lines)) {
        if (line.endsWith(u'\r')) {
            line.chop(1);
        }
        if (line.startsWith(QLatin1String("@@"))) {
            if (hasHunks) {
                before.append(kHunkGap);
                after.append(kHunkGap);
            }
            hasHunks = true;
        } else if (!hasHunks || line.startsWith(u'\\')) {
            continue;
        } else if (line.startsWith(u'-')) {
            before.append(line.mid(1));
        } else if (line.startsWith(u'+')) {
            after.append(line.mid(1));
        } else {
            before.append(line.mid(1));
            after.append(line.mid(1));
        }
    }
    return {before.join(u'\n'), after.join(u'\n'), hasHunks};
}

QStringList pullRequestCheckoutArguments(int number) {
    return {QStringLiteral("pr"), QStringLiteral("checkout"), QString::number(number)};
}

QStringList pullRequestCreateArguments(const PullRequestDraft& draft) {
    const QString title = draft.title.simplified();
    if (!validBranchName(draft.base) || !validBranchName(draft.head) || title.isEmpty() || title.size() > kMaxTitleChars) {
        return {};
    }
    // 選項與值寫成一個參數，以 - 開頭的標題也不會被當成選項 / Each option carries its value in one argument, so a title
    // that starts with - is never read as an option.
    QStringList arguments{QStringLiteral("pr"), QStringLiteral("create"), QStringLiteral("--base=") + draft.base,
                          QStringLiteral("--head=") + draft.head, QStringLiteral("--title=") + title, QStringLiteral("--body-file=-")};
    if (draft.draft) {
        arguments.append(QStringLiteral("--draft"));
    }
    return arguments;
}

bool isCommitId(const QString& text) {
    constexpr qsizetype kShortest = 40;
    return text.size() >= kShortest && std::all_of(text.cbegin(), text.cend(), [](QChar c) { return (c >= u'0' && c <= u'9') || (c >= u'a' && c <= u'f'); });
}

bool validBranchName(const QString& name) {
    if (name.isEmpty() || name.size() > kMaxNameChars || name.startsWith(u'-') || name.endsWith(u'/') || name.contains(QLatin1String(".."))
        || name.endsWith(QLatin1String(".lock"))) {
        return false;
    }
    return std::none_of(name.begin(), name.end(), [](QChar c) {
        return c.unicode() <= u' ' || c.unicode() == 0x7f || QStringLiteral("~^:?*[\\").contains(c);
    });
}

QStringList parseRemoteBranchNames(const QByteArray& output) {
    QStringList branches;
    for (const QByteArray& line : output.split('\n')) {
        const QString name = QString::fromUtf8(line).trimmed();
        if (name != QLatin1String("HEAD") && validBranchName(name) && !branches.contains(name)) {
            branches.append(name);
        }
    }
    return branches;
}

QString defaultBaseBranch(const QStringList& branches) {
    for (const char* name : {"main", "master", "develop"}) {
        if (branches.contains(QLatin1String(name))) {
            return QLatin1String(name);
        }
    }
    return branches.value(0);
}

GhFailure classifyGhFailure(const QString& errorText) {
    const QString text = errorText.toLower();
    // 「沒有 GitHub 遠端」的訊息裡也提到 gh auth login，所以先判斷它 / The "no GitHub remote" message also mentions
    // gh auth login, so it is checked first.
    for (const char* marker : {"no git remotes", "none of the git remotes", "not a git repository", "could not determine base repo"}) {
        if (text.contains(QLatin1String(marker))) {
            return GhFailure::NoGitHubRemote;
        }
    }
    for (const char* marker : {"gh auth login", "not logged in", "bad credentials", "http 401", "authentication required"}) {
        if (text.contains(QLatin1String(marker))) {
            return GhFailure::NotSignedIn;
        }
    }
    return GhFailure::Other;
}

}  // namespace je
