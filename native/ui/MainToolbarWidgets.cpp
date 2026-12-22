// PyCharm New UI 主工具列左邊的專案與 VCS 小工具，以及 VCS 小工具的分支彈出選單。
// The project and VCS widgets on the left of PyCharm's New UI main toolbar, and the VCS widget's branch popup.

#include "ui/MainToolbarWidgets.h"

#include "core/GitRepository.h"
#include "core/LspTypes.h"
#include "core/MainToolbarModel.h"
#include "core/Settings.h"
#include "ui/GitIntegration.h"
#include "ui/Theme.h"
#include "ui/UiMetrics.h"

#include <QAction>
#include <QApplication>
#include <QDir>
#include <QEvent>
#include <QFileInfo>
#include <QHeaderView>
#include <QKeyEvent>
#include <QLineEdit>
#include <QMenu>
#include <QPainter>
#include <QPixmap>
#include <QScreen>
#include <QTimer>
#include <QTreeWidget>
#include <QVBoxLayout>

#include <algorithm>
#include <utility>

namespace je {

namespace {

// 和 PyCharm 的專案小工具一樣最多列 10 個最近的專案 / At most 10 recent projects, as in PyCharm's project widget.
constexpr int kBadgeGap = 5;
constexpr qsizetype kRecentProjectLimit = 10;
// 以 16 像素行高設計的寬高，實際大小跟著字型 / Widths and heights designed for a 16-pixel line; they follow the font.
constexpr int kNameWidth = 180;
constexpr int kBranchWidth = 200;
constexpr int kRecentPathWidth = 280;
constexpr int kPopupWidth = 380;
constexpr int kPopupHeight = 440;
constexpr int kPopupIndent = 12;
// 徽章的圓角與字高，相對於徽章邊長 / The badge's corner radius and text height, relative to its side.
constexpr double kBadgeRadius = 0.25;
constexpr double kBadgeTextOneChar = 0.62;
constexpr double kBadgeTextTwoChars = 0.48;
constexpr char16_t kSubmenuMarker = 0x203A;

enum class Row { Header, Action, Branch };
constexpr int kRowRole = Qt::UserRole;
constexpr int kIndexRole = Qt::UserRole + 1;

const QString kFeatherIcon = QStringLiteral(":/branding/feather.png");

// 按鈕文字裡的 & 會變成助記符；名稱裡的要寫成 && / An & in button text marks a mnemonic, so a name's own is doubled.
QString escapedMnemonic(QString text) {
    return text.replace(u'&', QStringLiteral("&&"));
}

QString projectName(const QString& root) {
    const QString name = QFileInfo(root).fileName();
    return name.isEmpty() ? QDir::toNativeSeparators(root) : name;
}

}  // namespace

QIcon projectBadge(const QString& name, int side, qreal ratio) {
    const QString initials = projectInitials(name);
    if (initials.isEmpty()) {
        return QIcon(kFeatherIcon);
    }
    const BadgeColours colours = projectBadgeColours(name, currentTheme().dark);
    QPixmap pixmap(QSize(side, side) * ratio);
    pixmap.setDevicePixelRatio(ratio);
    pixmap.fill(Qt::transparent);
    QPainter painter(&pixmap);
    painter.setRenderHint(QPainter::Antialiasing);
    painter.setRenderHint(QPainter::TextAntialiasing);
    painter.setPen(Qt::NoPen);
    painter.setBrush(QColor::fromRgb(colours.background));
    const QRectF box(0, 0, side, side);
    painter.drawRoundedRect(box, side * kBadgeRadius, side * kBadgeRadius);
    QFont font = QApplication::font();
    font.setBold(true);
    const double scale = initials.size() > 1 ? kBadgeTextTwoChars : kBadgeTextOneChar;
    font.setPixelSize(std::max(1, qRound(side * scale)));
    painter.setFont(font);
    painter.setPen(QColor::fromRgb(colours.foreground));
    painter.drawText(box, Qt::AlignCenter, initials);
    painter.end();
    return QIcon(pixmap);
}

// ---- ProjectWidget ----

ProjectWidget::ProjectWidget(Hooks hooks, QWidget* parent)
    : QToolButton(parent), hooks_(std::move(hooks)), menu_(new QMenu(this)) {
    setObjectName(QStringLiteral("projectWidget"));
    setAutoRaise(true);
    setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
    setPopupMode(QToolButton::InstantPopup);
    // 工具列按鈕預設不接受焦點；Tab 能走到才能用鍵盤打開 / Toolbar buttons take no focus by default; reachable by
    // Tab, the menu opens from the keyboard.
    setFocusPolicy(Qt::TabFocus);
    // 新的 QFont 只標記粗體：字型與大小仍跟著介面字型縮放 / A fresh QFont marks only the weight, so the family and
    // size still follow the UI font when it is zoomed.
    QFont bold;
    bold.setBold(true);
    setFont(bold);
    menu_->setToolTipsVisible(true);
    setMenu(menu_);
    connect(menu_, &QMenu::aboutToShow, this, &ProjectWidget::populateMenu);
    connect(&ThemeManager::instance(), &ThemeManager::themeChanged, this, &ProjectWidget::refresh);
    refresh();
}

QString ProjectWidget::currentRoot() const {
    return hooks_.projectRoot ? hooks_.projectRoot() : QString();
}

void ProjectWidget::refresh() {
    const QString root = currentRoot();
    const int side = uiUnit();
    setIconSize(QSize(side, side));
    if (root.isEmpty()) {
        setIcon(QIcon(kFeatherIcon));
        setText(tr("Project"));
        setToolTip(tr("Open or create a project"));
        setAccessibleName(tr("Project"));
        return;
    }
    const QString name = projectName(root);
    // 徽章填滿自己的方格，右邊留一點空白，名稱才不會貼著它 / The badge fills its square; blank space on its right keeps the name off it.
    const int gap = side / kBadgeGap;
    const qreal ratio = devicePixelRatioF();
    QPixmap spaced(QSize(side + gap, side) * ratio);
    spaced.setDevicePixelRatio(ratio);
    spaced.fill(Qt::transparent);
    QPainter painter(&spaced);
    painter.drawPixmap(0, 0, projectBadge(name, side, ratio).pixmap(QSize(side, side), ratio));
    painter.end();
    setIconSize(QSize(side + gap, side));
    setIcon(QIcon(spaced));
    setText(escapedMnemonic(fontMetrics().elidedText(name, Qt::ElideRight, scaled(kNameWidth))));
    setToolTip(QDir::toNativeSeparators(root));
    setAccessibleName(tr("Project: %1").arg(name));
}

void ProjectWidget::changeEvent(QEvent* event) {
    QToolButton::changeEvent(event);
    // 介面字型或主題換了：重算省略的名稱並重畫徽章 / The UI font or theme changed: re-elide the name and redraw the badge.
    if (event->type() == QEvent::FontChange || event->type() == QEvent::PaletteChange) {
        refresh();
    }
}

void ProjectWidget::populateMenu() {
    menu_->clear();
    menu_->addAction(tr("New Project…"), this, [this] { hooks_.newProject(); });
    menu_->addAction(tr("Open…"), this, [this] { hooks_.open(); });
    if (hooks_.cloneRepository) {
        menu_->addAction(tr("Clone Repository…"), this, [this] { hooks_.cloneRepository(); });
    }
    addRecentProjects();
    menu_->addSeparator();
    QAction* close = menu_->addAction(tr("Close Project"), this, [this] { hooks_.closeProject(); });
    close->setEnabled(!currentRoot().isEmpty());
}

void ProjectWidget::addRecentProjects() {
    QStringList roots;
    const QStringList recent = openSettings()->value(QLatin1StringView(settings_keys::kRecentProjects)).toStringList();
    for (const QString& root : recentProjectsForMenu(recent, kRecentProjectLimit)) {
        if (QFileInfo(root).isDir()) {
            roots.append(root);
        }
    }
    if (roots.isEmpty()) {
        return;
    }
    menu_->addSection(tr("Recent Projects"));
    const QString current = pathKey(currentRoot());
    const QFontMetrics metrics(menu_->font());
    const int side = uiUnit();
    for (const QString& root : roots) {
        const QString name = projectName(root);
        const QString path = QDir::toNativeSeparators(root);
        // Tab 後的文字靠右顯示，像捷徑欄：同名的專案靠路徑分辨 / Text after a tab is right-aligned like a shortcut, so
        // projects with the same name are told apart by their path.
        const QString text = escapedMnemonic(name) + u'\t' + metrics.elidedText(path, Qt::ElideMiddle, scaled(kRecentPathWidth));
        QAction* action = menu_->addAction(projectBadge(name, side, devicePixelRatioF()), text, this,
                                           [this, root] { hooks_.openRecent(root); });
        action->setToolTip(path);
        if (pathKey(root) == current) {
            action->setCheckable(true);
            action->setChecked(true);
            QFont bold = menu_->font();
            bold.setBold(true);
            action->setFont(bold);
        }
    }
}

// ---- BranchPopup ----

BranchPopup::BranchPopup(GitIntegration* git, QList<GitBranch> branches, QWidget* parent)
    : QFrame(parent, Qt::Popup),
      git_(git),
      branches_(std::move(branches)),
      search_(new QLineEdit(this)),
      tree_(new QTreeWidget(this)) {
    setObjectName(QStringLiteral("branchPopup"));
    setAttribute(Qt::WA_DeleteOnClose);
    setFrameShape(QFrame::StyledPanel);
    search_->setObjectName(QStringLiteral("branchSearch"));
    search_->setPlaceholderText(tr("Search for branches and actions"));
    search_->setClearButtonEnabled(true);
    search_->installEventFilter(this);
    tree_->setObjectName(QStringLiteral("branchTree"));
    tree_->setColumnCount(2);
    tree_->setHeaderHidden(true);
    tree_->setRootIsDecorated(false);
    tree_->setIndentation(scaled(kPopupIndent));
    tree_->setUniformRowHeights(true);
    // 焦點一直留在搜尋欄，邊打字邊用方向鍵選 / Focus stays in the search field: type and pick with the arrow keys.
    tree_->setFocusPolicy(Qt::NoFocus);
    tree_->setMouseTracking(true);
    tree_->header()->setStretchLastSection(false);
    tree_->header()->setSectionResizeMode(0, QHeaderView::Stretch);
    tree_->header()->setSectionResizeMode(1, QHeaderView::ResizeToContents);
    auto* layout = new QVBoxLayout(this);
    layout->setContentsMargins(toolBarMargins());
    layout->setSpacing(toolBarSpacing());
    layout->addWidget(search_);
    layout->addWidget(tree_);
    actions_ = {{tr("Update Project…"), [git] { git->pull(); }},
                {tr("Commit…"), [git] { git->showCommitPanel(); }},
                {tr("Push…"), [git] { git->push(); }},
                {tr("New Branch…"), [git] { git->newBranch(); }}};
    connect(search_, &QLineEdit::textChanged, this, &BranchPopup::rebuild);
    connect(tree_, &QTreeWidget::itemClicked, this, [this](QTreeWidgetItem* item) { activate(item); });
    connect(tree_, &QTreeWidget::itemEntered, this, [this](QTreeWidgetItem* item) {
        if (item->flags().testFlag(Qt::ItemIsSelectable)) {
            tree_->setCurrentItem(item);
        }
    });
    // 換了專案，清單就不再對 / Another project makes the list wrong.
    connect(git_->repository(), &GitRepository::rootChanged, this, &QWidget::close);
    rebuild();
}

void BranchPopup::showBelow(QWidget* anchor) {
    resize(scaled(kPopupWidth), scaled(kPopupHeight));
    QPoint position = anchor->mapToGlobal(QPoint(0, anchor->height()));
    if (const QScreen* screen = anchor->screen()) {
        const QRect available = screen->availableGeometry();
        position.setX(std::clamp(position.x(), available.left(), std::max(available.left(), available.right() - width())));
        position.setY(std::min(position.y(), std::max(available.top(), available.bottom() - height())));
    }
    move(position);
    show();
    search_->setFocus();
}

void BranchPopup::rebuild() {
    const QString filter = search_->text();
    tree_->clear();
    shown_.clear();
    for (qsizetype i = 0; i < actions_.size(); ++i) {
        if (matchesFilter(filter, actions_.at(i).text)) {
            auto* item = new QTreeWidgetItem(tree_, QStringList{actions_.at(i).text});
            item->setData(0, kRowRole, static_cast<int>(Row::Action));
            item->setData(0, kIndexRole, static_cast<int>(i));
        }
    }
    const BranchGroups groups = groupBranches(branches_, filter);
    addBranchGroup(tr("Local"), groups.local);
    addBranchGroup(tr("Remote"), groups.remote);
    tree_->expandAll();
    step(1);
}

void BranchPopup::addBranchGroup(const QString& title, const QList<GitBranch>& branches) {
    if (branches.isEmpty()) {
        return;
    }
    auto* header = new QTreeWidgetItem(tree_, QStringList{title});
    header->setFlags(Qt::ItemIsEnabled);
    header->setData(0, kRowRole, static_cast<int>(Row::Header));
    QFont bold = header->font(0);
    bold.setBold(true);
    header->setFont(0, bold);
    header->setFirstColumnSpanned(true);
    const QBrush muted = palette().brush(QPalette::PlaceholderText);
    for (const GitBranch& branch : branches) {
        // 右欄是追蹤的上游與子選單記號 / The right column holds the tracked upstream and the submenu marker.
        const QString detail = branch.upstream.isEmpty() ? QString(QChar(kSubmenuMarker))
                                                         : branch.upstream + QStringLiteral("  ") + QChar(kSubmenuMarker);
        auto* item = new QTreeWidgetItem(header, QStringList{branch.name, detail});
        item->setData(0, kRowRole, static_cast<int>(Row::Branch));
        item->setData(0, kIndexRole, static_cast<int>(shown_.size()));
        item->setForeground(1, muted);
        item->setToolTip(0, branch.current ? tr("%1 (current branch)").arg(branch.name) : branch.name);
        if (branch.current) {
            item->setFont(0, bold);
        }
        shown_.append(branch);
    }
}

void BranchPopup::step(int direction) {
    // 跳過「Local」「Remote」標題列 / Skip the Local and Remote headings.
    QTreeWidgetItem* item = tree_->currentItem();
    do {
        if (item == nullptr) {
            item = tree_->topLevelItem(0);
        } else {
            item = direction > 0 ? tree_->itemBelow(item) : tree_->itemAbove(item);
        }
    } while (item != nullptr && !item->flags().testFlag(Qt::ItemIsSelectable));
    if (item != nullptr) {
        tree_->setCurrentItem(item);
        tree_->scrollToItem(item);
    }
}

bool BranchPopup::isBranch(const QTreeWidgetItem* item) const {
    return item != nullptr && static_cast<Row>(item->data(0, kRowRole).toInt()) == Row::Branch;
}

void BranchPopup::activate(QTreeWidgetItem* item) {
    if (item == nullptr) {
        return;
    }
    const auto row = static_cast<Row>(item->data(0, kRowRole).toInt());
    if (row == Row::Action) {
        runAndClose(actions_.value(item->data(0, kIndexRole).toInt()).run);
    } else if (row == Row::Branch) {
        showBranchMenu(item);
    }
}

void BranchPopup::showBranchMenu(QTreeWidgetItem* item) {
    const GitBranch branch = shown_.value(item->data(0, kIndexRole).toInt());
    const GitStatus& status = git_->repository()->status();
    const QString current = status.branch.isEmpty() ? QStringLiteral("HEAD") : status.branch;
    GitIntegration* git = git_;
    const QList<GitBranch> all = branches_;
    const bool other = !branch.current;
    std::function<void()> job;
    // 選單沒有父物件：選單開著時彈出視窗可能被關掉並刪除 / The menu has no parent: the popup may close and be
    // deleted while the menu is open.
    QMenu menu;
    const auto add = [&menu, &job](const QString& text, bool enabled, std::function<void()> run) {
        QAction* action = menu.addAction(text);
        action->setEnabled(enabled);
        QObject::connect(action, &QAction::triggered, &menu, [&job, run = std::move(run)] { job = run; });
    };
    add(tr("Checkout"), other, [git, branch, all] { git->checkout(branch.name, branch.remote, all); });
    add(tr("New Branch from '%1'…").arg(branch.name), true, [git, branch] { git->newBranch(branch.name); });
    menu.addSeparator();
    add(tr("Merge '%1' into '%2'").arg(branch.name, current), other, [git, branch] { git->mergeIntoCurrent(branch.name); });
    add(tr("Rebase '%1' onto '%2'…").arg(current, branch.name), other, [git, branch] { git->rebaseCurrentOnto(branch.name); });
    add(tr("Compare with '%1'").arg(current), other, [git, branch] { git->compareWithCurrent(branch.name); });
    menu.addSeparator();
    add(tr("Delete"), other, [git, branch] { git->deleteBranch(branch.name, branch.remote); });
    const QPointer<BranchPopup> self(this);
    const QRect rect = tree_->visualItemRect(item);
    menu.exec(tree_->viewport()->mapToGlobal(QPoint(rect.right(), rect.top())));
    if (!job) {
        return;
    }
    if (self) {
        runAndClose(std::move(job));
    } else {
        QTimer::singleShot(0, git, std::move(job));
    }
}

void BranchPopup::runAndClose(std::function<void()> job) {
    close();
    // 下一輪再執行：彈出視窗先消失，接著的對話框才不會被擋住
    // Run on the next turn, so the popup is gone before any dialog the action opens.
    if (job) {
        QTimer::singleShot(0, git_, std::move(job));
    }
}

bool BranchPopup::eventFilter(QObject* watched, QEvent* event) {
    if (watched != search_ || event->type() != QEvent::KeyPress) {
        return QFrame::eventFilter(watched, event);
    }
    const auto* key = static_cast<QKeyEvent*>(event);
    switch (key->key()) {
    case Qt::Key_Down:
        step(1);
        return true;
    case Qt::Key_Up:
        step(-1);
        return true;
    case Qt::Key_PageDown:
    case Qt::Key_PageUp:
        QCoreApplication::sendEvent(tree_, event);
        return true;
    case Qt::Key_Return:
    case Qt::Key_Enter:
        activate(tree_->currentItem());
        return true;
    case Qt::Key_Escape:
        close();
        return true;
    case Qt::Key_Right:
        // 游標在搜尋字尾端時，右鍵打開分支的子選單 / With the caret at the end of the search, Right opens the
        // branch's submenu.
        if (search_->cursorPosition() == search_->text().size() && isBranch(tree_->currentItem())) {
            showBranchMenu(tree_->currentItem());
            return true;
        }
        break;
    default:
        break;
    }
    return QFrame::eventFilter(watched, event);
}

// ---- VcsWidget ----

VcsWidget::VcsWidget(GitIntegration* git, Hooks hooks, const QIcon& icon, QWidget* parent)
    : QToolButton(parent), git_(git), hooks_(std::move(hooks)) {
    setObjectName(QStringLiteral("vcsWidget"));
    setAutoRaise(true);
    setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
    setFocusPolicy(Qt::TabFocus);
    setIcon(icon);
    connect(this, &QToolButton::clicked, this, &VcsWidget::showPopup);
    GitRepository* repository = git_->repository();
    connect(repository, &GitRepository::statusChanged, this, &VcsWidget::refresh);
    connect(repository, &GitRepository::rootChanged, this, &VcsWidget::refresh);
    refresh();
}

void VcsWidget::changeEvent(QEvent* event) {
    QToolButton::changeEvent(event);
    if (event->type() == QEvent::FontChange) {
        refresh();
    }
}

void VcsWidget::refresh() {
    const int side = uiUnit();
    setIconSize(QSize(side, side));
    const GitRepository* repository = git_->repository();
    if (!repository->isValid()) {
        setText(tr("Version Control"));
        setToolTip(tr("Set up version control"));
        setAccessibleName(tr("Version Control"));
        return;
    }
    const GitStatus& status = repository->status();
    const QString branch = vcsBranchLabel(status.branch, status.headOid);
    const QString counts = aheadBehindText(status.ahead, status.behind);
    const QString shown = escapedMnemonic(fontMetrics().elidedText(branch, Qt::ElideMiddle, scaled(kBranchWidth)));
    setText(counts.isEmpty() ? shown : shown + QStringLiteral("  ") + counts);
    QStringList tip{status.branch.isEmpty() ? tr("Detached HEAD at %1").arg(branch) : tr("Branch %1").arg(branch)};
    if (!status.upstream.isEmpty()) {
        tip.append(tr("Tracking %1").arg(status.upstream));
    }
    if (status.behind > 0) {
        tip.append(tr("Incoming commits: %1").arg(status.behind));
    }
    if (status.ahead > 0) {
        tip.append(tr("Outgoing commits: %1").arg(status.ahead));
    }
    setToolTip(tip.join(u'\n'));
    setAccessibleName(tip.join(QStringLiteral(", ")));
}

void VcsWidget::showPopup() {
    if (!git_->repository()->isValid()) {
        showSetupMenu();
        return;
    }
    if (popup_ != nullptr && popup_->isVisible()) {
        return;
    }
    git_->loadBranches(this, [this](const QList<GitBranch>& branches) {
        if (popup_ != nullptr && popup_->isVisible()) {
            return;
        }
        popup_ = new BranchPopup(git_, branches, this);
        popup_->showBelow(this);
    });
}

void VcsWidget::showSetupMenu() {
    auto* menu = new QMenu(this);
    menu->setAttribute(Qt::WA_DeleteOnClose);
    if (hooks_.cloneRepository) {
        menu->addAction(tr("Clone Repository…"), this, [this] { hooks_.cloneRepository(); });
    }
    if (hooks_.versionControlSettings) {
        menu->addAction(tr("Version Control Settings…"), this, [this] { hooks_.versionControlSettings(); });
    }
    menu->popup(mapToGlobal(QPoint(0, height())));
}

}  // namespace je
