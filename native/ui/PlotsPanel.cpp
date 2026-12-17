#include "ui/PlotsPanel.h"
#include "ui/UiMetrics.h"

#include <QClipboard>
#include <QDir>
#include <QFile>
#include <QFileDialog>
#include <QFileSystemWatcher>
#include <QGuiApplication>
#include <QHBoxLayout>
#include <QImage>
#include <QLabel>
#include <QListWidget>
#include <QMutex>
#include <QPixmap>
#include <QThreadPool>
#include <QResizeEvent>
#include <QSaveFile>
#include <QScrollArea>
#include <QSplitter>
#include <QTemporaryDir>
#include <QToolButton>
#include <QVBoxLayout>

namespace je {

namespace {

constexpr int kThumbnailSize = 96;
constexpr int kThumbnailColumnWidth = 130;
constexpr int kPathRole = Qt::UserRole + 1;

// matplotlib 後端：show() 時把每張圖存成 PNG（先寫 .part 再改名，面板不會讀到寫一半的檔）
// The matplotlib backend: show() saves every figure as PNG (written as .part, then renamed, so the
// panel never reads a half-written file).
const char kBackendSource[] = R"py(# JEditor Native matplotlib backend: figures go to the editor's Plots panel.
import itertools
import os
import time

from matplotlib._pylab_helpers import Gcf
from matplotlib.backend_bases import FigureManagerBase
from matplotlib.backends.backend_agg import FigureCanvasAgg

_DIRECTORY = os.environ.get("JEDITOR_PLOTS_DIR", "")
_COUNTER = itertools.count()


def _save(figure):
    if not _DIRECTORY:
        return
    name = "%d-%d-%04d.png" % (time.time_ns(), os.getpid(), next(_COUNTER))
    temporary = os.path.join(_DIRECTORY, name + ".part")
    figure.savefig(temporary, format="png", dpi=figure.dpi)
    os.replace(temporary, os.path.join(_DIRECTORY, name))


class FigureManagerJEditor(FigureManagerBase):
    def show(self):
        _save(self.canvas.figure)


class FigureCanvasJEditor(FigureCanvasAgg):
    manager_class = FigureManagerJEditor


FigureCanvas = FigureCanvasJEditor
FigureManager = FigureManagerJEditor


def show(*args, **kwargs):
    for manager in Gcf.get_all_fig_managers():
        _save(manager.canvas.figure)
    Gcf.destroy_all()
)py";

constexpr char kBackendModule[] = "jeditor_plots_backend";

QToolButton* toolButton(QWidget* parent, const QString& text, const QString& tip) {
    auto* button = new QToolButton(parent);
    button->setText(text);
    button->setToolTip(tip);
    button->setAutoRaise(true);
    return button;
}

}  // namespace

// 同時啟動的執行設定共用目錄。只有工作執行緒會建立、鎖定或回收目錄。
// Concurrent runs share one folder. Only workers create, lock and retire the directory.
class PlotDirectory final {
public:
    QString setup(QProcessEnvironment& env) {
        if (env.contains(QStringLiteral("MPLBACKEND"))) {
            return {};
        }
        QMutexLocker guard(&lock_);
        if (!folder_) {
            auto dir = std::make_unique<QTemporaryDir>(QDir::tempPath() + QStringLiteral("/jeditor-plots-XXXXXX"));
            if (!dir->isValid() || !QDir(dir->path()).mkdir(QStringLiteral("plots"))) {
                return {};
            }
            QSaveFile backend(dir->filePath(QLatin1StringView(kBackendModule) + QStringLiteral(".py")));
            if (!backend.open(QIODevice::WriteOnly) || backend.write(kBackendSource) != sizeof(kBackendSource) - 1
                || !backend.commit()) {
                return {};
            }
            folder_ = std::move(dir);
        }
        const auto path = folder_->filePath(QStringLiteral("plots"));
        env.insert(QStringLiteral("MPLBACKEND"), QStringLiteral("module://") + QLatin1StringView(kBackendModule));
        env.insert(QStringLiteral("JEDITOR_PLOTS_DIR"), QDir::toNativeSeparators(path));
        const QString existing = env.value(QStringLiteral("PYTHONPATH"));
        const QString backend = QDir::toNativeSeparators(folder_->path());
        env.insert(QStringLiteral("PYTHONPATH"), existing.isEmpty() ? backend : existing + QDir::listSeparator() + backend);
        return path;
    }

private:
    QMutex lock_;
    std::unique_ptr<QTemporaryDir> folder_;
};

PlotsPanel::PlotsPanel(QWidget* parent)
    : QWidget(parent),
      directory_(new PlotDirectory, [](PlotDirectory* directory) {
          QThreadPool::globalInstance()->start([directory] { delete directory; });
      }),
      thumbnails_(new QListWidget(this)), scroll_(new QScrollArea(this)), view_(new QLabel(this)) {
    auto* bar = new QHBoxLayout;
    bar->setContentsMargins(4, 2, 4, 2);
    QToolButton* close = toolButton(this, tr("Close Plot"), tr("Close the selected plot"));
    QToolButton* closeAll = toolButton(this, tr("Close All"), tr("Close every plot"));
    QToolButton* save = toolButton(this, tr("Save…"), tr("Save the plot as an image"));
    QToolButton* copy = toolButton(this, tr("Copy"), tr("Copy the plot to the clipboard"));
    for (QToolButton* button : {close, closeAll, save, copy}) {
        bar->addWidget(button);
    }
    bar->addStretch(1);
    view_->setAlignment(Qt::AlignCenter);
    scroll_->setWidget(view_);
    scroll_->setWidgetResizable(true);
    thumbnails_->setViewMode(QListView::IconMode);
    thumbnails_->setIconSize({scaled(kThumbnailSize), scaled(kThumbnailSize)});
    thumbnails_->setFlow(QListView::TopToBottom);
    thumbnails_->setMovement(QListView::Static);
    thumbnails_->setMaximumWidth(scaled(kThumbnailColumnWidth));
    auto* splitter = new QSplitter(this);
    splitter->addWidget(scroll_);
    splitter->addWidget(thumbnails_);
    splitter->setStretchFactor(0, 1);
    auto* layout = new QVBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(0);
    layout->addLayout(bar);
    layout->addWidget(splitter, 1);
    connect(thumbnails_, &QListWidget::currentRowChanged, this, &PlotsPanel::showPlot);
    connect(close, &QToolButton::clicked, this, &PlotsPanel::closeCurrent);
    connect(closeAll, &QToolButton::clicked, this, &PlotsPanel::closeAll);
    connect(save, &QToolButton::clicked, this, &PlotsPanel::saveCurrent);
    connect(copy, &QToolButton::clicked, this, &PlotsPanel::copyCurrent);
}

PlotsPanel::~PlotsPanel() = default;

PlotsPanel::Setup PlotsPanel::setup() const {
    return [store = directory_](QProcessEnvironment& environment) { return store->setup(environment); };
}

void PlotsPanel::watch(const QString& folder) {
    if (folder.isEmpty() || folder == plotsPath_) {
        return;
    }
    plotsPath_ = folder;
    delete watcher_;
    watcher_ = new QFileSystemWatcher({plotsPath_}, this);
    connect(watcher_, &QFileSystemWatcher::directoryChanged, this, &PlotsPanel::scanForPlots);
}

void PlotsPanel::scanForPlots() {
    const QStringList files = QDir(plotsPath_).entryList({QStringLiteral("*.png")}, QDir::Files, QDir::Name);
    bool added = false;
    for (const QString& name : files) {
        if (known_.contains(name)) {
            continue;
        }
        known_.append(name);
        const QString path = QDir(plotsPath_).filePath(name);
        // 縮圖只留小圖，原圖等選到時才讀 / Only a small thumbnail is kept; the full image loads when selected.
        const QImage image(path);
        auto* item = new QListWidgetItem(QIcon(QPixmap::fromImage(image.scaled(scaled(kThumbnailSize), scaled(kThumbnailSize),
                                                                               Qt::KeepAspectRatio, Qt::SmoothTransformation))),
                                         QString());
        item->setData(kPathRole, path);
        thumbnails_->addItem(item);
        added = true;
    }
    while (thumbnails_->count() > kMaxPlots) {
        QFile::remove(thumbnails_->item(0)->data(kPathRole).toString());
        delete thumbnails_->takeItem(0);
    }
    if (added) {
        thumbnails_->setCurrentRow(thumbnails_->count() - 1);
        emit plotAdded();
    }
}

void PlotsPanel::showPlot(int row) {
    if (row < 0) {
        view_->clear();
        return;
    }
    const QPixmap pixmap(thumbnails_->item(row)->data(kPathRole).toString());
    const QSize available = scroll_->viewport()->size();
    // 大圖縮到面板大小，小圖保持原尺寸 / Large plots shrink to the panel; small ones keep their size.
    const bool tooBig = pixmap.width() > available.width() || pixmap.height() > available.height();
    view_->setPixmap(tooBig ? pixmap.scaled(available, Qt::KeepAspectRatio, Qt::SmoothTransformation) : pixmap);
}

QString PlotsPanel::currentPath() const {
    const QListWidgetItem* item = thumbnails_->currentItem();
    return item != nullptr ? item->data(kPathRole).toString() : QString();
}

void PlotsPanel::closeCurrent() {
    const int row = thumbnails_->currentRow();
    if (row < 0) {
        return;
    }
    QFile::remove(currentPath());
    delete thumbnails_->takeItem(row);
    showPlot(thumbnails_->currentRow());
}

void PlotsPanel::closeAll() {
    for (int row = 0; row < thumbnails_->count(); ++row) {
        QFile::remove(thumbnails_->item(row)->data(kPathRole).toString());
    }
    thumbnails_->clear();
    view_->clear();
}

void PlotsPanel::saveCurrent() {
    const QString source = currentPath();
    if (source.isEmpty()) {
        return;
    }
    const QString target = QFileDialog::getSaveFileName(this, tr("Save Plot"), QStringLiteral("plot.png"), tr("PNG images (*.png)"));
    if (!target.isEmpty()) {
        QFile::remove(target);
        QFile::copy(source, target);
    }
}

void PlotsPanel::copyCurrent() {
    const QString source = currentPath();
    if (!source.isEmpty()) {
        QGuiApplication::clipboard()->setImage(QImage(source));
    }
}

}  // namespace je
