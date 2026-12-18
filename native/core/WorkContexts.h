#pragma once

#include <QByteArray>
#include <QDateTime>
#include <QJsonObject>
#include <QList>
#include <QString>
#include <QStringList>

namespace je {

inline constexpr int kMaxWorkContexts = 50;
inline constexpr int kMaxContextFiles = 200;
inline constexpr qsizetype kMaxContextName = 120;

/// PyCharm 的 Context：一組開啟的檔案，含各自的游標、捲動與摺疊，以及目前的檔案。
/// PyCharm's context: a set of open files with their caret, scroll and folds, plus the current file.
struct WorkContext {
    QString name;
    QStringList files;
    QString current;
    /// 檔案路徑 → 編輯器狀態 / File path → editor state.
    QJsonObject states;
    QDateTime saved;
};

/// 依儲存時間由新到舊；損毀或超出上限的項目略過，不影響其他項目。
/// Newest first. A damaged or oversized entry is skipped without affecting the others.
QList<WorkContext> readWorkContexts(const QByteArray& json);
QByteArray writeWorkContexts(const QList<WorkContext>& contexts);

/// 同名的取代舊的並移到最前面；超過上限時捨棄最舊的。名稱空白時不變。
/// A context with the same name replaces the old one and moves to the front. Past the limit the oldest is
/// dropped. An empty name changes nothing.
QList<WorkContext> withContext(QList<WorkContext> contexts, WorkContext context);
QList<WorkContext> withoutContext(QList<WorkContext> contexts, const QString& name);

}  // namespace je
