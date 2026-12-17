#include "ui/ToolExport.h"

#include "core/BackgroundTasks.h"

#include <QAbstractItemView>
#include <QApplicationStatic>
#include <QElapsedTimer>
#include <QPlainTextEdit>
#include <QPointer>
#include <QSaveFile>
#include <QTextCursor>
#include <QThread>

#include <atomic>
#include <memory>
#include <utility>

namespace je {
namespace {

constexpr int kSliceMs = 3;
constexpr int kCellsPerSlice = 512;
constexpr int kCharactersPerSlice = 32 * 1024;
constexpr int kMaxCell = 1024 * 1024;
constexpr int kMaxDepth = 256;

class ExportThread final : public QThread {
public:
    ExportThread() {
        setObjectName(QStringLiteral("Tool export"));
        start();
    }
    ~ExportThread() override {
        quit();
        wait();
    }
};

Q_APPLICATION_STATIC(ExportThread, exportThread)

class ExportWriter final : public QObject {
    Q_OBJECT

public:
    explicit ExportWriter(std::shared_ptr<std::atomic_bool> cancelled) : cancelled_(std::move(cancelled)) {}

    void open(const QString& path) {
        file_ = std::make_unique<QSaveFile>(path);
        if (cancelled_->load() || !file_->open(QIODevice::WriteOnly)) {
            finish(false);
            return;
        }
        emit ready();
    }

    void write(const QString& chunk, bool last) {
        const auto bytes = chunk.toUtf8();
        if (cancelled_->load() || file_->write(bytes) != bytes.size()) {
            finish(false);
        } else if (last) {
            finish(!cancelled_->load() && file_->commit());
        } else {
            emit ready();
        }
    }

signals:
    void ready();
    void completed(bool success, const QString& error);

private:
    void finish(bool success) {
        const auto error = success ? QString() : file_->errorString();
        file_.reset();
        emit completed(success, error);
    }

    std::shared_ptr<std::atomic_bool> cancelled_;
    std::unique_ptr<QSaveFile> file_;
};

class ExportJob final : public QObject {
public:
    ExportJob(QWidget* source, const QString& path, QObject* owner, std::function<void(const QString&)> done)
        : QObject(owner), finished_(std::move(done)) {
        if (auto* plain = qobject_cast<QPlainTextEdit*>(source)) {
            plain_ = plain;
            document_ = plain->document();
            total_ = document_->characterCount() - 1;
            connect(document_, &QTextDocument::contentsChanged, this, &ExportJob::changed);
        } else if (auto* list = qobject_cast<QAbstractItemView*>(source); list && list->model()) {
            view_ = list;
            model_ = view_->model();
            stack_.append(Frame{view_->rootIndex()});
            watchModel();
        }
        if (source) {
            connect(source, &QObject::destroyed, this, &ExportJob::changed);
        }
        task_ = BackgroundTasks::instance().start(this, tr("Exporting tool window…"), [this] {
            stop(tr("Export cancelled."));
        });
        writer_ = new ExportWriter(cancelled_);
        auto* io = exportThread();
        writer_->moveToThread(io);
        connect(io, &QThread::finished, writer_, &QObject::deleteLater);
        connect(this, &QObject::destroyed, writer_, &QObject::deleteLater);
        connect(writer_, &ExportWriter::ready, this, &ExportJob::next);
        connect(writer_, &ExportWriter::completed, this, &ExportJob::finish);
        QMetaObject::invokeMethod(writer_, [writer = writer_, path] { writer->open(path); }, Qt::QueuedConnection);
    }

    ~ExportJob() override { cancelled_->store(true); }

private:
    struct Frame {
        QModelIndex parent;
        int row = 0;
        int column = 0;
    };

    void watchModel() {
        for (auto signal : {&QAbstractItemModel::rowsAboutToBeInserted, &QAbstractItemModel::rowsAboutToBeRemoved,
                            &QAbstractItemModel::columnsAboutToBeInserted, &QAbstractItemModel::columnsAboutToBeRemoved}) {
            connect(model_, signal, this, &ExportJob::changed);
        }
        connect(model_, &QAbstractItemModel::modelAboutToBeReset, this, &ExportJob::changed);
        connect(model_, &QAbstractItemModel::layoutAboutToBeChanged, this, &ExportJob::changed);
        connect(model_, &QAbstractItemModel::rowsAboutToBeMoved, this, &ExportJob::changed);
        connect(model_, &QAbstractItemModel::columnsAboutToBeMoved, this, &ExportJob::changed);
        connect(model_, &QAbstractItemModel::dataChanged, this, &ExportJob::changed);
        connect(model_, &QObject::destroyed, this, &ExportJob::changed);
    }

    void stop(const QString& error) {
        if (!cancelled_->exchange(true)) {
            error_ = error;
        }
    }

    void changed() {
        if (!snapshotComplete_) {
            stop(tr("The source changed during export. Please try again."));
        }
    }

    QString textChunk() {
        int end = position_ + std::min(total_ - position_, kCharactersPerSlice);
        if (end < total_ && document_->characterAt(end).isLowSurrogate()) {
            --end;
        }
        QTextCursor cursor(document_);
        cursor.setPosition(position_);
        cursor.setPosition(end, QTextCursor::KeepAnchor);
        position_ = end;
        auto text = cursor.selectedText();
        text.replace(QChar::ParagraphSeparator, u'\n').replace(QChar::LineSeparator, u'\n');
        return text;
    }

    void appendCell(QString& chunk) {
        auto& item = stack_.last();
        if (item.row >= model_->rowCount(item.parent)) {
            stack_.removeLast();
            return;
        }
        auto index = model_->index(item.row, item.column, item.parent);
        const auto value = index.data().toString();
        if (value.size() > kMaxCell || stack_.size() > kMaxDepth) {
            stop(tr("A cell or the tree depth exceeds the export limit."));
            return;
        }
        chunk += item.column == 0 ? QString((stack_.size() - 1) * 2, u' ') : QStringLiteral("\t");
        chunk += value;
        if (++item.column < model_->columnCount(item.parent)) {
            return;
        }
        chunk += u'\n';
        index = index.siblingAtColumn(0);
        item.column = 0;
        ++item.row;
        if (index.isValid() && model_->rowCount(index) > 0) {
            stack_.append(Frame{index});
        }
    }

    QString rowsChunk() {
        QElapsedTimer elapsed;
        elapsed.start();
        total_ = model_->rowCount(stack_.first().parent);
        QString chunk;
        for (int i = 0; i < kCellsPerSlice && !stack_.isEmpty() && !cancelled_->load(); ++i) {
            appendCell(chunk);
            if (chunk.size() >= kCharactersPerSlice || elapsed.elapsed() >= kSliceMs) {
                break;
            }
        }
        position_ = stack_.isEmpty() ? total_ : stack_.first().row;
        return chunk;
    }

    void next() {
        // 一次只允許一個區塊在傳輸，磁碟比畫面慢時也不會累積整份匯出內容。
        // One chunk in flight bounds memory even when the disk is slower than the model.
        QString text;
        if (!cancelled_->load()) {
            if (plain_ && document_ && plain_->document() == document_) {
                text = textChunk();
                snapshotComplete_ = position_ >= total_;
            } else if (view_ && model_ && view_->model() == model_ && view_->rootIndex() == stack_.first().parent) {
                text = rowsChunk();
                snapshotComplete_ = stack_.isEmpty();
            } else {
                changed();
            }
            if (!total_) {
                stop(tr("There is nothing to export."));
            }
        }
        BackgroundTasks::instance().update(task_, position_, total_);
        QMetaObject::invokeMethod(writer_, [writer = writer_, text = std::move(text), last = snapshotComplete_] {
            writer->write(text, last);
        }, Qt::QueuedConnection);
    }

    void finish(bool success, const QString& error) {
        BackgroundTasks::instance().finish(task_);
        deleteLater();
        finished_(success ? QString() : error_.isEmpty() ? error : error_);
    }

    std::function<void(const QString&)> finished_;
    std::shared_ptr<std::atomic_bool> cancelled_ = std::make_shared<std::atomic_bool>(false);
    BackgroundTasks::Id task_ = 0;
    ExportWriter* writer_ = nullptr;
    QPointer<QAbstractItemView> view_;
    QPointer<QAbstractItemModel> model_;
    QPointer<QPlainTextEdit> plain_;
    QPointer<QTextDocument> document_;
    QList<Frame> stack_;
    int position_ = 0;
    int total_ = 0;
    bool snapshotComplete_ = false;
    QString error_;
};

}  // namespace

void exportToolText(QWidget* source, const QString& destination, QObject* owner,
                    std::function<void(const QString&)> finished) {
    new ExportJob(source, destination, owner, std::move(finished));
}

}  // namespace je

#include "ToolExport.moc"
