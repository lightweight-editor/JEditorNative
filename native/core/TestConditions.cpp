#include "core/TestConditions.h"

#include "core/PytestResults.h"
#include "core/RunConfig.h"

#include <QCryptographicHash>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QRegularExpression>

namespace je {
namespace {

constexpr qint64 kMaxFileBytes = 1024 * 1024;
constexpr qint64 kMaxTotalBytes = 8 * kMaxFileBytes;
constexpr int kMaxLines = 256;
constexpr int kMaxWidth = 512;

QString digest(const QByteArray& bytes) {
    return QString::fromLatin1(QCryptographicHash::hash(bytes, QCryptographicHash::Sha256).toHex());
}

struct Sources {
    QDateTime began;
    QHash<QString, TestConditions> cache;
    qint64 remaining = kMaxTotalBytes;

    TestConditions read(const QString& path, bool test = false) {
        if (cache.contains(path)) {
            return cache.value(path);
        }
        auto& sample = cache[path];
        QFile file(path);
        if (remaining <= 0 || path.isEmpty() || !QFileInfo(path).isFile() || !file.open(QIODevice::ReadOnly)) {
            return {};
        }
        const auto bytes = file.read(kMaxFileBytes + 1);
        remaining -= bytes.size();
        if (remaining < 0 || bytes.size() > kMaxFileBytes || file.error() != QFile::NoError || file.fileTime(QFile::FileModificationTime) > began) {
            return {};
        }
        sample.testDigest = digest(bytes);
        if (test) {
            const auto lines = QString::fromUtf8(bytes).split(u'\n');
            for (int i = 0; i < lines.size() && sample.lines.size() < kMaxLines; ++i) {
                const auto& line = lines.at(i);
                if (line.contains("assert") || line.contains("parametrize") || line.contains("skip") || line.contains("xfail")) {
                    sample.lines.insert(i, line.trimmed().left(kMaxWidth));
                }
            }
        }
        return sample;
    }
};

QString configuration(const RunCommand& command, const QJsonArray& metadata, Sources& sources) {
    auto labels = metadata.at(0).toArray();
    const auto ini = metadata.at(1).toString();
    if (!ini.isEmpty()) {
        const auto version = sources.read(ini).testDigest;
        if (version.isEmpty()) {
            return {};
        }
        labels.append(version);
    }
    labels.append(command.program);
    labels.append(QDir(command.workingDirectory).absolutePath());
    labels.append(QJsonArray::fromStringList(command.arguments));
    auto env = command.environment.toStringList();
    env.sort();
    labels.append(QJsonArray::fromStringList(env));
    return digest(QJsonDocument(labels).toJson(QJsonDocument::Compact));
}

QString fixtures(TestConditions& sample, const QJsonArray& files, Sources& sources, const QDir& cwd, const QString& physicalPrefix) {
    QByteArray versions;
    for (const auto& file : files) {
        const auto path = QDir::fromNativeSeparators(file.toString());
        const auto version = sources.read(path).testDigest;
        if (version.isEmpty()) {
            return {};
        }
        const auto relative = !physicalPrefix.isEmpty() && path.startsWith(physicalPrefix)
            ? path.mid(physicalPrefix.size()) : cwd.relativeFilePath(path);
        sample.fixtures.append(relative);
        versions += relative.toUtf8() + '\0' + version.toLatin1();
    }
    return digest(versions);
}

}  // namespace

Comparison compareRuns(const TestConditions& before, const TestConditions& after) {
    bool unknown = false;
    for (auto field : {&TestConditions::testDigest, &TestConditions::fixtureDigest, &TestConditions::configDigest}) {
        if ((before.*field).isEmpty() || (after.*field).isEmpty()) {
            unknown = true;
        } else if (before.*field != after.*field) {
            return Comparison::Changed;
        }
    }
    return unknown ? Comparison::Unknown : Comparison::Same;
}

QHash<QString, TestConditions> readTestConditions(const QString& report, const RunCommand& command,
                                                 const QDateTime& began, const std::atomic_bool& cancel) {
    QFile file(report + QStringLiteral(".root.cases"));
    if (command.remote || !file.open(QIODevice::ReadOnly) || file.size() > kMaxTotalBytes) {
        return {};
    }
    const auto metadata = QJsonDocument::fromJson(file.read(kMaxTotalBytes)).array();
    if (metadata.size() != 3 || metadata.at(0).toArray().size() != 4) {
        return {};
    }
    Sources sources{began};
    QHash<QString, TestConditions> result;
    const QDir cwd(command.workingDirectory);
    const auto physical = cwd.canonicalPath();
    const auto physicalPrefix = physical.isEmpty() || physical == cwd.absolutePath() ? QString() : physical + u'/';
    const auto version = configuration(command, metadata, sources);
    static const QRegularExpression python(QStringLiteral(R"(^([0-9]{1,3}\.[0-9]{1,3}\.[0-9]{1,3})(?:\s|$))"));
    const auto runtime = python.match(metadata.at(0).toArray().at(1).toString()).captured(1);
    const auto cases = metadata.at(2).toObject();
    for (auto it = cases.begin(); it != cases.end() && !cancel.load(); ++it) {
        if (!validTestNode(it.key()) || !it.value().isArray()) {
            continue;
        }
        const auto path = cwd.absoluteFilePath(it.key().section(QStringLiteral("::"), 0, 0));
        auto sample = sources.read(path, true);
        sample.configDigest = version;
        sample.pythonVersion = runtime;
        sample.fixtureDigest = fixtures(sample, it.value().toArray(), sources, cwd, physicalPrefix);
        result.insert(it.key(), sample);
    }
    return result;
}

}  // namespace je
