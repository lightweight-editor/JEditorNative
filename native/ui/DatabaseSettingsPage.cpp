#include "ui/DatabaseSettingsPage.h"

#include "ui/UiMetrics.h"

#include <QDialog>
#include <QDialogButtonBox>
#include <QDir>
#include <QFileDialog>
#include <QFileInfo>
#include <QFormLayout>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QMenu>
#include <QMessageBox>
#include <QPushButton>
#include <QSpinBox>
#include <QVBoxLayout>

namespace je {

namespace {

// 以 16 像素行高設計的最小寬度 / The minimum width, designed for a 16-pixel line height.
constexpr int kSourceDialogWidth = 410;

class SourceDialog : public QDialog {
public:
    SourceDialog(const DatabaseSource& source, QWidget* parent)
        : QDialog(parent), driver_(source.driver), name_(new QLineEdit(source.name, this)),
          database_(new QLineEdit(source.database, this)) {
        const bool local = driver_ == DatabaseSource::Driver::SQLite;
        setWindowTitle(databaseDriverTitle(driver_));
        auto* form = new QFormLayout(this);
        form->addRow(DatabaseSettingsPage::tr("Name:"), name_);
        if (local) {
            auto* row = new QHBoxLayout;
            auto* browse = new QPushButton(DatabaseSettingsPage::tr("Browse…"), this);
            row->addWidget(database_);
            row->addWidget(browse);
            form->addRow(DatabaseSettingsPage::tr("Database file:"), row);
            connect(browse, &QPushButton::clicked, this, [this] {
                const QString path = QFileDialog::getOpenFileName(this, DatabaseSettingsPage::tr("Open SQLite Database"),
                                                                 database_->text());
                if (!path.isEmpty()) {
                    database_->setText(path);
                    if (name_->text().trimmed().isEmpty()) {
                        name_->setText(QFileInfo(path).fileName());
                    }
                }
            });
        } else {
            addServerFields(form, source);
        }
        auto* buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, this);
        form->addRow(buttons);
        connect(buttons, &QDialogButtonBox::accepted, this, &QDialog::accept);
        connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
        setMinimumWidth(scaled(kSourceDialogWidth));
    }

    DatabaseSource profile() const {
        DatabaseSource source;
        source.driver = driver_;
        source.name = name_->text().trimmed();
        source.database = database_->text().trimmed();
        if (driver_ == DatabaseSource::Driver::SQLite) {
            source.database = QDir::fromNativeSeparators(source.database);
        } else {
            source.host = host_->text().trimmed();
            source.port = port_->value();
            source.user = user_->text().trimmed();
        }
        return source;
    }

private:
    void addServerFields(QFormLayout* form, const DatabaseSource& source) {
        constexpr int kMaxPort = 65535;
        host_ = new QLineEdit(source.host, this);
        port_ = new QSpinBox(this);
        port_->setRange(1, kMaxPort);
        port_->setValue(source.port);
        user_ = new QLineEdit(source.user, this);
        form->addRow(DatabaseSettingsPage::tr("Host:"), host_);
        form->addRow(DatabaseSettingsPage::tr("Port:"), port_);
        form->addRow(DatabaseSettingsPage::tr("Database:"), database_);
        form->addRow(DatabaseSettingsPage::tr("User:"), user_);
        // 各驅動程式需要的 Python 套件不同 / Each driver needs a different Python package.
        const QString text = driver_ == DatabaseSource::Driver::MySQL
                                 ? DatabaseSettingsPage::tr("Requires PyMySQL (pip install PyMySQL). Remote hosts need a trusted "
                                                            "TLS certificate. Passwords are requested at connection time.")
                                 : DatabaseSettingsPage::tr("Requires psycopg 3. Remote hosts need a trusted TLS certificate. "
                                                            "Passwords are requested at connection time.");
        auto* help = new QLabel(text, this);
        help->setWordWrap(true);
        form->addRow(help);
    }

    DatabaseSource::Driver driver_;
    QLineEdit* name_;
    QLineEdit* database_;
    QLineEdit* host_ = nullptr;
    QSpinBox* port_ = nullptr;
    QLineEdit* user_ = nullptr;
};

}  // namespace

DatabaseSettingsPage::DatabaseSettingsPage(QWidget* parent)
    : SettingsPage(parent), sources_(databaseSources()), list_(new QListWidget(this)) {
    auto* layout = new QVBoxLayout(this);
    auto* help = new QLabel(tr("Manage data sources for Tools → Database. Removing a source leaves its files intact."), this);
    help->setWordWrap(true);
    layout->addWidget(help);
    layout->addWidget(list_);
    auto* controls = new QHBoxLayout;
    layout->addLayout(controls);
    // 新增按鈕以選單列出驅動程式，日後再加驅動程式也不會撐寬這一列。
    // One Add button lists the drivers in a menu, so another driver never widens this row.
    auto* add = new QPushButton(tr("Add"), this);
    auto* drivers = new QMenu(add);
    for (const auto driver : {DatabaseSource::Driver::SQLite, DatabaseSource::Driver::PostgreSQL,
                              DatabaseSource::Driver::MySQL}) {
        drivers->addAction(databaseDriverTitle(driver) + QStringLiteral("…"), this, [this, driver] {
            DatabaseSource source;
            source.driver = driver;
            source.port = databaseDefaultPort(driver);
            if (driver != DatabaseSource::Driver::SQLite) {
                source.host = QStringLiteral("localhost");
            }
            edit(-1, source);
        });
    }
    add->setMenu(drivers);
    add->setObjectName(QStringLiteral("databaseAddSource"));
    auto* modify = new QPushButton(tr("Edit…"), this);
    auto* remove = new QPushButton(tr("Remove"), this);
    controls->addWidget(add);
    controls->addStretch();
    controls->addWidget(modify);
    controls->addWidget(remove);
    connect(modify, &QPushButton::clicked, this, [this] {
        const int index = list_->currentRow();
        if (index >= 0) {
            edit(index, sources_.at(index));
        }
    });
    connect(list_, &QListWidget::itemDoubleClicked, modify, &QPushButton::click);
    connect(remove, &QPushButton::clicked, this, &DatabaseSettingsPage::removeSource);
    connect(list_, &QListWidget::currentRowChanged, this, [modify, remove](int index) {
        modify->setEnabled(index >= 0);
        remove->setEnabled(index >= 0);
    });
    modify->setEnabled(false);
    remove->setEnabled(false);
    refresh(0);
}

QString DatabaseSettingsPage::title() const {
    return tr("Database");
}

void DatabaseSettingsPage::apply() {
    if (dirty_) {
        saveDatabaseSources(sources_);
        dirty_ = false;
    }
}

void DatabaseSettingsPage::refresh(int selected) {
    list_->clear();
    for (const auto& profile : std::as_const(sources_)) {
        const QString target = profile.driver == DatabaseSource::Driver::SQLite
                                   ? QDir::toNativeSeparators(profile.database)
                                   : QStringLiteral("%1 %2@%3:%4/%5")
                                         .arg(databaseDriverTitle(profile.driver), profile.user, profile.host)
                                         .arg(profile.port)
                                         .arg(profile.database);
        list_->addItem(profile.name + QStringLiteral("    ·    ") + target);
    }
    list_->setCurrentRow(qMin(selected, list_->count() - 1));
}

void DatabaseSettingsPage::edit(int index, DatabaseSource source) {
    SourceDialog dialog(source, this);
    while (dialog.exec() == QDialog::Accepted) {
        source = dialog.profile();
        bool unique = true;
        for (int i = 0; i < sources_.size(); ++i) {
            if (index != i && source.name.compare(sources_.at(i).name, Qt::CaseInsensitive) == 0) {
                unique = false;
            }
        }
        if (!source.valid() || !unique) {
            QMessageBox::warning(this, title(), tr("Use a unique name and fill in all required fields. "
                                                  "SQLite needs an absolute file path."));
            continue;
        }
        if (index < 0) {
            index = static_cast<int>(sources_.size());
            sources_.append(source);
        } else {
            sources_[index] = source;
        }
        dirty_ = true;
        refresh(index);
        break;
    }
}

void DatabaseSettingsPage::removeSource() {
    const int index = list_->currentRow();
    if (index >= 0) {
        dirty_ = true;
        sources_.removeAt(index);
        refresh(index);
    }
}

}  // namespace je
