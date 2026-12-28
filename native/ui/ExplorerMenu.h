#pragma once

#include <QString>

namespace je {

class ExplorerMenu {
public:
    static constexpr char kFileShell[] = "Software\\Classes\\*\\shell";
    explicit ExplorerMenu(QString executable, QString shellKey = QLatin1StringView(kFileShell));

    bool isAvailable() const;
    bool isEnabled() const;
    bool setEnabled(bool enabled, const QString& label) const;

private:
    QString executable_;
    QString shellKey_;
};

}  // namespace je
