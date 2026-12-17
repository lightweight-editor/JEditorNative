#pragma once

#include "core/RemoteJobs.h"

#include <QFutureWatcher>
#include <QPointer>
#include <QWidget>

#include <functional>

class QComboBox;
class QDialog;
class QLabel;
class QLineEdit;
class QPushButton;
class QTreeWidget;
class QTreeWidgetItem;
class QVBoxLayout;

namespace je {

class RemoteHostsPanel final : public QWidget {
    Q_OBJECT

public:
    struct Hooks {
        std::function<QString()> currentFile;
        std::function<bool(const QString&)> modified;
        std::function<bool(const QString&)> isOpen;
    };

    explicit RemoteHostsPanel(Hooks hooks, QWidget* parent = nullptr);
    ~RemoteHostsPanel() override;

    void refreshProfiles(const QString& project);
    void rerun(const RemoteHost& host, const QString& path);

signals:
    void configureRequested();
    void runRequested(const je::RemoteRequest& request, const je::RunCommand& command);
    void downloaded();

private:
    void addControls(QVBoxLayout* layout);
    void resetDirectory();
    RemoteHost selectedHost() const;
    QString selectedFile() const;
    void updateButtons();
    void activateDirectory(QTreeWidgetItem* item);
    void choose(RemoteRequest::Action action);
    bool transferAllowed(const RemoteRequest& request);
    void confirm(RemoteRequest request);
    void submit(RemoteRequest request);
    void cancel();
    void present(const RemoteRequest& request, const RemoteResult& result);
    void showDirectory(const QString& path, const RemoteResult& result);

    Hooks hooks_;
    QString project_;
    QList<RemoteHost> profiles_;
    QString directory_;
    QPointer<QDialog> confirmation_;
    QFutureWatcher<RemoteResult>* job_ = nullptr;
    QComboBox* profile_;
    QLineEdit* location_;
    QTreeWidget* files_;
    QPushButton* refresh_;
    QPushButton* up_;
    QPushButton* stop_;
    QPushButton* upload_;
    QPushButton* download_;
    QPushButton* run_;
    QLabel* status_;
};

}  // namespace je
