#pragma once

#include <QObject>
#include <QPointer>

class QProcess;

namespace je {

class CodeEditor;

/// PyCharm Full Line 補全的對應：手動觸發，把游標前後的程式碼交給 Claude（effort low），只插入補上的程式碼並選取，
/// 輸入就取代、復原一次就移除。等待期間文件或游標改了就丟棄結果。
/// The counterpart of PyCharm's Full Line completion: triggered by hand, it sends the code around the caret to
/// Claude at effort low and inserts only the completion, selected, so typing replaces it and one undo removes
/// it. A result whose document or caret changed while waiting is discarded.
/// AI 助理選了本機命令列工具（claude -p、codex exec…）時改用同一個工具 / When the AI Assistant uses a local
/// command-line tool (claude -p, codex exec…), the same tool answers here.
class AiCompletion final : public QObject {
    Q_OBJECT

public:
    /// command 空白時用系統的 curl.exe；測試可給替身程式 / An empty command uses curl.exe; tests may pass a stand-in.
    explicit AiCompletion(QStringList command = {}, QObject* parent = nullptr);
    ~AiCompletion() override;

    void complete(CodeEditor* editor);
    /// 去掉模型可能加上的 Markdown 程式碼框 / Strip a Markdown code fence the model may add.
    static QString cleanCompletion(const QString& text);
    /// 在 position 插入並選取；等待期間文件或游標改了就不插入並回傳假
    /// Insert at position and select it; returns false without inserting when the text or caret moved while waiting.
    static bool insertSelected(CodeEditor* editor, int revision, int position, const QString& code);

signals:
    void message(const QString& text);

private:
    void finish(const QByteArray& output, const QString& error);
    void completeWithTool(const QString& backend, const QString& prompt, const QString& folder);
    void completeWithOpenAi(const QString& prompt);
    void insertAnswer(const QString& text);

    QStringList command_;
    QPointer<QProcess> process_;
    QPointer<CodeEditor> editor_;
    int position_ = 0;
    int revision_ = 0;
};

}  // namespace je
