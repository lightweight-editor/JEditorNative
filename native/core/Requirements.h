#pragma once

#include "core/Packages.h"

#include <QByteArray>
#include <QHash>
#include <QList>
#include <QSet>
#include <QString>
#include <QStringList>

#include <optional>

namespace je {

/// 需求檔的種類：requirements*.txt／*.in 這類 pip 格式，或 pyproject.toml 的 [project] 相依套件。
/// The kind of requirements file: pip's format (requirements*.txt, *.in) or pyproject.toml's [project] dependencies.
enum class RequirementsKind { None, Text, Pyproject };
RequirementsKind requirementsKindForPath(const QString& path);

/// 一個版本條件，例如 >= 1.0 / One version clause, such as >= 1.0.
struct VersionClause {
    QString op;
    QString version;
    friend bool operator==(const VersionClause&, const VersionClause&) = default;
};

/// PEP 508 的一筆需求，以及它在檔案中的位置（UTF-16，行從 0 起算；-r 引入的需求 line 為 -1）。
/// One PEP 508 requirement and where it is in the file (UTF-16, 0-based lines; line is -1 for one pulled in by -r).
struct Requirement {
    QString name;
    /// PEP 503 正規化名稱 / The PEP 503 normalised name.
    QString key;
    QStringList extras;
    /// 原樣的版本條件文字，例如 ">=1.0,<2" / The specifier text as written, such as ">=1.0,<2".
    QString specifier;
    QList<VersionClause> clauses;
    /// 「;」後面的環境標記 / The environment marker after ';'.
    QString marker;
    /// name @ url 的網址 / The URL of a name @ url direct reference.
    QString url;
    int line = 0;
    int column = 0;
    int length = 0;

    /// 交給 pip install 的一個參數（不含標記，標記已經算過）/ The single pip install argument, without the
    /// marker, which has already been evaluated.
    QString installSpec() const;
};

/// requirements.txt 的內容：需求與 -r 引入的檔案（照寫法，相對於這個檔案）。
/// A requirements.txt: the requirements and the files -r pulls in, as written, relative to this file.
struct ParsedRequirements {
    QList<Requirement> requirements;
    QStringList includes;
};

/// 解析一筆 PEP 508 需求；不是合法需求時為空 / Parse one PEP 508 requirement; empty when it is not one.
std::optional<Requirement> parseRequirement(const QString& text);
/// 解析 pip 的需求檔：略過註解、選項（-e、-c、--index-url…）、路徑與網址，接上以 \ 結尾的行，記下 -r。
/// Parse a pip requirements file: comments, options (-e, -c, --index-url…), paths and URLs are skipped, lines ending
/// in \ are joined and -r includes are recorded.
ParsedRequirements parseRequirementsText(const QString& text);
/// pyproject.toml 的 [project].dependencies 與 [project.optional-dependencies] / pyproject.toml's
/// [project].dependencies and [project.optional-dependencies].
QList<Requirement> parsePyprojectDependencies(const QString& text);
/// 讀入 -r 引入的檔案（只讀一層，必須在 root 裡面，大小有上限）；在工作執行緒上呼叫。
/// Read the files -r pulls in: one level only, inside root, with a size cap. Call it on a worker thread.
QList<Requirement> readIncludedRequirements(const QString& filePath, const QStringList& includes, const QString& root);

/// 解析以逗號分隔的版本條件；有不合法的條件時 ok 為 false / Parse comma-separated version clauses; ok is false when
/// one of them is invalid.
QList<VersionClause> parseVersionSpecifiers(const QString& text, bool* ok = nullptr);
/// 版本是否符合全部條件（PEP 440：==、!=、通配 .*、~=、<、<=、>、>=、===）/ Whether a version meets every clause.
bool versionSatisfies(const QString& version, const QList<VersionClause>& clauses);

/// 環境標記的變數（python_version、sys_platform…）；沒有的變數視為符合。
/// The marker variables (python_version, sys_platform…); a variable that is missing counts as satisfied.
using MarkerEnvironment = QHash<QString, QString>;
/// 計算環境標記；無法解析時視為符合 / Evaluate an environment marker; one that cannot be parsed counts as satisfied.
bool evaluateMarker(const QString& marker, const MarkerEnvironment& environment);

/// 專案直譯器裡安裝的套件（以正規化名稱為鍵）、標記用的環境與模組到套件的對照。
/// What the project interpreter has installed (keyed by normalised name), its marker environment and the
/// module-to-distribution map.
struct InstalledPackages {
    QHash<QString, QString> versions;
    QHash<QString, QString> names;
    MarkerEnvironment environment;
    QHash<QString, QStringList> modules;
};

/// 查詢已安裝套件的指令（第一個元素是直譯器）；不經 pip，uv 建的環境也能用。
/// The command that lists the installed packages, interpreter first; it needs no pip, so uv's environments work too.
QStringList installedPackagesCommand(const QString& python, bool withModules);
/// 解析上面指令的輸出 / Parse that command's output.
std::optional<InstalledPackages> parseInstalledPackages(const QByteArray& output);

/// 不滿足的需求：installed 為空表示沒有安裝 / An unsatisfied requirement; installed is empty when it is missing.
struct RequirementProblem {
    Requirement requirement;
    QString installed;
};
/// 標記不適用與被忽略（正規化名稱）的需求不算 / Requirements whose marker does not apply, or that are ignored
/// (by normalised name), are skipped.
QList<RequirementProblem> unsatisfiedRequirements(const QList<Requirement>& requirements, const InstalledPackages& installed,
                                                  const QSet<QString>& ignored);

/// Sync Python Requirements 的版本寫法 / How Sync Python Requirements writes versions.
enum class VersionPolicy { Exact, Minimum, Compatible, None };
struct SyncOptions {
    VersionPolicy policy = VersionPolicy::Exact;
    bool removeUnused = false;
    bool keepExisting = true;
};
/// 一行需求，例如 requests==2.32.3 / One requirement line, such as requests==2.32.3.
QString requirementLine(const QString& name, const QString& version, VersionPolicy policy);
/// 把用到的套件同步進既有的需求檔內容：更新、保留或移除既有的行，新的依名稱排序加在最後。
/// Sync the used packages into an existing requirements text: existing lines are updated, kept or removed, and new
/// ones are appended sorted by name.
QString syncRequirementsText(const QString& existing, const QList<PackageInfo>& used, const SyncOptions& options);

/// 原始碼 import 的頂層模組（不含相對 import）/ The top-level modules a source imports, relative imports excluded.
QSet<QString> importedTopLevelModules(const QString& source);
/// 專案自己的頂層模組（由 / 分隔的相對路徑推得，src 版面也算）/ The project's own top-level modules, from
/// '/'-separated relative paths, src layouts included.
QSet<QString> localModuleNames(const QStringList& relativePaths);
/// import 的模組對應到已安裝的套件，依名稱排序 / The installed distributions behind the imported modules, sorted by name.
QList<PackageInfo> usedDistributions(const QSet<QString>& imports, const InstalledPackages& installed);

}  // namespace je
