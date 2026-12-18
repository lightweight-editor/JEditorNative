#include "ui/LearnPanel.h"

#include "core/Settings.h"
#include "ui/SettingsDialog.h"
#include "ui/UiMetrics.h"

#include <QAction>
#include <QDir>
#include <QFileInfo>
#include <QFutureWatcher>
#include <QHBoxLayout>
#include <QKeySequence>
#include <QLabel>
#include <QListWidget>
#include <QPushButton>
#include <QSaveFile>
#include <QSignalBlocker>
#include <QVBoxLayout>
#include <QtConcurrentRun>

namespace je {

namespace {

constexpr char kCompletedKey[] = "learn/completed";
constexpr int kLessonListWidth = 200;

QList<QKeySequence> defaultKeys(const QAction* action) {
    const QVariant defaults = action->property(kDefaultShortcutsProperty);
    return defaults.isValid() ? defaults.value<QList<QKeySequence>>() : action->shortcuts();
}

QString writePractice(const QString& path, const QByteArray& text) {
    QSaveFile file(path);
    const bool written = QDir().mkpath(QFileInfo(path).absolutePath()) && file.open(QIODevice::WriteOnly)
                         && file.write(text) == text.size() && file.commit();
    return written ? path : QString();
}

}  // namespace

LearnPanel::LearnPanel(QWidget* parent)
    : QWidget(parent), lessons_(new QListWidget(this)), steps_(new QListWidget(this)), summary_(new QLabel(this)),
      catalog_(builtInLessons()), completed_(knownLessonIds(openSettings()->value(kCompletedKey).toStringList())) {
    auto* open = new QPushButton(tr("Open Practice File"), this);
    auto* restart = new QPushButton(tr("Restart Lesson"), this);
    auto* bar = new QHBoxLayout;
    bar->addWidget(summary_, 1);
    bar->addWidget(restart);
    bar->addWidget(open);
    auto* right = new QVBoxLayout;
    right->addLayout(bar);
    right->addWidget(steps_, 1);
    auto* layout = new QHBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);
    lessons_->setMaximumWidth(scaled(kLessonListWidth));
    layout->addWidget(lessons_);
    layout->addLayout(right, 1);
    steps_->setSelectionMode(QAbstractItemView::NoSelection);
    steps_->setWordWrap(true);
    summary_->setWordWrap(true);
    refreshLessons();
    connect(lessons_, &QListWidget::currentRowChanged, this, &LearnPanel::selectLesson);
    connect(open, &QPushButton::clicked, this, &LearnPanel::openPractice);
    connect(restart, &QPushButton::clicked, this, [this] { selectLesson(lesson_); });
    lessons_->setCurrentRow(0);
}

void LearnPanel::refreshLessons() {
    const int row = lessons_->currentRow();
    lessons_->clear();
    for (const auto& lesson : std::as_const(catalog_)) {
        const bool done = completed_.contains(QLatin1String(lesson.id));
        lessons_->addItem((done ? QStringLiteral("✓ ") : QStringLiteral("    ")) + tr(lesson.title));
    }
    if (row >= 0) {
        const QSignalBlocker blocker(lessons_);
        lessons_->setCurrentRow(row);
    }
}

void LearnPanel::watch(const QList<QAction*>& actions) {
    for (QAction* action : actions) {
        if (!actions_.contains(action)) {
            actions_.append(action);
            connect(action, &QAction::triggered, this, [this, action] { observe(action); });
        }
    }
    showSteps();
}

void LearnPanel::selectLesson(int row) {
    if (row < 0 || row >= catalog_.size()) {
        return;
    }
    lesson_ = row;
    step_ = 0;
    showSteps();
}

// 目前的鍵：找預設快捷鍵相同的動作，顯示使用者現在的設定 / The current keys: the user's binding for the action with this default.
QString LearnPanel::currentKeys(const char* portable) const {
    const QKeySequence wanted(QString::fromLatin1(portable), QKeySequence::PortableText);
    for (const auto& action : actions_) {
        if (action && defaultKeys(action).contains(wanted) && !action->shortcuts().isEmpty()) {
            return action->shortcuts().first().toString(QKeySequence::NativeText);
        }
    }
    return wanted.toString(QKeySequence::NativeText);
}

void LearnPanel::showSteps() {
    const Lesson& lesson = catalog_.at(lesson_);
    steps_->clear();
    for (int i = 0; i < lesson.steps.size(); ++i) {
        const auto& step = lesson.steps.at(i);
        const QString mark = i < step_ ? QStringLiteral("✓") : i == step_ ? QStringLiteral("▶") : QStringLiteral("·");
        auto* item = new QListWidgetItem(QStringLiteral("%1  %2  (%3)").arg(mark, tr(step.text), currentKeys(step.shortcut)), steps_);
        item->setForeground(palette().color(i < step_ ? QPalette::PlaceholderText : QPalette::Text));
    }
    summary_->setText(step_ >= lesson.steps.size()
                          ? tr("Lesson complete. Choose another lesson or restart this one.")
                          : tr("Step %1 of %2. Open the practice file, then perform the step.").arg(step_ + 1).arg(lesson.steps.size()));
}

void LearnPanel::observe(const QAction* action) {
    const Lesson& lesson = catalog_.at(lesson_);
    if (step_ >= lesson.steps.size()) {
        return;
    }
    const QKeySequence wanted(QString::fromLatin1(lesson.steps.at(step_).shortcut), QKeySequence::PortableText);
    if (!defaultKeys(action).contains(wanted)) {
        return;
    }
    ++step_;
    if (step_ == lesson.steps.size() && !completed_.contains(QLatin1String(lesson.id))) {
        completed_.append(QLatin1String(lesson.id));
        openSettings()->setValue(kCompletedKey, completed_);
        refreshLessons();
        emit message(tr("Lesson \"%1\" complete").arg(tr(lesson.title)));
    }
    showSteps();
}

// 練習檔放在設定資料夾，寫入在工作執行緒 / The practice file lives in the settings folder and is written on a worker.
void LearnPanel::openPractice() {
    const Lesson& lesson = catalog_.at(lesson_);
    const QString path = QDir(configDirectory()).filePath(QStringLiteral("learn/%1.py").arg(QLatin1String(lesson.id)));
    auto* watcher = new QFutureWatcher<QString>(this);
    connect(watcher, &QFutureWatcherBase::finished, this, [this, watcher] {
        watcher->deleteLater();
        const QString written = watcher->result();
        if (written.isEmpty()) {
            emit message(tr("The practice file could not be written."));
        } else {
            emit practiceReady(written);
        }
    });
    watcher->setFuture(QtConcurrent::run(writePractice, path, QByteArray(lesson.sample)));
}

}  // namespace je
