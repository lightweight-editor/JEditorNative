#pragma once

#include <QFileDialog>
#include <QFileInfo>
#include <QLineEdit>

// 檔名欄有焦點時，selectFile() 會保留既有文字。離屏測試直接填入並核對路徑。
// A focused filename field keeps its text on selectFile(). Fill it and check the path in offscreen tests.
inline bool chooseDialogFile(QFileDialog* dialog, const QString& path) {
    const QFileInfo target(path);
    dialog->setDirectory(target.absolutePath());
    auto* name = dialog->findChild<QLineEdit*>("fileNameEdit");
    if (name) name->setText(target.fileName());
    const auto files = dialog->selectedFiles();
    if (!name || files.size() != 1 || QFileInfo(files.first()) != target) {
        dialog->reject();
        return false;
    }
    static_cast<QDialog*>(dialog)->accept();
    if (dialog->result() == QDialog::Accepted) return true;
    dialog->reject();
    return false;
}
