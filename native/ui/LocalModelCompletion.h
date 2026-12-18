#pragma once

#include "core/LocalModel.h"

#include <QObject>
#include <QPointer>

class QProcess;

namespace je {

class CodeEditor;

/// 用使用者本機的模型伺服器補完目前這一行（經系統的 curl.exe，編輯器不載入網路模組）。
/// Completes the current line with the user's local model server, through the system curl.exe so the editor loads
/// no network module.
class LocalModelCompletion final : public QObject {
    Q_OBJECT

public:
    /// command 空白時用系統的 curl.exe；測試可給替身程式 / An empty command uses curl.exe; tests may pass a stand-in.
    explicit LocalModelCompletion(QStringList command = {}, QObject* parent = nullptr);
    ~LocalModelCompletion() override;

    static LocalModelConfig storedConfig();
    static void storeConfig(const LocalModelConfig& config);
    void complete(CodeEditor* editor, const LocalModelConfig& config);

signals:
    void message(const QString& text);

private:
    QStringList command_;
    QPointer<QProcess> process_;
};

}  // namespace je
