#pragma once

#include "core/NotebookWidgets.h"

#include <QHash>
#include <QScrollArea>

#include <functional>

class QLayout;

namespace je {

/// 用原生 Qt 元件畫出 ipywidgets：滑桿、進度條、文字、核取方塊、切換按鈕、下拉選單、按鈕、標籤、HTML、HBox／VBox 與 Output。
/// 使用者改值時本地先更新，再透過 send 送給核心；核心的更新只重畫受影響的元件。
/// Draws ipywidgets with native Qt widgets: sliders, progress bars, text, checkboxes, toggle buttons, dropdowns,
/// buttons, labels, HTML, HBox / VBox and Output. A change by the user updates the store first and goes to the
/// kernel through send; an update from the kernel redraws only the affected control.
class NotebookWidgetView final : public QScrollArea {
    Q_OBJECT

public:
    using Sender = std::function<void(const QString& modelId, const QJsonObject& data)>;
    NotebookWidgetView(WidgetStore& store, Sender send, QWidget* parent = nullptr);

    /// 顯示這些模型（目前儲存格輸出裡的元件）；空的就隱藏 / Show these models (the widgets in the current cell's
    /// output); empty hides the view.
    void showModels(const QStringList& modelIds);
    /// 核心改了模型之後呼叫 / Call after the kernel changed a model.
    void modelChanged(const QString& modelId, WidgetStore::Change change);
    void setLiveAvailable(bool available) { live_ = available; }

signals:
    /// 這個元件需要自己的 JavaScript：請在瀏覽器開啟它的匯出頁 / This widget needs its own JavaScript: open its
    /// exported page in the browser.
    void openInBrowser(const QString& modelId);
    /// 在內嵌的即時畫面開啟（JEditorWidgets 可用時）/ Open in the embedded live view (when JEditorWidgets is available).
    void openLive(const QString& modelId);

private:
    void rebuild();
    QWidget* build(const QString& id, int depth);
    QWidget* control(const QString& id, const WidgetModel& model);
    QWidget* slider(const QString& id, const WidgetModel& model);
    QWidget* choice(const QString& id, const WidgetModel& model);
    QWidget* box(const QString& id, const WidgetModel& model, int depth);
    QWidget* textControl(const QString& id, const WidgetModel& model);
    QWidget* displayControl(const QString& id, const WidgetModel& model);
    QWidget* foreignControl(const QString& id, const WidgetModel& model);
    QWidget* labelled(const WidgetModel& model, QWidget* control);
    void change(const QString& id, const QJsonObject& state);

    WidgetStore& store_;
    Sender send_;
    QStringList roots_;
    bool live_ = false;
    /// 每個模型的重畫函式；核心只改值時呼叫它，不重建整個畫面 / Per-model refresh functions, called when the kernel
    /// changes only values, without rebuilding the whole view.
    QHash<QString, std::function<void()>> refresh_;
};

}  // namespace je
