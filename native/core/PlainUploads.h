#pragma once

#include "core/RemoteHost.h"

#include <QByteArray>
#include <QString>
#include <QStringList>

#include <functional>

namespace je {

/// 上傳到只收檔案的主機（RemoteHost::uploadOnly()）：SFTP 用系統的 sftp，FTP／FTPS 用 curl，遠端不需要 Python。
/// 檔案直接寫到原本的位置，保留遠端的權限；底下的資料夾會自動建立，專案資料夾本身必須已存在。
/// Uploads to hosts that only take files (RemoteHost::uploadOnly()): SFTP through the system's sftp, FTP and FTPS
/// through curl, without Python on the host. A file is written in place, which keeps its remote permissions. Folders
/// below the project folder are created, while the project folder itself has to exist.
struct PlainUpload {
    RemoteHost host;
    /// 相對於專案；空白時只檢查連線與專案資料夾 / Relative to the project; empty only checks the connection and the folder.
    QString path;
    QByteArray bytes;
    /// 只在這次上傳用到，不寫進設定、記錄或命令列 / Used for this upload only; never in settings, logs or command lines.
    QString password;
};

struct PlainUploadResult {
    /// 成功時是空的 / Empty on success.
    QString error;
    /// 連不上、登入被拒或專案資料夾不在：這台主機的其他檔案也會失敗。
    /// No connection, a refused login or no project folder: the host's other files would fail too.
    bool hostFailed = false;
};

/// 會等連線，在工作執行緒呼叫 / It waits for the connection, so call it on a worker.
PlainUploadResult runPlainUpload(const PlainUpload& upload, const std::function<bool()>& canceled);

/// 以下分開來是為了測試 / Separate for testing.
QByteArray sftpBatch(const RemoteHost& host, const QString& path);
QStringList sftpArguments(const RemoteHost& host, const QString& ssh);
QStringList ftpArguments(const RemoteHost& host, const QString& path);
/// curl 從標準輸入讀的登入設定；密碼含有換行時是空的 / The login read by curl from standard input; empty for a password
/// with a line break.
QByteArray curlLogin(const RemoteHost& host, const QString& password);

}  // namespace je
