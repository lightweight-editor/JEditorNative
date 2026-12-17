#include "ui/WelcomePage.h"

#include "core/Settings.h"
#include "ui/ProjectView.h"
#include "ui/UiMetrics.h"

#include <QDir>
#include <QFileInfo>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QMenu>
#include <QPushButton>
#include <QVBoxLayout>

namespace je {

namespace {

constexpr int kPathRole = Qt::UserRole + 1;
constexpr int kActionColumnWidth = 220;
constexpr int kTitleScale = 2;
constexpr int kRecentLimit = 30;
const QString kPinMark = QStringLiteral("★ ");

QPushButton* actionButton(QWidget* parent, const QString& text) {
    auto* button = new QPushButton(text, parent);
    button->setFlat(true);
    button->setStyleSheet(QStringLiteral("text-align: left; padding: 4px 8px;"));
    return button;
}

}  // namespace

WelcomePage::WelcomePage(QWidget* parent)
    : QWidget(parent), filter_(new QLineEdit(this)), projects_(new QListWidget(this)) {
    filter_->setPlaceholderText(tr("Search projects"));
    filter_->setClearButtonEnabled(true);
    projects_->setContextMenuPolicy(Qt::CustomContextMenu);
    auto* right = new QVBoxLayout;
    right->addWidget(filter_);
    right->addWidget(projects_, 1);
    auto* layout = new QHBoxLayout(this);
    layout->addWidget(createActions());
    layout->addLayout(right, 1);
    connect(filter_, &QLineEdit::textChanged, this, &WelcomePage::applyFilter);
    connect(projects_, &QListWidget::itemActivated, this, [this](QListWidgetItem* item) {
        emit openProjectRequested(item->data(kPathRole).toString(), false);
    });
    connect(projects_, &QWidget::customContextMenuRequested, this, &WelcomePage::showItemMenu);
}

void WelcomePage::setPythonMissing(bool missing) {
    if (pythonNotice_ != nullptr) {
        pythonNotice_->setVisible(missing);
    }
}

QWidget* WelcomePage::createActions() {
    auto* column = new QWidget(this);
    column->setFixedWidth(scaled(kActionColumnWidth));
    auto* layout = new QVBoxLayout(column);
    auto* title = new QLabel(QStringLiteral("JEditor Native"), column);
    QFont titleFont = title->font();
    titleFont.setPointSize(titleFont.pointSize() * kTitleScale);
    titleFont.setBold(true);
    title->setFont(titleFont);
    layout->addWidget(title);
    layout->addWidget(new QLabel(QStringLiteral(JEDITOR_VERSION), column));
    layout->addSpacing(uiUnit());
    const auto add = [this, column, layout](const QString& text, auto signal) {
        QPushButton* button = actionButton(column, text);
        connect(button, &QPushButton::clicked, this, signal);
        layout->addWidget(button);
    };
    add(tr("New Project…"), &WelcomePage::newProjectRequested);
    add(tr("Open…"), &WelcomePage::openFolderRequested);
    add(tr("Get from VCS…"), &WelcomePage::cloneRequested);
    layout->addSpacing(uiUnit());
    layout->addWidget(new QLabel(tr("Customize"), column));
    // 自訂的捷徑直接開到設定的對應頁面 / Customize shortcuts open the matching Settings page.
    for (const auto& [text, page] : {std::pair{tr("Color theme and font size…"), tr("Appearance")},
                                     std::pair{tr("Interface language…"), tr("General")},
                                     std::pair{tr("Keymap…"), tr("Keymap")},
                                     std::pair{tr("All settings…"), QString()}}) {
        QPushButton* button = actionButton(column, text);
        connect(button, &QPushButton::clicked, this, [this, page] { emit settingsRequested(page); });
        layout->addWidget(button);
    }
    layout->addStretch(1);
    // 像 PyCharm：沒有 Python 時在歡迎畫面就提供下載 / As in PyCharm: without Python, the welcome screen offers a download.
    pythonNotice_ = new QWidget(column);
    auto* notice = new QVBoxLayout(pythonNotice_);
    notice->setContentsMargins(0, 0, 0, 0);
    auto* text = new QLabel(tr("No Python found on this computer."), pythonNotice_);
    text->setWordWrap(true);
    QPushButton* download = actionButton(pythonNotice_, tr("Download Python…"));
    connect(download, &QPushButton::clicked, this, &WelcomePage::downloadPythonRequested);
    notice->addWidget(text);
    notice->addWidget(download);
    pythonNotice_->hide();
    layout->addWidget(pythonNotice_);
    return column;
}

void WelcomePage::refresh() {
    projects_->clear();
    const std::unique_ptr<QSettings> settings = openSettings();
    const QStringList pinned = settings->value(QLatin1StringView(settings_keys::kPinnedProjects)).toStringList();
    QStringList recent = settings->value(settings_keys::kRecentProjects).toStringList();
    // 釘選的在最上面，其餘照最近使用的順序 / Pinned projects on top, the rest by most recent use.
    QStringList ordered = pinned;
    for (const QString& root : recent) {
        if (!ordered.contains(root)) {
            ordered.append(root);
        }
    }
    for (const QString& root : ordered.mid(0, kRecentLimit + pinned.size())) {
        if (!QFileInfo(root).isDir()) {
            continue;
        }
        const QString mark = pinned.contains(root) ? kPinMark : QString();
        auto* item = new QListWidgetItem(QStringLiteral("%1%2\n%3").arg(mark, QFileInfo(root).fileName(),
                                                                         QDir::toNativeSeparators(root)), projects_);
        item->setData(kPathRole, root);
    }
    applyFilter();
    filter_->setFocus();
}

void WelcomePage::applyFilter() {
    const QString text = filter_->text().trimmed();
    for (int row = 0; row < projects_->count(); ++row) {
        QListWidgetItem* item = projects_->item(row);
        item->setHidden(!text.isEmpty() && !item->text().contains(text, Qt::CaseInsensitive));
    }
}

void WelcomePage::showItemMenu(const QPoint& position) {
    QListWidgetItem* item = projects_->itemAt(position);
    if (item == nullptr) {
        return;
    }
    const QString root = item->data(kPathRole).toString();
    const bool pinned = item->text().startsWith(kPinMark);
    QMenu menu(this);
    menu.addAction(tr("Open"), this, [this, root] { emit openProjectRequested(root, false); });
    menu.addAction(tr("Open in New Window"), this, [this, root] { emit openProjectRequested(root, true); });
    menu.addAction(pinned ? tr("Unpin Project") : tr("Pin Project"), this, [this, root] { togglePin(root); });
    menu.addAction(tr("Reveal in Explorer"), this, [root] { ProjectView::revealInFileManager(root); });
    menu.addSeparator();
    menu.addAction(tr("Remove from Recent Projects"), this, [this, root] { removeFromList(root); });
    menu.exec(projects_->viewport()->mapToGlobal(position));
}

void WelcomePage::togglePin(const QString& root) {
    const std::unique_ptr<QSettings> settings = openSettings();
    QStringList pinned = settings->value(QLatin1StringView(settings_keys::kPinnedProjects)).toStringList();
    if (pinned.removeAll(root) == 0) {
        pinned.prepend(root);
    }
    settings->setValue(QLatin1StringView(settings_keys::kPinnedProjects), pinned);
    refresh();
}

void WelcomePage::removeFromList(const QString& root) {
    const std::unique_ptr<QSettings> settings = openSettings();
    for (const char* key : {settings_keys::kRecentProjects, settings_keys::kPinnedProjects}) {
        QStringList list = settings->value(QLatin1StringView(key)).toStringList();
        list.removeAll(root);
        settings->setValue(QLatin1StringView(key), list);
    }
    refresh();
}

}  // namespace je
