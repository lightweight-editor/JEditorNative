#pragma once

#include <QList>
#include <QString>

namespace je {

/// 可以選的 Claude 模型 / A Claude model on offer.
struct ClaudeModel {
    QString id;
    QString name;
    /// 伺服器端拒答備援；Haiku 沒有 / Server-side refusal fallbacks, which Haiku does not have.
    bool fallbacks = true;
};

/// 預設值維持 5.5：5.6 要求帳號保留資料 30 天，沒有保留資料的組織會被拒絕，所以由使用者自己選
/// The default stays on 5.5: 5.6 requires 30-day data retention and refuses organizations without it, so moving is the
/// user's choice.
inline constexpr char kDefaultClaudeModel[] = "claude-opus-5-5";

/// 順序就是選單順序 / In menu order.
const QList<ClaudeModel>& claudeModels();
/// 只接受模型代號會有的字元 / Accepts only the characters a model ID has.
bool validClaudeModel(const QString& id);
/// 不在清單裡的模型不送備援參數，免得整個請求被拒 / A model that is not listed gets no fallback parameter, which it might reject.
bool claudeModelHasFallbacks(const QString& id);

/// 設定裡存的模型；沒有或不合法時是預設值 / The model kept in settings, or the default when missing or invalid.
QString savedClaudeModel();
void saveClaudeModel(const QString& id);

}  // namespace je
