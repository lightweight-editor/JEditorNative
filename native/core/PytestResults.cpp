#include "core/PytestResults.h"

#include <QFile>
#include <QRegularExpression>
#include <QXmlStreamReader>

#include "core/TestRunnerScript.h"

namespace je {

namespace {

constexpr qint64 kReportBytes = 64 * 1024 * 1024;
constexpr int kMaxCases = 100000;
constexpr qsizetype kMaxDetails = 32768;
constexpr qsizetype kMaxCharacters = 16 * 1024 * 1024;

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

void readOutcome(QXmlStreamReader& reader, TestCaseResult& result) {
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
            reader.skipCurrentElement();
            continue;
        }
        result.message = message;
        result.details = reader.readElementText(QXmlStreamReader::IncludeChildElements);
    }
}

TestCaseResult readTestCase(QXmlStreamReader& reader) {
    const QXmlStreamAttributes attributes = reader.attributes();
    TestCaseResult result;
    result.file = attributes.value("file").toString();
    result.name = attributes.value("name").toString();
    result.seconds = attributes.value("time").toDouble();
    bool hasLine = false;
    const int line = attributes.value("line").toInt(&hasLine);
    result.line = hasLine ? line : -1;
    result.className = classFrom(attributes.value("classname").toString(), result.file);
    QStringList parts = {result.file};
    if (!result.className.isEmpty()) {
        parts.append(result.className.split(u'.'));
    }
    parts.append(result.name);
    result.nodeId = parts.join(QStringLiteral("::"));
    readOutcome(reader, result);
    return result;
}

}  // namespace

QList<TestCaseResult> parseJUnitXml(const QByteArray& xml) {
    QList<TestCaseResult> results;
    QXmlStreamReader reader(xml);
    while (!reader.atEnd()) {
        reader.readNext();
        if (reader.isStartElement() && reader.name() == QStringLiteral("testcase")) {
            results.append(readTestCase(reader));
        }
    }
    return reader.hasError() ? QList<TestCaseResult>{} : results;
}

TestReport readTestReport(const QString& path, const std::atomic_bool& cancel) {
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly)) {
        return {};
    }
    using State = TestReport::State;
    if (file.size() > kReportBytes) {
        return {State::TooLarge, {}, {}};
    }
    TestReport report;
    QXmlStreamReader reader(&file);
    qsizetype characters = 0;
    while (!reader.atEnd()) {
        if (cancel.load(std::memory_order_relaxed)) {
            return {State::Cancelled, {}, {}};
        }
        reader.readNext();
        if (reader.isDTD()) {
            return {State::Invalid, {}, {}};
        }
        if (reader.isStartElement() && reader.name() == QStringLiteral("testcase")) {
            auto test = readTestCase(reader);
            if (test.details.size() > kMaxDetails) {
                test.details = QStringLiteral("…") + test.details.right(kMaxDetails);
            }
            if (test.message.size() > kMaxDetails) {
                test.message = test.message.left(kMaxDetails) + QStringLiteral("…");
            }
            characters += test.nodeId.size() + test.file.size() + test.name.size() + test.className.size()
                          + test.message.size() + test.details.size();
            if (report.cases.size() >= kMaxCases || characters > kMaxCharacters || test.nodeId.size() > kMaxDetails) {
                return {State::TooLarge, {}, {}};
            }
            report.cases.append(std::move(test));
        }
    }
    if (reader.hasError()) {
        return {State::Invalid, {}, {}};
    }
    report.summary = summarize(report.cases);
    report.state = State::Complete;
    return report;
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

}  // namespace je
