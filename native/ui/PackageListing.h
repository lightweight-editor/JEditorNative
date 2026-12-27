#pragma once

#include "core/Packages.h"

#include <QObject>

#include <atomic>
#include <functional>
#include <memory>

namespace je {

struct PackageListResult {
    QList<PackageInfo> packages;
    QString error;
    QByteArray diagnostics;
};

/// 每個檢視只接收最後一次查詢結果。安裝與移除另用獨立的程序。
/// Each view receives only its latest listing. Installs and removals use a separate process.
class PackageListing final : public QObject {
    Q_OBJECT

public:
    PackageListing();
    ~PackageListing() override;
    using Callback = std::function<void(const PackageListResult&)>;
    void start(const QStringList& command, const QString& root, const PackageEnvironment& environment, Callback done);
    void cancel();
    bool running() const { return cancelled_ != nullptr; }

private:
    std::shared_ptr<std::atomic_bool> cancelled_;
};

}  // namespace je
