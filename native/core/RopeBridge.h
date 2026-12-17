#pragma once

#include "core/LspTypes.h"

#include <QByteArray>
#include <QHash>
#include <QJsonArray>
#include <QJsonObject>
#include <QList>
#include <QString>
#include <QObject>
#include <QStringList>

#include <functional>
#include <optional>

namespace je {

/// 有文件快照時使用編輯器的 UTF-16 位置，背景工作會轉碼並驗證檔案內容。
/// A buffer carries UTF-16 offsets. The worker converts them and verifies the saved text.
/// 沒有文件快照的呼叫端直接提供 Python 碼位。 / Other callers supply Python code-point offsets.
struct RefactorRequest {
    QString kind;
    QString root;
    QString path;
    int start = 0;
    int end = 0;
    QString name;
    /// 其他參數，例如 Move 的目的地或 Change Signature 的修改 / Extra arguments: a Move destination, signature changes.
    QJsonObject extra;
    std::optional<QString> buffer;
};

/// 重構結果裡的一個檔案操作，依序套用 / One file operation of a refactoring result, applied in order.
struct RefactorOperation {
    enum class Kind { Write, Create, MakeDirectory, Move, Remove };
    Kind kind = Kind::Write;
    QString path;
    /// Move 的目的地 / The destination of a Move.
    QString target;
    QString text;
    QString before;
    QByteArray version;
    QByteArray bytes;
    std::optional<QHash<QString, QByteArray>> tree;
    LspTextEdit edit;
    int linesBefore = 0;
    int linesAfter = 0;
};

struct RefactorResult {
    QString description;
    QList<RefactorOperation> operations;
    /// 查詢型的要求（例如函式參數）直接回傳的資料 / Data returned by queries such as a signature.
    QJsonObject data;
    QString error;
    /// 缺少的 Python 模組（通常是 rope）/ The missing Python module, usually rope.
    QString missingModule;
    QByteArray sourceVersion;
};

/// 內嵌的 rope 輔助程式原始碼（執行時寫到暫存資料夾）/ The embedded rope helper's source, written to a temp folder at run time.
const char* ropeHelperSource();

QByteArray refactorRequestJson(const RefactorRequest& request);
RefactorResult parseRefactorResult(const QByteArray& json);

/// UTF-16 位置與 Python 碼位位置互轉（表情符號等補充平面字元在 UTF-16 佔兩格）。
/// Convert between UTF-16 positions and Python code-point positions; characters outside the BMP,
/// such as emoji, take two UTF-16 units.
int codePointOffset(const QString& text, int utf16Position);
int utf16Position(const QString& text, int codePointOffset);

/// 把整份文字換成另一份時，只動中間不同的那一段，游標與復原紀錄比較好看。
/// The single edit that turns one text into another, touching only the part in the middle that
/// differs, so the caret and the undo history stay sensible.
LspTextEdit minimalEdit(const QString& oldText, const QString& newText);

/// 換行統一成 \n（rope 在 Windows 上可能回傳 \r\n）/ Normalise line breaks to \n; rope may return \r\n on Windows.
QString normalizeLineBreaks(QString text);

/// Change Signature 對話框裡的一個參數 / One parameter in the Change Signature dialog.
struct SignatureParameter {
    /// 原本的位置，新加的參數是 -1 / The original position; -1 for an added parameter.
    int originalIndex = -1;
    QString name;
    QString defaultValue;
    /// 新參數在呼叫處要傳的值 / The value passed at call sites for an added parameter.
    QString callValue;
};

/// 把對話框的結果換成 rope 的修改步驟：先刪、再加在最後、最後重排。
/// Turn the dialog's result into rope's change steps: removals first, additions at the end, then
/// one reorder.
QJsonArray signatureChangers(int originalCount, const QList<SignatureParameter>& final);

/// 程序、輔助程式與結果解析全部留在工作執行緒，取消時只設定旗標。
/// The worker owns the whole helper lifetime and result parsing. Cancellation only sets a flag.
class RefactorRunner : public QObject {
    Q_OBJECT

public:
    explicit RefactorRunner(QObject* parent = nullptr);

    /// 用 python 執行要求；context 消失後不再呼叫 handler。
    /// Run a request with python; handler is not called once context is gone.
    quint64 run(const QString& python, const RefactorRequest& request, QObject* context,
                std::function<void(const RefactorResult&)> handler);
};

}  // namespace je
