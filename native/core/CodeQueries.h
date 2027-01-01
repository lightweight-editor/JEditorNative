#pragma once

#include "core/LspTypes.h"

#include <QHash>
#include <QJsonObject>
#include <QJsonValue>
#include <QList>
#include <QObject>
#include <QPointer>
#include <QString>
#include <QStringList>

#include <functional>
#include <memory>

namespace je {

class FileIndex;
class LspClient;
class LspManager;

/// 替 AI 用戶端問語言伺服器。答案一定以磁碟與編輯器現在的內容為準：先通知伺服器哪些檔案變了，沒開啟的檔案先暫時開啟再問，
/// 因為伺服器對沒開啟的檔案會直接回答「沒有問題」。沒有把握時說明原因，不把舊結果當成新的。
/// Asks the language servers for AI clients. An answer always reflects what is on disk and in the editor now: the servers are
/// told about changed files first, and a file that is not open is opened for the question, since servers answer "no problems" for
/// one that is not. Without certainty it says why, and never passes an old result off as a new one.
class CodeQueries final : public QObject {
    Q_OBJECT

public:
    struct Hooks {
        std::function<int(const QString& path, LspClient* client)> resendText;
        /// 在工作執行緒讀檔前再檢查專案範圍 / Recheck project boundaries on the worker just before a disk read.
        std::function<QString(const QString& path)> resolveOnDisk;
        /// 編輯器裡的文字，鍵是 pathKey / The text in the editors, by pathKey.
        std::function<QHash<QString, QString>()> buffers;
    };

    CodeQueries(LspManager* lsp, FileIndex* index, Hooks hooks, QObject* parent);

    QString root() const;
    QHash<QString, QString> buffers() const;

    struct Problems {
        QString path;
        QList<Diagnostic> items;
        /// 結果不完整的原因；空的表示完整 / Why the result is incomplete; empty when it is complete.
        QString unfinished;
        /// 檢查的是這份內容 / The content that was checked.
        QString text;
    };
    void problems(const QStringList& paths, std::function<void(const QList<Problems>&)> ready);

    struct Snapshot {
        QString path;
        QString text;
        int version = 0;
    };
    struct Answer {
        QJsonValue result;
        QString error;
        /// 伺服器剛啟動，跨檔案的結果可能還不完整 / The server has only just started, so results across files may be incomplete.
        bool justStarted = false;
        Snapshot source{};
    };
    /// 由檔案的文字決定參數；說不出位置時填 error / Makes the parameters from the file's text; fills in error when it cannot.
    using MakeParams = std::function<QJsonObject(const QString& text, QString* error)>;
    void ask(const QString& path, const QString& method, const QString& provider, MakeParams params, std::function<void(const Answer&)> ready);

private:
    struct Document {
        QPointer<LspClient> client;
        QString text;
        QString error;
        bool justStarted = false;
    };
    struct Batch;

    void open(const QString& path, std::function<void(const Document&)> ready);
    void whenReady(LspClient* client, std::function<void(bool)> ready);
    void readText(const QString& path, std::function<void(const QString& text, const QString& error)> ready);
    void checkNext(const std::shared_ptr<Batch>& batch);
    void check(const QString& path, std::function<void(const Problems&)> ready);
    void pull(const QPointer<LspClient>& client, const QString& path, int attempt, std::function<void(const QList<Diagnostic>&, const QString&)> ready);
    void waitForPush(LspClient* client, const QString& path, int version, std::function<void(const QList<Diagnostic>&, const QString&)> ready);

    LspManager* lsp_;
    FileIndex* index_;
    Hooks hooks_;
    QHash<LspClient*, QList<std::function<void(bool)>>> waitingForServer_;
};

}  // namespace je
