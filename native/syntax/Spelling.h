#pragma once

#include "syntax/EditorAnalysis.h"

namespace je {

void checkSpelling(QStringView prose, int start, const QSet<QString>& accepted, QList<SpellingIssue>& issues);

}  // namespace je
