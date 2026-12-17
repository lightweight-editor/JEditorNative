#include "syntax/TextMateImport.h"

#include "syntax/TextMate.h"

#include <QCryptographicHash>
#include <QDir>
#include <QDirIterator>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSet>
#include <QTemporaryDir>
#include <QThreadPool>

#include <algorithm>

namespace je {
namespace {

constexpr int kMaxBundleEntries = 512;
constexpr int kMaxBundleGrammars = 32;
constexpr int kMaxBundleBytes = 4 * 1024 * 1024;
constexpr int kMaxLabelUnits = 160;

bool grammarFile(const QString& name) {
    return name.endsWith(QStringLiteral(".tmLanguage.json"), Qt::CaseInsensitive)
           || name.endsWith(QStringLiteral(".tmLanguage"), Qt::CaseInsensitive)
           || name.endsWith(QStringLiteral(".plist"), Qt::CaseInsensitive);
}

QStringList collectFiles(const QFileInfo& source, const std::atomic_bool& cancel) {
    if (cancel.load() || pluginLink(source)) {
        return {};
    }
    if (source.isFile() && grammarFile(source.fileName())) {
        return {source.absoluteFilePath()};
    }
    if (!source.isDir()) {
        return {};
    }
    for (const auto& path : {QStringLiteral("Syntaxes"), QStringLiteral("syntaxes"),
                             QStringLiteral("Contents/Resources/Syntaxes")}) {
        const auto directory = pluginChild(source.absoluteFilePath(), path);
        if (directory.isEmpty() || !QFileInfo(directory).isDir()) {
            continue;
        }
        QStringList files;
        int visited = 0;
        QDirIterator entries(directory, QDir::AllEntries | QDir::NoDotAndDotDot | QDir::System | QDir::Hidden);
        while (entries.hasNext() && !cancel.load()) {
            const auto file = entries.nextFileInfo();
            if (++visited > kMaxBundleEntries) {
                return {};
            }
            if (grammarFile(file.fileName())) {
                if (files.size() >= kMaxBundleGrammars || pluginLink(file) || !file.isFile()) {
                    return {};
                }
                files.append(file.absoluteFilePath());
            }
        }
        files.sort();
        return files;
    }
    return {};
}

QString identifier(const QString& domain, const QString& key) {
    const auto bytes = (domain + u'/' + key.toCaseFolded()).toUtf8();
    return QStringLiteral("textmate.") + QString::fromLatin1(QCryptographicHash::hash(bytes, QCryptographicHash::Sha256)
                                                                 .toHex().left(20));
}

QJsonObject languageEntry(const TextMateGrammar& grammar, const QString& file) {
    QJsonArray extensions;
    QJsonArray filenames;
    for (auto type : grammar.fileTypes()) {
        if (type.startsWith(QStringLiteral("*."))) {
            type.remove(0, 2);
        }
        if (!validPluginPath(type) || type.contains(u'/')) {
            continue;
        }
        if (type.startsWith(u'.') || type.at(0).isUpper()) {
            filenames.append(type);
        }
        if (!type.startsWith(u'.')) {
            extensions.append(type);
        }
    }
    const auto label = grammar.name().isEmpty() ? grammar.scopeName() : grammar.name().left(kMaxLabelUnits);
    return {{"id", identifier(QStringLiteral("scope"), grammar.scopeName())}, {"name", label},
            {"extensions", extensions}, {"filenames", filenames}, {"textMate", file}};
}

bool writeSource(const QString& path, const QByteArray& data, QString* error) {
    QFile file(path);
    if (!file.open(QIODevice::WriteOnly | QIODevice::NewOnly) || file.write(data) != data.size() || !file.flush()) {
        if (error) {
            *error = file.errorString();
        }
        return false;
    }
    return true;
}

struct Bundle {
    QSet<QString> scopes;
    QJsonArray languages;
    qint64 available = kMaxBundleBytes;

    bool append(const QString& path, const QTemporaryDir& folder, const std::atomic_bool& cancel, QString* error) {
        const auto bytes = readPluginFile(path, std::min(available, kMaxTextMateBytes), error);
        if (bytes.isEmpty() || cancel.load()) {
            return false;
        }
        available -= bytes.size();
        const auto grammar = TextMateGrammar::compile(bytes, error, &cancel);
        if (!grammar) {
            return false;
        }
        const auto scope = grammar->scopeName().toCaseFolded();
        if (scopes.contains(scope)) {
            if (error) {
                *error = QStringLiteral("duplicate scopeName: %1").arg(scope);
            }
            return false;
        }
        scopes.insert(scope);
        const auto name = QStringLiteral("grammar-%1.tmLanguage").arg(languages.size() + 1);
        if (!writeSource(folder.filePath(name), bytes, error)) {
            return false;
        }
        languages.append(languageEntry(*grammar, name));
        return true;
    }
};

}  // namespace

std::optional<PluginInstallPlan> planTextMateInstall(const QString& source, const QString& pluginsDir,
                                                     const std::atomic_bool& cancel, QString* error) {
    if (error) {
        error->clear();
    }
    const QFileInfo info(source);
    const auto files = collectFiles(info, cancel);
    if (files.isEmpty() || cancel.load()) {
        if (error) {
            *error = QStringLiteral("expected a grammar file or a bundle containing Syntaxes");
        }
        return std::nullopt;
    }
    auto folder = std::make_unique<QTemporaryDir>();
    if (!folder->isValid()) {
        if (error) {
            *error = folder->errorString();
        }
        return std::nullopt;
    }
    Bundle bundle;
    for (const auto& file : files) {
        if (cancel.load() || !bundle.append(file, *folder, cancel, error)) {
            return std::nullopt;
        }
    }
    const auto name = info.isDir() ? info.completeBaseName().left(kMaxLabelUnits)
                                   : bundle.languages.first().toObject().value("name").toString();
    const auto id = info.isDir() ? identifier(QStringLiteral("bundle"), name)
                                 : identifier(QStringLiteral("grammar"), *bundle.scopes.cbegin());
    const QJsonObject manifest{{"id", id}, {"name", name}, {"formatVersion", 2},
                               {"description", "TextMate"}, {"languages", bundle.languages}};
    if (cancel.load() || !writeSource(folder->filePath("plugin.json"), QJsonDocument(manifest).toJson(), error)) {
        return std::nullopt;
    }
    auto plan = planPluginInstall(folder->path(), pluginsDir, id, error);
    if (plan) {
        plan->preparedSource = std::shared_ptr<QTemporaryDir>(folder.release(), [](QTemporaryDir* temp) {
            pluginFilePool()->start([temp] { delete temp; });
        });
    }
    return plan;
}

}  // namespace je
