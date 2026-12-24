#pragma once

#include "core/LargeFile.h"

#include <QObject>
#include <QPointer>

#include <memory>
#include <optional>

class QLabel;
class QSpinBox;
class QToolButton;

namespace je {

class CodeEditor;

/// 所有分割檢視共用主要編輯器的讀寫作業。工作執行緒只接收快照，Qt 文件永遠留在 GUI 執行緒。載入後不超過
/// kLanguageFeatureChars 的文件仍有語法與語言伺服器，更大或分頁顯示的才只當純文字。
/// Split views share the primary's operation. Workers only receive snapshots. The Qt document stays on the GUI thread.
/// Once loaded, a document of up to kLanguageFeatureChars still has syntax and a language server; only a larger or a paged
/// one is plain text.
class LargeFileEditor final : public QObject {
public:
    explicit LargeFileEditor(CodeEditor* editor);
    ~LargeFileEditor() override;

    bool loading() const;
    bool saving() const;
    bool editable() const;
    bool paged() const { return state_ == State::Paged; }
    /// 太大、分頁顯示或還沒載入完，所以沒有語言功能 / Too large, paged or still loading, hence without language features.
    bool plainText() const { return plainText_; }
    LspPosition sourcePosition(LspPosition local) const;
    bool reload(const QString& encoding, QString* error);
    bool deferNavigation(CodeEditor* view, LspPosition& position);
    void open();
    void adopt(FileRevision previous);
    void restore(const QString& text);
    void save(const QString& destination);

private:
    enum class State { Reading, Applying, Ready, Paged, Failed, Saving };
    enum class Request { Open, Reload, Page, Save, Restore };

    void startRead(Request request, const QString& encoding, int page, const QString& history = {});
    void applyImage(Request request, LargeFileImage image);
    void insertSlice();
    void replaceAtOnce();
    void finishRead();
    void enterPlainText();
    void showError(const QString& error);
    void updatePanel();
    void captureCarets();
    void restoreCarets();
    void finishSave(const QString& source, const QString& destination, LargeFileImage image);
    void fail(const QString& error);
    void setReadOnly(bool on);

    struct Caret {
        QPointer<CodeEditor> view;
        LspPosition position;
        int scroll = -1;
    };

    CodeEditor* editor_;
    State state_ = State::Reading;
    State readFallback_ = State::Failed;
    Request request_ = Request::Open;
    std::shared_ptr<std::atomic_bool> cancel_;
    LargeFileImage image_;
    QList<Caret> carets_;
    qsizetype offset_ = 0;
    int end_ = 0;
    int remove_ = 0;
    int revision_ = 0;
    qint64 reserved_ = 0;
    bool selectEncoding_ = false;
    bool keepUndo_ = false;
    bool firstEdit_ = true;
    bool plainText_ = true;
    QLabel* label_;
    QSpinBox* page_;
    QToolButton* retry_;
};

}  // namespace je
