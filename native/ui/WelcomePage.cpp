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

#include <algorithm>

namespace je {

namespace {

constexpr int kPathRole = Qt::UserRole + 1;
constexpr int kContentWidth = 800;
constexpr int kLogoSize = 72;
constexpr int kRecentHeight = 280;
constexpr int kTitleScale = 2;
constexpr int kRecentLimit = 30;
const QString kPinMark = QStringLiteral("★ ");
constexpr int kButtonHeight = 36;
constexpr int kBorderWidth = 1;
constexpr int kFocusBorderWidth = 2;
constexpr int kCornerRadius = 5;
constexpr int kButtonPadding = 12;
constexpr int kListSpacing = 4;
constexpr int kColumnSpacing = 32;
constexpr int kPanelPadding = 22;
constexpr int kPanelSpacing = 10;

QPushButton* actionButton(QWidget* parent, const QString& text) {
    auto* button = new QPushButton(text, parent);
    button->setMinimumHeight(scaled(kButtonHeight));
    return button;
}

// 主要按鈕的樣式；邊框、圓角與內距都跟著介面字型縮放
// The primary button's style sheet; border, corner radius and padding follow the interface font.
QString primaryButtonStyle() {
    return QStringLiteral("QPushButton { background: palette(highlight); color: palette(highlighted-text);"
                          "border: %1px solid palette(link); border-radius: %3px; padding: 0 %4px; font-weight: bold; }"
                          "QPushButton:hover, QPushButton:focus { border: %2px solid palette(link); }"
                          "QPushButton:pressed { background: palette(base); color: palette(text); }")
        .arg(std::max(1, scaled(kBorderWidth)))
        .arg(std::max(1, scaled(kFocusBorderWidth)))
        .arg(scaled(kCornerRadius))
        .arg(scaled(kButtonPadding));
}

}  // namespace

WelcomePage::WelcomePage(QWidget* parent)
    : QWidget(parent), filter_(new QLineEdit(this)), projects_(new QListWidget(this)) {
    filter_->setPlaceholderText(tr("Search projects"));
    filter_->setClearButtonEnabled(true);
    projects_->setContextMenuPolicy(Qt::CustomContextMenu);
    filter_->setMinimumHeight(2 * uiUnit());
    projects_->setFrameShape(QFrame::NoFrame);
    projects_->setSpacing(scaled(kListSpacing));
    projects_->setUniformItemSizes(true);
    projects_->setTextElideMode(Qt::ElideMiddle);
    projects_->setMaximumHeight(scaled(kRecentHeight));

    auto* content = new QWidget(this);
    content->setMaximumWidth(scaled(kContentWidth));
    auto* columns = new QHBoxLayout(content);
    columns->setSpacing(scaled(kColumnSpacing));
    columns->addWidget(createActions(), 2);
    auto* panel = new QWidget(content);
    panel->setAutoFillBackground(true);
    panel->setBackgroundRole(QPalette::Base);
    auto* stack = new QVBoxLayout(panel);
    const int padding = scaled(kPanelPadding);
    stack->setContentsMargins(padding, padding, padding, padding);
    stack->setSpacing(scaled(kPanelSpacing));
    recentTitle_ = new QLabel(tr("Recent projects"), panel);
    QFont heading = font();
    heading.setBold(true);
    recentTitle_->setFont(heading);
    stack->addWidget(recentTitle_);
    stack->addWidget(filter_);
    stack->addWidget(projects_, 1);
    preferences_ = createPreferences();
    stack->addWidget(preferences_, 1);
    columns->addWidget(panel, 3);
    auto* layout = new QVBoxLayout(this);
    layout->addStretch();
    auto* row = new QHBoxLayout;
    row->addStretch();
    row->addWidget(content, 1);
    row->addStretch();
    layout->addLayout(row);
    layout->addWidget(createPythonNotice(), 0, Qt::AlignHCenter);
    layout->addStretch();

    connect(filter_, &QLineEdit::returnPressed, this, [this] {
        if (auto* item = projects_->currentItem(); item && !item->isHidden()) {
            emit openProjectRequested(item->data(kPathRole).toString(), false);
        }
    });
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
    auto* layout = new QVBoxLayout(column);
    layout->setContentsMargins(0, 0, 0, 0);
    logo_ = new QLabel(column);
    layout->addWidget(logo_, 0, Qt::AlignHCenter);
    auto* title = new QLabel(QStringLiteral("JEditor Native"), column);
    QFont titleFont = title->font();
    // 以像素設定的字型沒有點數，改放大像素大小 / A font set in pixels has no point size; scale its pixels instead.
    if (titleFont.pointSizeF() > 0) {
        titleFont.setPointSizeF(titleFont.pointSizeF() * kTitleScale);
    } else {
        titleFont.setPixelSize(titleFont.pixelSize() * kTitleScale);
    }
    titleFont.setBold(true);
    title->setFont(titleFont);
    layout->addWidget(title, 0, Qt::AlignHCenter);
    layout->addWidget(new QLabel(QStringLiteral(JEDITOR_VERSION), column), 0, Qt::AlignHCenter);
    layout->addSpacing(uiUnit());
    auto* actions = new QVBoxLayout;
    layout->addLayout(actions);
    const auto add = [this, column, actions](const QString& text, auto signal) {
        QPushButton* button = actionButton(column, text);
        connect(button, &QPushButton::clicked, this, signal);
        actions->addWidget(button, 1);
        return button;
    };
    open_ = add(tr("Open Project"), &WelcomePage::openFolderRequested);
    open_->setStyleSheet(primaryButtonStyle());
    add(tr("New Project…"), &WelcomePage::newProjectRequested);
    add(tr("Get from VCS…"), &WelcomePage::cloneRequested);
    auto* settings = actionButton(column, tr("All settings…"));
    settings->setFlat(true);
    connect(settings, &QPushButton::clicked, this, [this] { emit settingsRequested(QString()); });
    layout->addWidget(settings);
    return column;
}

QWidget* WelcomePage::createPreferences() {
    auto* panel = new QWidget(this);
    auto* layout = new QVBoxLayout(panel);
    layout->setContentsMargins(0, 0, 0, 0);
    for (const auto& [text, page] : {std::pair{tr("Color theme and font size…"), tr("Appearance")},
                                     std::pair{tr("Interface language…"), tr("General")},
                                     std::pair{tr("Keymap…"), tr("Keymap")}}) {
        auto* button = actionButton(panel, text);
        connect(button, &QPushButton::clicked, this, [this, page] { emit settingsRequested(page); });
        layout->addWidget(button);
    }
    return panel;
}

QWidget* WelcomePage::createPythonNotice() {
    pythonNotice_ = new QWidget(this);
    auto* notice = new QHBoxLayout(pythonNotice_);
    notice->setContentsMargins(0, 0, 0, 0);
    auto* text = new QLabel(tr("No Python found on this computer."), pythonNotice_);
    text->setWordWrap(true);
    QPushButton* download = actionButton(pythonNotice_, tr("Download Python…"));
    connect(download, &QPushButton::clicked, this, &WelcomePage::downloadPythonRequested);
    notice->addWidget(text);
    notice->addWidget(download);
    pythonNotice_->hide();
    return pythonNotice_;
}

void WelcomePage::refresh() {
    if (logo_->pixmap().isNull()) {
        const int size = scaled(kLogoSize);
        logo_->setPixmap(QPixmap(QStringLiteral(":/branding/feather.png")).scaled(
            size, size, Qt::KeepAspectRatio, Qt::SmoothTransformation));
    }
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
        item->setToolTip(QDir::toNativeSeparators(root));
    }
    const bool hasProjects = projects_->count() > 0;
    preferences_->setVisible(!hasProjects);
    recentTitle_->setText(hasProjects ? tr("Recent projects") : tr("Customize"));
    filter_->setVisible(hasProjects);
    projects_->setVisible(hasProjects);
    filter_->clear();
    applyFilter();
    setFocusProxy(hasProjects ? static_cast<QWidget*>(filter_) : open_);
    setFocus();
}

void WelcomePage::applyFilter() {
    const QString text = filter_->text().trimmed();
    QListWidgetItem* first = nullptr;
    for (int row = 0; row < projects_->count(); ++row) {
        QListWidgetItem* item = projects_->item(row);
        item->setHidden(!text.isEmpty() && !item->text().contains(text, Qt::CaseInsensitive));
        if (!first && !item->isHidden()) {
            first = item;
        }
    }
    projects_->setCurrentItem(first);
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
