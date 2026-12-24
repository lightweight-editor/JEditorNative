#include "ui/UploadPassword.h"

#include <QCoreApplication>
#include <QInputDialog>
#include <QLineEdit>

#include <utility>

namespace je {

namespace {

QString tr(const char* text) {
    return QCoreApplication::translate("UploadPassword", text);
}

}  // namespace

void askUploadPassword(QWidget* parent, const RemoteHost& host, std::function<void(const QString&)> next) {
    auto* dialog = new QInputDialog(parent);
    dialog->setObjectName(QStringLiteral("uploadPassword"));
    dialog->setAttribute(Qt::WA_DeleteOnClose);
    dialog->setWindowTitle(tr("Password"));
    QString label = tr("Password for %1. It is not saved.").arg(host.address);
    if (host.kind == RemoteHost::Kind::Ftp) {
        label += u'\n' + tr("FTP sends the password and the files unencrypted.");
    }
    dialog->setLabelText(label);
    dialog->setTextEchoMode(QLineEdit::Password);
    QObject::connect(dialog, &QInputDialog::textValueSelected, dialog, [next = std::move(next)](const QString& password) { next(password); });
    dialog->open();
}

}  // namespace je
