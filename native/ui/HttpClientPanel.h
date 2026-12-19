#pragma once

#include "core/HttpRequests.h"

#include <QImage>
#include <QList>
#include <QWidget>

class QLabel;
class QListWidget;
class QPlainTextEdit;
class QScrollArea;
class QStackedWidget;
class QToolButton;

namespace je {

/// HTTP Client 工具視窗：左邊是這個專案最近 50 筆回應，右邊是所選回應的請求、狀態、標頭與本文（JSON 重新排版，
/// 小圖片直接顯示）。只是檢視；執行、讀檔與紀錄都由 HttpClient 負責。
/// The HTTP Client tool window: the project's last 50 responses on the left, the chosen one's request, status,
/// headers and body on the right (JSON reformatted, small images shown). A view only; HttpClient runs requests and
/// reads and writes the history.
class HttpClientPanel : public QWidget {
    Q_OBJECT

public:
    explicit HttpClientPanel(QWidget* parent = nullptr);

    void setEntries(const QList<HttpHistoryEntry>& entries);
    /// 新完成的回應放到最上面並選取 / A response that just finished goes on top and is selected.
    void prependEntry(const HttpHistoryEntry& entry, const QString& text, const QImage& image);
    /// 顯示一筆紀錄；不是目前選取的那筆時不理會 / Show one entry; ignored unless it is still the selected one.
    void showEntry(const HttpHistoryEntry& entry, const QString& text, const QImage& image);
    /// 執行中的說明，空白表示沒有在執行 / What is running; empty when idle.
    void setRunning(const QString& text);
    const QList<HttpHistoryEntry>& entries() const { return entries_; }

signals:
    void entrySelected(const je::HttpHistoryEntry& entry);
    void cancelRequested();
    void openRequested(const QString& bodyFile);

private:
    void selectionChanged();
    void updateSummary(const HttpHistoryEntry& entry);
    QString itemText(const HttpHistoryEntry& entry) const;
    bool isSelected(const HttpHistoryEntry& entry) const;

    QList<HttpHistoryEntry> entries_;
    QListWidget* list_;
    QLabel* summary_;
    QLabel* running_;
    QStackedWidget* views_;
    QPlainTextEdit* text_;
    QScrollArea* imageArea_;
    QLabel* image_;
    QToolButton* cancel_;
    QToolButton* open_;
};

}  // namespace je
