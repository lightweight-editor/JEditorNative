#pragma once

#include <QByteArray>
#include <QDateTime>
#include <QList>
#include <QSet>
#include <QStringList>
#include <optional>

class QDir;

namespace je {

struct PackageObservation {
    QString outcome;
    QDateTime sampled;
    QString tree;
    QString testDigest;
    QString configDigest;
    QString failurePath;
    int failureLine = 0;
    bool operator==(const PackageObservation&) const = default;
};

struct PackageItem {
    enum Kind { Scope, Comment, Test, Criterion };
    QString id;
    Kind kind = Scope;
    QString path = {};
    int line = 0;
    int lines = 0;
    bool deleted = false;
    QString tree = {};
    QString node = {};
    QString text = {};
    QString link = {};
    std::optional<PackageObservation> observation = {};
    bool operator==(const PackageItem&) const = default;
};

struct HandoffPackage {
    static constexpr int kMaxItems = 100;
    static constexpr int kMaxBytes = 256 * 1024;
    QString id;
    QString previous;
    int version = 1;
    QString tree;
    QList<PackageItem> items;
    bool operator==(const HandoffPackage&) const = default;
};

struct PackageRead {
    std::optional<HandoffPackage> package;
    QString error;
    QSet<QString> missing;
};

QByteArray encodePackage(const HandoffPackage& package);
QByteArray fingerprint(const HandoffPackage& package);

namespace handoffFormat {
bool safeText(const QString& text);
bool validId(const QString& text);
bool validTree(const QString& text);
bool safePath(const QString& path);
bool inside(const QDir& root, const QString& relative, bool& missing);
int fields(const QByteArray& data);
}
PackageRead decodePackage(const QByteArray& bytes);
PackageRead loadPackage(const QString& path, const QString& project);
QString savePackage(const QString& path, const QByteArray& bytes);

struct ImportedItem {
    QString packageId;
    QByteArray fingerprint;
    PackageItem item;
    int localComment = 0;
};

struct PackageInbox {
    QList<ImportedItem> items;
    bool conflicts(const HandoffPackage& package) const;
    bool contains(const QString& packageId, const QString& itemId) const;
    bool include(const HandoffPackage& package, const QSet<QString>& ids);
};

}  // namespace je
