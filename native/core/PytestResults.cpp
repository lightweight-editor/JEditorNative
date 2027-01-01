#include "core/PytestResults.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSaveFile>
#include <QSet>
#include <QRegularExpression>
#include <QXmlStreamReader>

#include "core/LspTypes.h"
#include "core/TestRunnerScript.h"

namespace je {

namespace {

// 由 pytest 本身告知組態的根目錄，不覆寫使用者的探索規則。
// Let pytest report the configured root without changing project discovery.
constexpr char kPytestEntry[] = R"py(import os, sys
from functools import lru_cache
import pytest
launch = os.getcwd()
root_file = os.path.abspath(sys.argv.pop(1))
targets = sys.argv.pop(1)
requested = []
if targets:
    with open(targets, encoding="utf-8", newline="") as stream:
        requested = stream.read().split("\0")
        sys.argv.extend(requested)

MAX_STEPS = 5000
MAX_BYTES = 4 * 1024 * 1024

@lru_cache()
def relative_file(path):
    return os.path.relpath(path, launch).replace(os.sep, "/")

def node_key(item):
    _, sep, parts = item.nodeid.partition("::")
    return relative_file(str(item.fspath)) + sep + parts

class Sequence:
    stream = None

    def write(self, *fields):
        if self.stream is None:
            return
        try:
            row = ("\t".join(map(str, fields)) + "\n").encode("utf-8")
            overflow = b"too-large\n"
            if len(row) + len(overflow) > self.remaining:
                self.stream.write(overflow)
                self.stream.close()
                self.stream = None
                return
            self.remaining -= self.stream.write(row)
            if fields[0] == "start":
                self.stream.flush()
        except (OSError, UnicodeError):
            self.stream = None

    def stop(self, *fields):
        self.write(*fields)
        if self.stream:
            try:
                self.stream.close()
            except OSError:
                pass
            self.stream = None

    def pytest_configure(self, config):
        try:
            self.stream = open(root_file + ".events", "xb")
        except OSError:
            return
        self.remaining = MAX_BYTES
        self.indices = {}
        self.active = {}
        self.write("pytest/1", len(requested))
        if (getattr(config.option, "numprocesses", None) or hasattr(config, "workerinput")
                or getattr(config.option, "forked", False) or getattr(config.option, "dist", "no") != "no"):
            self.stop("parallel")

    def pytest_deselected(self, items):
        if items:
            self.write("deselected")

    def pytest_collection_finish(self, session):
        if self.stream is None:
            return
        if len(session.items) > MAX_STEPS or len(requested) > MAX_STEPS:
            self.stop("too-many")
            return
        try:
            for index, item in enumerate(session.items):
                key = node_key(item)
                if any(c in key for c in "\t\r\n\0"):
                    self.stop("invalid")
                    return
                self.indices.setdefault(item.nodeid, []).append(index)
                self.write("collect", key)
            for indices in self.indices.values():
                indices.reverse()
            if self.stream:
                self.stream.flush()
        except Exception:
            self.stop("invalid")

    def pytest_runtest_logstart(self, nodeid):
        if self.stream is None:
            return
        if nodeid in self.active:
            self.stop("overlap")
        elif not self.indices.get(nodeid):
            self.stop("retry" if nodeid in self.indices else "invalid")
        else:
            index = self.active[nodeid] = self.indices[nodeid].pop()
            self.write("start", index)

    def pytest_runtest_logreport(self, report):
        if self.stream is None:
            return
        if hasattr(report, "worker_id") or hasattr(report, "node"):
            self.stop("parallel")
        elif hasattr(report, "rerun") or report.outcome == "rerun":
            self.stop("retry")
        elif report.when in ("setup", "call", "teardown") and report.outcome in ("passed", "failed", "skipped"):
            self.write(report.when, self.active.get(report.nodeid, -1), report.outcome)
        else:
            self.stop("invalid")

    def pytest_runtest_logfinish(self, nodeid):
        if self.stream:
            self.write("finish", self.active.pop(nodeid, -1))

    def pytest_sessionfinish(self, exitstatus):
        self.stop("end", int(exitstatus))

class ProjectRoot:
    def pytest_configure(self, config):
        root = getattr(config, "rootpath", None) or config.rootdir
        with open(root_file, "x", encoding="utf-8") as stream:
            stream.write(str(root))

    def pytest_collection_finish(self, session):
        try:
            self.record(session)
        except Exception:
            pass

    def record(self, session):
        import json, inspect
        config = session.config
        cases = {}
        for item in session.items[:MAX_STEPS]:
            info = getattr(item, "_fixtureinfo", None)
            if info is None:
                continue
            fixtures = set()
            for entries in info.name2fixturedefs.values():
                for entry in entries or ():
                    source = inspect.getsourcefile(entry.func)
                    fixtures.add(os.path.abspath(source) if source else "")
            if "::" in item.nodeid:
                cases[node_key(item)] = sorted(fixtures)
        ini = getattr(config, "inipath", None) or getattr(config, "inifile", None)
        tags = [sys.executable, sys.version, pytest.__version__, sys.prefix]
        with open(root_file + ".cases", "x", encoding="utf-8") as stream:
            json.dump([tags, str(ini) if ini else "", cases], stream)

raise SystemExit(pytest.main(plugins=[ProjectRoot(), Sequence()]))
)py";

constexpr qint64 kReportBytes = 64 * 1024 * 1024;
constexpr int kMaxCases = 100000;
constexpr qsizetype kMaxDetails = 32768;
constexpr qsizetype kMaxCharacters = 16 * 1024 * 1024;
constexpr qint64 kMaxRootFileBytes = 128 * 1024;
// 顯示的指令只列出前幾個重跑目標，完整清單放在目標檔裡。
// The displayed command lists only the first rerun targets; the whole list lives in the targets file.
constexpr qsizetype kDisplayedTargets = 10;

}  // namespace

QStringList pytestSelectionOptions(const QStringList& arguments, qsizetype from) {
    QStringList options;
    for (qsizetype i = from; i < arguments.size() && arguments[i] != QStringLiteral("--"); ++i) {
        const QString& option = arguments.at(i);
        if ((option == QStringLiteral("-c") || option == QStringLiteral("--config-file") || option == QStringLiteral("--rootdir")
             || option == QStringLiteral("--confcutdir") || option == QStringLiteral("-o")
             || option == QStringLiteral("--override-ini")) && i + 1 < arguments.size()) {
            options.append(option);
            options.append(arguments.at(++i));
        } else if (option.startsWith(QStringLiteral("--config-file=")) || option.startsWith(QStringLiteral("--rootdir="))
                   || option.startsWith(QStringLiteral("--confcutdir=")) || option.startsWith(QStringLiteral("--override-ini="))) {
            options.append(option);
        }
    }
    return options;
}

namespace {

QString writeTargets(const QString& path, const QStringList& targets) {
    QFile file(path);
    if (!file.open(QIODevice::WriteOnly | QIODevice::NewOnly)) {
        return file.errorString();
    }
    bool first = true;
    for (const auto& target : targets) {
        const QByteArray bytes = target.toUtf8();
        if ((!first && !file.putChar('\0')) || file.write(bytes) != bytes.size()) {
            return file.errorString();
        }
        first = false;
    }
    return file.flush() ? QString() : file.errorString();
}

// pytest 的 classname 是「模組路徑.類別」：去掉由檔名推出的模組部分，剩下的就是類別
// pytest's classname is "module.path.Class": drop the module part implied by the file and the class remains.
QString classFrom(const QString& classname, const QString& file) {
    QString module = file;
    if (module.endsWith(QStringLiteral(".py"))) {
        module.chop(3);
    }
    module.replace(u'/', u'.');
    if (classname == module) {
        return {};
    }
    return classname.startsWith(module + u'.') ? classname.mid(module.size() + 1) : QString();
}

void readOutcome(QXmlStreamReader& reader, TestCaseResult& result, bool& consistent) {
    bool hasOutcome = false;
    while (reader.readNextStartElement()) {
        const QStringView element = reader.name();
        const QString message = reader.attributes().value("message").toString();
        if (element == QStringLiteral("failure")) {
            result.outcome = TestCaseResult::Outcome::Failed;
        } else if (element == QStringLiteral("error")) {
            result.outcome = TestCaseResult::Outcome::Error;
        } else if (element == QStringLiteral("skipped")) {
            result.outcome = TestCaseResult::Outcome::Skipped;
        } else {
            if (element != QStringLiteral("properties") && element != QStringLiteral("system-out")
                && element != QStringLiteral("system-err")) {
                consistent = false;
            }
            reader.skipCurrentElement();
            continue;
        }
        if (hasOutcome) {
            consistent = false;
        }
        hasOutcome = true;
        result.message = message;
        result.details = reader.readElementText(QXmlStreamReader::IncludeChildElements);
    }
}

class ReportPaths {
public:
    ReportPaths() = default;

    // pytest 回報解析過連結的根目錄；macOS 上兩邊都改回 /var 寫法，同一個資料夾才不會變成 ../../private/var/…
    // pytest reports its root with links resolved. On macOS fold both sides back to /var so the same folder does not
    // turn into ../../private/var/….
    ReportPaths(const QString& path, const QString& workingDirectory, const std::function<QString(const QString&)>& toLocal)
        : launch_(withoutSystemAlias(workingDirectory)) {
        QFile file(path + QStringLiteral(".root"));
        if (workingDirectory.isEmpty() || !file.open(QIODevice::ReadOnly) || file.size() > kMaxRootFileBytes) {
            return;
        }
        const QString reported = QString::fromUtf8(file.readAll());
        const QString root = withoutSystemAlias(QDir::fromNativeSeparators(toLocal ? toLocal(reported) : reported));
        if (QDir::isAbsolutePath(root) && launch_.relativeFilePath(root) != QStringLiteral(".")) {
            root_ = QDir(root);
            if (toLocal) {
                // 遠端的根目錄可能在專案上面，所以每個檔案各自換算 / The remote root may lie above the project, so map each file.
                local_ = [reported, toLocal](const QString& file) { return toLocal(reported + u'/' + file); };
            }
        }
    }

    QString atLaunch(const QString& file) {
        if (!root_ || file.isEmpty() || QDir::isAbsolutePath(file)) {
            return file;
        }
        if (previous_ != file) {
            previous_ = file;
            mapped_ = launch_.relativeFilePath(local_ ? local_(file) : root_->absoluteFilePath(file));
        }
        return mapped_;
    }

private:
    QDir launch_;
    std::optional<QDir> root_;
    std::function<QString(const QString&)> local_;
    QString previous_;
    QString mapped_;
};

TestCaseResult readTestCase(QXmlStreamReader& reader, ReportPaths& paths, bool& consistent) {
    const QXmlStreamAttributes attributes = reader.attributes();
    TestCaseResult result;
    const auto file = QDir::fromNativeSeparators(attributes.value("file").toString());
    result.file = paths.atLaunch(file);
    result.name = attributes.value("name").toString();
    result.seconds = attributes.value("time").toDouble();
    bool hasLine = false;
    const int line = attributes.value("line").toInt(&hasLine);
    result.line = hasLine ? line : -1;
    result.className = classFrom(attributes.value("classname").toString(), file);
    QStringList parts = {result.file};
    if (!result.className.isEmpty()) {
        parts.append(result.className.split(u'.'));
    }
    parts.append(result.name);
    result.nodeId = parts.join(QStringLiteral("::"));
    readOutcome(reader, result, consistent);
    return result;
}

}  // namespace

QList<TestCaseResult> parseJUnitXml(const QByteArray& xml) {
    QList<TestCaseResult> results;
    bool consistent = true;
    ReportPaths paths;
    QXmlStreamReader reader(xml);
    while (!reader.atEnd()) {
        reader.readNext();
        if (reader.isStartElement() && reader.name() == QStringLiteral("testcase")) {
            results.append(readTestCase(reader, paths, consistent));
        }
    }
    return reader.hasError() ? QList<TestCaseResult>{} : results;
}

namespace {

bool matchesSummary(const QXmlStreamAttributes& suite, const TestReport& report) {
    const auto matches = [&suite](const char* key, qsizetype count) {
        return suite.value(QLatin1StringView(key)) == QString::number(count);
    };
    return matches("tests", report.cases.size()) && matches("failures", report.summary.failed)
           && matches("errors", report.summary.errors) && matches("skipped", report.summary.skipped);
}

bool retainCase(TestReport& report, TestCaseResult test, QSet<QString>& failed, qsizetype& characters) {
    if (test.details.size() > kMaxDetails) {
        test.details = QStringLiteral("…") + test.details.right(kMaxDetails);
    }
    if (test.message.size() > kMaxDetails) {
        test.message = test.message.left(kMaxDetails) + QStringLiteral("…");
    }
    characters += test.nodeId.size() + test.file.size() + test.name.size() + test.className.size()
                  + test.message.size() + test.details.size();
    if (report.cases.size() >= kMaxCases || characters > kMaxCharacters || test.nodeId.size() > kMaxDetails) {
        return false;
    }
    if ((test.outcome == TestCaseResult::Outcome::Failed || test.outcome == TestCaseResult::Outcome::Error)
        && !test.file.isEmpty() && !failed.contains(test.nodeId)) {
        failed.insert(test.nodeId);
        report.failed.append(test.nodeId);
    }
    report.cases.append(std::move(test));
    return true;
}

TestReport readJUnitReport(const QString& path, const std::atomic_bool& cancel, const QString& workingDirectory,
                          const std::function<QString(const QString&)>& toLocal, bool& consistent) {
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly)) {
        return {};
    }
    using State = TestReport::State;
    if (file.size() > kReportBytes) {
        return {State::TooLarge, {}, {}, {}};
    }
    TestReport report;
    ReportPaths paths(path, workingDirectory, toLocal);
    QSet<QString> failed;
    QXmlStreamReader reader(&file);
    QXmlStreamAttributes suite;
    bool inSuite = false;
    qsizetype characters = 0;
    while (!reader.atEnd()) {
        if (cancel.load(std::memory_order_relaxed)) {
            return {State::Cancelled, {}, {}, {}};
        }
        reader.readNext();
        if (reader.isDTD()) {
            return {State::Invalid, {}, {}, {}};
        }
        if (reader.isStartElement() && reader.name() == QStringLiteral("testsuite")) {
            consistent = consistent && suite.isEmpty() && !reader.attributes().isEmpty();
            suite = reader.attributes();
            inSuite = true;
        } else if (reader.isEndElement() && reader.name() == QStringLiteral("testsuite")) {
            inSuite = false;
        } else if (reader.isStartElement() && reader.name() == QStringLiteral("testcase")) {
            consistent = consistent && inSuite;
            if (!retainCase(report, readTestCase(reader, paths, consistent), failed, characters)) {
                return {State::TooLarge, {}, {}, {}};
            }
        }
    }
    if (reader.hasError()) {
        return {State::Invalid, {}, {}, {}};
    }
    report.summary = summarize(report.cases);
    report.state = State::Complete;
    consistent = consistent && matchesSummary(suite, report);
    return report;
}

}  // namespace

TestReport readTestReport(const QString& path, const std::atomic_bool& cancel, const QString& workingDirectory,
                          const std::function<QString(const QString&)>& toLocal) {
    bool consistent = true;
    auto report = readJUnitReport(path, cancel, workingDirectory, toLocal, consistent);
    if (!toLocal && !cancel.load()) {
        report.sequence = readCaseSequence(path, report, cancel);
        if (!consistent && report.sequence.complete()) {
            report.sequence.issue = SequenceIssue::ReportMismatch;
        }
    }
    if (cancel.load()) {
        return {TestReport::State::Cancelled, {}, {}, {}};
    }
    return report;
}

TestTargetMatch matchTestTargets(const QStringList& targets, const QList<TestCaseResult>& results) {
    QSet<QString> pending(targets.cbegin(), targets.cend());
    TestTargetMatch match;
    for (const auto& result : results) {
        if (!pending.remove(result.nodeId)) {
            ++match.extra;
        } else if (result.outcome == TestCaseResult::Outcome::Passed) {
            ++match.passed;
        } else if (result.outcome == TestCaseResult::Outcome::Skipped) {
            ++match.skipped;
        } else if (result.outcome == TestCaseResult::Outcome::Error) {
            ++match.errors;
        } else {
            ++match.failed;
        }
    }
    match.missing = static_cast<int>(pending.size());
    return match;
}

void TargetEvidence::record(TargetObservation observation, bool reliable) {
    if (confirmed) {
        previous = current;
    }
    current = observation;
    confirmed = reliable;
}

TargetEvidence::Change TargetEvidence::change() const {
    using State = TargetObservation::State;
    if (previous.state == State::Missing && current.state != State::Missing && !current.node.isEmpty()) {
        return Change::Added;
    }
    if (current.state == State::Missing && previous.session) {
        return Change::Removed;
    }
    if (previous.state == State::Error && current.state == State::Passed) {
        return Change::Recovered;
    }
    if (previous.state == State::Failed) {
        if (current.state == State::Skipped) {
            return Change::Skipped;
        }
        if (current.state == State::Passed) {
            const auto conditions = compareRuns(previous.conditions, current.conditions);
            if (previous.node != current.node || conditions == Comparison::Changed) {
                return Change::Changed;
            }
            if (!confirmed || current.node.isEmpty() || conditions != Comparison::Same
                || current.tree.isEmpty() || previous.tree.isEmpty()) {
                return Change::Unknown;
            }
            return Change::Fixed;
        }
        if (current.state == State::Failed) {
            return Change::StillFailed;
        }
    }
    return previous.state == State::Passed && current.state == State::Failed ? Change::Regressed : Change::None;
}

ReproductionStatus compareRuns(const TargetObservation& old, const TargetObservation& candidate,
                               const QString& expectedLocation, const QString& description) {
    using State = TargetObservation::State;
    using Status = ReproductionStatus;
    const auto conditions = compareRuns(old.conditions, candidate.conditions);
    if (old.node.isEmpty() || candidate.node.isEmpty()) {
        return Status::Unknown;
    }
    if (old.node != candidate.node || conditions == Comparison::Changed) {
        return Status::Changed;
    }
    if (conditions != Comparison::Same || old.tree.isEmpty() || candidate.tree.isEmpty() || old.session == candidate.session
        || expectedLocation.trimmed().isEmpty() || description.trimmed().isEmpty()
        || (candidate.state != State::Passed && candidate.state != State::Failed)
        || (old.state != State::Passed && old.state != State::Failed)) {
        return Status::Unknown;
    }
    if (old.state == State::Passed) {
        return Status::NotReproduced;
    }
    if (old.failurePath.isEmpty() || old.failureLine < 0) {
        return Status::Unknown;
    }
    const auto location = old.failurePath + u':' + QString::number(old.failureLine + 1);
    return expectedLocation.trimmed() == location ? Status::Reproduced : Status::NotReproduced;
}

TargetBatch observeTargets(const QStringList& ids, const QList<TestCaseResult>& results, int session, const QDateTime& began) {
    using State = TargetObservation::State;
    TargetBatch batch;
    constexpr qsizetype kUnexpectedLimit = 100;
    for (const auto& id : ids) {
        batch.targets.insert(id, TargetObservation{State::Missing, session, began});
    }
    for (const auto& result : results) {
        auto item = batch.targets.find(result.nodeId);
        if (item == batch.targets.end() || item->state != State::Missing) {
            if (batch.unexpected.size() < kUnexpectedLimit) {
                batch.unexpected.append(result.nodeId);
            }
            continue;
        }
        item->seconds = result.seconds;
        item->node = result.nodeId;
        item->definitionLine = result.line;
        if (const auto place = failureLocation(result.details)) {
            item->failurePath = QDir::fromNativeSeparators(place->first);
            item->failureLine = place->second;
        }
        item->state = result.outcome == TestCaseResult::Outcome::Passed ? State::Passed
                      : result.outcome == TestCaseResult::Outcome::Error ? State::Error
                      : result.outcome == TestCaseResult::Outcome::Skipped ? State::Skipped : State::Failed;
    }
    return batch;
}

bool validTestNode(const QString& id) {
    const qsizetype separator = id.indexOf(QStringLiteral("::"));
    static const QRegularExpression control(QStringLiteral(R"([\p{Cc}\p{Cf}\p{Zl}\p{Zp}])"));
    if (separator < 1 || separator + 2 >= id.size() || id.startsWith(u'-') || id.startsWith(u'@')
        || id.trimmed() != id || id.contains(control)) {
        return false;
    }
    const auto file = id.left(separator);
    if (!file.endsWith(QStringLiteral(".py")) || file.contains(u':') || file.contains(u'\\')) {
        return false;
    }
    for (const auto& part : file.split(u'/')) {
        if (part.isEmpty() || part.endsWith(u'.') || part.trimmed() != part) {
            return false;
        }
    }
    return true;
}

QString encodeTestList(const TestList& list) {
    QJsonArray nodes;
    for (const auto& id : list.ids) {
        nodes.append(QJsonObject{{"path", id.section(QStringLiteral("::"), 0, 0)}, {"id", id}});
    }
    const QJsonObject object{{"format", "jeditor-tests/1"}, {"source", list.source}, {"version", list.version}, {"nodes", nodes}};
    return QString::fromUtf8(QJsonDocument(object).toJson());
}

std::optional<TestList> decodeTestList(const QString& data) {
    constexpr qsizetype kMaxList = 128 * 1024;
    constexpr qsizetype kMaxNodes = 100;
    constexpr qsizetype kMaxLabel = 256;
    if (data.size() > kMaxList) {
        return {};
    }
    const auto object = QJsonDocument::fromJson(data.toUtf8()).object();
    TestList list{object.value("source").toString(), object.value("version").toString(), {}};
    const auto nodes = object.value("nodes").toArray();
    static const QRegularExpression control(QStringLiteral(R"([\p{Cc}\p{Cf}\p{Zl}\p{Zp}])"));
    if (object.size() != 4 || object.value("format").toString() != QStringLiteral("jeditor-tests/1")
        || nodes.isEmpty() || nodes.size() > kMaxNodes || list.source.trimmed().isEmpty() || list.version.trimmed().isEmpty()
        || list.source.size() > kMaxLabel || list.version.size() > kMaxLabel || (list.source + list.version).contains(control)) {
        return {};
    }
    for (const auto& entry : nodes) {
        const auto node = entry.toObject();
        const auto id = node.value("id").toString();
        if (node.size() != 2 || !validTestNode(id) || node.value("path").toString() != id.section(QStringLiteral("::"), 0, 0)) {
            return {};
        }
        list.ids.append(id);
    }
    list.ids.removeDuplicates();
    return list;
}

QStringList resolveTestList(const TestList& list, const QList<TestCaseResult>& local) {
    QSet<QString> wanted(list.ids.cbegin(), list.ids.cend());
    QStringList matched;
    for (const auto& test : local) {
        if (!wanted.contains(test.nodeId)) {
            continue;
        }
        if (!validTestNode(test.nodeId) || test.file != test.nodeId.section(QStringLiteral("::"), 0, 0)
            || test.name.isEmpty() || matched.contains(test.nodeId)) {
            return {};
        }
        // 貼入內容只用於比對，執行時只取本機報告中的節點。
        // Pasted text is a lookup key only. Take execution targets from the local report.
        matched.append(test.nodeId);
    }
    return matched.size() == wanted.size() ? matched : QStringList{};
}

bool testFilesInside(const QString& project, const QString& directory, const QStringList& ids) {
    const auto root = QFileInfo(project).canonicalFilePath();
    if (root.isEmpty()) {
        return false;
    }
    for (const auto& id : ids) {
        const QFileInfo file(QDir(directory), id.section(QStringLiteral("::"), 0, 0));
        const auto canonical = file.canonicalFilePath();
        const auto relative = QDir(root).relativeFilePath(canonical);
        if (!validTestNode(id) || !file.isFile() || canonical.isEmpty() || !QDir::isRelativePath(relative)
            || relative.startsWith(QStringLiteral("../"))) {
            return false;
        }
    }
    return !ids.isEmpty();
}

TestRunSummary summarize(const QList<TestCaseResult>& results) {
    TestRunSummary summary;
    for (const TestCaseResult& result : results) {
        summary.seconds += result.seconds;
        switch (result.outcome) {
        case TestCaseResult::Outcome::Passed:
            ++summary.passed;
            break;
        case TestCaseResult::Outcome::Failed:
            ++summary.failed;
            break;
        case TestCaseResult::Outcome::Error:
            ++summary.errors;
            break;
        case TestCaseResult::Outcome::Skipped:
            ++summary.skipped;
            break;
        }
    }
    return summary;
}

std::optional<std::pair<QString, int>> failureLocation(const QString& details) {
    // pytest 的追蹤訊息以 "tests/test_a.py:12: AssertionError" 這樣的行標出位置
    // pytest's tracebacks mark places with lines such as "tests/test_a.py:12: AssertionError".
    static const QRegularExpression location(QStringLiteral(R"re(^((?:[A-Za-z]:)?[^:\n]+\.py):(\d+):)re"),
                                             QRegularExpression::MultilineOption);
    std::optional<std::pair<QString, int>> last;
    QRegularExpressionMatchIterator it = location.globalMatch(details);
    while (it.hasNext()) {
        const QRegularExpressionMatch match = it.next();
        last = std::pair<QString, int>{match.captured(1).trimmed(), match.captured(2).toInt() - 1};
    }
    return last;
}

QString failuresText(const QList<TestCaseResult>& results, int limit) {
    // 追蹤訊息的結尾才有斷言與出錯的那一行 / The assertion and the failing line are at the end of a traceback.
    constexpr qsizetype kMaxDetailChars = 3000;
    QStringList parts;
    int failed = 0;
    for (const TestCaseResult& result : results) {
        if (result.outcome != TestCaseResult::Outcome::Failed && result.outcome != TestCaseResult::Outcome::Error) {
            continue;
        }
        if (++failed > limit) {
            continue;
        }
        QString text = (result.outcome == TestCaseResult::Outcome::Failed ? QStringLiteral("FAILED ") : QStringLiteral("ERROR ")) + result.nodeId;
        if (const auto place = failureLocation(result.details)) {
            text += QStringLiteral("\nat %1:%2").arg(QDir::fromNativeSeparators(place->first)).arg(place->second + 1);
        }
        const QString details = (result.details.isEmpty() ? result.message : result.details).trimmed();
        parts.append(text + u'\n' + (details.size() > kMaxDetailChars ? QStringLiteral("…") + details.right(kMaxDetailChars) : details));
    }
    if (failed > limit) {
        parts.append(QStringLiteral("… and %1 more failed tests").arg(failed - limit));
    }
    return parts.join(QStringLiteral("\n\n"));
}

QStringList junitArguments(const QString& path) {
    return {QStringLiteral("--junitxml=") + path, QStringLiteral("-o"), QStringLiteral("junit_family=xunit1")};
}

QStringList pytestPrefix(const QStringList& arguments) {
    // 內嵌的 unittest／doctest 執行器：前綴到 --mode= 為止 / The embedded runner: the prefix runs through --mode=.
    for (qsizetype i = 0; i < arguments.size(); ++i) {
        if (arguments[i].startsWith(QStringLiteral("--mode=")) && i > 0
            && arguments[i - 1].endsWith(QLatin1StringView(kTestRunnerFileName))) {
            return arguments.mid(0, i + 1);
        }
    }
    const qsizetype at = arguments.indexOf(QStringLiteral("pytest"));
    return at >= 0 ? arguments.mid(0, at + 1) : QStringList{QStringLiteral("-m"), QStringLiteral("pytest")};
}

QStringList singleTestArguments(const QStringList& arguments, const QString& target) {
    QStringList result = pytestPrefix(arguments);
    if (result.last() == QStringLiteral("pytest")) {
        result += pytestSelectionOptions(arguments, result.size());
    }
    return result + QStringList{target};
}

TestInvocation prepareTestInvocation(const QStringList& arguments, const QStringList& targets, const QString& report) {
    TestInvocation result;
    const auto base = targets.isEmpty() ? arguments : pytestPrefix(arguments);
    const qsizetype module = base.indexOf(QStringLiteral("-m"));
    const bool pytest = module >= 0 && base.value(module + 1) == QStringLiteral("pytest");
    const bool embedded = !base.isEmpty() && base.last().startsWith(QStringLiteral("--mode="));
    QString targetFile;
    if (!targets.isEmpty() && (pytest || embedded)) {
        targetFile = report + QStringLiteral(".targets");
        result.error = writeTargets(targetFile, targets);
        if (!result.error.isEmpty()) {
            return result;
        }
    }
    result.arguments = base;
    if (pytest && !targets.isEmpty()) {
        result.arguments += pytestSelectionOptions(arguments, base.size());
    }
    const auto junit = junitArguments(report);
    const auto separator = result.arguments.indexOf(QStringLiteral("--"));
    if (separator < 0) {
        result.arguments += junit;
    } else {
        result.arguments = result.arguments.mid(0, separator) + junit + result.arguments.mid(separator);
    }
    result.display = result.arguments.join(u' ');
    if (!targets.isEmpty()) {
        result.display += u' ' + targets.mid(0, kDisplayedTargets).join(u' ');
        if (targets.size() > kDisplayedTargets) {
            result.display += QStringLiteral(" … (+%1)").arg(targets.size() - kDisplayedTargets);
        }
    }
    if (pytest) {
        // 保留 -c 的模組搜尋路徑，也讓長清單和事件鉤子都不佔用命令列。
        // Keep the -c import path and leave both long target lists and the event hooks off the command line.
        const auto entry = report + QStringLiteral(".py");
        QSaveFile script(entry);
        constexpr qint64 kScriptSize = sizeof(kPytestEntry) - 1;
        if (!script.open(QIODevice::WriteOnly) || script.write(kPytestEntry, kScriptSize) != kScriptSize || !script.commit()) {
            result.error = script.errorString();
            return result;
        }
        result.arguments = base.mid(0, module)
                           + QStringList{QStringLiteral("-c"), QStringLiteral("import runpy,sys;runpy.run_path(sys.argv.pop(1))"), entry,
                                         report + QStringLiteral(".root"), targetFile}
                           + result.arguments.mid(module + 2);
    } else if (!targetFile.isEmpty()) {
        result.arguments.append(QStringLiteral("--jeditor-targets=") + targetFile);
    }
    return result;
}

}  // namespace je
