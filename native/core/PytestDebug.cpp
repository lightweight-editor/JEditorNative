#include "core/PytestDebug.h"

#include "core/LspTypes.h"

#include <QDir>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSaveFile>
#include <QSet>
#include <QTemporaryDir>

namespace je {

namespace {

constexpr int kMaxSteps = 50;
constexpr qint64 kMaxCaseBytes = 4 * 1024 * 1024;
constexpr qint64 kMaxSnapshotBytes = 64 * 1024;

// 只在偵錯程序內記錄已開始的節點索引與第一次失敗。不能從中斷行猜出參數、次序或重複次數。
// Record started indices and the first failure inside the debuggee. A line cannot identify parameters, order or repeats.
constexpr char kEntry[] = R"py(import json, os, sys
folder = os.path.dirname(os.path.abspath(__file__))
if sys.path and os.path.abspath(sys.path[0]) == folder:
    sys.path[0] = os.getcwd()
import pytest

with open(os.path.join(folder, "cases.json"), encoding="utf-8") as stream:
    cases = json.load(stream)
sys.argv.extend(cases)
snapshot = os.path.join(folder, "step.json")

def key(node):
    path, sep, rest = node.partition("::")
    return os.path.normcase(os.path.abspath(path)) + sep + rest

class Steps:
    def __init__(self):
        self.starts = []
        self.indices = {}
        self.failure = None
        self.active = None

    def save(self):
        try:
            state = dict(starts=self.starts, active=self.active is not None, failure=self.failure)
            with open(snapshot + ".new", "x", encoding="utf-8") as stream:
                json.dump(state, stream)
            os.replace(snapshot + ".new", snapshot)
        except OSError:
            self.disable()

    def disable(self):
        self.indices.clear()
        self.active = None
        try:
            os.remove(snapshot)
        except OSError:
            pass

    def pytest_collection_finish(self, session):
        config = session.config
        if (len(session.items) > len(cases) or hasattr(config, "workerinput")
                or getattr(config.option, "numprocesses", None)
                or getattr(config.option, "forked", False) or getattr(config.option, "dist", "no") != "no"):
            return
        pending = {}
        for index, node in enumerate(cases):
            pending.setdefault(key(node), []).append(index)
        for item in session.items:
            _, sep, suffix = item.nodeid.partition("::")
            matched = pending.get(key(str(item.fspath) + sep + suffix))
            if not matched:
                self.disable()
                return
            self.indices.setdefault(item.nodeid, []).append(matched.pop(0))

    def pytest_runtest_logstart(self, nodeid):
        if self.active is not None or not self.indices.get(nodeid):
            self.disable()
            return
        self.active = nodeid
        self.starts.append(self.indices[nodeid].pop(0))
        self.save()

    def pytest_runtest_logreport(self, report):
        if (report.nodeid != self.active or hasattr(report, "worker_id")
                or hasattr(report, "rerun") or report.outcome == "rerun"):
            self.disable()
        elif report.failed and not self.failure:
            crash = getattr(report.longrepr, "reprcrash", None)
            if crash and len(str(crash.path)) < 4096:
                self.failure = [len(self.starts), str(crash.path), crash.lineno]
                self.save()

    def pytest_runtest_logfinish(self, nodeid):
        if nodeid != self.active:
            self.disable()
        else:
            self.active = None
            self.save()

raise SystemExit(pytest.main(plugins=[Steps()]))
)py";

bool save(const QString& path, const QByteArray& bytes) {
    QSaveFile file(path);
    return file.open(QIODevice::WriteOnly) && file.write(bytes) == bytes.size() && file.commit();
}

void readFailure(PytestDebugStep& step, const QJsonArray& failure, const QString& root) {
    if (failure.size() != 3) {
        return;
    }
    const int number = failure.at(0).toInt();
    const int line = failure.at(2).toInt();
    const QString path = QDir::fromNativeSeparators(failure.at(1).toString());
    if (number <= 0 || number > step.number || line <= 0 || path.isEmpty() || path.startsWith("//")) {
        return;
    }
    const QFileInfo source(QDir(root), path);
    const QString canonicalRoot = QFileInfo(root).canonicalFilePath();
    const QString canonical = source.canonicalFilePath();
    if (!canonicalRoot.isEmpty() && pathKey(canonical).startsWith(pathKey(canonicalRoot) + u'/') && source.isFile()) {
        step.failureNumber = number;
        step.failurePath = canonical;
        step.failureLine = line - 1;
    }
}

}  // namespace

QFuture<ConsoleDirectory> preparePytestDebug(const QStringList& cases) {
    return createConsoleDirectory(QStringLiteral("pytest-debug")).then(QtFuture::Launch::Async, [cases](ConsoleDirectory dir) {
        if (!dir->isValid() || cases.isEmpty() || cases.size() > kMaxSteps) {
            return ConsoleDirectory{};
        }
        const auto bytes = QJsonDocument(QJsonArray::fromStringList(cases)).toJson(QJsonDocument::Compact);
        if (bytes.size() > kMaxCaseBytes || !save(dir->filePath("cases.json"), bytes) ||
            !save(dir->filePath(QLatin1StringView(kPytestDebugScript)), kEntry)) {
            return ConsoleDirectory{};
        }
        return dir;
    });
}

PytestDebugStep readPytestDebugStep(const ConsoleDirectory& directory, const QStringList& cases,
                                   int targetCase, const QString& root) {
    QFile file(directory->filePath("step.json"));
    if (!file.open(QIODevice::ReadOnly)) {
        return {};
    }
    const auto bytes = file.read(kMaxSnapshotBytes + 1);
    file.close();
    if (bytes.size() > kMaxSnapshotBytes) {
        return {};
    }
    const auto snapshot = QJsonDocument::fromJson(bytes).object();
    const auto starts = snapshot.value("starts").toArray();
    if (!snapshot.value("active").toBool() || starts.isEmpty() || starts.size() > cases.size()) {
        return {};
    }
    PytestDebugStep step;
    step.number = static_cast<int>(starts.size());
    step.total = static_cast<int>(cases.size());
    const int active = starts.last().toInt(-1);
    step.target = active == (targetCase < 0 ? step.total - 1 : targetCase);
    step.node = cases.value(active);
    QSet<int> seen;
    for (const auto& value : starts) {
        const int index = value.toInt(-1);
        if (index < 0 || index >= cases.size() || seen.contains(index)) {
            return {};
        }
        step.reordered |= index != seen.size();
        seen.insert(index);
        if (cases.at(index) == step.node) {
            ++step.occurrence;
        }
    }
    readFailure(step, snapshot.value("failure").toArray(), root);
    return step;
}

}  // namespace je
