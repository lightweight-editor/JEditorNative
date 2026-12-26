#pragma once

#include "core/LspTypes.h"

#include <QRegularExpression>
#include <QString>
#include <QStringList>

#include <atomic>
#include <optional>

namespace je {

/// 搜尋一整個專案時只編譯一次遮罩 / Compile wildcards once per project search.
class FileScope {
public:
    FileScope(const QString& directory, const QString& mask);
    bool contains(const QString& relativePath) const;

private:
    QString prefix_;
    QList<QRegularExpression> included_;
    QList<QRegularExpression> excluded_;
};

/// 檔名是否符合遮罩（以逗號或分號分隔的萬用字元，例如 "*.py, *.md"；!開頭表示排除）；空遮罩全部符合。
/// Whether a file name matches a mask: comma- or semicolon-separated wildcards such as "*.py, *.md",
/// with a leading ! to exclude; an empty mask matches everything.
bool matchesFileMask(const QString& relativePath, const QString& mask);

/// 搜尋範圍內的檔案：directory 是相對於專案根目錄的資料夾（空白表示整個專案），再套用遮罩。
/// The files in a search scope: directory is relative to the project root (empty for the whole
/// project), then the mask applies.
QStringList filterSearchFiles(const QStringList& relativeFiles, const QString& directory, const QString& mask);

bool appendReplacement(QString& out, QStringView replacement, const QRegularExpressionMatch& match,
                       bool regex, qsizetype limit);

/// 把文字裡所有符合處換掉；不是正規表示式時取代文字照字面放（\1 不會被展開），count 回報換了幾處。
/// Replace every match in a text; without regex the replacement is taken literally (\1 is not
/// expanded). count reports how many were replaced.
QString replaceMatches(const QString& text, const QRegularExpression& pattern, const QString& replacement, bool regex,
                       int* count, const std::atomic_bool* cancel = nullptr);

struct ReplacementSpec {
    QRegularExpression pattern;
    QString replacement;
    bool regex = false;
};

struct PreparedReplacement {
    QString text;
    QByteArray bytes;
    /// 磁碟檔案原本的內容 / What the file on disk held.
    QByteArray original;
    int count = 0;
    QByteArray diskVersion;
    int documentVersion = -1;
};

/// 空的 diskVersion 表示只改編輯器，絕不落盤。磁碟檔在讀入與提交前都要比對搜尋時的版本。
/// An empty diskVersion means an editor-only edit. Verify disk content on read and again just before commit.
PreparedReplacement prepareReplacement(const QString& path, const QByteArray& diskVersion, const QString& buffer,
                                       const ReplacementSpec& spec, const std::atomic_bool& cancel);
/// 沒有緩衝區時讀取磁碟快照。無效範圍或重疊的編輯會令整份檔案失敗。
/// Read a disk snapshot when no editor buffer is supplied. Invalid or overlapping ranges reject the whole file.
PreparedReplacement prepareWorkspaceReplacement(const QString& path, const std::optional<QString>& buffer,
                                                 QList<LspTextEdit> edits, const std::atomic_bool& cancel);
bool commitReplacement(const QString& path, const QByteArray& diskVersion, const QByteArray& bytes,
                       const std::atomic_bool& cancel, const std::atomic_bool& opened);

}  // namespace je
