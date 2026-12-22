#include "ui/WelcomePage.h"
#include "ui/ItemViewKeys.h"

#include "core/Settings.h"
#include "ui/ActionRow.h"
#include "ui/MainToolbarWidgets.h"
#include "ui/ProjectView.h"
#include "ui/Theme.h"
#include "ui/ToolDock.h"
#include "ui/UiMetrics.h"

#include <QApplication>
#include <QDir>
#include <QFileInfo>
#include <QFutureWatcher>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QMenu>
#include <QPainter>
#include <QPushButton>
#include <QStyledItemDelegate>
#include <QVBoxLayout>
#include <QtConcurrentRun>

namespace je {

namespace {

constexpr int kPathRole = Qt::UserRole + 1;
constexpr int kPinnedRole = Qt::UserRole + 2;
constexpr int kRecentLimit = 30;
// 以 16 像素行高設計的尺寸 / Sizes designed at a 16-pixel line height.
constexpr int kContentWidth = 860;
constexpr int kContentHeight = 460;
constexpr int kActionsWidth = 260;
constexpr int kLogoSize = 48;
constexpr int kColumnSpacing = 28;
constexpr int kPanelPadding = 18;
constexpr int kPanelSpacing = 10;
constexpr int kRowSpacing = 4;
constexpr int kProjectRow = 48;
constexpr int kProjectBadge = 30;
constexpr int kProjectPadding = 9;
constexpr int kPinSize = 14;
constexpr double kTitleScale = 1.45;
constexpr double kHeadingScale = 1.12;

// 找不到資料夾的專案會被停用 / A project whose folder is missing is disabled.
bool isOpenable(const QListWidgetItem* item) {
    return item->flags().testFlag(Qt::ItemIsEnabled);
}

// 以像素設定的字型沒有點數，改放大像素大小 / A font set in pixels has no point size, so its pixels are scaled instead.
QFont scaledFont(QFont font, double factor) {
    if (font.pointSizeF() > 0) {
        font.setPointSizeF(font.pointSizeF() * factor);
    } else {
        font.setPixelSize(qRound(font.pixelSize() * factor));
    }
    font.setBold(true);
    return font;
}

/// 最近專案的一列：縮寫徽章、名稱、路徑，釘選的在右邊有圖釘
/// A row of the recent projects: the initials badge, the name and the path, with a pin on the right when pinned.
class ProjectDelegate final : public QStyledItemDelegate {
public:
    using QStyledItemDelegate::QStyledItemDelegate;

    QSize sizeHint(const QStyleOptionViewItem&, const QModelIndex&) const override { return {0, scaled(kProjectRow)}; }

    void paint(QPainter* painter, const QStyleOptionViewItem& option, const QModelIndex& index) const override {
        QStyleOptionViewItem row(option);
        initStyleOption(&row, index);
        row.text.clear();
        const QStyle* style = row.widget != nullptr ? row.widget->style() : QApplication::style();
        style->drawControl(QStyle::CE_ItemViewItem, &row, painter, row.widget);
        const QString root = index.data(kPathRole).toString();
        const QString name = QFileInfo(root).fileName();
        const bool enabled = row.state.testFlag(QStyle::State_Enabled);
        const bool selected = row.state.testFlag(QStyle::State_Selected);
        const Theme& theme = currentTheme();
        const int padding = scaled(kProjectPadding);
        const int side = scaled(kProjectBadge);
        painter->save();
        const QRect badge(row.rect.left() + padding, row.rect.center().y() - side / 2, side, side);
        painter->setOpacity(enabled ? 1.0 : 0.4);
        projectBadge(name, side, painter->device()->devicePixelRatio()).paint(painter, badge);
        painter->setOpacity(1.0);
        QRect words = row.rect.adjusted(2 * padding + side, 0, -padding, 0);
        if (index.data(kPinnedRole).toBool()) {
            const int pin = scaled(kPinSize);
            paintIcon(painter, IconId::Pin, QRectF(words.right() - pin, row.rect.center().y() - pin / 2.0, pin, pin), theme.link);
            words.setRight(words.right() - pin - padding);
        }
        const int line = row.fontMetrics.height();
        const int top = row.rect.center().y() - line;
        painter->setFont(row.font);
        painter->setPen(!enabled ? theme.mutedForeground : selected ? theme.selectionText : theme.foreground);
        painter->drawText(QRect(words.left(), top, words.width(), line), Qt::AlignLeft | Qt::AlignVCenter,
                          row.fontMetrics.elidedText(name.isEmpty() ? root : name, Qt::ElideRight, words.width()));
        painter->setPen(selected ? theme.selectionText : theme.mutedForeground);
        painter->drawText(QRect(words.left(), top + line, words.width(), line), Qt::AlignLeft | Qt::AlignVCenter,
                          row.fontMetrics.elidedText(QDir::toNativeSeparators(root), Qt::ElideMiddle, words.width()));
        painter->restore();
    }
};

}  // namespace

WelcomePage::WelcomePage(QWidget* parent)
    : QWidget(parent), filter_(new QLineEdit(this)), projects_(new QListWidget(this)) {
    auto* content = new QWidget(this);
    content->setMaximumWidth(scaled(kContentWidth));
    content->setFixedHeight(scaled(kContentHeight));
    auto* columns = new QHBoxLayout(content);
    columns->setSpacing(scaled(kColumnSpacing));
    columns->addWidget(createActions());
    columns->addWidget(createProjects(), 1);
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
        if (auto* item = projects_->currentItem(); item && !item->isHidden() && isOpenable(item)) {
            emit openProjectRequested(item->data(kPathRole).toString(), false);
        }
    });
    connect(filter_, &QLineEdit::textChanged, this, &WelcomePage::applyFilter);
    activateOnReturn(projects_);
    connect(projects_, &QListWidget::itemActivated, this, [this](QListWidgetItem* item) {
        if (isOpenable(item)) {
            emit openProjectRequested(item->data(kPathRole).toString(), false);
        }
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
    column->setFixedWidth(scaled(kActionsWidth));
    auto* layout = new QVBoxLayout(column);
    layout->setContentsMargins(0, scaled(kPanelPadding), 0, scaled(kPanelPadding));
    layout->setSpacing(scaled(kRowSpacing));
    logo_ = new QLabel(column);
    auto* title = new QLabel(QStringLiteral("JEditor Native"), column);
    title->setFont(scaledFont(title->font(), kTitleScale));
    auto* version = new QLabel(QStringLiteral(JEDITOR_VERSION), column);
    version->setForegroundRole(QPalette::PlaceholderText);
    auto* names = new QVBoxLayout;
    names->setSpacing(0);
    names->addStretch();
    names->addWidget(title);
    names->addWidget(version);
    names->addStretch();
    auto* brand = new QHBoxLayout;
    brand->setSpacing(scaled(kPanelSpacing));
    brand->addWidget(logo_);
    brand->addLayout(names, 1);
    layout->addLayout(brand);
    layout->addSpacing(uiUnit());
    const auto add = [this, column, layout](IconId id, const QString& text, auto signal, ActionRow::Look look = ActionRow::Look::Plain) {
        auto* row = new ActionRow(id, text, column, look);
        connect(row, &QPushButton::clicked, this, signal);
        layout->addWidget(row);
        return row;
    };
    open_ = add(IconId::Open, tr("Open Project"), &WelcomePage::openFolderRequested, ActionRow::Look::Primary);
    add(IconId::Plus, tr("New Project…"), &WelcomePage::newProjectRequested);
    add(IconId::Clone, tr("Get from VCS…"), &WelcomePage::cloneRequested);
    layout->addStretch();
    add(IconId::Settings, tr("All settings…"), [this] { emit settingsRequested(QString()); });
    return column;
}

QWidget* WelcomePage::createProjects() {
    filter_->setPlaceholderText(tr("Search projects"));
    filter_->setClearButtonEnabled(true);
    filter_->addAction(icon(IconId::Search, IconTone::Muted), QLineEdit::LeadingPosition);
    projects_->setContextMenuPolicy(Qt::CustomContextMenu);
    projects_->setFrameShape(QFrame::NoFrame);
    projects_->setUniformItemSizes(true);
    projects_->setItemDelegate(new ProjectDelegate(projects_));
    projects_->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    panel_ = new QWidget(this);
    auto* stack = new QVBoxLayout(panel_);
    const int padding = scaled(kPanelPadding);
    stack->setContentsMargins(padding, padding, padding, padding);
    stack->setSpacing(scaled(kPanelSpacing));
    recentTitle_ = new QLabel(tr("Recent projects"), panel_);
    recentTitle_->setFont(scaledFont(font(), kHeadingScale));
    stack->addWidget(recentTitle_);
    stack->addWidget(filter_);
    stack->addWidget(projects_, 1);
    preferences_ = createPreferences();
    stack->addWidget(preferences_, 1);
    return panel_;
}

QWidget* WelcomePage::createPreferences() {
    auto* panel = new QWidget(this);
    auto* layout = new QVBoxLayout(panel);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(scaled(kRowSpacing));
    const auto add = [this, panel, layout](IconId id, const QString& text, const QString& description, const QString& page) {
        auto* row = new ActionRow(id, text, panel);
        row->setDescription(description);
        connect(row, &QPushButton::clicked, this, [this, page] { emit settingsRequested(page); });
        layout->addWidget(row);
    };
    add(IconId::Palette, tr("Color theme and font size…"), tr("Light, dark and high contrast themes, editor colors and zoom"), tr("Appearance"));
    add(IconId::Http, tr("Interface language…"), tr("English, 繁體中文, 简体中文 or 日本語"), tr("General"));
    add(IconId::Keyboard, tr("Keymap…"), tr("Choose a keymap and change any shortcut"), tr("Keymap"));
    layout->addStretch();
    return panel;
}

void WelcomePage::paintEvent(QPaintEvent*) {
    // 右欄是一塊和主視窗面板相同的島；底色與圓角都來自同一個地方 / The right column is an island like the main window's
    // panels, with its colour and corners from the same place.
    QPainter painter(this);
    island::paint(&painter, QRect(panel_->mapTo(this, QPoint(0, 0)), panel_->size()), currentTheme().panelBackground);
}

QWidget* WelcomePage::createPythonNotice() {
    pythonNotice_ = new QWidget(this);
    auto* notice = new QHBoxLayout(pythonNotice_);
    notice->setContentsMargins(0, 0, 0, 0);
    auto* text = new QLabel(tr("No Python found on this computer."), pythonNotice_);
    text->setWordWrap(true);
    auto* download = new QPushButton(tr("Download Python…"), pythonNotice_);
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
    // 先全部列出，資料夾是否還在由工作執行緒確認；QFileInfo::fileName 只處理字串，不碰磁碟
    // List everything first and let a worker check that the folders still exist; QFileInfo::fileName only
    // handles the string and never touches the disk.
    const QStringList shown = ordered.mid(0, kRecentLimit + pinned.size());
    for (const QString& root : shown) {
        auto* item = new QListWidgetItem(QStringLiteral("%1\n%2").arg(QFileInfo(root).fileName(), QDir::toNativeSeparators(root)), projects_);
        item->setData(kPathRole, root);
        item->setData(kPinnedRole, pinned.contains(root));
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
    checkProjects(shown);
}

void WelcomePage::applyFilter() {
    const QString text = filter_->text().trimmed();
    QListWidgetItem* first = nullptr;
    for (int row = 0; row < projects_->count(); ++row) {
        QListWidgetItem* item = projects_->item(row);
        item->setHidden(!text.isEmpty() && !item->text().contains(text, Qt::CaseInsensitive));
        if (!first && !item->isHidden() && isOpenable(item)) {
            first = item;
        }
    }
    projects_->setCurrentItem(first);
}

void WelcomePage::checkProjects(const QStringList& roots) {
    // 新的檢查取代舊的：舊的取消，結果也不再接收 / A new check replaces the old one, which is cancelled and ignored.
    if (checks_ != nullptr) {
        checks_->disconnect(this);
        checks_->cancel();
        checks_->deleteLater();
        checks_ = nullptr;
    }
    if (roots.isEmpty()) {
        return;
    }
    auto* watcher = new QFutureWatcher<QString>(this);
    checks_ = watcher;
    // 一個一個回報找不到的資料夾，慢的網路路徑不會拖住其他專案的結果
    // Missing folders are reported one at a time, so a slow network path does not hold back the others.
    connect(watcher, &QFutureWatcherBase::resultReadyAt, this, [this, watcher](int index) {
        markMissing(watcher->resultAt(index));
    });
    connect(watcher, &QFutureWatcherBase::finished, this, [this, watcher] {
        if (checks_ == watcher) {
            checks_ = nullptr;
        }
        watcher->deleteLater();
    });
    watcher->setFuture(QtConcurrent::run(
        [](QPromise<QString>& promise, const QStringList& paths) {
            for (const QString& root : paths) {
                if (promise.isCanceled()) {
                    return;
                }
                if (!QFileInfo(root).isDir()) {
                    promise.addResult(root);
                }
            }
        },
        roots));
}

void WelcomePage::markMissing(const QString& root) {
    for (int row = 0; row < projects_->count(); ++row) {
        QListWidgetItem* item = projects_->item(row);
        if (item->data(kPathRole).toString() != root) {
            continue;
        }
        // 停用的項目以停用色（灰色）畫出且無法開啟；右鍵選單仍能把它移出清單
        // A disabled item is drawn in the disabled (grey) colour and cannot be opened; its context menu
        // can still remove it from the list.
        item->setFlags(item->flags() & ~Qt::ItemIsEnabled);
        item->setToolTip(tr("Folder not found: %1").arg(QDir::toNativeSeparators(root)));
        if (projects_->currentItem() == item) {
            applyFilter();
        }
    }
}

void WelcomePage::showItemMenu(const QPoint& position) {
    QListWidgetItem* item = projects_->itemAt(position);
    if (item == nullptr) {
        return;
    }
    const QString root = item->data(kPathRole).toString();
    const bool pinned = item->data(kPinnedRole).toBool();
    const bool openable = isOpenable(item);
    QMenu menu(this);
    menu.addAction(tr("Open"), this, [this, root] { emit openProjectRequested(root, false); })->setEnabled(openable);
    menu.addAction(tr("Open in New Window"), this, [this, root] { emit openProjectRequested(root, true); })->setEnabled(openable);
    menu.addAction(pinned ? tr("Unpin Project") : tr("Pin Project"), this, [this, root] { togglePin(root); });
    menu.addAction(tr("Reveal in Explorer"), this, [root] { ProjectView::revealInFileManager(root); })->setEnabled(openable);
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
