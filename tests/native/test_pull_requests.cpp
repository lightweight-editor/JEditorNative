#include "core/GitRepository.h"
#include "core/MergeRequests.h"
#include "core/PullRequests.h"
#include "core/Settings.h"
#include "ui/PullRequestsPanel.h"

#include <QApplication>
#include <QCheckBox>
#include <QComboBox>
#include <QDialog>
#include <QDir>
#include <QFile>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLabel>
#include <QLineEdit>
#include <QPlainTextEdit>
#include <QProcess>
#include <QPushButton>
#include <QScopeGuard>
#include <QSignalSpy>
#include <QStandardPaths>
#include <QTabWidget>
#include <QTemporaryDir>
#include <QTextBrowser>
#include <QTimeZone>
#include <QTimer>
#include <QToolButton>
#include <QTreeWidget>
#include <QtTest>

namespace {

constexpr int kTimeoutMs = 30000;

// gh pr list --json 的真實樣子 / What gh pr list --json really prints.
const char* const kListJson = R"j([
  {"author": {"id": "MDQ6VXNlcjE=", "is_bot": false, "login": "octocat", "name": "The Octocat"},
   "baseRefName": "main", "headRefName": "feature/parser", "isDraft": false, "number": 12,
   "reviewDecision": "REVIEW_REQUIRED", "state": "OPEN", "title": "Add a   parser",
   "updatedAt": "2026-12-01T10:00:00Z", "url": "https://github.com/o/r/pull/12"},
  {"author": {"login": "app/dependabot", "is_bot": true}, "baseRefName": "main", "headRefName": "deps",
   "isDraft": true, "number": 13, "reviewDecision": "", "state": "OPEN", "title": "Bump x",
   "updatedAt": "2026-12-02T10:00:00Z", "url": "https://github.com/o/r/pull/13"}
])j";

const char* const kViewJson = R"j({
  "number": 12, "title": "Add a parser", "body": "Adds a **parser**.", "author": {"login": "octocat"},
  "headRefName": "feature/parser", "baseRefName": "main", "isDraft": false, "state": "OPEN",
  "url": "https://github.com/o/r/pull/12", "updatedAt": "2026-12-01T10:00:00Z", "reviewDecision": "APPROVED",
  "additions": 10, "deletions": 2,
  "statusCheckRollup": [
    {"__typename": "CheckRun", "name": "build", "workflowName": "CI", "status": "COMPLETED", "conclusion": "SUCCESS",
     "detailsUrl": "https://github.com/o/r/actions/runs/1"},
    {"__typename": "CheckRun", "name": "test", "workflowName": "CI", "status": "COMPLETED", "conclusion": "FAILURE",
     "detailsUrl": "javascript:alert(1)"},
    {"__typename": "CheckRun", "name": "lint", "workflowName": "", "status": "IN_PROGRESS", "conclusion": ""},
    {"__typename": "CheckRun", "name": "docs", "workflowName": "CI", "status": "COMPLETED", "conclusion": "SKIPPED"},
    {"__typename": "StatusContext", "context": "ci/legacy", "state": "PENDING", "targetUrl": "https://ci.example/1"},
    {"__typename": "StatusContext", "context": "ci/old", "state": "ERROR", "targetUrl": ""}
  ],
  "comments": [
    {"author": {"login": "hubot"}, "body": "Second", "createdAt": "2026-12-03T10:00:00Z"},
    {"author": {"login": "octocat"}, "body": "First", "createdAt": "2026-12-01T11:00:00Z"}
  ],
  "reviews": [
    {"author": {"login": "monalisa"}, "body": "", "state": "APPROVED", "submittedAt": "2026-12-02T10:00:00Z"},
    {"author": {"login": "monalisa"}, "body": "", "state": "COMMENTED", "submittedAt": "2026-12-02T11:00:00Z"},
    {"author": {"login": "me"}, "body": "draft", "state": "PENDING", "submittedAt": ""}
  ]
})j";

// 修改、新增、刪除、純改名、二進位檔、含空白與需引用的檔名；被刪掉的 "-- x" 行看起來像 "--- x" 標頭。
// A change, an addition, a deletion, a pure rename, a binary file, and names with a space or needing quotes;
// a removed "-- x" line looks like a "--- x" header.
const char* const kDiff =
    "diff --git a/src/app.py b/src/app.py\n"
    "index 1111111..2222222 100644\n"
    "--- a/src/app.py\n"
    "+++ b/src/app.py\n"
    "@@ -1,3 +1,3 @@\n"
    " def value():\n"
    "-    return 1\n"
    "+    return 2\n"
    " \n"
    "@@ -10,2 +10,2 @@\n"
    "--- trailing comment\n"
    "+# trailing comment\n"
    "\\ No newline at end of file\n"
    "diff --git a/README.md b/README.md\n"
    "new file mode 100644\n"
    "--- /dev/null\n"
    "+++ b/README.md\n"
    "@@ -0,0 +1 @@\n"
    "+# Demo\n"
    "diff --git a/old.txt b/old.txt\n"
    "deleted file mode 100644\n"
    "--- a/old.txt\n"
    "+++ /dev/null\n"
    "@@ -1 +0,0 @@\n"
    "-gone\n"
    "diff --git a/a.txt b/b.txt\n"
    "similarity index 100%\n"
    "rename from a.txt\n"
    "rename to b.txt\n"
    "diff --git a/logo.png b/logo.png\n"
    "Binary files a/logo.png and b/logo.png differ\n"
    "diff --git a/my notes.txt b/my notes.txt\n"
    "--- a/my notes.txt\t\n"
    "+++ b/my notes.txt\t\n"
    "@@ -1 +1 @@\n"
    "-a\n"
    "+b\n"
    "diff --git \"a/na\\303\\257ve.txt\" \"b/na\\303\\257ve.txt\"\n"
    "--- \"a/na\\303\\257ve.txt\"\n"
    "+++ \"b/na\\303\\257ve.txt\"\n"
    "@@ -1 +1 @@\n"
    "-x\n"
    "+y\n";

// 替身 gh：清單、詳細資料、差異、簽出（建立 pr-N 分支）與建立（把參數與標準輸入寫進記錄檔）。
// A stand-in gh: list, details, diff, checkout (creates branch pr-N) and create (writes its arguments and
// standard input to a log file).
const char* const kFakeGh = R"py(
import json, os, subprocess, sys
args = sys.argv[1:]

def pr(number, title, author, head, draft=False, decision='REVIEW_REQUIRED'):
    return {'number': number, 'title': title, 'author': {'login': author, 'is_bot': False}, 'headRefName': head,
            'baseRefName': 'main', 'isDraft': draft, 'reviewDecision': decision, 'updatedAt': '2026-12-01T10:00:00Z',
            'url': 'https://github.com/o/r/pull/%d' % number, 'state': 'OPEN'}

DIFF = '\n'.join(['diff --git a/src/app.py b/src/app.py', '--- a/src/app.py', '+++ b/src/app.py', '@@ -1,3 +1,3 @@',
                  ' def value():', '-    return 1', '+    return 2', ' ',
                  'diff --git a/README.md b/README.md', 'new file mode 100644', '--- /dev/null', '+++ b/README.md',
                  '@@ -0,0 +1 @@', '+# Demo', ''])

if args[:2] == ['auth', 'status']:
    sys.exit(1 if os.environ.get('JE_FAKE_GH_SIGNED_OUT') else 0)
if args[:2] == ['pr', 'list']:
    items = [pr(7, 'Add parser', 'me', 'parser'), pr(8, 'Fix docs', 'octo', 'docs', True, 'APPROVED')]
    if '--author' in args:
        items = items[:1]
    print(json.dumps(items))
elif args[:2] == ['pr', 'view']:
    details = pr(int(args[2]), 'Add parser', 'me', 'parser')
    details.update({'body': 'Adds a **parser**.', 'additions': 3, 'deletions': 1,
                    'statusCheckRollup': [
                        {'__typename': 'CheckRun', 'name': 'build', 'workflowName': 'CI', 'status': 'COMPLETED',
                         'conclusion': 'SUCCESS', 'detailsUrl': 'https://example.invalid/1'},
                        {'__typename': 'CheckRun', 'name': 'test', 'workflowName': 'CI', 'status': 'COMPLETED',
                         'conclusion': 'FAILURE', 'detailsUrl': 'https://github.com/o/r/actions/runs/5/job/42'},
                        {'__typename': 'StatusContext', 'context': 'lint', 'state': 'FAILURE', 'targetUrl': ''}],
                    'comments': [{'author': {'login': 'octo'}, 'body': 'Looks good', 'createdAt': '2026-12-02T10:00:00Z'}],
                    'reviews': [{'author': {'login': 'hubot'}, 'body': '', 'state': 'APPROVED',
                                 'submittedAt': '2026-12-03T10:00:00Z'}]})
    print(json.dumps(details))
elif args == ['run', 'view', '--job=42', '--log-failed']:
    sys.stderr.write('run 5 is still in progress; logs will be available when it is complete\n')
    sys.exit(1)
elif args == ['api', '--hostname', 'github.com', 'repos/o/r/actions/jobs/42/logs']:
    print('2026-12-25T19:30:26.1Z \x1b[36;1mctest\x1b[0m\n2026-12-25T19:30:26.2Z test_parser failed')
elif args[:2] == ['api', 'graphql'] and 'owner=o' in args and 'name=r' in args and 'number=' + '7' in args:
    def thread(path, line, author, body, resolved=False):
        return {'isResolved': resolved, 'isOutdated': False, 'path': path, 'line': line, 'startLine': None, 'originalLine': line,
                'originalStartLine': None, 'diffSide': 'RIGHT', 'comments': {'nodes': [{'author': {'login': author}, 'body': body,
                'createdAt': '2026-12-02T10:00:00Z', 'url': 'https://github.com/o/r/pull/7#discussion_r%d' % line,
                'diffHunk': '@@ -1,3 +1,3 @@\n def value():\n-    return 1\n+    return 2'}]}}
    nodes = [thread('src/app.py', 1, 'octo', 'Old remark', True), thread('src/app.py', 2, 'octo', 'Why two?\u200b')]
    second = 'after=page2' in args
    if second:
        nodes = [thread('README.md', 1, 'hubot', 'Typo')]
    print(json.dumps({'data': {'repository': {'pullRequest': {'reviewThreads': {
        'pageInfo': {'hasNextPage': not second, 'endCursor': 'page2'}, 'nodes': nodes}}}}}))
elif args[:2] == ['pr', 'diff'] and '--name-only' in args:
    print('src/app.py')
    print('README.md')
elif args[:2] == ['pr', 'diff']:
    sys.stdout.write(DIFF)
elif args[:2] == ['pr', 'checkout']:
    subprocess.run(['git', 'checkout', '-q', '-b', 'pr-' + args[2]], check=True)
elif args[:2] == ['pr', 'create']:
    with open(os.environ['JE_FAKE_GH_LOG'], 'w', encoding='utf-8') as log:
        log.write('\n'.join(args) + '\n--\n' + sys.stdin.read())
    print('https://github.com/o/r/pull/9')
else:
    sys.stderr.write('unknown command\n')
    sys.exit(1)
)py";

// 替身 glab：REST 的 JSON 照 GitLab 文件的欄位；標準輸入（建立）寫進記錄檔。
// A stand-in glab: REST answers with the fields GitLab documents; standard input (create) goes to a log file.
const char* const kFakeGlab = R"py(
import json, os, subprocess, sys
args = sys.argv[1:]

def mr(iid, title, author, source, draft=False, status='mergeable'):
    return {'id': 100 + iid, 'iid': iid, 'title': title, 'author': {'username': author, 'name': 'x'}, 'source_branch': source,
            'target_branch': 'main', 'draft': draft, 'detailed_merge_status': status, 'updated_at': '2026-12-01T10:00:00.000Z',
            'web_url': 'https://gitlab.example.com/o/r/-/merge_requests/%d' % iid, 'state': 'opened'}

if args[0] == 'api':
    end = args[1]
    base = 'projects/:fullpath/merge_requests'
    if '--method' in args:
        with open(os.environ['JE_FAKE_GH_LOG'], 'w', encoding='utf-8') as log:
            log.write(sys.stdin.read())
        print(json.dumps(mr(9, 'New', 'me', 'x')))
    elif end.startswith(base + '?'):
        items = [mr(7, 'Add parser', 'me', 'parser', status='not_approved'), mr(8, 'Draft: Fix docs', 'octo', 'docs', True)]
        print(json.dumps(items[:1] if 'created_by_me' in end else items))
    elif end == base + '/7':
        details = mr(7, 'Add parser', 'me', 'parser', status='not_approved')
        details.update({'description': 'Adds a **parser**.', 'sha': 'f00d', 'head_pipeline': {'id': 55, 'project_id': 3, 'status': 'failed'}})
        print(json.dumps(details))
    elif end.startswith(base + '/7/notes?'):
        print(json.dumps([
            {'body': 'approved this merge request', 'author': {'username': 'hubot'}, 'created_at': '2026-12-03T10:00:00.000Z', 'system': True},
            {'body': 'added 1 commit', 'author': {'username': 'me'}, 'created_at': '2026-12-02T11:00:00.000Z', 'system': True},
            {'body': 'Looks good', 'author': {'username': 'octo'}, 'created_at': '2026-12-02T10:00:00.000Z', 'system': False}]))
    elif end.startswith('projects/3/pipelines/55/jobs?'):
        print(json.dumps([{'id': 61, 'pipeline': {'project_id': 3}, 'name': 'lint', 'stage': 'test', 'status': 'failed',
                           'web_url': 'https://gitlab.example.com/j/2'},
                          {'name': 'build', 'stage': 'build', 'status': 'success', 'web_url': 'javascript:alert(1)'}]))
    elif end == 'projects/3/jobs/61/trace':
        print('section_start:1:step\r\x1b[0K\x1b[32;1mflake8 .\x1b[0;m\nE501 line too long')
    elif end.startswith(base + '/7/discussions?'):
        position = {'new_path': 'src/app.py', 'old_path': 'src/app.py', 'new_line': 2, 'old_line': None,
                    'line_range': {'start': {'new_line': 1}, 'end': {'new_line': 2}}}
        note = {'type': 'DiffNote', 'system': False, 'resolved': False, 'created_at': '2026-12-02T10:00:00.000Z', 'position': position}
        if end.endswith('&page=2'):
            if 'JE_FAKE_GLAB_NO_SECOND_PAGE' in os.environ:
                sys.stderr.write('glab: 502 Bad Gateway (HTTP 502)\n')
                sys.exit(1)
            side = {'line_code': 'ab12_2_2', 'type': 'old', 'old_line': 2, 'new_line': None}
            gone = dict(position, new_line=None, old_line=2, line_range={'start': side, 'end': side})
            plain = {'type': 'old', 'old_line': 2, 'new_line': None}
            bare = dict(gone, head_sha='f00d', line_range={'start': plain, 'end': plain})
            earlier = dict(bare, head_sha='beef')
            print(json.dumps([{'id': 'c', 'notes': [dict(note, id=33, body='Still needed?', author={'username': 'octo'}, position=gone)]},
                              {'id': 'd', 'notes': [dict(note, id=34, body='And this?', author={'username': 'octo'}, position=bare)]},
                              {'id': 'e', 'notes': [dict(note, id=35, body='Before the push', author={'username': 'octo'}, position=earlier)]}]))
            sys.exit(0)
        print(json.dumps([
            {'id': 'a', 'notes': [{'id': 30, 'type': None, 'body': 'Looks good', 'author': {'username': 'octo'}, 'position': None}]}] * 99 + [
            {'id': 'b', 'notes': [dict(note, id=31, body='Why two?', author={'username': 'octo'}),
                                  dict(note, id=32, body='Because.', author={'username': 'me'})]}]))
    else:
        sys.stderr.write('glab: 404 Not Found (HTTP 404)\n')
        sys.exit(1)
elif args[:2] == ['mr', 'diff'] and '--raw' in args:
    sys.stdout.write('\n'.join(['diff --git a/src/app.py b/src/app.py', '--- a/src/app.py', '+++ b/src/app.py', '@@ -1,3 +1,3 @@',
                                ' def value():', '-    return 1', '+    return 2', ' ', '']))
elif args[:2] == ['mr', 'checkout']:
    subprocess.run(['git', 'checkout', '-q', '-b', 'mr-' + args[2]], check=True)
else:
    sys.stderr.write('unknown command\n')
    sys.exit(1)
)py";

bool runGit(const QString& directory, const QStringList& arguments) {
    QProcess process;
    process.setWorkingDirectory(directory);
    process.start(QStringLiteral("git"), arguments);
    return process.waitForFinished(kTimeoutMs) && process.exitCode() == 0;
}

void writeFile(const QString& path, const QByteArray& bytes) {
    QFile file(path);
    QVERIFY(file.open(QIODevice::WriteOnly));
    file.write(bytes);
}

QToolButton* button(QWidget& panel, const QString& text) {
    for (auto* candidate : panel.findChildren<QToolButton*>()) {
        if (candidate->text() == text) {
            return candidate;
        }
    }
    return nullptr;
}

int visibleRows(const QTreeWidget* list) {
    int count = 0;
    for (int i = 0; i < list->topLevelItemCount(); ++i) {
        count += list->topLevelItem(i)->isHidden() ? 0 : 1;
    }
    return count;
}

}  // namespace

class TestPullRequests : public QObject {
    Q_OBJECT

private slots:
    void init() {
        const auto settings = je::openSettings();
        settings->remove(QStringLiteral("pullRequests"));
        qunsetenv("JE_FAKE_GH_SIGNED_OUT");
    }

    void listArgumentsFollowStateAndScope() {
        const QStringList open = je::pullRequestListArguments(je::PullRequestState::Open, je::PullRequestScope::All);
        QCOMPARE(open.mid(0, 4), QStringList({"pr", "list", "--state", "open"}));
        QVERIFY(open.contains("number,title,author,headRefName,baseRefName,isDraft,reviewDecision,updatedAt,url,state"));
        QCOMPARE(open.at(open.indexOf("--limit") + 1), QString("100"));
        QVERIFY(!open.contains("--author") && !open.contains("--search"));
        const QStringList mine = je::pullRequestListArguments(je::PullRequestState::Merged, je::PullRequestScope::Mine);
        QCOMPARE(mine.at(3), QString("merged"));
        QCOMPARE(mine.mid(mine.size() - 2), QStringList({"--author", "@me"}));
        const QStringList review = je::pullRequestListArguments(je::PullRequestState::All, je::PullRequestScope::ReviewRequested);
        QCOMPARE(review.at(3), QString("all"));
        QCOMPARE(review.mid(review.size() - 2), QStringList({"--search", "review-requested:@me"}));
        QCOMPARE(je::pullRequestListArguments(je::PullRequestState::Closed, je::PullRequestScope::All).at(3), QString("closed"));
        QCOMPARE(je::ghAuthStatusArguments(), QStringList({"auth", "status"}));
    }

    void listJsonIsParsedAndAnythingElseRejected() {
        const auto requests = je::parsePullRequests(kListJson);
        QVERIFY(requests);
        QCOMPARE(requests->size(), 2);
        const je::PullRequest& first = requests->at(0);
        QCOMPARE(first.number, 12);
        QCOMPARE(first.title, QString("Add a parser"));
        QCOMPARE(first.author, QString("octocat"));
        QCOMPARE(first.headRef, QString("feature/parser"));
        QCOMPARE(first.baseRef, QString("main"));
        QCOMPARE(first.reviewDecision, QString("REVIEW_REQUIRED"));
        QCOMPARE(first.updated, QDateTime(QDate(2026, 12, 1), QTime(10, 0), QTimeZone::UTC));
        QVERIFY(!first.draft);
        QVERIFY(requests->at(1).draft);
        QCOMPARE(requests->at(1).author, QString("app/dependabot"));
        QVERIFY(je::parsePullRequests("[]")->isEmpty());
        QVERIFY(!je::parsePullRequests("{}"));
        QVERIFY(!je::parsePullRequests("not json"));
        const QByteArray zero = "[{\"number\": 0, \"url\": \"https://github.com/o/r/pull/0\"}]";
        const QByteArray plainHttp = "[{\"number\": 3, \"url\": \"http://github.com/o/r/pull/3\"}]";
        QVERIFY(!je::parsePullRequests(zero));
        QVERIFY(!je::parsePullRequests(plainHttp));
        QVERIFY(!je::parsePullRequests("[1]"));
    }

    void filterMatchesNumberTitleAuthorAndBranches() {
        const je::PullRequest request{12, "Add a parser", "octocat", "feature/parser", "main", false, {}, {}, "https://x", "OPEN"};
        QVERIFY(je::pullRequestMatches(request, ""));
        QVERIFY(je::pullRequestMatches(request, "  "));
        QVERIFY(je::pullRequestMatches(request, "PARSER"));
        QVERIFY(je::pullRequestMatches(request, "octo main"));
        QVERIFY(je::pullRequestMatches(request, "#1"));
        QVERIFY(je::pullRequestMatches(request, "#12"));
        QVERIFY(je::pullRequestMatches(request, "!12"));
        QVERIFY(je::pullRequestMatches(request, "12"));
        QVERIFY(!je::pullRequestMatches(request, "#13"));
        QVERIFY(!je::pullRequestMatches(request, "parser lexer"));
    }

    void detailsReadChecksCommentsAndReviews() {
        QCOMPARE(je::pullRequestViewArguments(12).mid(0, 4), QStringList({"pr", "view", "12", "--json"}));
        const auto details = je::parsePullRequestDetails(kViewJson);
        QVERIFY(details);
        QCOMPARE(details->summary.number, 12);
        QCOMPARE(details->body, QString("Adds a **parser**."));
        QCOMPARE(details->additions, 10);
        QCOMPARE(details->deletions, 2);
        QCOMPARE(details->checks.size(), 6);
        QCOMPARE(details->checks.at(0).name, QString("CI / build"));
        QCOMPARE(details->checks.at(0).link, QString("https://github.com/o/r/actions/runs/1"));
        QVERIFY(details->checks.at(1).link.isEmpty());
        QCOMPARE(details->checks.at(2).name, QString("lint"));
        QCOMPARE(details->checks.at(4).name, QString("ci/legacy"));
        const je::CheckCounts counts = je::countChecks(details->checks);
        QCOMPARE(counts.passed, 1);
        QCOMPARE(counts.failed, 2);
        QCOMPARE(counts.pending, 2);
        QCOMPARE(counts.skipped, 1);
        // 只有行內留言的審查與未送出的審查略過，其餘依時間排序
        // Reviews holding only inline comments and unsent reviews are left out; the rest are in time order.
        QCOMPARE(details->comments.size(), 3);
        QCOMPARE(details->comments.at(0).body, QString("First"));
        QCOMPARE(details->comments.at(1).author, QString("monalisa"));
        QCOMPARE(details->comments.at(1).reviewState, QString("APPROVED"));
        QCOMPARE(details->comments.at(2).body, QString("Second"));
        QVERIFY(!je::parsePullRequestDetails("[]"));
        const QByteArray fileLink = "{\"number\": 1, \"url\": \"file:///etc/passwd\"}";
        QVERIFY(!je::parsePullRequestDetails(fileLink));
    }

    void unifiedDiffIsSplitPerFile() {
        QCOMPARE(je::pullRequestDiffArguments(4), QStringList({"pr", "diff", "4", "--color=never"}));
        QCOMPARE(je::pullRequestFilesArguments(4), QStringList({"pr", "diff", "4", "--name-only"}));
        QCOMPARE(je::parseChangedFiles("a.py\r\nb/c.txt\n\na.py\n"), QStringList({"a.py", "b/c.txt"}));
        const QList<je::FileDiff> files = je::splitUnifiedDiff(QString::fromUtf8(kDiff));
        QStringList paths;
        for (const auto& file : files) {
            paths.append(file.path);
        }
        QCOMPARE(paths, QStringList({"src/app.py", "README.md", "old.txt", "b.txt", "logo.png", "my notes.txt", QString::fromUtf8("na\xc3\xafve.txt")}));
        QCOMPARE(files.at(0).oldPath, QString("src/app.py"));
        QVERIFY(files.at(0).text.startsWith("diff --git a/src/app.py"));
        QVERIFY(files.at(0).text.endsWith("\\ No newline at end of file"));
        QVERIFY(files.at(1).oldPath.isEmpty());
        QCOMPARE(files.at(3).oldPath, QString("a.txt"));
        QVERIFY(je::splitUnifiedDiff("").isEmpty());
        QVERIFY(je::splitUnifiedDiff("not a diff\n").isEmpty());
    }

    void diffSidesRebuildBeforeAndAfter() {
        const QList<je::FileDiff> files = je::splitUnifiedDiff(QString::fromUtf8(kDiff));
        const je::DiffSides app = je::diffSides(files.at(0).text);
        QVERIFY(app.hasHunks);
        QCOMPARE(app.before, QString::fromUtf8("def value():\n    return 1\n\n⋯\n-- trailing comment"));
        QCOMPARE(app.after, QString::fromUtf8("def value():\n    return 2\n\n⋯\n# trailing comment"));
        const je::DiffSides added = je::diffSides(files.at(1).text);
        QVERIFY(added.before.isEmpty());
        QCOMPARE(added.after, QString("# Demo"));
        QVERIFY(!je::diffSides(files.at(4).text).hasHunks);
        QCOMPARE(je::diffSides("@@ -1 +1 @@\r\n-a\r\n+b\r\n").after, QString("b"));
    }

    void createArgumentsKeepValuesInOneArgument() {
        const QStringList arguments = je::pullRequestCreateArguments({"main", "feature/x", "  -Fix\nthings ", true});
        QCOMPARE(arguments, QStringList({"pr", "create", "--base=main", "--head=feature/x", "--title=-Fix things", "--body-file=-", "--draft"}));
        QVERIFY(!je::pullRequestCreateArguments({"main", "feature/x", "Title", false}).contains("--draft"));
        QVERIFY(je::pullRequestCreateArguments({"-main", "x", "Title", false}).isEmpty());
        QVERIFY(je::pullRequestCreateArguments({"main", "x", "   ", false}).isEmpty());
        QVERIFY(je::pullRequestCreateArguments({"main", "a b", "Title", false}).isEmpty());
        QCOMPARE(je::pullRequestCheckoutArguments(7), QStringList({"pr", "checkout", "7"}));
    }

    void branchNamesAreValidatedAndListed() {
        for (const QString& name : {QString("main"), QString("feature/x"), QString("release-1.2"), QString::fromUtf8("修正")}) {
            QVERIFY2(je::validBranchName(name), qPrintable(name));
        }
        for (const QString& name : {QString(), QString("-x"), QString("a b"), QString("a..b"), QString("x.lock"), QString("x/"),
                                    QString("a:b"), QString("a\tb"), QString(256, u'a')}) {
            QVERIFY2(!je::validBranchName(name), qPrintable(name));
        }
        QCOMPARE(je::parseRemoteBranchNames("HEAD\nmain\ndev\nmain\n-bad\n\n"), QStringList({"main", "dev"}));
        QCOMPARE(je::defaultBaseBranch({"dev", "master", "x"}), QString("master"));
        QCOMPARE(je::defaultBaseBranch({"dev", "main"}), QString("main"));
        QCOMPARE(je::defaultBaseBranch({"dev", "x"}), QString("dev"));
        QVERIFY(je::defaultBaseBranch({}).isEmpty());
    }

    void ghFailuresAreClassified() {
        QVERIFY(je::classifyGhFailure("To get started with GitHub CLI, please run:  gh auth login") == je::GhFailure::NotSignedIn);
        QVERIFY(je::classifyGhFailure("HTTP 401: Bad credentials (https://api.github.com/graphql)") == je::GhFailure::NotSignedIn);
        QVERIFY(je::classifyGhFailure("none of the git remotes configured for this repository point to a known GitHub host. "
                                      "To tell gh about a new GitHub host, please use `gh auth login`")
                == je::GhFailure::NoGitHubRemote);
        QVERIFY(je::classifyGhFailure("no git remotes found") == je::GhFailure::NoGitHubRemote);
        QVERIFY(je::classifyGhFailure("error connecting to api.github.com") == je::GhFailure::Other);
    }

    void theForgeComesFromTheRemoteHosts() {
        const auto forge = [](const char* remotes) { return je::forgeOfRemotes(remotes); };
        QVERIFY(forge("origin\tgit@github.com:o/r.git (fetch)\norigin\tgit@github.com:o/r.git (push)\n") == je::Forge::GitHub);
        QVERIFY(forge("origin\thttps://gitlab.com/o/r.git (fetch)\n") == je::Forge::GitLab);
        QVERIFY(forge("origin\tssh://git@gitlab.example.com:2222/o/r.git (fetch)\n") == je::Forge::GitLab);
        // origin 優先；路徑裡的字不算主機 / origin comes first, and a word in the path is not the host.
        QVERIFY(forge("backup\thttps://github.com/o/r (fetch)\norigin\tgit@gitlab.com:o/r.git (fetch)\n") == je::Forge::GitLab);
        QVERIFY(forge("origin\tC:/work/r (fetch)\nupstream\thttps://github.com/o/r (fetch)\n") == je::Forge::GitHub);
        QVERIFY(!forge("origin\thttps://git.example.com/mirror/github (fetch)\n"));
        QVERIFY(!forge(""));
    }

    void mergeRequestsUseTheRestFields() {
        const QStringList mine = je::mergeRequestListArguments(je::PullRequestState::Open, je::PullRequestScope::Mine);
        QCOMPARE(mine, QStringList({"api", "projects/:fullpath/merge_requests?state=opened&scope=created_by_me&order_by=updated_at&sort=desc&per_page=100"}));
        QVERIFY(je::mergeRequestListArguments(je::PullRequestState::All, je::PullRequestScope::ReviewRequested).at(1).contains("state=all&scope=reviews_for_me"));
        QCOMPARE(je::pipelineJobsArguments({5, 0}).at(1), QString("projects/:fullpath/pipelines/5/jobs?per_page=100"));
        const QByteArray merged = "[{\"iid\": 3, \"title\": \"T\", \"web_url\": \"http://gitlab.local/3\", \"state\": \"merged\", "
                                  "\"detailed_merge_status\": \"not_approved\"}]";
        const auto list = je::parseMergeRequests(merged);
        QVERIFY(list);
        QCOMPARE(list->first().state, QString("MERGED"));
        QVERIFY(list->first().reviewDecision.isEmpty());
        const QByteArray object = "{\"message\": \"404 Project Not Found\"}";
        const QByteArray badLink = "[{\"iid\": 3, \"web_url\": \"file:///x\"}]";
        QVERIFY(!je::parseMergeRequests(object));
        QVERIFY(!je::parseMergeRequests(badLink));
        QVERIFY(!je::parseMergeRequestDetails(object));
        QVERIFY(je::parsePipelineJobs(object).isEmpty());
        QVERIFY(je::parseMergeRequestNotes("not json").isEmpty());
    }

    void mergeRequestBodiesAndFailures() {
        const QJsonObject body = QJsonDocument::fromJson(je::mergeRequestCreateBody({"main", "feature/x", " Fix\nit ", true}, "a \"b\"")).object();
        QCOMPARE(body.value("title").toString(), QString("Draft: Fix it"));
        QCOMPARE(body.value("source_branch").toString(), QString("feature/x"));
        QCOMPARE(body.value("target_branch").toString(), QString("main"));
        QCOMPARE(body.value("description").toString(), QString("a \"b\""));
        QVERIFY(je::mergeRequestCreateBody({"-main", "x", "Title", false}, {}).isEmpty());
        QVERIFY(je::mergeRequestCreateBody({"main", "x", " ", false}, {}).isEmpty());
        QVERIFY(je::classifyGlabFailure("none of the git remotes configured for this repository point to a known GitLab host. "
                                        "Please use `glab auth login` to authenticate")
                == je::GhFailure::NoGitHubRemote);
        QVERIFY(je::classifyGlabFailure("glab: 401 Unauthorized (HTTP 401)") == je::GhFailure::NotSignedIn);
        QVERIFY(je::classifyGlabFailure("glab: 500 (HTTP 500)") == je::GhFailure::Other);
    }

    void gitLabMergeRequestsUseTheSamePanel() {
        const QString python = qEnvironmentVariable("JEDITOR_TEST_PYTHON");
        if (python.isEmpty() || !QFile::exists(python) || QStandardPaths::findExecutable("git").isEmpty()) {
            QSKIP("needs git and a test interpreter (JEDITOR_TEST_PYTHON)");
        }
        QTemporaryDir project;
        QTemporaryDir remote;
        QTemporaryDir tools;
        const QString root = project.path();
        QVERIFY(runGit(root, {"init", "-q", "-b", "feature"}));
        QVERIFY(runGit(root, {"-c", "user.name=T", "-c", "user.email=t@example.invalid", "-c", "commit.gpgsign=false", "commit", "-q",
                              "--allow-empty", "-m", "first"}));
        QVERIFY(runGit(remote.path(), {"init", "-q", "--bare"}));
        QVERIFY(runGit(root, {"remote", "add", "origin", "git@gitlab.example.com:o/r.git"}));
        QVERIFY(runGit(root, {"remote", "set-url", "--push", "origin", remote.path()}));
        const QString script = tools.filePath("glab_fake.py");
        writeFile(script, kFakeGlab);
        const QString log = tools.filePath("create.json");
        qputenv("JE_FAKE_GH_LOG", QFile::encodeName(log));
        je::GitRepository repository;
        repository.setProjectRoot(root);
        QTRY_VERIFY_WITH_TIMEOUT(repository.isValid() && repository.status().branch == "feature", kTimeoutMs);
        je::PullRequestsPanel panel(&repository, {}, {python, script});
        QSignalSpy messages(&panel, &je::PullRequestsPanel::message);
        panel.show();
        auto* list = panel.findChild<QTreeWidget*>("pullRequestList");
        QTRY_COMPARE_WITH_TIMEOUT(list->topLevelItemCount(), 2, kTimeoutMs);
        QCOMPARE(list->headerItem()->text(0), QString("Merge Request"));
        QCOMPARE(list->topLevelItem(0)->text(0), QString("!7 Add parser"));
        QCOMPARE(list->topLevelItem(0)->text(4), QString("Review required"));
        QCOMPARE(list->topLevelItem(1)->text(3), QString("Draft"));
        QTRY_COMPARE_WITH_TIMEOUT(panel.findChild<QLabel*>("pullRequestHeading")->text(), QString("!7 Add parser"), kTimeoutMs);
        auto* meta = panel.findChild<QLabel*>("pullRequestMeta");
        QTRY_VERIFY_WITH_TIMEOUT(meta->text().contains("Checks: 1 passed, 1 failed, 0 pending, 0 skipped"), kTimeoutMs);
        QVERIFY2(!meta->text().contains(QString::fromUtf8("−")), qPrintable(meta->text()));
        auto* checks = panel.findChild<QTreeWidget*>("pullRequestChecks");
        QCOMPARE(checks->topLevelItem(0)->text(0), QString("build / build"));
        QVERIFY(checks->topLevelItem(0)->toolTip(0).isEmpty());
        auto* comments = panel.findChild<QTextBrowser*>("pullRequestComments");
        QTRY_VERIFY_WITH_TIMEOUT(comments->toPlainText().contains("Looks good"), kTimeoutMs);
        QVERIFY(comments->toPlainText().contains(QString::fromUtf8("hubot · approved")) && !comments->toPlainText().contains("added 1 commit"));
        auto* files = panel.findChild<QTreeWidget*>("pullRequestFiles");
        QTRY_COMPARE_WITH_TIMEOUT(files->topLevelItemCount(), 1, kTimeoutMs);
        checkFileDiff(panel, files);
        QTRY_VERIFY(button(panel, "Checkout")->isEnabled());
        button(panel, "Checkout")->click();
        QTRY_COMPARE_WITH_TIMEOUT(repository.status().branch, QString("mr-7"), kTimeoutMs);
        createMergeRequest(panel, messages, log);
    }

    void gitLabLogsAndLineCommentsAreReadToo() {
        const QString python = qEnvironmentVariable("JEDITOR_TEST_PYTHON");
        if (python.isEmpty() || !QFile::exists(python) || QStandardPaths::findExecutable("git").isEmpty()) {
            QSKIP("needs git and a test interpreter (JEDITOR_TEST_PYTHON)");
        }
        QTemporaryDir project;
        QTemporaryDir tools;
        QVERIFY(runGit(project.path(), {"init", "-q", "-b", "parser"}));
        QVERIFY(runGit(project.path(), {"remote", "add", "origin", "git@gitlab.example.com:o/r.git"}));
        const QString script = tools.filePath("glab_fake.py");
        writeFile(script, kFakeGlab);
        je::GitRepository repository;
        repository.setProjectRoot(project.path());
        QTRY_VERIFY_WITH_TIMEOUT(repository.isValid(), kTimeoutMs);
        je::PullRequestsPanel panel(&repository, {}, {python, script});
        QSignalSpy reviewed(&panel, &je::PullRequestsPanel::reviewRequested);
        panel.show();
        auto* threads = panel.findChild<QTreeWidget*>("pullRequestThreads");
        QTRY_COMPARE_WITH_TIMEOUT(threads->topLevelItemCount(), 4, kTimeoutMs);
        QCOMPARE(threads->topLevelItem(0)->text(0), QString("src/app.py:1-2"));
        QCOMPARE(threads->topLevelItem(1)->text(0), QString("src/app.py:2"));
        // 沒有附位置的等差異來了才知道 / The place that was not given is known once the diff has arrived.
        QTRY_COMPARE_WITH_TIMEOUT(threads->topLevelItem(2)->text(0), QString("src/app.py:2"), kTimeoutMs);
        QCOMPARE(threads->topLevelItem(2)->text(2), QString("Open"));
        // 寫在推送之前的版本上：說明程式碼改過，不猜行號 / Written on the version before a push: it says so, and no line is guessed.
        QCOMPARE(threads->topLevelItem(3)->text(0), QString("src/app.py"));
        QCOMPARE(threads->topLevelItem(3)->text(2), QString("Code changed since"));
        QVERIFY(panel.findChild<QPlainTextEdit*>("pullRequestThreadText")->toPlainText().contains("comments on !7 (branch parser)"));
        // 目前就在那個分支上，可以放進審查 / That branch is checked out, so they can go into the review.
        panel.findChild<QPushButton*>("reviewThreads")->click();
        QCOMPARE(reviewed.size(), 1);
        const auto comments = reviewed.first().at(0).value<QList<je::ReviewComment>>();
        QCOMPARE(comments.size(), 1);
        QCOMPARE(comments.first().text, QString("octo: Why two?\nme: Because."));
        QCOMPARE(comments.first().source, QString("https://gitlab.example.com/o/r/-/merge_requests/7#note_31"));
        auto* tabs = panel.findChild<QTabWidget*>();
        tabs->setCurrentIndex(3);
        QTRY_COMPARE_WITH_TIMEOUT(panel.findChild<QPlainTextEdit*>("pullRequestLog")->toPlainText(), QString("flake8 .\nE501 line too long"), kTimeoutMs);

        // 後面的頁讀不到時，讀到的照樣列出，也說明還有 / When a later page fails, what was read is listed and the rest is mentioned.
        qputenv("JE_FAKE_GLAB_NO_SECOND_PAGE", "1");
        const auto restore = qScopeGuard([] { qunsetenv("JE_FAKE_GLAB_NO_SECOND_PAGE"); });
        je::PullRequestsPanel partial(&repository, {}, {python, script});
        partial.show();
        QTRY_COMPARE_WITH_TIMEOUT(partial.findChild<QTreeWidget*>("pullRequestThreads")->topLevelItemCount(), 1, kTimeoutMs);
        const auto labels = partial.findChildren<QLabel*>();
        QVERIFY(std::any_of(labels.begin(), labels.end(), [](const QLabel* label) { return label->text().startsWith("More line comments could not be loaded"); }));
    }

    // 只在測試自己建立的暫存倉庫裡動作；替身 gh 由 JEDITOR_TEST_PYTHON 執行
    // Only ever touches temporary repositories the test creates; the stand-in gh runs on JEDITOR_TEST_PYTHON.
    void panelListsShowsDetailsChecksOutAndCreates() {
        const QString python = qEnvironmentVariable("JEDITOR_TEST_PYTHON");
        if (python.isEmpty() || !QFile::exists(python) || QStandardPaths::findExecutable("git").isEmpty()) {
            QSKIP("needs git and a test interpreter (JEDITOR_TEST_PYTHON)");
        }
        QTemporaryDir project;
        QTemporaryDir remote;
        QTemporaryDir tools;
        const QString root = project.path();
        QVERIFY(runGit(root, {"init", "-q", "-b", "feature"}));
        QVERIFY(runGit(root, {"config", "user.name", "Test"}));
        QVERIFY(runGit(root, {"config", "user.email", "test@example.invalid"}));
        QVERIFY(runGit(root, {"config", "commit.gpgsign", "false"}));
        writeFile(QDir(root).filePath("a.py"), "x = 1\n");
        QVERIFY(runGit(root, {"add", "a.py"}));
        QVERIFY(runGit(root, {"commit", "-q", "-m", "first"}));
        QVERIFY(runGit(remote.path(), {"init", "-q", "--bare"}));
        QVERIFY(runGit(root, {"remote", "add", "origin", remote.path()}));
        const QString script = tools.filePath("gh_fake.py");
        writeFile(script, kFakeGh);
        const QString log = tools.filePath("create.log");
        qputenv("JE_FAKE_GH_LOG", QFile::encodeName(log));

        je::GitRepository repository;
        repository.setProjectRoot(root);
        QTRY_VERIFY_WITH_TIMEOUT(repository.isValid() && repository.status().branch == "feature", kTimeoutMs);
        je::PullRequestsPanel panel(&repository, {}, {python, script});
        QSignalSpy messages(&panel, &je::PullRequestsPanel::message);
        panel.show();
        auto* list = panel.findChild<QTreeWidget*>("pullRequestList");
        QTRY_COMPARE_WITH_TIMEOUT(list->topLevelItemCount(), 2, kTimeoutMs);
        QCOMPARE(list->topLevelItem(0)->text(0), QString("#7 Add parser"));
        QCOMPARE(list->topLevelItem(1)->text(3), QString("Draft"));
        QCOMPARE(list->topLevelItem(1)->text(4), QString("Approved"));
        QVERIFY(panel.findChild<QLabel*>("pullRequestStatus")->text().contains("2"));

        auto* filter = panel.findChild<QLineEdit*>();
        filter->setText("docs");
        QCOMPARE(visibleRows(list), 1);
        filter->clear();
        QCOMPARE(visibleRows(list), 2);

        // 第一筆自動選取並載入詳細資料 / The first row is selected and its details load.
        auto* heading = panel.findChild<QLabel*>("pullRequestHeading");
        QTRY_COMPARE_WITH_TIMEOUT(heading->text(), QString("#7 Add parser"), kTimeoutMs);
        const QString meta = panel.findChild<QLabel*>("pullRequestMeta")->text();
        QVERIFY2(meta.contains("me wants to merge parser into main"), qPrintable(meta));
        QVERIFY2(meta.contains("Checks: 1 passed, 2 failed, 0 pending, 0 skipped"), qPrintable(meta));
        QVERIFY(panel.findChild<QTextBrowser*>("pullRequestDescription")->toPlainText().contains("Adds a parser."));
        const QString comments = panel.findChild<QTextBrowser*>("pullRequestComments")->toPlainText();
        QVERIFY2(comments.contains("Looks good") && comments.contains("hubot · approved"), qPrintable(comments));
        QCOMPARE(panel.findChild<QTreeWidget*>("pullRequestChecks")->topLevelItemCount(), 3);
        handOverFailedCheck(panel);
        handOverLineComments(panel, messages);
        auto* files = panel.findChild<QTreeWidget*>("pullRequestFiles");
        QTRY_COMPARE_WITH_TIMEOUT(files->topLevelItemCount(), 2, kTimeoutMs);

        checkFileDiff(panel, files);

        auto* scope = panel.findChild<QComboBox*>("pullRequestScope");
        scope->setCurrentIndex(1);
        QTRY_COMPARE_WITH_TIMEOUT(list->topLevelItemCount(), 1, kTimeoutMs);
        QCOMPARE(je::openSettings()->value("pullRequests/scope").toInt(), 1);

        checkoutAndCreate(panel, repository, messages, log);
    }

    void signedOutCliIsReported() {
        const QString python = qEnvironmentVariable("JEDITOR_TEST_PYTHON");
        if (python.isEmpty() || !QFile::exists(python) || QStandardPaths::findExecutable("git").isEmpty()) {
            QSKIP("needs git and a test interpreter (JEDITOR_TEST_PYTHON)");
        }
        QTemporaryDir project;
        QTemporaryDir tools;
        QVERIFY(runGit(project.path(), {"init", "-q", "-b", "main"}));
        const QString script = tools.filePath("gh_fake.py");
        writeFile(script, kFakeGh);
        qputenv("JE_FAKE_GH_SIGNED_OUT", "1");
        je::GitRepository repository;
        repository.setProjectRoot(project.path());
        QTRY_VERIFY_WITH_TIMEOUT(repository.isValid(), kTimeoutMs);
        je::PullRequestsPanel panel(&repository, {}, {python, script});
        panel.show();
        QTRY_VERIFY_WITH_TIMEOUT(panel.findChild<QLabel*>("pullRequestStatus")->text().contains("gh auth login"), kTimeoutMs);
        QCOMPARE(panel.findChild<QTreeWidget*>("pullRequestList")->topLevelItemCount(), 0);
        // 換專案：清單清空，訊息改成要先開 Git 專案 / A project change empties the list and asks for a Git project.
        repository.setProjectRoot({});
        QTRY_VERIFY(panel.findChild<QLabel*>("pullRequestStatus")->text().contains("Open a project"));
        qunsetenv("JE_FAKE_GH_SIGNED_OUT");
    }

private:
    // 整次執行還沒結束，紀錄改從那一個工作讀；選了失敗的檢查就會自己讀
    // The run is still going, so the log comes from that one job; selecting the failed check is enough to read it.
    void handOverFailedCheck(je::PullRequestsPanel& panel) {
        QSignalSpy sent(&panel, &je::PullRequestsPanel::sendRequested);
        auto* send = panel.findChild<QPushButton*>("sendCheck");
        QVERIFY(!send->isEnabled());
        panel.findChild<QTabWidget*>()->setCurrentIndex(3);
        auto* log = panel.findChild<QPlainTextEdit*>("pullRequestLog");
        QTRY_COMPARE_WITH_TIMEOUT(log->toPlainText(), QString("ctest\ntest_parser failed"), kTimeoutMs);
        QVERIFY(send->isEnabled());
        send->click();
        QCOMPARE(sent.size(), 1);
        const QString text = sent.first().at(0).toString();
        QVERIFY2(text.contains("\"CI / test\" fails for #7 (branch parser)") && text.endsWith("ctest\ntest_parser failed\n"), qPrintable(text));
        // 只交出選取的部分 / Only the selected part is handed over.
        log->moveCursor(QTextCursor::Start);
        log->moveCursor(QTextCursor::EndOfLine, QTextCursor::KeepAnchor);
        send->click();
        QVERIFY(sent.last().at(0).toString().endsWith("log:\n\nctest\n"));
        // 紀錄在別的服務 / Another service keeps the log.
        auto* checks = panel.findChild<QTreeWidget*>("pullRequestChecks");
        checks->setCurrentItem(checks->topLevelItem(2));
        QVERIFY(log->toPlainText().isEmpty() && !send->isEnabled());
        QVERIFY(panel.findChild<QLabel*>("pullRequestLogNote")->text().contains("Another service"));
    }

    void handOverLineComments(je::PullRequestsPanel& panel, QSignalSpy& messages) {
        QSignalSpy sent(&panel, &je::PullRequestsPanel::sendRequested);
        QSignalSpy reviewed(&panel, &je::PullRequestsPanel::reviewRequested);
        auto* tabs = panel.findChild<QTabWidget*>();
        auto* threads = panel.findChild<QTreeWidget*>("pullRequestThreads");
        QTRY_COMPARE_WITH_TIMEOUT(threads->topLevelItemCount(), 3, kTimeoutMs);
        QCOMPARE(tabs->tabText(2), QString("Line Comments (2)"));
        // 已經解決的排在最後 / The resolved one comes last.
        QCOMPARE(threads->topLevelItem(2)->text(2), QString("Resolved"));
        auto* shown = panel.findChild<QPlainTextEdit*>("pullRequestThreadText");
        QVERIFY(shown->toPlainText().endsWith("src/app.py:2\n>     return 2\nocto: Why two?\n"));
        QVERIFY(shown->toPlainText().contains("Other people wrote this text."));
        threads->topLevelItem(1)->setSelected(true);
        panel.findChild<QPushButton*>("sendThreads")->click();
        QCOMPARE(sent.size(), 1);
        QCOMPARE(sent.first().at(0).toString(), shown->toPlainText());
        QVERIFY(shown->toPlainText().contains("Typo") && !shown->toPlainText().contains("Old remark"));
        // 在別的分支上，行號對不起來 / On another branch the lines would not fit.
        panel.findChild<QPushButton*>("reviewThreads")->click();
        QCOMPARE(reviewed.size(), 0);
        QVERIFY(messages.last().at(0).toString().startsWith("Check out parser first"));
    }

    void createMergeRequest(je::PullRequestsPanel& panel, QSignalSpy& messages, const QString& log) {
        auto* timer = new QTimer(&panel);
        connect(timer, &QTimer::timeout, &panel, [timer] {
            auto* dialog = qobject_cast<QDialog*>(QApplication::activeModalWidget());
            if (!dialog || dialog->objectName() != "createPullRequestDialog") {
                return;
            }
            timer->stop();
            QCOMPARE(dialog->windowTitle(), QString("Create Merge Request"));
            dialog->findChild<QComboBox*>("createBase")->setCurrentText("main");
            dialog->findChild<QPlainTextEdit*>("createBody")->setPlainText("Line one\nLine two");
            dialog->accept();
        });
        timer->start(20);
        QTRY_VERIFY(button(panel, "Create Merge Request…")->isEnabled());
        button(panel, "Create Merge Request…")->click();
        const QString created = "Created merge request https://gitlab.example.com/o/r/-/merge_requests/9";
        QTRY_VERIFY_WITH_TIMEOUT(!messages.isEmpty() && messages.last().at(0).toString() == created, kTimeoutMs);
        QFile file(log);
        QVERIFY(file.open(QIODevice::ReadOnly));
        const QJsonObject sent = QJsonDocument::fromJson(file.readAll()).object();
        QCOMPARE(sent.value("source_branch").toString(), QString("mr-7"));
        QCOMPARE(sent.value("description").toString(), QString("Line one\nLine two"));
    }

    // 雙擊檔案：並排顯示由差異區塊拼出的前後版本 / Double-clicking a file shows the before and after rebuilt from its hunks.
    void checkFileDiff(je::PullRequestsPanel& panel, QTreeWidget* files) {
        emit files->itemActivated(files->topLevelItem(0), 0);
        QTRY_VERIFY_WITH_TIMEOUT(panel.findChild<QDialog*>() != nullptr, kTimeoutMs);
        auto* diff = panel.findChild<QDialog*>();
        QVERIFY(diff->windowTitle().contains("src/app.py"));
        auto* left = diff->findChild<QPlainTextEdit*>("diffLeft");
        auto* right = diff->findChild<QPlainTextEdit*>("diffRight");
        QVERIFY(left && right);
        QTRY_VERIFY_WITH_TIMEOUT(left->toPlainText().contains("return 1") && right->toPlainText().contains("return 2"), kTimeoutMs);
        QVERIFY(!left->toPlainText().contains("return 2"));
        delete diff;
    }

    void checkoutAndCreate(je::PullRequestsPanel& panel, je::GitRepository& repository, QSignalSpy& messages, const QString& log) {
        QTRY_VERIFY(button(panel, "Checkout")->isEnabled());
        button(panel, "Checkout")->click();
        QTRY_COMPARE_WITH_TIMEOUT(repository.status().branch, QString("pr-7"), kTimeoutMs);
        QTRY_VERIFY(!messages.isEmpty() && messages.last().at(0).toString() == "Checked out #7");

        // 新分支沒有上游：先推送到 origin，再以標準輸入傳本文建立 / The new branch has no upstream: it is pushed to
        // origin first, then created with the body on standard input.
        auto* timer = new QTimer(&panel);
        connect(timer, &QTimer::timeout, &panel, [timer] {
            auto* dialog = qobject_cast<QDialog*>(QApplication::activeModalWidget());
            if (!dialog || dialog->objectName() != "createPullRequestDialog") {
                return;
            }
            timer->stop();
            QVERIFY(dialog->findChild<QCheckBox*>("createPush")->isChecked());
            QCOMPARE(dialog->findChild<QLineEdit*>("createTitle")->text(), QString("first"));
            dialog->findChild<QComboBox*>("createBase")->setCurrentText("main");
            dialog->findChild<QLineEdit*>("createTitle")->setText("-Add parser");
            dialog->findChild<QPlainTextEdit*>("createBody")->setPlainText("Line one\nLine two");
            dialog->accept();
        });
        timer->start(20);
        QTRY_VERIFY(button(panel, "Create Pull Request…")->isEnabled());
        button(panel, "Create Pull Request…")->click();
        QTRY_VERIFY_WITH_TIMEOUT(QFile::exists(log), kTimeoutMs);
        QTRY_VERIFY_WITH_TIMEOUT(!messages.isEmpty() && messages.last().at(0).toString() == "Created pull request https://github.com/o/r/pull/9",
                                 kTimeoutMs);
        QFile file(log);
        QVERIFY(file.open(QIODevice::ReadOnly));
        const QString recorded = QString::fromUtf8(file.readAll()).replace("\r\n", "\n");
        QCOMPARE(recorded, QString("pr\ncreate\n--base=main\n--head=pr-7\n--title=-Add parser\n--body-file=-\n--\nLine one\nLine two"));
        QTRY_COMPARE_WITH_TIMEOUT(repository.status().upstream, QString("origin/pr-7"), kTimeoutMs);
    }
};

QTEST_MAIN(TestPullRequests)
#include "test_pull_requests.moc"
