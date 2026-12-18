#pragma once

#include <QHash>
#include <QJsonObject>
#include <QString>
#include <QStringList>

namespace je {

/// Jupyter 互動元件（ipywidgets）的模型，依 comm 協定從核心收到。介面用原生 Qt 元件畫，不需要瀏覽器引擎。
/// Jupyter interactive widget (ipywidgets) models, received from the kernel over the comm protocol. The interface
/// draws them with native Qt widgets, so no browser engine is needed.
struct WidgetModel {
    QString name;
    QJsonObject state;
};

class WidgetStore {
public:
    static constexpr int kMaxModels = 5000;

    enum class Change { None, Value, Structure };
    /// 套用核心的 comm_open、comm_msg 或 comm_close。Structure 表示子元件或輸出改變，需要重建畫面。
    /// Apply a comm_open, comm_msg or comm_close from the kernel. Structure means children or outputs changed and the
    /// view needs rebuilding.
    Change apply(const QString& kind, const QJsonObject& content, QString* modelId);

    const WidgetModel* model(const QString& id) const;
    void clear() { models_.clear(); }
    qsizetype size() const { return models_.size(); }

    /// 介面改值時，本地先更新再送出 / Update locally first when the interface changes a value, then send.
    void setLocal(const QString& id, const QJsonObject& state);

    /// 顯示輸出裡的 widget 模型 ID；不是元件輸出時為空 / The widget model id in a display output; empty otherwise.
    static QString viewModelId(const QJsonObject& outputData);
    /// "IPY_MODEL_<id>" 清單轉成 ID / Turn a list of "IPY_MODEL_<id>" references into ids.
    static QStringList children(const WidgetModel& model);
    static QJsonObject updateMessage(const QJsonObject& state);
    static QJsonObject clickMessage();
    /// 讓核心用 ipywidgets.embed 把元件與目前狀態匯出成 HTML 的程式碼；ID 不是十六進位時回傳空字串
    /// Code for the kernel to export a widget and its current state as HTML with ipywidgets.embed; empty when the id
    /// is not hexadecimal.
    static QString embedScript(const QString& modelId, const QString& path);
    /// 匯出 {"state": 元件管理器狀態, "view": 模型 ID} 的程式碼，給內嵌的即時元件畫面用
    /// Code exporting {"state": manager state, "view": model id}, for the embedded live widget view.
    static QString stateScript(const QString& modelId, const QString& path);

private:
    QHash<QString, WidgetModel> models_;
};

}  // namespace je
