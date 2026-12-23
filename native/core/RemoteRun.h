#pragma once

#include "core/RemoteJobs.h"
#include "core/RunConfig.h"

#include <QString>
#include <QStringList>

#include <atomic>

namespace je {

/// 遠端專案的執行：執行設定一律先用本機鏡像的路徑組好，啟動前才把整份指令換成遠端的。跑測試與覆蓋率時，本機的暫存
/// 資料夾對應到遠端的一個暫存資料夾：裡面的檔案跟著送過去，報告跑完再取回來。
/// Runs of a remote project: a configuration is always built with the local mirror's paths and the whole command is
/// turned into the remote one just before the start. For tests and coverage the local temporary folder corresponds to
/// one on the host: its files travel along and the reports come back afterwards.

/// 會列出 directory 的檔案，請在工作執行緒呼叫。directory 空白時沒有報告要取回。
/// Lists the files of directory, so call it on a worker. With an empty directory no reports come back.
RemoteRequest remoteRunRequest(const RunCommand& command, const QString& directory, bool debug = false);
/// 取回 request 那次執行的報告並刪掉遠端的暫存資料夾 / Bring back the reports of that run and remove its folder on the host.
RemoteRequest remoteCollectRequest(const RemoteRequest& request);

/// 主控台第一行顯示的指令，directory 裡的檔案寫成遠端暫存資料夾的 / The command shown on the console's first line,
/// with files of directory shown in the host's temporary folder.
QString remoteDisplayText(const RunCommand& command, const QString& directory = {});

/// 程式輸出的路徑換回本機的；不在遠端專案裡或不是遠端執行時原樣傳回。
/// A path from the program's output as a local one; unchanged outside the remote project or for a local run.
QString localOutputPath(const RunCommand& command, const QString& path);

/// 遠端的 Python 有沒有 pytest。會連線並等待，只在工作執行緒呼叫；找到後記住，之後不再問。
/// Whether the host's Python has pytest. It connects and waits, so call it on a worker only; a yes is remembered.
bool remoteHasPytest(const RemoteHost& host, const std::atomic_bool& cancel, QString* error);

}  // namespace je
