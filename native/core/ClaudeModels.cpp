#include "core/ClaudeModels.h"

#include "core/Settings.h"

#include <QRegularExpression>

#include <algorithm>

namespace je {

namespace {

constexpr char kModelKey[] = "assistant/claude/model";

}  // namespace

const QList<ClaudeModel>& claudeModels() {
    static const QList<ClaudeModel> models{
        {QStringLiteral("claude-opus-5-6"), QStringLiteral("Claude Opus 5.6")},
        {QStringLiteral("claude-opus-5-5"), QStringLiteral("Claude Opus 5.5")},
        {QStringLiteral("claude-sonnet-5-6"), QStringLiteral("Claude Sonnet 5.6")},
        {QStringLiteral("claude-haiku-5-5"), QStringLiteral("Claude Haiku 5.5"), false},
        {QStringLiteral("claude-fable-5-2"), QStringLiteral("Claude Fable 5.2")},
    };
    return models;
}

bool validClaudeModel(const QString& id) {
    static const QRegularExpression pattern(QStringLiteral("\\A[a-z0-9][a-z0-9.@:-]{0,99}\\z"));
    return pattern.match(id).hasMatch();
}

bool claudeModelHasFallbacks(const QString& id) {
    const auto& models = claudeModels();
    return std::any_of(models.begin(), models.end(), [&id](const ClaudeModel& model) { return model.id == id && model.fallbacks; });
}

QString savedClaudeModel() {
    const QString id = openSettings()->value(QLatin1StringView(kModelKey)).toString().trimmed();
    return validClaudeModel(id) ? id : QString::fromLatin1(kDefaultClaudeModel);
}

void saveClaudeModel(const QString& id) {
    const auto settings = openSettings();
    if (!validClaudeModel(id) || id == QLatin1StringView(kDefaultClaudeModel)) {
        settings->remove(QLatin1StringView(kModelKey));
    } else {
        settings->setValue(QLatin1StringView(kModelKey), id);
    }
}

}  // namespace je
