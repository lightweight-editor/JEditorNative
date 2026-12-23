#include "core/UpdateCheck.h"

#include <QJsonDocument>
#include <QJsonObject>
#include <QVersionNumber>

namespace je {

namespace {

constexpr int kReleaseParts = 4;
constexpr qint64 kMaxBytes = 1024 * 1024;
constexpr char kLatestRelease[] = "https://api.github.com/repos/lightweight-editor/JEditorNative/releases/latest";
constexpr char kReleasePages[] = "https://github.com/lightweight-editor/JEditorNative/releases/";

std::optional<QVersionNumber> versionNumber(const QString& text) {
    qsizetype end = 0;
    const auto version = QVersionNumber::fromString(text, &end);
    return version.isNull() || end != text.size() ? std::nullopt : std::optional(version);
}

}  // namespace

bool isReleaseVersion(const QString& version) {
    const auto number = versionNumber(version);
    return number && number->segmentCount() == kReleaseParts;
}

bool isNewerVersion(const QString& candidate, const QString& current) {
    const auto left = versionNumber(candidate);
    const auto right = versionNumber(current);
    return left && right && QVersionNumber::compare(*left, *right) > 0;
}

std::optional<ReleaseInfo> parseLatestRelease(const QByteArray& json) {
    const QJsonObject release = QJsonDocument::fromJson(json).object();
    QString version = release.value("tag_name").toString();
    if (version.startsWith(u'v')) {
        version.remove(0, 1);
    }
    const QString page = release.value("html_url").toString();
    if (!isReleaseVersion(version) || release.value("draft").toBool() || release.value("prerelease").toBool()
        || !page.startsWith(QLatin1StringView(kReleasePages))) {
        return std::nullopt;
    }
    return ReleaseInfo{version, QUrl(page, QUrl::StrictMode)};
}

QStringList updateCheckArguments() {
    return {"--silent",   "--show-error", "--fail",         "--location",     "--proto", "=https",
            "--max-redirs", "3",          "--connect-timeout", "10",          "--max-time", "30",
            "--max-filesize", QString::number(kMaxBytes),   "--user-agent",   "JEditorNative",
            "--header",   "Accept: application/vnd.github+json", QString::fromLatin1(kLatestRelease)};
}

qint64 updateCheckMaxBytes() {
    return kMaxBytes;
}

}  // namespace je
