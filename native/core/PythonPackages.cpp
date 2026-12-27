#include "core/PythonPackages.h"

#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QRegularExpression>
#include <QUrl>

#include <algorithm>
#include <initializer_list>
#include <iterator>
#include <limits>
#include <utility>

namespace je {

namespace {

constexpr qsizetype kMaxResponseBytes = qsizetype{32} * 1024 * 1024;
constexpr int kConnectTimeoutSeconds = 10;
constexpr int kMaxTimeSeconds = 30;
constexpr qsizetype kMaxNameLength = 200;
// 預覽階段：a、b、rc；沒有預覽段時依 PEP 440 排在全部之前（只有 dev）或之後
// Pre-release phases a, b and rc; without one, PEP 440 puts the version before them all (dev only) or after.
constexpr int kPhaseAlpha = 0;
constexpr int kPhaseBeta = 1;
constexpr int kPhaseCandidate = 2;
constexpr int kPhaseBeforeAll = -1;
constexpr int kPhaseAfterAll = 3;
constexpr qint64 kNone = -1;

struct ParsedVersion {
    bool valid = false;
    qint64 epoch = 0;
    QList<qint64> release;
    int prePhase = kPhaseBeforeAll;
    qint64 preNumber = 0;
    bool hasPre = false;
    qint64 post = kNone;
    qint64 dev = kNone;
    QString local;
};

// PEP 440 附錄的正規表示式 / The regular expression from PEP 440's appendix.
constexpr char kVersionPattern[] = R"re(^v?(?:(\d+)!)?(\d+(?:\.\d+)*))re"
                                   R"re((?:[-_.]?(alpha|beta|preview|pre|a|b|c|rc)[-_.]?(\d+)?)?)re"
                                   R"re((?:-(\d+)|[-_.]?(post|rev|r)[-_.]?(\d+)?)?)re"
                                   R"re((?:[-_.]?(dev)[-_.]?(\d+)?)?)re"
                                   R"re((?:\+([a-z0-9]+(?:[-_.][a-z0-9]+)*))?$)re";

const QRegularExpression& versionPattern() {
    // 解析在工作執行緒上也會用到：每個執行緒一份，不共用同一個物件
    // Parsing also runs on workers: one object per thread instead of sharing one.
    static thread_local const QRegularExpression pattern(QString::fromLatin1(kVersionPattern), QRegularExpression::CaseInsensitiveOption);
    return pattern;
}

int phaseOf(const QString& label) {
    const QString lower = label.toLower();
    if (lower == QLatin1String("a") || lower == QLatin1String("alpha")) {
        return kPhaseAlpha;
    }
    return lower == QLatin1String("b") || lower == QLatin1String("beta") ? kPhaseBeta : kPhaseCandidate;
}

ParsedVersion parseVersion(const QString& text) {
    ParsedVersion version;
    const QRegularExpressionMatch match = versionPattern().match(text.trimmed());
    if (!match.hasMatch()) {
        return version;
    }
    version.valid = true;
    version.epoch = match.captured(1).toLongLong();
    for (const QString& part : match.captured(2).split(u'.')) {
        version.release.append(part.toLongLong());
    }
    if (match.hasCaptured(3)) {
        version.hasPre = true;
        version.prePhase = phaseOf(match.captured(3));
        version.preNumber = match.captured(4).toLongLong();
    }
    if (match.hasCaptured(5)) {
        version.post = match.captured(5).toLongLong();
    } else if (match.hasCaptured(6)) {
        version.post = match.captured(7).toLongLong();
    }
    if (match.hasCaptured(8)) {
        version.dev = match.captured(9).toLongLong();
    }
    version.local = match.captured(10).toLower();
    return version;
}

template <typename T>
int compareValues(const T& left, const T& right) {
    return left < right ? -1 : (right < left ? 1 : 0);
}

int compareRelease(const QList<qint64>& left, const QList<qint64>& right) {
    // 結尾的 0 不算：1.0 與 1.0.0 相同 / Trailing zeros do not count: 1.0 equals 1.0.0.
    const qsizetype length = std::max(left.size(), right.size());
    for (qsizetype i = 0; i < length; ++i) {
        if (const int result = compareValues(left.value(i), right.value(i))) {
            return result;
        }
    }
    return 0;
}

std::pair<int, qint64> preKey(const ParsedVersion& version) {
    if (version.hasPre) {
        return {version.prePhase, version.preNumber};
    }
    // 只有 dev 的版本（1.0.dev1）排在 1.0a1 之前；其他沒有預覽段的排在預覽版之後
    // A dev-only version (1.0.dev1) sorts before 1.0a1; any other version without a pre-release part after them.
    return {version.post == kNone && version.dev != kNone ? kPhaseBeforeAll : kPhaseAfterAll, 0};
}

qint64 devKey(const ParsedVersion& version) {
    return version.dev == kNone ? std::numeric_limits<qint64>::max() : version.dev;
}

int compareLocal(const QString& left, const QString& right) {
    // 數字段比數字、比文字段大；短的排前面 / Numeric segments compare as numbers and beat text; shorter first.
    static thread_local const QRegularExpression separator(QStringLiteral("[-_.]"));
    const QStringList leftParts = left.split(separator, Qt::SkipEmptyParts);
    const QStringList rightParts = right.split(separator, Qt::SkipEmptyParts);
    const qsizetype common = std::min(leftParts.size(), rightParts.size());
    for (qsizetype i = 0; i < common; ++i) {
        bool leftNumeric = false;
        bool rightNumeric = false;
        const qint64 leftNumber = leftParts.at(i).toLongLong(&leftNumeric);
        const qint64 rightNumber = rightParts.at(i).toLongLong(&rightNumeric);
        int result = 0;
        if (leftNumeric && rightNumeric) {
            result = compareValues(leftNumber, rightNumber);
        } else if (leftNumeric != rightNumeric) {
            result = leftNumeric ? 1 : -1;
        } else {
            result = compareValues(leftParts.at(i), rightParts.at(i));
        }
        if (result != 0) {
            return result;
        }
    }
    return compareValues(leftParts.size(), rightParts.size());
}

int compareParsed(const ParsedVersion& left, const ParsedVersion& right) {
    if (const int result = compareValues(left.epoch, right.epoch)) {
        return result;
    }
    if (const int result = compareRelease(left.release, right.release)) {
        return result;
    }
    if (const int result = compareValues(preKey(left), preKey(right))) {
        return result;
    }
    if (const int result = compareValues(left.post, right.post)) {
        return result;
    }
    if (const int result = compareValues(devKey(left), devKey(right))) {
        return result;
    }
    return compareLocal(left.local, right.local);
}

bool isWebUrl(const QString& text) {
    const QUrl url(text.trimmed(), QUrl::StrictMode);
    return url.isValid() && !url.host().isEmpty()
           && (url.scheme() == QLatin1String("https") || url.scheme() == QLatin1String("http"));
}

/// project_urls 的鍵各專案寫法不同（Homepage、Source Code…）：比對時去掉大小寫、空白與連字號
/// Projects spell project_urls keys differently (Homepage, Source Code…): compare without case, spaces or dashes.
QString projectUrl(const QJsonObject& urls, std::initializer_list<QLatin1StringView> keys) {
    static thread_local const QRegularExpression ignored(QStringLiteral("[\\s_-]+"));
    for (auto it = urls.begin(); it != urls.end(); ++it) {
        const QString key = it.key().toLower().remove(ignored);
        const QString value = it.value().toString().trimmed();
        if (std::find(keys.begin(), keys.end(), key) != keys.end() && isWebUrl(value)) {
            return value;
        }
    }
    return {};
}

QString firstWebUrl(std::initializer_list<QString> candidates) {
    for (const QString& candidate : candidates) {
        if (isWebUrl(candidate)) {
            return candidate.trimmed();
        }
    }
    return {};
}

void fillLinks(PyPiProject& project, const QJsonObject& info) {
    const QJsonObject urls = info.value(QLatin1String("project_urls")).toObject();
    project.homePage = firstWebUrl({info.value(QLatin1String("home_page")).toString(),
                                    projectUrl(urls, {QLatin1StringView("homepage"), QLatin1StringView("home")}),
                                    info.value(QLatin1String("project_url")).toString()});
    project.documentation = firstWebUrl(
        {info.value(QLatin1String("docs_url")).toString(),
         projectUrl(urls, {QLatin1StringView("documentation"), QLatin1StringView("docs"), QLatin1StringView("doc")})});
    project.source = projectUrl(urls, {QLatin1StringView("source"), QLatin1StringView("sourcecode"), QLatin1StringView("repository"),
                                       QLatin1StringView("code"), QLatin1StringView("github")});
}

bool allFilesYanked(const QJsonArray& files) {
    return std::all_of(files.begin(), files.end(),
                       [](const QJsonValue& file) { return file.toObject().value(QLatin1String("yanked")).toBool(); });
}

QStringList availableVersions(const QJsonObject& releases) {
    // 沒有檔案或全部撤回的版本裝不了；不合 PEP 440 的鍵不放進指令 / A release without files, or with every file
    // yanked, cannot be installed; a key that is not PEP 440 never goes into a command.
    QStringList versions;
    for (auto it = releases.begin(); it != releases.end(); ++it) {
        const QJsonArray files = it.value().toArray();
        if (!files.isEmpty() && !allFilesYanked(files) && parseVersion(it.key()).valid) {
            versions.append(it.key());
        }
    }
    sortVersionsDescending(versions);
    return versions;
}

}  // namespace

std::optional<PyPiProject> parsePyPiProject(const QByteArray& json) {
    QJsonParseError error{};
    const QJsonObject root = QJsonDocument::fromJson(json, &error).object();
    const QJsonObject info = root.value(QLatin1String("info")).toObject();
    if (error.error != QJsonParseError::NoError || info.value(QLatin1String("name")).toString().isEmpty()) {
        return std::nullopt;
    }
    PyPiProject project;
    project.name = info.value(QLatin1String("name")).toString();
    project.summary = info.value(QLatin1String("summary")).toString().simplified();
    project.latest = info.value(QLatin1String("version")).toString();
    project.requiresPython = info.value(QLatin1String("requires_python")).toString();
    fillLinks(project, info);
    project.versions = availableVersions(root.value(QLatin1String("releases")).toObject());
    if (!parseVersion(project.latest).valid) {
        const auto stable = std::find_if(project.versions.cbegin(), project.versions.cend(),
                                         [](const QString& version) { return !isPreReleaseVersion(version); });
        project.latest = stable != project.versions.cend() ? *stable : project.versions.value(0);
    }
    return project;
}

QString normalizedPackageName(const QString& name) {
    static const QRegularExpression separators(QStringLiteral("[-_.]+"));
    return name.trimmed().toLower().replace(separators, QStringLiteral("-"));
}

bool isValidPackageName(const QString& name) {
    static const QRegularExpression pattern(QStringLiteral("^[A-Za-z0-9](?:[A-Za-z0-9._-]*[A-Za-z0-9])?$"));
    return name.size() <= kMaxNameLength && pattern.match(name).hasMatch();
}

int comparePythonVersions(const QString& left, const QString& right) {
    const ParsedVersion leftVersion = parseVersion(left);
    const ParsedVersion rightVersion = parseVersion(right);
    if (!leftVersion.valid || !rightVersion.valid) {
        if (leftVersion.valid != rightVersion.valid) {
            return leftVersion.valid ? 1 : -1;
        }
        return compareValues(left, right);
    }
    return compareParsed(leftVersion, rightVersion);
}

bool isPreReleaseVersion(const QString& version) {
    const ParsedVersion parsed = parseVersion(version);
    return parsed.valid && (parsed.hasPre || parsed.dev != kNone);
}

void sortVersionsDescending(QStringList& versions) {
    std::stable_sort(versions.begin(), versions.end(),
                     [](const QString& left, const QString& right) { return comparePythonVersions(left, right) > 0; });
}

PackageUpdate packageUpdate(const QString& installed, const QString& latest) {
    const auto current = parseVersion(installed);
    const auto available = parseVersion(latest);
    if (!current.valid || !available.valid) return PackageUpdate::Unknown;
    return compareParsed(available, current) > 0 ? PackageUpdate::Available : PackageUpdate::Current;
}

bool hasNewerVersion(const QString& installed, const QString& latest) {
    return packageUpdate(installed, latest) == PackageUpdate::Available;
}

QString pypiProjectUrl(const QString& name) {
    if (!isValidPackageName(name)) {
        return {};
    }
    return QStringLiteral("https://pypi.org/pypi/%1/json").arg(normalizedPackageName(name));
}

QStringList pypiCurlArguments(const QString& name) {
    const QString url = pypiProjectUrl(name);
    if (url.isEmpty()) {
        return {};
    }
    // --fail：查無此專案時 curl 以 22 結束，不把錯誤頁當成資料 / --fail: an unknown project ends curl with 22,
    // so an error page is never taken for data.
    return {QStringLiteral("--silent"),          QStringLiteral("--show-error"),
            QStringLiteral("--fail"),            QStringLiteral("--location"),
            QStringLiteral("--proto"),           QStringLiteral("=https"),
            QStringLiteral("--proto-redir"),     QStringLiteral("=https"),
            QStringLiteral("--tlsv1.2"),         QStringLiteral("--connect-timeout"),
            QString::number(kConnectTimeoutSeconds), QStringLiteral("--max-time"),
            QString::number(kMaxTimeSeconds),    QStringLiteral("--max-filesize"),
            QString::number(kMaxResponseBytes),  QStringLiteral("--header"),
            QStringLiteral("Accept: application/json"), url};
}

qsizetype pypiMaxResponseBytes() {
    return kMaxResponseBytes;
}

QList<PackageInfo> filterInstalledPackages(const QList<PackageInfo>& packages, const QString& query) {
    const QString needle = normalizedPackageName(query);
    if (needle.isEmpty()) {
        return packages;
    }
    QList<PackageInfo> matches;
    std::copy_if(packages.cbegin(), packages.cend(), std::back_inserter(matches),
                 [&needle](const PackageInfo& package) { return normalizedPackageName(package.name).contains(needle); });
    return matches;
}

QStringList packageInstallArguments(const QString& name, const QString& version) {
    if (version.isEmpty() || !parseVersion(version).valid) {
        return {QStringLiteral("install"), name};
    }
    return {QStringLiteral("install"), name + QStringLiteral("==") + version.trimmed()};
}

QStringList packageUninstallArguments(const QString& name) {
    return {QStringLiteral("uninstall"), QStringLiteral("-y"), name};
}

QStringList bytecodeCommand(const QString& python, const QString& codeName) {
    // 原始碼從標準輸入讀，未存檔的內容也看得到；語法錯誤只印一行
    // The source comes from standard input, so unsaved text is shown too; a syntax error prints one line.
    static const QString script = QStringLiteral(
        "import dis, sys\n"
        "source = sys.stdin.read()\n"
        "try:\n"
        "    code = compile(source, sys.argv[1], 'exec')\n"
        "except SyntaxError as error:\n"
        "    sys.exit('SyntaxError: %s (line %s)' % (error.msg, error.lineno))\n"
        "dis.dis(code)\n");
    return {python, QStringLiteral("-I"), QStringLiteral("-X"), QStringLiteral("utf8"), QStringLiteral("-c"), script, codeName};
}

}  // namespace je
