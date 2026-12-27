#include "ui/PackageListing.h"

#include "core/ClientProcess.h"
#include "core/WorkerPools.h"

#include <QCoreApplication>
#include <QFutureWatcher>
#include <QProcessEnvironment>
#include <QtConcurrentRun>

#include <utility>

namespace je {

namespace {

constexpr ClientLimits kLimits{4 * 1024 * 1024, 30000};
constexpr int kWorkers = 2;

PackageListResult readList(const ClientReply& reply) {
    PackageListResult result;
    result.diagnostics = reply.errors;
    if (reply.end == ClientReply::End::Stopped) {
        result.error = PackageListing::tr("Listing packages timed out.");
    } else if (reply.end == ClientReply::End::TooLarge) {
        result.error = PackageListing::tr("The package list was too large.");
    } else if (reply.end != ClientReply::End::Exited || reply.code != 0) {
        result.error = PackageListing::tr("Could not list packages (exit code %1).").arg(reply.code);
    } else {
        bool ok = false;
        result.packages = parsePackageList(reply.output, &ok);
        if (!ok) result.error = PackageListing::tr("The package manager returned an invalid list.");
    }
    return result;
}

}  // namespace

PackageListing::PackageListing() {
    connect(QCoreApplication::instance(), &QCoreApplication::aboutToQuit, this, &PackageListing::cancel);
}

PackageListing::~PackageListing() {
    cancel();
}

void PackageListing::cancel() {
    if (cancelled_) cancelled_->store(true);
    cancelled_.reset();
}

void PackageListing::start(const QStringList& command, const QString& root, const PackageEnvironment& environment, Callback done) {
    cancel();
    static auto* pool = createWorkerPool(kWorkers);
    cancelled_ = std::make_shared<std::atomic_bool>(false);
    const RunCommand request{command.value(0), command.mid(1), root, QProcessEnvironment::systemEnvironment()};
    auto* watcher = new QFutureWatcher<PackageListResult>(this);
    connect(watcher, &QFutureWatcherBase::finished, this, [this, watcher, done = std::move(done), flag = cancelled_] {
        watcher->deleteLater();
        if (flag->load()) return;
        cancelled_.reset();
        done(watcher->result());
    });
    watcher->setFuture(QtConcurrent::run(pool, [request, environment, flag = cancelled_] {
        // 等待工作執行緒時代理可能剛重建了 .venv。啟動前再核對一次。
        // An agent might have rebuilt .venv while this request was queued. Check again before launch.
        if (flag->load()) return PackageListResult{};
        if (request.program.isEmpty() || !environment.isValid() || environment != packageEnvironment(environment.python)) {
            return readList({});
        }
        if (flag->load()) return PackageListResult{};
        return readList(runClient(request, {}, kLimits, [flag] { return flag->load(); }));
    }));
}

}  // namespace je
