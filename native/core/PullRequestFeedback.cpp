#include "core/PullRequestFeedback.h"

#include "core/AnsiText.h"

#include <QCoreApplication>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QRegularExpression>
#include <QSet>

#include <algorithm>
#include <utility>

namespace je {

namespace {

constexpr int kMaxLogLines = 3000;
constexpr int kMaxLogLineChars = 2000;
constexpr int kEndLines = 80;
constexpr int kMaxErrorLines = 40;
/// 留一些空間給說明；啟動代理時最多帶 12000 個字元 / Leaves room for the explanation; an agent can be started with at most 12000 characters.
constexpr qsizetype kMaxExcerptChars = 9000;
constexpr qsizetype kMaxCommentChars = 20000;
constexpr int kMaxThreadComments = 50;
constexpr int kMaxNameChars = 255;

QString tr(const char* text) {
    return QCoreApplication::translate("PullRequestFeedback", text);
}

QString withoutColours(const QString& text) {
    AnsiParser parser;
    QString plain;
    for (const AnsiSpan& span : parser.feed(text)) {
        plain += span.text;
    }
    return plain;
}

/// 一行紀錄：gh 在前面加上工作與步驟的名稱 / A line of a log. gh puts the names of the job and the step in front.
struct LogLine {
    QString step;
    QString text;
};

LogLine readLogLine(const QString& line) {
    static const QRegularExpression github(QStringLiteral("^([^\\t]*)\\t([^\\t]*)\\t\\x{FEFF}?\\d{4}-\\d\\d-\\d\\dT[\\d:.]+Z ?"));
    static const QRegularExpression time(QStringLiteral("^\\x{FEFF}?\\d{4}-\\d\\d-\\d\\dT[\\d:.]+Z (\\d\\d[OE]\\+? ?)?"));
    if (const QRegularExpressionMatch match = github.match(line); match.hasMatch()) {
        return {match.captured(1) + QStringLiteral(" / ") + match.captured(2), line.mid(match.capturedLength())};
    }
    const QRegularExpressionMatch match = time.match(line);
    return {{}, match.hasMatch() ? line.mid(match.capturedLength()) : line};
}

bool mentionsError(const QString& line) {
    static const QRegularExpression pattern(QStringLiteral("\\b(error|errors|failed|failure|fatal|panic|exception|traceback|assert\\w*)\\b|FAIL"),
                                            QRegularExpression::CaseInsensitiveOption);
    static const QRegularExpression nothing(QStringLiteral("\\b(0|no) (error|failure|failed)|0 failed"), QRegularExpression::CaseInsensitiveOption);
    return pattern.match(line).hasMatch() && !nothing.match(line).hasMatch();
}

/// 一段差異結尾的幾行，加上它們在新檔案裡的位置 / The last lines of a hunk, and where they are in the new file.
void readHunkEnd(const QString& hunk, ReviewThread& thread) {
    static const QRegularExpression header(QStringLiteral("^@@ -\\d+(?:,\\d+)? \\+(\\d+)"));
    const QStringList lines = hunk.split(u'\n');
    int next = header.match(lines.value(0)).captured(1).toInt();
    QStringList code;
    const QChar other = thread.deletedLine ? u'+' : u'-';
    for (const QString& line : lines.mid(1)) {
        if (!line.startsWith(other) && !line.startsWith(u'\\')) {
            code.append(line.mid(1));
        }
        next += line.startsWith(u'-') || line.startsWith(u'\\') ? 0 : 1;
    }
    // 舊版那邊沒改過的行，兩邊都有 / An unchanged line of the old side exists on both sides.
    if (thread.deletedLine && lines.constLast().startsWith(u' ')) {
        thread.deletedLine = false;
        thread.line = std::max(1, next - 1);
        thread.lines = 1;
    } else if (thread.deletedLine) {
        thread.line = std::max(1, next);
    }
    thread.code = textFromOthers(code.mid(std::max<qsizetype>(0, code.size() - thread.lines)).join(u'\n'));
}

PullRequestComment readComment(const QJsonObject& object, const char* author, const char* name, const char* created) {
    return {textFromOthers(object.value(QLatin1String(author)).toObject().value(QLatin1String(name)).toString().left(kMaxNameChars)).simplified(),
            textFromOthers(object.value(QLatin1String("body")).toString().left(kMaxCommentChars)).trimmed(), {},
            QDateTime::fromString(object.value(QLatin1String(created)).toString(), Qt::ISODate)};
}

QString webLink(const QJsonObject& object, const char* key) {
    const QString link = object.value(QLatin1String(key)).toString();
    return link.startsWith(QLatin1String("https://")) ? link : QString();
}

/// 專案外的路徑不可信 / A path outside the project is not to be trusted.
bool isProjectPath(const QString& path) {
    return !path.isEmpty() && !path.startsWith(u'/') && !path.contains(u':') && !path.contains(u'\\') && !path.split(u'/').contains(QStringLiteral(".."));
}

std::optional<QJsonDocument> readJson(const QByteArray& output) {
    QJsonParseError error;
    QJsonDocument document = QJsonDocument::fromJson(output, &error);
    return error.error == QJsonParseError::NoError && output.size() <= kMaxPullRequestOutput ? std::optional(document) : std::nullopt;
}

struct Repository {
    QString host;
    QString owner;
    QString name;
};

/// 由網址得知倉庫；gh api 不看專案的遠端，自架的 GitHub 要指定主機
/// The repository from the link. gh api does not look at the project's remote, so a GitHub server of one's own has to be named.
Repository repositoryOf(const PullRequest& request) {
    static const QRegularExpression pattern(QStringLiteral("^https://([\\w.:-]+)/([\\w.-]+)/([\\w.-]+)/pull/\\d+$"));
    const QRegularExpressionMatch match = pattern.match(request.url);
    return {match.captured(1), match.captured(2), match.captured(3)};
}

}  // namespace

QString textFromOthers(const QString& text) {
    QString clean;
    clean.reserve(text.size());
    QString plain = withoutColours(text);
    plain.replace(QStringLiteral("\r\n"), QStringLiteral("\n")).replace(u'\r', u'\n');
    for (const char32_t c : plain.toUcs4()) {
        const QChar::Category category = QChar::category(c);
        // 零寬字元、文字方向控制與標籤字元都屬於 Format / Zero-width characters, direction controls and tag characters are all of the category Format.
        const bool hidden = category == QChar::Other_Format || category == QChar::Other_PrivateUse || category == QChar::Other_NotAssigned
                            || (category == QChar::Other_Control && c != U'\n' && c != U'\t');
        if (!hidden) {
            clean += QChar::fromUcs4(c);
        }
    }
    return clean;
}

QStringList failedLogArguments(qint64 job) {
    return {QStringLiteral("run"), QStringLiteral("view"), QStringLiteral("--job=%1").arg(job), QStringLiteral("--log-failed")};
}

QStringList jobLogArguments(const PullRequest& request, qint64 job) {
    const Repository repository = repositoryOf(request);
    return repository.name.isEmpty() ? QStringList()
                                     : QStringList{QStringLiteral("api"), QStringLiteral("--hostname"), repository.host,
                                                   QStringLiteral("repos/%1/%2/actions/jobs/%3/logs").arg(repository.owner, repository.name, QString::number(job))};
}

QStringList jobTraceArguments(const PullRequestCheck& check) {
    const QString project = check.project > 0 ? QString::number(check.project) : QStringLiteral(":fullpath");
    return {QStringLiteral("api"), QStringLiteral("projects/%1/jobs/%2/trace").arg(project, QString::number(check.job))};
}

QString readJobLog(const QByteArray& log) {
    QStringList result;
    QString step;
    QByteArray end = log.last(std::min(log.size(), kMaxJobLog));
    if (end.size() < log.size()) {
        // 切在一行的中間 / Cut in the middle of a line.
        end = end.mid(end.indexOf('\n') + 1);
    }
    for (const QString& raw : QString::fromUtf8(end).split(u'\n')) {
        LogLine line = readLogLine(raw);
        // 進度列用 \r 蓋掉自己，只有最後一次有意義 / A progress line overwrites itself with \r, and only its last state means something.
        QString text = withoutColours(line.text);
        while (text.endsWith(u'\r')) {
            text.chop(1);
        }
        text = textFromOthers(text.mid(text.lastIndexOf(u'\r') + 1)).left(kMaxLogLineChars);
        if (text.startsWith(QLatin1String("section_start:")) || text.startsWith(QLatin1String("section_end:")) || text == QLatin1String("##[endgroup]")) {
            continue;
        }
        for (const char* mark : {"##[group]", "##[command]", "[command]", "##[error]"}) {
            if (text.startsWith(QLatin1String(mark))) {
                text = (QLatin1StringView(mark) == QLatin1StringView("##[error]") ? QStringLiteral("Error: ") : QString()) + text.mid(static_cast<qsizetype>(qstrlen(mark)));
            }
        }
        if (!line.step.isEmpty() && line.step != step) {
            step = line.step;
            result.append(QStringLiteral("── %1 ──").arg(textFromOthers(step).simplified()));
        }
        result.append(text);
    }
    while (!result.isEmpty() && result.constLast().trimmed().isEmpty()) {
        result.removeLast();
    }
    return result.mid(std::max<qsizetype>(0, result.size() - kMaxLogLines)).join(u'\n');
}

int failureLine(const QString& log) {
    const QStringList lines = log.split(u'\n');
    const auto found = std::find_if(lines.crbegin(), lines.crend(), [](const QString& line) { return line.startsWith(QLatin1String("Error: ")) || line.startsWith(QLatin1String("ERROR: ")); });
    return static_cast<int>(found == lines.crend() ? lines.size() - 1 : lines.crend() - found - 1);
}

QString failureExcerpt(const QString& log) {
    const QStringList lines = log.split(u'\n').first(failureLine(log) + 1);
    const qsizetype end = std::max<qsizetype>(0, lines.size() - kEndLines);
    QStringList errors;
    QSet<QString> known;
    for (const QString& line : lines.first(end)) {
        if (mentionsError(line) && !known.contains(line)) {
            known.insert(line);
            errors.append(line);
        }
    }
    // 測試的失敗常常離結尾很遠，最後面的最接近原因 / A failed test is often far from the end, and the latest mentions are the closest to the cause.
    errors = errors.mid(std::max<qsizetype>(0, errors.size() - kMaxErrorLines));
    QString tail = lines.mid(end).join(u'\n').right(kMaxExcerptChars);
    const QString head = errors.join(u'\n').right(std::max<qsizetype>(0, kMaxExcerptChars - tail.size()));
    return head.isEmpty() ? tail : head + QStringLiteral("\n…\n") + tail;
}

QString failedCheckText(const PullRequest& request, const QString& number, const QString& check, const QString& log) {
    return tr("The check \"%1\" fails for %2 (branch %3). Find the cause and fix it. This is from its log:")
               .arg(textFromOthers(check).simplified(), number, textFromOthers(request.headRef).simplified())
           + QStringLiteral("\n\n") + log.trimmed() + u'\n';
}

// 是否已解決只有 GraphQL 說得出來 / Only GraphQL tells whether a conversation is resolved.
QStringList reviewThreadsArguments(const PullRequest& request, const QString& cursor) {
    const Repository repository = repositoryOf(request);
    if (repository.name.isEmpty()) {
        return {};
    }
    const QString query = QStringLiteral(
        "query($owner:String!,$name:String!,$number:Int!,$after:String){repository(owner:$owner,name:$name){pullRequest(number:$number){"
        "reviewThreads(first:%1,after:$after){pageInfo{hasNextPage endCursor} nodes{isResolved isOutdated path line startLine originalLine originalStartLine diffSide "
        "comments(first:%2){nodes{author{login} body createdAt url diffHunk}}}}}}}").arg(kReviewThreadsPerPage).arg(kMaxThreadComments);
    // -f 的值一律當成文字，-F 會把 @ 開頭的當成檔名 / -f takes every value as text; -F would read one that starts with @ from a file.
    QStringList arguments{QStringLiteral("api"), QStringLiteral("graphql"), QStringLiteral("--hostname"), repository.host,
                          QStringLiteral("-f"), QStringLiteral("owner=") + repository.owner, QStringLiteral("-f"), QStringLiteral("name=") + repository.name,
                          QStringLiteral("-F"), QStringLiteral("number=%1").arg(request.number), QStringLiteral("-f"), QStringLiteral("query=") + query};
    // 沒有給的變數是 null，也就是從頭開始 / A variable that is not given is null, which means from the start.
    if (!cursor.isEmpty()) {
        arguments << QStringLiteral("-f") << QStringLiteral("after=") + cursor;
    }
    return arguments;
}

std::optional<ReviewThreadPage> parseReviewThreads(const QByteArray& output) {
    const auto document = readJson(output);
    const QJsonValue request = document ? document->object().value("data").toObject().value("repository").toObject().value("pullRequest") : QJsonValue();
    if (!request.isObject()) {
        return std::nullopt;
    }
    const QJsonObject found = request.toObject().value("reviewThreads").toObject();
    const QJsonObject position = found.value("pageInfo").toObject();
    ReviewThreadPage page;
    page.cursor = position.value("endCursor").toString();
    page.more = position.value("hasNextPage").toBool() && !page.cursor.isEmpty();
    for (const auto& value : found.value("nodes").toArray()) {
        const QJsonObject object = value.toObject();
        ReviewThread thread;
        thread.path = object.value("path").toString();
        thread.resolved = object.value("isResolved").toBool();
        thread.outdated = object.value("isOutdated").toBool() || object.value("line").isNull();
        const int line = object.value("line").toInt(object.value("originalLine").toInt());
        const int start = object.value(object.value("line").isNull() ? "originalStartLine" : "startLine").toInt(line);
        thread.line = std::max(line > 0 ? 1 : 0, std::min(start, line));
        thread.lines = std::max(1, line - thread.line + 1);
        thread.deletedLine = object.value("diffSide").toString() == QLatin1String("LEFT");
        const QJsonArray comments = object.value("comments").toObject().value("nodes").toArray();
        for (const auto& comment : comments) {
            thread.comments.append(readComment(comment.toObject(), "author", "login", "createdAt"));
        }
        if (!isProjectPath(thread.path) || comments.isEmpty()) {
            continue;
        }
        thread.url = webLink(comments.first().toObject(), "url");
        const QString hunk = comments.first().toObject().value("diffHunk").toString();
        if (thread.line > 0 && hunk.startsWith(QLatin1String("@@"))) {
            readHunkEnd(hunk, thread);
        }
        page.threads.append(thread);
    }
    return page;
}

QStringList mergeRequestDiscussionsArguments(int number, int page) {
    return {QStringLiteral("api"), QStringLiteral("projects/:fullpath/merge_requests/%1/discussions?per_page=%2&page=%3").arg(number).arg(kReviewThreadsPerPage).arg(page)};
}

namespace {

/// GitLab 說刪除的行在舊檔案第幾行；審查要的是它在新檔案裡的位置，也就是刪除之後的那一行。
/// 位置寫在 line_code（<路徑雜湊>_<舊行>_<新行>）裡；較新的 GitLab 有時不附，先放在整個檔案，等差異來了再換算
/// GitLab gives the line of the old file for a deleted line, while the review wants its place in the new file: the line behind the deletion. It is
/// in the line_code, <hash of the path>_<old line>_<new line>. Newer GitLab versions leave it out at times; the comment then belongs to the whole
/// file until the diff tells the line.
void placeDeletedLine(const QJsonObject& position, ReviewThread& thread) {
    static const QRegularExpression code(QStringLiteral("^[0-9a-f]+_(\\d+)_(\\d+)$"));
    const QJsonObject range = position.value("line_range").toObject();
    const int oldLine = position.value("old_line").toInt();
    const QRegularExpressionMatch match = code.match(range.value("end").toObject().value("line_code").toString());
    thread.path = position.value("new_path").toString(position.value("old_path").toString());
    thread.deletedLine = match.hasMatch() && match.captured(1).toInt() == oldLine;
    thread.line = thread.deletedLine ? std::max(1, match.captured(2).toInt()) : 0;
    const int lines = std::max(1, oldLine - range.value("start").toObject().value("old_line").toInt(oldLine) + 1);
    if (thread.deletedLine) {
        thread.lines = lines;
    } else {
        thread.oldLine = oldLine;
        thread.oldLines = lines;
        thread.version = position.value("head_sha").toString();
    }
}

/// 一個檔案的差異裡，舊檔案的這一行在新檔案的位置；不在差異裡時不動
/// Where this line of the old file is in the new one, from the diff of one file. Nothing changes when the diff does not have it.
bool placeInDiff(const QString& diff, ReviewThread& thread) {
    static const QRegularExpression header(QStringLiteral("^@@ -(\\d+)(?:,\\d+)? \\+(\\d+)"));
    int before = 0;
    int after = 0;
    bool inHunks = false;
    for (const QString& line : diff.split(u'\n')) {
        if (const QRegularExpressionMatch match = header.match(line); match.hasMatch()) {
            before = match.captured(1).toInt();
            after = match.captured(2).toInt();
            inHunks = true;
            continue;
        }
        const bool removed = line.startsWith(u'-');
        const bool kept = line.startsWith(u' ');
        if (inHunks && (removed || kept) && before == thread.oldLine) {
            thread.deletedLine = removed;
            thread.lines = removed ? thread.oldLines : 1;
            thread.line = std::max(1, after);
            return true;
        }
        before += removed || kept ? 1 : 0;
        after += kept || line.startsWith(u'+') ? 1 : 0;
    }
    return false;
}

}  // namespace

bool placeOldLines(QList<ReviewThread>& threads, const QString& diff, const QString& head) {
    const auto waits = [&head](const ReviewThread& thread) { return thread.line == 0 && thread.oldLine > 0 && !head.isEmpty() && thread.version == head; };
    if (std::none_of(threads.cbegin(), threads.cend(), waits)) {
        return false;
    }
    const QList<FileDiff> files = splitUnifiedDiff(diff);
    bool placed = false;
    for (ReviewThread& thread : threads) {
        const auto file = std::find_if(files.begin(), files.end(), [&thread](const FileDiff& one) { return one.path == thread.path; });
        placed |= waits(thread) && file != files.end() && placeInDiff(file->text, thread);
    }
    return placed;
}

std::optional<ReviewThreadPage> parseDiscussions(const QByteArray& output, const QString& requestUrl, const QString& head) {
    const auto document = readJson(output);
    if (!document || !document->isArray()) {
        return std::nullopt;
    }
    ReviewThreadPage page;
    page.more = document->array().size() >= kReviewThreadsPerPage;
    for (const auto& value : document->array()) {
        const QJsonArray notes = value.toObject().value("notes").toArray();
        const QJsonObject first = notes.first().toObject();
        const QJsonObject position = first.value("position").toObject();
        if (first.value("type").toString() != QLatin1String("DiffNote") || position.isEmpty()) {
            continue;
        }
        ReviewThread thread;
        if (position.value("new_line").toInt() == 0 && position.value("old_line").toInt() > 0) {
            placeDeletedLine(position, thread);
        } else {
            thread.path = position.value("new_path").toString();
            const int line = position.value("new_line").toInt();
            const int start = position.value("line_range").toObject().value("start").toObject().value("new_line").toInt(line);
            thread.line = std::max(line > 0 ? 1 : 0, std::min(start, line));
            thread.lines = std::max(1, line - thread.line + 1);
        }
        // GitLab 推送後會更新還對得上的位置，停在舊版本的就是對不上了 / After a push GitLab moves the places that still fit; one left on an earlier
        // version no longer does.
        const QString version = position.value("head_sha").toString();
        thread.outdated = !head.isEmpty() && !version.isEmpty() && version != head;
        thread.resolved = first.value("resolved").toBool();
        thread.url = QStringLiteral("%1#note_%2").arg(requestUrl).arg(first.value("id").toInteger());
        for (const auto& note : notes) {
            if (!note.toObject().value("system").toBool() && thread.comments.size() < kMaxThreadComments) {
                thread.comments.append(readComment(note.toObject(), "author", "username", "created_at"));
            }
        }
        if (isProjectPath(thread.path)) {
            page.threads.append(thread);
        }
    }
    return page;
}

QString threadPlace(const ReviewThread& thread) {
    ReviewComment place;
    place.path = thread.path;
    place.line = thread.line;
    place.lines = thread.lines;
    place.deletedLine = thread.deletedLine;
    return thread.line > 0 ? commentPlace(place) : thread.path;
}

QString threadText(const ReviewThread& thread) {
    QString text = threadPlace(thread) + u'\n';
    if (!thread.code.trimmed().isEmpty()) {
        for (const QString& line : thread.code.split(u'\n')) {
            text += (thread.deletedLine ? QStringLiteral("- ") : QStringLiteral("> ")) + line + u'\n';
        }
    }
    for (const PullRequestComment& comment : thread.comments) {
        text += comment.author + QStringLiteral(": ") + comment.body + u'\n';
    }
    return text;
}

QString threadsText(const PullRequest& request, const QString& number, const QList<ReviewThread>& threads) {
    QString text = tr("Please address these comments on %1 (branch %2).").arg(number, textFromOthers(request.headRef).simplified()) + u' ' + othersWroteThis() + u'\n';
    for (const ReviewThread& thread : threads) {
        text += u'\n' + threadText(thread);
    }
    return text;
}

QList<ReviewComment> toReviewComments(const QList<ReviewThread>& threads) {
    QList<ReviewComment> comments;
    for (const ReviewThread& thread : threads) {
        ReviewComment comment;
        comment.path = thread.path;
        comment.line = std::max(1, thread.line);
        comment.lines = thread.lines;
        comment.code = thread.code;
        comment.deletedLine = thread.deletedLine;
        QStringList parts;
        for (const PullRequestComment& each : thread.comments) {
            parts.append(each.author + QStringLiteral(": ") + each.body);
        }
        comment.text = parts.join(u'\n');
        comment.source = thread.url.isEmpty() ? QStringLiteral("pull-request:") + commentPlace(comment) : thread.url;
        comment.written = thread.comments.isEmpty() ? QDateTime() : thread.comments.constFirst().created;
        comments.append(comment);
    }
    return comments;
}

}  // namespace je
