#pragma once

#include "core/BackgroundTasks.h"
#include "core/Deployment.h"
#include "core/RemoteJobs.h"

#include <QFutureWatcher>
#include <QObject>

#include <optional>

namespace je {

/// Deployment：一次上傳一個檔案到遠端主機，成功的寫進該主機的上傳紀錄。可在背景工作清單取消。
/// Deployment: uploads one file at a time to a remote host and records each success for that host. It can
/// be cancelled from the background task list.
class DeploymentQueue final : public QObject {
    Q_OBJECT

public:
    explicit DeploymentQueue(QObject* parent = nullptr);
    ~DeploymentQueue() override;

    bool busy() const { return current_ != nullptr; }
    /// 上傳中再呼叫會排到後面 / Called while busy, the files are queued behind the current ones.
    /// 密碼只留到這批上傳完 / The password is kept only until these uploads are done.
    void upload(const RemoteHost& host, const DeploymentPlan& plan, const QString& password = {});
    void cancel();

    static QHash<QString, QString> record(const RemoteHost& host);
    /// 同步時換成遠端版本的檔案，之前的上傳紀錄不再有意義 / Files a sync replaced with the remote version; their earlier
    /// upload no longer says anything.
    static void forget(const RemoteHost& host, const QStringList& files);

signals:
    void finished(int uploaded, int failed, const QString& firstError);

private:
    struct Item {
        RemoteHost host;
        QString file;
        QString stamp;
        QString password;

        friend bool operator==(const Item&, const Item&) = default;
    };

    void next();
    void dropRest(const Item& failed);
    void remember(const Item& item);

    QList<Item> queue_;
    std::optional<Item> uploading_;
    QFutureWatcher<RemoteResult>* current_ = nullptr;
    BackgroundTasks::Id task_ = 0;
    int done_ = 0;
    int total_ = 0;
    int failed_ = 0;
    QString firstError_;
};

}  // namespace je
