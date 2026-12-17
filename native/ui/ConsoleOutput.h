#pragma once

#include "core/ConsoleProcess.h"

#include <QPlainTextEdit>

namespace je {

/// 執行、測試與偵錯共用的唯讀輸出，限制歷史和超長單行。
/// Shared read-only output for Run, Tests and Debug with bounded history and line length.
class ConsoleOutput final : public QPlainTextEdit {
    Q_OBJECT

public:
    static constexpr int kHistoryLines = 20000;

    explicit ConsoleOutput(QWidget* parent);
    void appendText(const QString& text, bool error = false);
    void appendBatch(const QList<ConsoleSpan>& spans, bool truncated);
};

}  // namespace je
