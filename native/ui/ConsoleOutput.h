#pragma once

#include "core/ConsoleProcess.h"

#include <QPlainTextEdit>

namespace je {

/// Run 與 Tests 共用的唯讀輸出。只套用已解析的樣式，限制歷史和超長單行。
/// Shared read-only output for Run and Tests. Render parsed spans with bounded history and line length.
class ConsoleOutput final : public QPlainTextEdit {
    Q_OBJECT

public:
    explicit ConsoleOutput(QWidget* parent);
    void appendText(const QString& text, bool error = false);
    void appendBatch(const QList<ConsoleSpan>& spans, bool truncated);
};

}  // namespace je
