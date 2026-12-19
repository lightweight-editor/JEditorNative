#pragma once

#include "core/ProfileSession.h"

#include <QWidget>

class QTabWidget;

namespace je {

class ProfilePanel final : public QWidget {
    Q_OBJECT

public:
    explicit ProfilePanel(QWidget* parent = nullptr);

    QString capacityError() const;
    ProfileSession* run(const RunConfig& config, RunCommand command, const QString& root,
                        ProfileSession::Mode mode, int iterations, ProfilerKind profiler = ProfilerKind::CProfile);
    void clear();

signals:
    void sourceRequested(const QString& path, int line);

private:
    void closePage(int index);

    QTabWidget* tabs_;
};

}  // namespace je
