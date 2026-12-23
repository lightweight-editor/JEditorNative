#include "ui/RemoteInstall.h"

#include "core/BackgroundTasks.h"
#include "core/RemoteJobs.h"

#include <QCoreApplication>
#include <QFutureWatcher>
#include <QMessageBox>

namespace je {

void installRemotePackage(QWidget* parent, const QString& title, const RemoteHost& host, const QString& package,
                          std::function<void()> done) {
    auto* watcher = new QFutureWatcher<RemoteResult>(parent);
    const QString task = QCoreApplication::translate("RemoteInstall", "Installing %1 on %2…").arg(package, host.address);
    BackgroundTasks::instance().watch(watcher, task, [watcher] { watcher->cancel(); });
    QObject::connect(watcher, &QFutureWatcherBase::finished, parent, [parent, title, watcher, done = std::move(done)] {
        watcher->deleteLater();
        if (watcher->isCanceled() || watcher->future().resultCount() == 0) {
            return;
        }
        const QString error = watcher->result().error;
        if (!error.isEmpty()) {
            QMessageBox::warning(parent, title, error);
            return;
        }
        done();
    });
    RemoteRequest request{host, RemoteRequest::Action::Install, {}};
    request.package = package;
    watcher->setFuture(startRemoteRequest(std::move(request)));
}

}  // namespace je
