#pragma once

#include <QByteArray>
#include <QList>
#include <QString>
#include <QStringList>

namespace je {

/// Git Log 視窗的一筆提交 / One commit in the Git Log window.
struct GitLogCommit {
    QString hash;
    QString shortHash;
    QStringList parents;
    QString author;
    qint64 time = 0;
    QStringList refs;
    QString subject;
};

/// `git log` 要用的格式：欄位以 NUL 分隔、每筆以 RS（0x1e）結尾，提交訊息裡的換行不會打亂解析。
/// The `git log` format to use: fields separated by NUL and records ended by RS (0x1e), so line
/// breaks in subjects cannot confuse the parser.
QString gitLogFormat();

/// 解析 gitLogFormat() 格式的輸出 / Parse output in the gitLogFormat() format.
QList<GitLogCommit> parseGitLogRecords(const QByteArray& output);

/// 圖中的一段線：從 from 欄畫到 to 欄 / One line segment of the graph, from lane from to lane to.
struct GraphEdge {
    int from = 0;
    int to = 0;
    friend bool operator==(const GraphEdge&, const GraphEdge&) = default;
};

/// 一列的圖：提交點所在的欄、上半段（從上一列進來）與下半段（往父提交）的線，以及這列用到的欄數。
/// One row of the graph: the commit's lane, the upper half (coming from the row above) and the lower
/// half (towards the parents) segments, and how many lanes the row uses.
struct GraphRow {
    int lane = 0;
    QList<GraphEdge> upper;
    QList<GraphEdge> lower;
    int width = 1;
};

/// 依父子關係排出分支線。輸入是由新到舊的提交（可分頁接續：lanes 帶著上一頁結束時的狀態）。
/// 自己算而不用 `git log --graph`，畫面才能用連續的線、不受字元格限制。
/// Lay out branch lanes from the parent links. Input is commits newest first; pages continue through
/// lanes, which carries the state at the end of the previous page. Computed here rather than parsed
/// from `git log --graph`, so the view can draw continuous lines unconstrained by character cells.
QList<GraphRow> layoutGraph(const QList<GitLogCommit>& commits, QStringList& lanes);

}  // namespace je
