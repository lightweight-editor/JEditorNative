#pragma once

#include "core/RemoteHost.h"
#include "ui/SettingsPage.h"

class QPushButton;
class QTreeWidget;

namespace je {

class RemoteInterpretersPage final : public SettingsPage {
    Q_OBJECT

public:
    explicit RemoteInterpretersPage(const QString& project, QWidget* parent = nullptr);
    QString title() const override;
    void apply() override;

private:
    /// raspberryPi：以 Raspberry Pi 的預設值新增 / raspberryPi: add one with Raspberry Pi defaults.
    void edit(int row, bool raspberryPi = false);
    void populate(int row);
    void updateButtons();

    QString project_;
    QList<RemoteHost> hosts_;
    QTreeWidget* profiles_;
    QPushButton* add_;
    QPushButton* addPi_;
    QPushButton* edit_;
    QPushButton* remove_;
    bool changed_ = false;
};

}  // namespace je
