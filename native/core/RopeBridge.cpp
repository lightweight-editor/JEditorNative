#include "core/RopeBridge.h"

#include "core/BackgroundTasks.h"

#include <QApplicationStatic>
#include <QCryptographicHash>
#include <QDir>
#include <QElapsedTimer>
#include <QFileInfo>
#include <QFutureWatcher>
#include <QJsonDocument>
#include <QPointer>
#include <QProcess>
#include <QSaveFile>
#include <QTemporaryDir>
#include <QThreadPool>
#include <QtConcurrentRun>

#include <algorithm>
#include <atomic>
#include <memory>

static QByteArray refactorScript() {
    Q_INIT_RESOURCE(refactor);
    QFile file(QStringLiteral(":/refactor/PythonRefactoring.py"));
    return file.open(QIODevice::ReadOnly) ? file.readAll() : QByteArray();
}

namespace je {

namespace {

// 每次分析各有 Python 程序。限制並行數量，避免和全域執行緒池的索引互相等待。
// Each analysis owns a Python process. Bound their number and keep indexing off the same queue.
class AnalysisPool final : public QThreadPool {
public:
    AnalysisPool() { setMaxThreadCount(2); }
};

// 隨 QApplication 一起銷毀，不是在行程結束時：那時工作執行緒已被系統終止，解構會永遠等下去。
// Destroyed with QApplication rather than at process exit, when Windows has already ended the worker
// threads and the destructor would wait for them forever.
Q_APPLICATION_STATIC(AnalysisPool, analysisPoolInstance)

QThreadPool* analysisPool() {
    return analysisPoolInstance();
}

constexpr qsizetype kMaxReply = 16 * 1024 * 1024;
constexpr int kMaxOperations = 256;
constexpr int kMaxError = 4096;
constexpr int kPollMs = 50;
constexpr int kTimeoutMs = 120000;

RefactorResult fail(const QString& reason) {
    RefactorResult result;
    result.error = reason;
    return result;
}

std::optional<RefactorOperation::Kind> operationKind(const QString& name) {
    using Kind = RefactorOperation::Kind;
    static const QHash<QString, Kind> types = {{"write", Kind::Write}, {"create", Kind::Create}, {"mkdir", Kind::MakeDirectory},
                                              {"move", Kind::Move}, {"remove", Kind::Remove}};
    const auto it = types.constFind(name);
    if (it == types.cend()) {
        return {};
    }
    return it.value();
}

QByteArray digest(const QJsonValue& value) {
    const auto hex = value.toString().toLatin1();
    const auto bytes = QByteArray::fromHex(hex);
    return bytes.size() == QCryptographicHash::hashLength(QCryptographicHash::Sha256) && bytes.toHex() == hex ? bytes
                                                                                                              : QByteArray();
}

std::optional<RefactorOperation> parseOperation(const QJsonObject& item) {
    const auto kind = operationKind(item.value("op").toString());
    RefactorOperation operation;
    operation.path = QDir::fromNativeSeparators(item.value("path").toString());
    operation.target = QDir::fromNativeSeparators(item.value("target").toString());
    if (!kind || operation.path.isEmpty() || (*kind == RefactorOperation::Kind::Move && operation.target.isEmpty())) {
        return {};
    }
    operation.kind = *kind;
    operation.version = digest(item.value("version"));
    if (item.value("tree").isObject()) {
        const auto tree = item.value("tree").toObject();
        operation.tree.emplace();
        for (auto it = tree.begin(); it != tree.end(); ++it) {
            const auto hash = digest(it.value());
            if (hash.isEmpty() && it.value() != QStringLiteral("")) {
                return {};
            }
            operation.tree->insert(it.key(), hash);
        }
    }
    if (*kind == RefactorOperation::Kind::Write || *kind == RefactorOperation::Kind::Create) {
        if (!item.value("text").isString()) {
            return {};
        }
        operation.text = normalizeLineBreaks(item.value("text").toString());
        operation.before = normalizeLineBreaks(item.value("before").toString());
        if (item.contains("bytes")) {
            const auto decoded = QByteArray::fromBase64Encoding(item.value("bytes").toString().toLatin1(),
                                                                 QByteArray::AbortOnBase64DecodingErrors);
            if (!decoded) {
                return {};
            }
            operation.bytes = decoded.decoded;
        } else {
            operation.bytes = operation.text.toUtf8();
        }
        const auto lines = [](const QString& text) { return text.isEmpty() ? 0 : static_cast<int>(text.count(u'\n')) + 1; };
        operation.linesBefore = lines(operation.before);
        operation.linesAfter = lines(operation.text);
        operation.edit = minimalEdit(operation.before, operation.text);
    }
    return operation;
}

}  // namespace

const char* ropeHelperSource() {
    static const QByteArray script = refactorScript();
    return script.constData();
}

QByteArray refactorRequestJson(const RefactorRequest& request) {
    QJsonObject object{
        {"kind", request.kind}, {"root", request.root}, {"path", request.path}, {"start", request.start},
        {"end", request.end},   {"name", request.name}, {"extra", request.extra},
    };
    if (request.buffer) {
        object.insert("start", codePointOffset(*request.buffer, request.start));
        object.insert("end", codePointOffset(*request.buffer, request.end));
        const auto hash = QCryptographicHash::hash(request.buffer->toUtf8(), QCryptographicHash::Sha256);
        object.insert("sourceHash", QString::fromLatin1(hash.toHex()));
    }
    return QJsonDocument(object).toJson(QJsonDocument::Compact);
}

RefactorResult parseRefactorResult(const QByteArray& json) {
    if (json.size() > kMaxReply) {
        return fail(QObject::tr("The refactoring preview is too large."));
    }
    QJsonParseError parseError;
    // 輸出前面可能夾著警告：從第一個 { 開始解析 / Warnings may come first: parse from the first {.
    const qsizetype start = json.indexOf('{');
    const QJsonDocument document = QJsonDocument::fromJson(start >= 0 ? json.mid(start) : json, &parseError);
    if (parseError.error != QJsonParseError::NoError || !document.isObject()) {
        const auto error = QString::fromUtf8(json.left(kMaxError)).trimmed();
        return fail(error.isEmpty() ? QObject::tr("The refactoring helper printed nothing") : error);
    }
    const QJsonObject object = document.object();
    RefactorResult result;
    result.error = object.value("error").toString();
    result.missingModule = object.value("missing").toString();
    result.description = object.value("description").toString();
    result.data = object.value("data").toObject();
    result.sourceVersion = digest(object.value("sourceVersion"));
    const auto operations = object.value("operations").toArray();
    if (operations.size() > kMaxOperations) {
        return fail(QObject::tr("The refactoring preview is too large."));
    }
    for (const auto& value : operations) {
        const auto operation = parseOperation(value.toObject());
        if (!operation) {
            return fail(QObject::tr("Invalid refactoring operation."));
        }
        result.operations.append(*operation);
    }
    return result;
}

int codePointOffset(const QString& text, int utf16Position) {
    const int limit = std::min(utf16Position, static_cast<int>(text.size()));
    int offset = 0;
    for (int i = 0; i < limit; ++i) {
        // 代理對的後半不算一個字元 / The low half of a surrogate pair is not a character of its own.
        if (!(text[i].isLowSurrogate() && i > 0 && text[i - 1].isHighSurrogate())) {
            ++offset;
        }
    }
    return offset;
}

int utf16Position(const QString& text, int codePointOffset) {
    int position = 0;
    for (int count = 0; count < codePointOffset && position < text.size(); ++count) {
        const bool pair = text[position].isHighSurrogate() && position + 1 < text.size() && text[position + 1].isLowSurrogate();
        position += pair ? 2 : 1;
    }
    return position;
}

QString normalizeLineBreaks(QString text) {
    text.replace(QStringLiteral("\r\n"), QStringLiteral("\n"));
    text.replace(u'\r', u'\n');
    return text;
}

LspTextEdit minimalEdit(const QString& oldText, const QString& newText) {
    qsizetype prefix = 0;
    const qsizetype shorter = std::min(oldText.size(), newText.size());
    while (prefix < shorter && oldText[prefix] == newText[prefix]) {
        ++prefix;
    }
    // 相同的高代理碼不能單獨留在前綴，尾端也必須落在完整字元之間。
    // Keep shared surrogate halves inside the replacement so both boundaries are valid.
    if (prefix > 0 && prefix < shorter && oldText.at(prefix - 1).isHighSurrogate()) {
        --prefix;
    }
    qsizetype suffix = 0;
    while (suffix < shorter - prefix && oldText[oldText.size() - 1 - suffix] == newText[newText.size() - 1 - suffix]) {
        ++suffix;
    }
    if (suffix > 0 && oldText.at(oldText.size() - suffix).isLowSurrogate()) {
        --suffix;
    }
    // 位置換成行與欄（UTF-16），和 LSP 編輯一樣 / Positions become line and column (UTF-16), like LSP edits.
    const auto toPosition = [&oldText](qsizetype offset) {
        // lastIndexOf 的起點是 -1 時會從結尾找，所以開頭另外處理 / A start of -1 searches from the end, so offset 0 is special.
        const qsizetype lineStart = offset == 0 ? 0 : oldText.lastIndexOf(u'\n', offset - 1) + 1;
        return LspPosition{static_cast<int>(oldText.left(offset).count(u'\n')), static_cast<int>(offset - lineStart)};
    };
    LspTextEdit edit;
    edit.range = {toPosition(prefix), toPosition(oldText.size() - suffix)};
    edit.newText = newText.mid(prefix, newText.size() - prefix - suffix);
    return edit;
}

QJsonArray signatureChangers(int originalCount, const QList<SignatureParameter>& final) {
    QJsonArray changers;
    QList<bool> kept(originalCount, false);
    for (const SignatureParameter& parameter : final) {
        if (parameter.originalIndex >= 0 && parameter.originalIndex < originalCount) {
            kept[parameter.originalIndex] = true;
        }
    }
    // 由後往前刪，前面的位置才不會跑掉 / Remove from the back so earlier positions stay put.
    QList<int> current;
    for (int index = originalCount - 1; index >= 0; --index) {
        if (!kept[index]) {
            changers.append(QJsonObject{{"type", "remove"}, {"index", index}});
        }
    }
    for (int index = 0; index < originalCount; ++index) {
        if (kept[index]) {
            current.append(index);
        }
    }
    // 新參數先加在最後，用負數標記它在 final 裡的位置 / New parameters go last first, marked by their final position.
    for (qsizetype position = 0; position < final.size(); ++position) {
        const SignatureParameter& parameter = final[position];
        if (parameter.originalIndex < 0) {
            changers.append(QJsonObject{{"type", "add"}, {"index", static_cast<int>(current.size())}, {"name", parameter.name},
                                        {"default", parameter.defaultValue}, {"value", parameter.callValue}});
            current.append(-1 - static_cast<int>(position));
        }
    }
    // rope 要的是「每個新位置放原本第幾個」，不是「每個參數搬去哪」
    // rope wants, for each new position, which current argument goes there, not where each one moves.
    QJsonArray order;
    bool reordered = false;
    for (qsizetype position = 0; position < final.size(); ++position) {
        const int wanted = final[position].originalIndex >= 0 ? final[position].originalIndex : -1 - static_cast<int>(position);
        const int from = static_cast<int>(current.indexOf(wanted));
        order.append(from);
        reordered = reordered || from != position;
    }
    if (reordered) {
        changers.append(QJsonObject{{"type", "reorder"}, {"order", order}});
    }
    return changers;
}

namespace {

RefactorResult readReply(QProcess& process, const std::atomic_bool& cancel) {
    QByteArray reply;
    QByteArray errors;
    QElapsedTimer timer;
    timer.start();
    for (;;) {
        reply.append(process.readAllStandardOutput());
        errors.append(process.readAllStandardError().left(kMaxError - errors.size()));
        const bool large = reply.size() > kMaxReply;
        if (cancel.load() || large || timer.hasExpired(kTimeoutMs)) {
            process.kill();
            process.waitForFinished();
            return fail(large ? QObject::tr("The refactoring preview is too large.") : QObject::tr("Refactoring stopped."));
        }
        if (process.state() == QProcess::NotRunning) {
            break;
        }
        process.waitForReadyRead(kPollMs);
    }
    const auto details = QString::fromUtf8(errors).trimmed();
    if (process.exitStatus() != QProcess::NormalExit || process.exitCode() != 0) {
        return fail(details.isEmpty() ? process.errorString() : details);
    }
    auto result = parseRefactorResult(reply);
    if (!result.error.isEmpty() && result.missingModule.isEmpty() && !details.isEmpty()) {
        result.error += u'\n' + details;
    }
    return result;
}

RefactorResult analyze(const QString& python, const RefactorRequest& request, const std::atomic_bool& cancel) {
    if (cancel.load()) {
        return {};
    }
    QTemporaryDir temp(QDir::tempPath() + QStringLiteral("/jeditor-refactor-XXXXXX"));
    const QString helper = temp.filePath(QStringLiteral("jeditor_refactor.py"));
    QSaveFile file(helper);
    const QByteArray source(ropeHelperSource());
    if (!temp.isValid() || source.isEmpty() || !file.open(QIODevice::WriteOnly) || file.write(source) != source.size()
        || !file.commit()) {
        return fail(QObject::tr("Could not prepare the refactoring helper."));
    }
    QProcess process;
    process.setWorkingDirectory(request.root);
    process.start(python, {QStringLiteral("-I"), QStringLiteral("-B"), helper});
    if (!process.waitForStarted()) {
        return fail(process.errorString());
    }
    process.write(refactorRequestJson(request));
    process.closeWriteChannel();
    return readReply(process, cancel);
}

}  // namespace

RefactorRunner::RefactorRunner(QObject* parent) : QObject(parent) {}

quint64 RefactorRunner::run(const QString& python, const RefactorRequest& request, QObject* context,
                            std::function<void(const RefactorResult&)> handler) {
    const auto cancel = std::make_shared<std::atomic_bool>(false);
    auto* watcher = new QFutureWatcher<RefactorResult>(this);
    const auto stop = [cancel] { cancel->store(true); };
    const auto task = BackgroundTasks::instance().watch(watcher, tr("Analyze %1").arg(QFileInfo(request.path).fileName()), stop);
    connect(context, &QObject::destroyed, watcher, stop);
    connect(watcher, &QObject::destroyed, stop);
    connect(watcher, &QFutureWatcherBase::finished, this, [watcher, cancel, guard = QPointer<QObject>(context),
                                                         handler = std::move(handler)] {
        watcher->deleteLater();
        if (guard && !cancel->load()) {
            handler(watcher->result());
        }
    });
    watcher->setFuture(QtConcurrent::run(analysisPool(), [python, request, cancel] {
        return analyze(python, request, *cancel);
    }));
    return task;
}

}  // namespace je
