#pragma once

#include "core/Database.h"
#include "ui/SettingsPage.h"

class QListWidget;

namespace je {

class DatabaseSettingsPage : public SettingsPage {
    Q_OBJECT
public:
    explicit DatabaseSettingsPage(QWidget* parent = nullptr);
    QString title() const override;
    void apply() override;

private:
    void edit(int index, DatabaseSource source);
    void removeSource();
    void refresh(int selected);

    QList<DatabaseSource> sources_;
    QListWidget* list_;
    bool dirty_ = false;
};

}  // namespace je
