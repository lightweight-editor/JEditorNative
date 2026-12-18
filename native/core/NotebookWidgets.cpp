#include "core/NotebookWidgets.h"

#include <QJsonArray>
#include <QJsonDocument>
#include <QRegularExpression>

namespace je {

namespace {

constexpr char kWidgetTarget[] = "jupyter.widget";
constexpr char kViewMime[] = "application/vnd.jupyter.widget-view+json";
constexpr char kModelPrefix[] = "IPY_MODEL_";

bool structural(const QJsonObject& state) {
    return state.contains("children") || state.contains("outputs");
}

}  // namespace

WidgetStore::Change WidgetStore::apply(const QString& kind, const QJsonObject& content, QString* modelId) {
    const QString id = content.value("comm_id").toString();
    *modelId = id;
    if (id.isEmpty()) {
        return Change::None;
    }
    const QJsonObject data = content.value("data").toObject();
    if (kind == QLatin1String("comm_open")) {
        if (content.value("target_name").toString() != QLatin1String(kWidgetTarget) || models_.size() >= kMaxModels) {
            return Change::None;
        }
        const QJsonObject state = data.value("state").toObject();
        models_.insert(id, {state.value("_model_name").toString(), state});
        return Change::Structure;
    }
    if (kind == QLatin1String("comm_close")) {
        return models_.remove(id) ? Change::Structure : Change::None;
    }
    auto it = models_.find(id);
    const QString method = data.value("method").toString();
    if (kind != QLatin1String("comm_msg") || it == models_.end()
        || (method != QLatin1String("update") && method != QLatin1String("echo_update"))) {
        return Change::None;
    }
    const QJsonObject state = data.value("state").toObject();
    for (auto field = state.constBegin(); field != state.constEnd(); ++field) {
        it->state.insert(field.key(), field.value());
    }
    // 自己送出的值被回聲時只記下，不重畫，免得拖曳中的滑桿被打斷
    // An echo of our own change is only stored, not redrawn, so a slider being dragged is not interrupted.
    if (method == QLatin1String("echo_update")) {
        return Change::None;
    }
    return structural(state) ? Change::Structure : Change::Value;
}

const WidgetModel* WidgetStore::model(const QString& id) const {
    const auto it = models_.constFind(id);
    return it == models_.cend() ? nullptr : &*it;
}

void WidgetStore::setLocal(const QString& id, const QJsonObject& state) {
    const auto it = models_.find(id);
    if (it == models_.end()) {
        return;
    }
    for (auto field = state.constBegin(); field != state.constEnd(); ++field) {
        it->state.insert(field.key(), field.value());
    }
}

QString WidgetStore::viewModelId(const QJsonObject& outputData) {
    return outputData.value(QLatin1String(kViewMime)).toObject().value("model_id").toString();
}

QStringList WidgetStore::children(const WidgetModel& model) {
    QStringList ids;
    for (const QJsonValue& value : model.state.value("children").toArray()) {
        const QString reference = value.toString();
        if (reference.startsWith(QLatin1String(kModelPrefix))) {
            ids.append(reference.mid(static_cast<qsizetype>(sizeof(kModelPrefix)) - 1));
        }
    }
    return ids;
}

QJsonObject WidgetStore::updateMessage(const QJsonObject& state) {
    return {{"method", "update"}, {"state", state}, {"buffer_paths", QJsonArray()}};
}

QString WidgetStore::embedScript(const QString& modelId, const QString& path) {
    static const QRegularExpression hex(QStringLiteral("^[0-9a-f]{1,64}$"));
    if (!hex.match(modelId).hasMatch()) {
        return {};
    }
    // 路徑用 JSON 字串表示，也是合法的 Python 字串 / The path as a JSON string, which is also a valid Python string.
    const QString literal = QString::fromUtf8(QJsonDocument(QJsonArray{path}).toJson(QJsonDocument::Compact)).mid(1).chopped(1);
    return QStringLiteral(
               "def __jeditor_embed(path, model):\n"
               "    import ipywidgets.widgets.widget as w\n"
               "    from ipywidgets.embed import embed_minimal_html\n"
               "    found = getattr(w, '_instances', {}).get(model)\n"
               "    if found is None:\n"
               "        raise LookupError('The widget no longer exists in the kernel.')\n"
               "    embed_minimal_html(path, views=[found], title='JEditor Native widget')\n"
               "try:\n"
               "    __jeditor_embed(%1, '%2')\n"
               "finally:\n"
               "    del __jeditor_embed\n")
        .arg(literal, modelId);
}

QString WidgetStore::stateScript(const QString& modelId, const QString& path) {
    QString script = embedScript(modelId, path);
    if (script.isEmpty()) {
        return {};
    }
    script.replace(QStringLiteral("    from ipywidgets.embed import embed_minimal_html\n"),
                   QStringLiteral("    import json\n    from ipywidgets.embed import embed_data\n"));
    script.replace(QStringLiteral("    embed_minimal_html(path, views=[found], title='JEditor Native widget')\n"),
                   QStringLiteral("    data = embed_data(views=[found])\n"
                                  "    with open(path, 'w', encoding='utf-8') as stream:\n"
                                  "        json.dump({'state': data['manager_state'], 'view': model}, stream)\n"));
    return script;
}

QJsonObject WidgetStore::clickMessage() {
    return {{"method", "custom"}, {"content", QJsonObject{{"event", "click"}}}};
}

}  // namespace je
