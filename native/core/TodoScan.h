#pragma once

#include <QRegularExpression>
#include <QString>

namespace je {

/// TODO 工具視窗找的字：TODO 與 FIXME，不分大小寫，整個字 / What the TODO tool window looks for.
const QRegularExpression& todoPattern();

/// 這個位置前面是否有註解記號（#、//、/*、* 開頭、<!--、--、;）；簡單判斷，不解析字串。
/// Whether a comment marker (#, //, /*, a leading *, <!--, --, ;) comes before this column; a simple
/// check that does not parse strings.
qsizetype commentStart(QStringView line);
bool isInComment(const QString& line, int column);

}  // namespace je
