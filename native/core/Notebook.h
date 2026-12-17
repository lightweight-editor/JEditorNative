#pragma once

#include <QJsonArray>
#include <QJsonObject>
#include <QList>
#include <QString>

namespace je {

/// 只編輯已知欄位，其他擴充資料原封保留。
/// Keep the original record so cell attachments and extension data survive edits.
struct NotebookCell {
    enum class Kind { Code, Markdown, Raw };
    Kind kind = Kind::Code;
    QString source;
    QJsonObject record;
    int liveOutputBytes = 0;

    static NotebookCell create(Kind kind);
    QJsonObject toJson() const;
    void setResult(const QJsonArray& outputs, QJsonValue executionCount);
    QJsonArray outputs() const;
    QString summary() const;
};

struct Notebook {
    QJsonObject metadata;
    QList<NotebookCell> cells;

    static Notebook blank();
    QByteArray serialize() const;
    bool isPython() const;
};

struct NotebookRead {
    Notebook notebook;
    QByteArray diskHash;
    QString error;
};

struct NotebookWrite {
    QByteArray diskHash;
    QString error;
};

/// 在工作執行緒讀寫。沒有檔案摘要時只允許建立新檔。
/// Run on a worker. An empty baseline digest means this must be a new file.
NotebookRead readNotebook(const QString& path);
NotebookWrite writeNotebook(const QString& path, const Notebook& notebook, const QByteArray& baseline);
QString notebookText(const QJsonValue& value);

}  // namespace je
