#include "core/Notebook.h"

#include <QCoreApplication>
#include <QCryptographicHash>
#include <QFile>
#include <QFileInfo>
#include <QJsonDocument>
#include <QSaveFile>
#include <QUuid>

namespace je {

namespace {

constexpr qint64 kMaxFileBytes = 64 * 1024 * 1024;
constexpr int kSummaryLength = 90;

QString tr(const char* text) {
    return QCoreApplication::translate("Notebook", text);
}

QByteArray digest(const QByteArray& bytes) {
    return QCryptographicHash::hash(bytes, QCryptographicHash::Sha256);
}

bool validSource(const QJsonValue& source) {
    if (source.isString()) {
        return true;
    }
    if (!source.isArray()) {
        return false;
    }
    for (const QJsonValue& line : source.toArray()) {
        if (!line.isString()) {
            return false;
        }
    }
    return true;
}

bool parseCell(const QJsonObject& record, NotebookCell& cell) {
    using Kind = NotebookCell::Kind;
    const QString type = record.value("cell_type").toString();
    if (type == "code" && record.value("outputs").isArray()) {
        cell.kind = Kind::Code;
    } else if (type == "markdown") {
        cell.kind = Kind::Markdown;
    } else if (type == "raw") {
        cell.kind = Kind::Raw;
    } else {
        return false;
    }
    if (!validSource(record.value("source"))) {
        return false;
    }
    cell.record = record;
    cell.source = notebookText(record.value("source"));
    return true;
}

QString checkFile(const QString& path, const QByteArray& baseline) {
    const auto conflict = [] { return tr("The notebook changed on disk. Save a copy to keep both versions."); };
    if (baseline.isEmpty()) {
        return QFileInfo::exists(path) ? conflict() : QString();
    }
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly) || file.size() > kMaxFileBytes) {
        return conflict();
    }
    const QByteArray bytes = file.read(kMaxFileBytes + 1);
    return file.error() == QFile::NoError && digest(bytes) == baseline ? QString() : conflict();
}

}  // namespace

QString notebookText(const QJsonValue& value) {
    if (value.isString()) {
        return value.toString();
    }
    QString result;
    for (const QJsonValue& part : value.toArray()) {
        result += part.toString();
    }
    return result;
}

NotebookCell NotebookCell::create(Kind kind) {
    NotebookCell cell;
    cell.kind = kind;
    cell.record = {{"id", QUuid::createUuid().toString(QUuid::Id128)}, {"metadata", QJsonObject{}}, {"source", QJsonArray{}}};
    if (kind == Kind::Code) {
        cell.setResult({}, QJsonValue::Null);
    }
    return cell;
}

QJsonObject NotebookCell::toJson() const {
    QJsonObject result = record;
    result.insert("cell_type", kind == Kind::Code ? "code" : kind == Kind::Markdown ? "markdown" : "raw");
    if (source != notebookText(record.value("source"))) {
        result.insert("source", source);
    }
    return result;
}

void NotebookCell::setResult(const QJsonArray& outputs, QJsonValue executionCount) {
    if (kind == Kind::Code) {
        record.insert("outputs", outputs);
        record.insert("execution_count", executionCount);
    }
}

QJsonArray NotebookCell::outputs() const {
    return record.value("outputs").toArray();
}

QString NotebookCell::summary() const {
    const auto count = record.value("execution_count");
    const QString prefix = kind == Kind::Code
        ? QStringLiteral("[%1]").arg(count.isDouble() ? QString::number(count.toInt()) : QStringLiteral(" "))
        : (kind == Kind::Markdown ? QStringLiteral("MD") : QStringLiteral("RAW"));
    return prefix + QStringLiteral("  ") + source.left(kSummaryLength).section(u'\n', 0, 0).simplified();
}

Notebook Notebook::blank() {
    Notebook result;
    const QJsonObject spec{{"display_name", "Python 3"}, {"language", "python"}, {"name", "python3"}};
    result.metadata = {{"nbformat", 4}, {"nbformat_minor", 5}, {"metadata", QJsonObject{{"kernelspec", spec}}}};
    result.cells.append(NotebookCell::create(NotebookCell::Kind::Code));
    return result;
}

QByteArray Notebook::serialize() const {
    QJsonObject root = metadata;
    QJsonArray items;
    for (const auto& cell : cells) {
        items.append(cell.toJson());
    }
    root.insert("cells", items);
    return QJsonDocument(root).toJson(QJsonDocument::Indented);
}

bool Notebook::isPython() const {
    const auto info = metadata.value("metadata").toObject();
    const QString language = info.value("kernelspec").toObject().value("language").toString();
    const QString name = info.value("language_info").toObject().value("name").toString();
    const auto python = [](const QString& value) { return value.isEmpty() || value.compare("python", Qt::CaseInsensitive) == 0; };
    return python(language) && python(name);
}

NotebookRead readNotebook(const QString& path) {
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly)) {
        return {{}, {}, file.errorString()};
    }
    const auto bytes = file.read(kMaxFileBytes + 1);
    if (file.error() != QFile::NoError) {
        return {{}, {}, file.errorString()};
    }
    if (bytes.size() > kMaxFileBytes) {
        return {{}, {}, tr("This notebook exceeds the 64 MiB file limit.")};
    }
    if (bytes.isEmpty()) {
        return {Notebook::blank(), digest(bytes), {}};
    }
    Notebook notebook;
    notebook.metadata = QJsonDocument::fromJson(bytes).object();
    if (notebook.metadata.value("nbformat").toInt() != 4 || !notebook.metadata.value("cells").isArray()) {
        return {{}, {}, tr("Open a valid Jupyter notebook in nbformat 4.")};
    }
    const auto items = notebook.metadata.take("cells").toArray();
    notebook.cells.reserve(items.size());
    for (const auto& item : items) {
        NotebookCell cell;
        if (!parseCell(item.toObject(), cell)) {
            return {{}, {}, tr("Unsupported or invalid notebook cell %1.").arg(notebook.cells.size() + 1)};
        }
        notebook.cells.append(std::move(cell));
    }
    return {std::move(notebook), digest(bytes), {}};
}

NotebookWrite writeNotebook(const QString& path, const Notebook& notebook, const QByteArray& baseline) {
    const QByteArray bytes = notebook.serialize();
    if (bytes.size() > kMaxFileBytes) {
        return {{}, tr("This notebook exceeds the 64 MiB file limit.")};
    }
    QSaveFile file(path);
    if (!file.open(QIODevice::WriteOnly) || file.write(bytes) != bytes.size()) {
        return {{}, file.errorString()};
    }
    // 在提交暫存檔前再比對，避免覆蓋其他視窗或程式的修改。
    // Check after writing the temporary file to narrow the window for conflicting changes.
    if (const auto error = checkFile(path, baseline); !error.isEmpty()) {
        file.cancelWriting();
        return {{}, error};
    }
    if (!file.commit()) {
        return {{}, file.errorString()};
    }
    return {digest(bytes), {}};
}

}  // namespace je
