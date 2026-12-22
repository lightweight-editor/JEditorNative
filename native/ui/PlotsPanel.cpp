#include "ui/PlotsPanel.h"
#include "core/BackgroundTasks.h"
#include "ui/IconButton.h"
#include "ui/PlotImages.h"
#include "ui/UiMetrics.h"

#include <QClipboard>
#include <QDir>
#include <QFile>
#include <QFileDialog>
#include <QFileSystemWatcher>
#include <QFutureWatcher>
#include <QGuiApplication>
#include <QTimer>
#include <QtConcurrentRun>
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

constexpr int kScanDelayMs = 30;
constexpr int kPreviewDelayMs = 60;
constexpr int kMaxThumbnail = 192;
constexpr int kThumbnailSize = 96;
constexpr int kThumbnailColumnWidth = 130;
constexpr int kBarMarginX = 4;
constexpr int kBarMarginY = 2;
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

QToolButton* toolButton(QWidget* parent, IconId id, const QString& text, const QString& tip) {
    auto* button = new QToolButton(parent);
    button->setText(text);
    button->setToolTip(tip);
    return showIconOnly(button, id);
}

}  // namespace

// 同時啟動的執行設定共用目錄。只有工作執行緒會建立、鎖定或回收目錄。
// Concurrent runs share one folder. Only workers create, lock and retire the directory.
class PlotDirectory final {
public:
    bool owns(const QString& path) {
        QMutexLocker guard(&lock_);
        return folder_ && folder_->filePath(QStringLiteral("plots")) == path;
    }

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
      scanDelay_(new QTimer(this)), previewDelay_(new QTimer(this)),
      thumbnails_(new QListWidget(this)), scroll_(new QScrollArea(this)), view_(new QLabel(this)) {
    scanDelay_->setSingleShot(true);
    previewDelay_->setSingleShot(true);
    connect(scanDelay_, &QTimer::timeout, this, &PlotsPanel::scanForPlots);
    connect(previewDelay_, &QTimer::timeout, this, &PlotsPanel::loadPreview);
    auto* bar = new QHBoxLayout;
    bar->setContentsMargins(scaled(kBarMarginX), scaled(kBarMarginY), scaled(kBarMarginX), scaled(kBarMarginY));
    QToolButton* close = toolButton(this, IconId::Close, tr("Close Plot"), tr("Close the selected plot"));
    QToolButton* closeAll = toolButton(this, IconId::Trash, tr("Close All"), tr("Close every plot"));
    QToolButton* save = toolButton(this, IconId::Save, tr("Save…"), tr("Save the plot as an image"));
    QToolButton* copy = toolButton(this, IconId::Copy, tr("Copy"), tr("Copy the plot to the clipboard"));
    for (QToolButton* button : {close, closeAll, save, copy}) {
        bar->addWidget(button);
    }
    bar->addStretch(1);
    view_->setAlignment(Qt::AlignCenter);
    view_->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Ignored);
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

PlotsPanel::~PlotsPanel() {
    for (auto& task : {scanning_, preview_}) {
        if (task) {
            task->store(true);
        }
    }
}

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
    connect(watcher_, &QFileSystemWatcher::directoryChanged, this, &PlotsPanel::scheduleScan);
}

void PlotsPanel::scheduleScan() {
    if (scanning_) {
        pendingScan_ = true;
    } else if (!scanDelay_->isActive()) {
        scanDelay_->start(kScanDelayMs);
    }
}

void PlotsPanel::scanForPlots() {
    auto* watcher = new QFutureWatcher<PlotBatch>(this);
    const auto token = std::make_shared<std::atomic_bool>(false);
    scanning_ = token;
    BackgroundTasks::instance().watch(watcher, tr("Reading plots…"), [token] { token->store(true); });
    connect(watcher, &QFutureWatcherBase::finished, this, [this, watcher, token] {
        watcher->deleteLater();
        scanning_.reset();
        if (!token->load()) {
            applyPlots(watcher->future().takeResult());
        }
        if (std::exchange(pendingScan_, false)) {
            scheduleScan();
        }
    });
    QSet<QString> known;
    for (int i = 0; i < thumbnails_->count(); ++i) {
        known.insert(thumbnails_->item(i)->data(kPathRole).toString());
    }
    const int size = std::min(kMaxThumbnail, scaled(kThumbnailSize));
    watcher->setFuture(QtConcurrent::run(plotWorkers(), [path = plotsPath_, known, size, token, keep = directory_] {
        return keep->owns(path) ? readPlots(path, known, size, kMaxPlots, *token) : PlotBatch{};
    }));
}

void PlotsPanel::applyPlots(const PlotBatch& batch) {
    const auto previous = currentPath();
    QSignalBlocker blocker(thumbnails_);
    for (int row = thumbnails_->count() - 1; row >= 0; --row) {
        if (!batch.retained.contains(thumbnails_->item(row)->data(kPathRole).toString())) {
            delete thumbnails_->takeItem(row);
        }
    }
    for (auto it = batch.thumbnails.cbegin(); it != batch.thumbnails.cend(); ++it) {
        auto* item = new QListWidgetItem(QIcon(QPixmap::fromImage(it.value())), QString(), thumbnails_);
        item->setData(kPathRole, it.key());
        item->setToolTip(QFileInfo(it.key()).fileName());
        item->setData(Qt::AccessibleTextRole, item->toolTip());
    }
    if (!batch.thumbnails.isEmpty()) {
        thumbnails_->setCurrentRow(thumbnails_->count() - 1);
    }
    blocker.unblock();
    if (!batch.thumbnails.isEmpty()) {
        emit plotAdded();
    }
    if (previous != currentPath()) {
        showPlot(thumbnails_->currentRow());
    }
    if (batch.invalid) {
        emit message(tr("Skipped %n invalid or oversized plot(s).", nullptr, batch.invalid));
    }
}

void PlotsPanel::resizeEvent(QResizeEvent* event) {
    QWidget::resizeEvent(event);
    if (!currentPath().isEmpty()) {
        previewDelay_->start(kPreviewDelayMs);
    }
}

void PlotsPanel::showPlot(int row) {
    if (preview_) {
        preview_->store(true);
    }
    previewDelay_->stop();
    view_->clear();
    if (row >= 0) {
        previewDelay_->start(kPreviewDelayMs);
    }
}

void PlotsPanel::loadPreview() {
    const auto path = currentPath();
    if (path.isEmpty()) {
        return;
    }
    if (preview_) {
        preview_->store(true);
    }
    auto* watcher = new QFutureWatcher<QImage>(this);
    const auto token = std::make_shared<std::atomic_bool>(false);
    preview_ = token;
    connect(watcher, &QFutureWatcherBase::finished, this, [this, path, watcher, token] {
        watcher->deleteLater();
        if (!token->load() && path == currentPath()) {
            view_->setPixmap(QPixmap::fromImage(watcher->future().takeResult()));
        }
    });
    const auto size = scroll_->viewport()->size().expandedTo({1, 1});
    watcher->setFuture(QtConcurrent::run(plotWorkers(), [keep = directory_, path, size, token] {
        return token->load() ? QImage() : readPlot(path, size);
    }));
}

QString PlotsPanel::currentPath() const {
    const QListWidgetItem* item = thumbnails_->currentItem();
    return item != nullptr ? item->data(kPathRole).toString() : QString();
}

void PlotsPanel::removePlots(const QStringList& paths) {
    if (scanning_) {
        scanning_->store(true);
        pendingScan_ = true;
    }
    plotWorkers()->start([paths, keep = directory_] {
        for (const auto& path : paths) {
            removePlot(path);
        }
    });
}

void PlotsPanel::closeCurrent() {
    const int row = thumbnails_->currentRow();
    if (row >= 0) {
        removePlots({currentPath()});
        delete thumbnails_->takeItem(row);
        showPlot(thumbnails_->currentRow());
    }
}

void PlotsPanel::closeAll() {
    QStringList paths;
    for (int row = 0; row < thumbnails_->count(); ++row) {
        paths.append(thumbnails_->item(row)->data(kPathRole).toString());
    }
    removePlots(paths);
    thumbnails_->clear();
    showPlot(-1);
}

void PlotsPanel::saveCurrent() {
    const QString source = currentPath();
    if (source.isEmpty()) {
        return;
    }
    auto* dialog = new QFileDialog(this, tr("Save Plot"), QStringLiteral("plot.png"), tr("PNG images (*.png)"));
    dialog->setAttribute(Qt::WA_DeleteOnClose);
    dialog->setAcceptMode(QFileDialog::AcceptSave);
    dialog->setDefaultSuffix(QStringLiteral("png"));
    connect(dialog, &QFileDialog::fileSelected, this, [this, source](const QString& target) {
        auto* watcher = new QFutureWatcher<QString>(this);
        const auto token = std::make_shared<std::atomic_bool>(false);
        connect(watcher, &QObject::destroyed, [token] { token->store(true); });
        BackgroundTasks::instance().watch(watcher, tr("Saving plot…"), [token] { token->store(true); });
        connect(watcher, &QFutureWatcherBase::finished, this, [this, watcher] {
            watcher->deleteLater();
            const auto error = watcher->future().takeResult();
            if (!error.isEmpty()) {
                emit message(error);
            }
        });
        watcher->setFuture(QtConcurrent::run(plotWorkers(), [source, target, keep = directory_, token] {
            return savePlot(source, target, *token);
        }));
    });
    dialog->open();
}

void PlotsPanel::copyCurrent() {
    const auto path = currentPath();
    if (path.isEmpty()) {
        return;
    }
    auto* watcher = new QFutureWatcher<QImage>(this);
    connect(watcher, &QFutureWatcherBase::finished, this, [this, watcher, path] {
        watcher->deleteLater();
        auto image = watcher->future().takeResult();
        if (!image.isNull() && currentPath() == path) {
            QGuiApplication::clipboard()->setImage(image);
        }
    });
    watcher->setFuture(QtConcurrent::run(plotWorkers(), [path, keep = directory_] { return readPlot(path); }));
}

}  // namespace je
