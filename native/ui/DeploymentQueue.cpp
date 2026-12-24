#include "ui/DeploymentQueue.h"

#include "core/Settings.h"

#include <QCryptographicHash>

namespace je {

namespace {

constexpr int kRecordKeyChars = 16;

// 每個專案、每台主機各有一份紀錄；鍵用雜湊，主機名稱裡的字元不會影響設定檔結構
// One record per project and host. The key is a hash, so characters in a host name never shape the settings file.
QString recordKey(const RemoteHost& host) {
    const QByteArray identity = (host.name + u'\n' + host.destination() + u'\n' + host.root).toUtf8();
    const QString digest = QString::fromLatin1(QCryptographicHash::hash(identity, QCryptographicHash::Sha256).toHex());
    return projectGroup(host.project) + QStringLiteral("/deployment-") + digest.left(kRecordKeyChars);
}

}  // namespace

DeploymentQueue::DeploymentQueue(QObject* parent) : QObject(parent) {}

DeploymentQueue::~DeploymentQueue() {
    // 銷毀時取消但不回報：接收者（主視窗）可能正在拆解 / Cancel without reporting while being destroyed: the receiver,
    // the main window, may be tearing down.
    blockSignals(true);
    cancel();
}

QHash<QString, QString> DeploymentQueue::record(const RemoteHost& host) {
    return readDeploymentRecord(openSettings()->value(recordKey(host)).toByteArray());
}

void DeploymentQueue::forget(const RemoteHost& host, const QStringList& files) {
    auto settings = openSettings();
    auto stored = readDeploymentRecord(settings->value(recordKey(host)).toByteArray());
    const auto before = stored.size();
    for (const QString& file : files) {
        stored.remove(file);
    }
    if (stored.size() != before) {
        settings->setValue(recordKey(host), writeDeploymentRecord(stored));
    }
}

void DeploymentQueue::remember(const Item& item) {
    auto settings = openSettings();
    auto stored = readDeploymentRecord(settings->value(recordKey(item.host)).toByteArray());
    stored.insert(item.file, item.stamp);
    settings->setValue(recordKey(item.host), writeDeploymentRecord(stored));
}

void DeploymentQueue::upload(const RemoteHost& host, const DeploymentPlan& plan, const QString& password) {
    for (const QString& file : plan.files) {
        // 存檔與執行可能同時要求上傳同一份內容 / Saving and running may both ask for the same content.
        const Item item{host, file, plan.stamps.value(file), password};
        if (uploading_ != item && !queue_.contains(item)) {
            queue_.append(item);
            ++total_;
        }
    }
    if (!task_ && !queue_.isEmpty()) {
        done_ = 0;
        failed_ = 0;
        firstError_.clear();
        task_ = BackgroundTasks::instance().start(this, tr("Uploading to %1…").arg(host.name), [this] { cancel(); });
    }
    if (!current_) {
        next();
    }
}

void DeploymentQueue::cancel() {
    queue_.clear();
    if (current_) {
        std::exchange(current_, nullptr)->cancel();
        uploading_.reset();
    }
    if (task_) {
        BackgroundTasks::instance().finish(std::exchange(task_, 0));
        emit finished(done_ - failed_, failed_, tr("Canceled. If a transfer had started, check the remote copy."));
    }
    total_ = 0;
}

// 密碼錯時每個檔案都再登入一次，伺服器可能會鎖住帳號 / Signing in again with a wrong password for every file may make the server
// lock the account.
void DeploymentQueue::dropRest(const Item& failed) {
    const auto dropped = queue_.removeIf([&failed](const Item& item) { return item.host == failed.host && item.password == failed.password; });
    done_ += static_cast<int>(dropped);
    failed_ += static_cast<int>(dropped);
}

void DeploymentQueue::next() {
    if (queue_.isEmpty()) {
        if (task_) {
            BackgroundTasks::instance().finish(std::exchange(task_, 0));
            total_ = 0;
            emit finished(done_ - failed_, failed_, firstError_);
        }
        return;
    }
    const Item item = queue_.takeFirst();
    uploading_ = item;
    BackgroundTasks::instance().update(task_, done_, total_);
    auto* watcher = new QFutureWatcher<RemoteResult>(this);
    current_ = watcher;
    connect(watcher, &QFutureWatcher<RemoteResult>::finished, this, [this, watcher, item] {
        watcher->deleteLater();
        if (watcher != current_) {
            return;
        }
        current_ = nullptr;
        uploading_.reset();
        ++done_;
        const RemoteResult result = watcher->isCanceled() ? RemoteResult{} : watcher->result();
        if (watcher->isCanceled() || !result.error.isEmpty()) {
            ++failed_;
            if (firstError_.isEmpty()) {
                firstError_ = item.file + QStringLiteral(": ") + (result.error.isEmpty() ? tr("canceled") : result.error);
            }
            if (result.hostFailed) {
                dropRest(item);
            }
        } else {
            remember(item);
        }
        next();
    });
    RemoteRequest request{item.host, RemoteRequest::Action::Upload, item.file, {}};
    request.password = item.password;
    watcher->setFuture(startRemoteRequest(std::move(request)));
}

}  // namespace je
