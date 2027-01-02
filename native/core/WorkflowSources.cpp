#include "core/WorkflowSources_p.h"

#include "core/WorkflowData_p.h"

#include <QCoreApplication>
#include <QCryptographicHash>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QRegularExpression>
#include <QStringTokenizer>
#include <QXmlStreamReader>

#include <algorithm>

namespace je {
namespace {

using Type = WorkflowSourceKind;
using Row = WorkflowCandidate;

QString tr(const char* message) {
    return QCoreApplication::translate("WorkflowSources", message);
}

Type detected(const QString& text, const QString& path) {
    const QFileInfo file(path);
    const auto ext = file.suffix().toLower();
    const auto name = file.fileName().toLower();
    static const QStringList guides{"agents.md", "skill.md", "claude.md", "gemini.md", "copilot-instructions.md", ".cursorrules"};
    static const QStringList scripts{"ps1", "sh", "bash", "zsh", "cmd", "bat", "py", "js", "pl", "rb", "fish"};
    if (ext == "json") return Type::Json;
    if (ext == "yaml" || ext == "yml") return Type::Yaml;
    if (guides.contains(name) || name.endsWith(".instructions.md")) return Type::Instructions;
    if (scripts.contains(ext) || text.startsWith("#!")) return Type::Script;
    if (ext == "xml") return Type::Report;
    const auto start = text.trimmed();
    if (start.startsWith(u'{') || start.startsWith(u'['))
        return workflow::dataSyntax(start) == workflow::Syntax::Yaml ? Type::Yaml : Type::Json;
    static const QRegularExpression format(QStringLiteral(R"(^['"]?format['"]?[ \t]*:)"));
    if (start.contains(format)) return Type::Yaml;
    static const QRegularExpression yaml(QStringLiteral(R"((?m)^[ \t]*['"]?(?:format|jobs|steps|tasks)['"]?[ \t]*:)"));
    static const QRegularExpression fence(QStringLiteral(R"((?m)^[ \t]*(?:\x60{3,}|~{3,}))"));
    const auto mapping = start.indexOf(yaml);
    if (ext != "md" && mapping >= 0 && !QStringView(start).first(mapping).contains(fence)) return Type::Yaml;
    return Type::Markdown;
}

class Instructions {
public:
    explicit Instructions(WorkflowSource& input) : input_(input), guidance_(input.kind == Type::Instructions) {}

    void read() {
        // 保留空行的行號，不另建整份文件的行清單。
        // Count blank lines without allocating a second copy of the document as a list of strings.
        for (const QStringView line : QStringView(input_.original).tokenize(u'\n')) {
            ++line_;
            const auto text = line.trimmed();
            if (text.isEmpty()) continue;
            // 縮排範例中的標題或圍欄不能改變後續條文的章節。
            // Headings and fences in indented examples must not change the following section.
            if (indentedCode(line)) {
                if (!front_ && fence_.isEmpty()) reference(tr("Code blocks stay in the source."));
                continue;
            }
            if (special(text) || heading(text)) continue;
            if (toolsLevel_ || link(text)) {
                reference(tr("Links, code and tool lists are for reference."));
                continue;
            }
            instruction(text);
        }
    }

private:
    WorkflowSource& input_;
    bool guidance_;
    int line_ = 0;
    bool front_ = false;
    qsizetype toolsLevel_ = 0;
    QString fence_;
    QString group_;
    QSet<QString> seen_;

    void reference(const QString& reason) {
        input_.rows.append({Row::Reference, line_, {}, group_, {}, reason});
    }

    static bool indentedCode(QStringView line) {
        constexpr qsizetype kCodeIndent = 4;
        for (const QChar ch : line.left(kCodeIndent)) {
            if (ch != u' ') return ch == u'\t';
        }
        return line.size() >= kCodeIndent;
    }

    bool special(QStringView text) {
        if (line_ == 1 && text == u"---") {
            front_ = true;
            reference(tr("Front matter stays in the source."));
            return true;
        }
        if (front_) {
            if (text == u"---" || text == u"...") front_ = false;
            return true;
        }
        if (!fence_.isEmpty()) {
            const auto isMarker = [mark = fence_.front()](QChar ch) { return ch == mark; };
            if (text.size() >= fence_.size() && std::all_of(text.begin(), text.end(), isMarker)) {
                fence_.clear();
            }
            return true;
        }
        if (text.front() != u'`' && text.front() != u'~') return false;
        static const QRegularExpression fence(QStringLiteral(R"(^(\x60{3,}|~{3,}))"));
        const auto match = fence.matchView(text);
        if (!match.hasMatch()) return false;
        fence_ = match.captured(1);
        reference(tr("Code blocks stay in the source."));
        return true;
    }

    bool link(QStringView text) const {
        static const QRegularExpression links(QStringLiteral(R"((?:\]\s*[(\[]|^\[[^]]+\]:|https?://|<[^>]+>))"),
                                              QRegularExpression::CaseInsensitiveOption);
        return text.contains(links);
    }

    bool heading(QStringView text) {
        if (!text.startsWith(u'#')) return false;
        static const QRegularExpression header(QStringLiteral(R"(^(#{1,6})\s+(.+))"));
        const auto match = header.matchView(text);
        if (!match.hasMatch()) return false;
        const auto level = match.capturedLength(1);
        group_ = match.capturedView(2).trimmed().toString();
        static const QRegularExpression tools(QStringLiteral(R"(^(?:(?:allowed[- ]|available )?tools?\b|工具|可用工具|ツール))"),
                                              QRegularExpression::CaseInsensitiveOption);
        // 保留最外層工具章節的層級，直到遇到同層或更高的標題。
        // A tools section includes all its subheadings until a heading at the same or higher level.
        if (!toolsLevel_ || level <= toolsLevel_) {
            toolsLevel_ = guidance_ && group_.contains(tools) ? level : 0;
        }
        if (toolsLevel_ || link(text)) reference(tr("Links, code and tool lists are for reference."));
        else if (!guidance_) input_.rows.append({Row::Manual, line_, {}, group_, group_});
        return true;
    }

    void instruction(QStringView text) {
        static const QRegularExpression list(QStringLiteral(R"(^(?:[-+*] +(?:\[[ xX]\] +)?|[0-9]+[.)] +)(.+))"));
        const auto match = list.matchView(text);
        if (!match.hasMatch() && !guidance_) {
            reference(tr("Prose outside a list stays in the source."));
            return;
        }
        const auto title = (match.hasMatch() ? match.capturedView(1).trimmed() : text).toString();
        WorkflowCandidate row{guidance_ ? Row::Instruction : Row::Manual, line_, {}, group_, title};
        const auto key = workflow::ruleKey(title);
        if (seen_.contains(key)) row.reason = tr("Possible duplicate or conflicting instruction. Compare the wording.");
        seen_.insert(key);
        input_.rows.append(std::move(row));
    }
};

bool readReport(WorkflowSource& source) {
    QXmlStreamReader reader(source.original);
    QStringList stack;
    int testDepth = -1;
    bool failed = false;
    bool skipped = false;
    while (!reader.atEnd()) {
        const auto token = reader.readNext();
        if (token == QXmlStreamReader::DTD || token == QXmlStreamReader::EntityReference
            || token == QXmlStreamReader::ProcessingInstruction) return false;
        const auto name = reader.name();
        if (token == QXmlStreamReader::StartElement) {
            if (stack.size() == WorkflowLimits::kDepth) return false;
            if (stack.isEmpty() && name != u"testsuites" && name != u"testsuite") return false;
            if (name == u"testcase") {
                if (testDepth >= 0 || stack.isEmpty() || stack.last() != "testsuite") return false;
                testDepth = static_cast<int>(stack.size());
                failed = skipped = false;
            } else if (testDepth >= 0 && stack.size() == testDepth + 1) {
                if (name == u"failure" || name == u"error") failed = true;
                if (name == u"skipped") skipped = true;
            }
            stack.append(name.toString());
        } else if (token == QXmlStreamReader::EndElement) {
            if (stack.isEmpty()) return false;
            stack.removeLast();
            if (testDepth == stack.size()) {
                ++source.reported;
                if (failed) ++source.failed;
                else if (skipped) ++source.skipped;
                testDepth = -1;
            }
        }
    }
    if (reader.hasError() || source.reported == 0) return false;
    const auto summary = tr("Advisory JUnit report · %1 cases, %2 failed, %3 skipped").arg(source.reported).arg(source.failed).arg(source.skipped);
    source.rows.append({Row::Report, 1, {}, {}, summary, tr("Reference only. Run the local check to collect evidence.")});
    return true;
}

void rows(WorkflowSource& input, const QByteArray& bytes, const QString& project) {
    switch (input.kind) {
    case Type::Instructions:
    case Type::Markdown:
        Instructions(input).read();
        break;
    case Type::Command:
    case Type::Script: {
        const auto label = input.kind == Type::Script ? QFileInfo(input.path).fileName() : QString{};
        input.rows.append({Row::Check, 1, {}, {}, label, tr("Only the purpose is carried over. Bind the program and arguments locally.")});
        break;
    }
    case Type::Report:
        if (!readReport(input)) input.error = tr("Choose a JUnit XML report containing test cases and no DTD.");
        break;
    default:
        workflow::structuredRows(input, bytes, project);
    }
}

QByteArray localBytes(const QString& path, QString& error) {
    const auto local = QDir::fromNativeSeparators(path);
    if (path.isEmpty() || local.startsWith("//") || !QDir::isAbsolutePath(local) || !QFileInfo(local).isFile()) {
        error = tr("Select a local text file.");
        return {};
    }
    QFile file(local);
    if (!file.open(QIODevice::ReadOnly)) {
        error = file.errorString();
        return {};
    }
    auto bytes = file.read(WorkflowLimits::kBytes + 1);
    if (file.error() != QFile::NoError) error = file.errorString();
    return bytes;
}

}  // namespace

QString workflow::ruleKey(const QString& text) {
    static const QRegularExpression words(QStringLiteral(R"((?:\b(?:do|don['’]t|not|never|must|always)\b|不得|禁止|不要|必須|必需|必须|不许|\s+|[。.!]))"));
    return text.toCaseFolded().remove(words);
}

WorkflowSource inspectWorkflowSource(const QByteArray& bytes, WorkflowSourceKind kind, const QString& path, const QString& project) {
    WorkflowSource input;
    input.path = path;
    input.bytes = bytes.size();
    input.error = workflow::sourceProblem(bytes);
    if (!input.error.isEmpty()) return input;
    input.original = QString::fromUtf8(bytes);
    if (input.original.trimmed().isEmpty()) input.error = tr("Choose a non-empty source.");
    else if (workflowSensitive(input.original)) input.error = tr("Remove possible credentials before continuing.");
    if (input.error.isEmpty()) {
        input.digest = QCryptographicHash::hash(bytes, QCryptographicHash::Sha256);
        input.kind = kind == Type::Auto ? detected(input.original, path) : kind;
        rows(input, bytes, project);
        if (input.error.isEmpty() && input.rows.isEmpty()) input.error = tr("No workflow items found. Select the source type or paste a list.");
    }
    if (!input.error.isEmpty()) {
        input.original.clear();
        input.rows.clear();
        input.plan.reset();
    }
    return input;
}

WorkflowSource readWorkflowSource(const QString& path, WorkflowSourceKind kind, const QString& project) {
    WorkflowSource input;
    input.path = path;
    const auto bytes = localBytes(path, input.error);
    if (!input.error.isEmpty()) return input;
    return inspectWorkflowSource(bytes, kind, path, project);
}

QString workflowSourceProblem(const QList<WorkflowSource>& sources) {
    if (sources.isEmpty() || sources.size() > WorkflowLimits::kSources) return tr("Choose 1 to 16 workflow sources.");
    qsizetype bytes = 0;
    for (qsizetype i = 0; i < sources.size(); ++i) {
        const auto& source = sources.at(i);
        if (!source.error.isEmpty()) return tr("Source %1 · %2").arg(i + 1).arg(source.error);
        if (source.bytes > WorkflowLimits::kBytes || source.digest.isEmpty()) return tr("Source %1 must be a valid file of at most 256 KiB.").arg(i + 1);
        bytes += source.bytes;
        if (bytes > WorkflowLimits::kTotalBytes) return tr("Source %1 exceeds the 1 MiB total. Use a smaller selection.").arg(i + 1);
    }
    return {};
}

QString verifyWorkflowSources(const QList<WorkflowSource>& sources) {
    const auto problem = workflowSourceProblem(sources);
    if (!problem.isEmpty()) return problem;
    for (qsizetype i = 0; i < sources.size(); ++i) {
        const auto& source = sources.at(i);
        if (source.path.isEmpty()) continue;
        QString error;
        const auto bytes = localBytes(source.path, error);
        if (!error.isEmpty() || QCryptographicHash::hash(bytes, QCryptographicHash::Sha256) != source.digest)
            return tr("Source %1 changed or is unavailable. Select it again and review the new contents.").arg(i + 1);
    }
    return {};
}

}  // namespace je
