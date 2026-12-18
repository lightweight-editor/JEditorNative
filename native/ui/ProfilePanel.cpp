#include "ui/ProfilePanel.h"

#include "ui/ChartView.h"
#include "ui/ConsoleOutput.h"
#include "ui/ProfileResults.h"
#include "ui/UiMetrics.h"

#include <QFileInfo>
#include <QHeaderView>
#include <QLabel>
#include <QLineEdit>
#include <QStackedWidget>
#include <QTableWidget>
#include <QTabWidget>
#include <QToolButton>
#include <QVBoxLayout>

#include <utility>

namespace je {

namespace {

using Mode = ProfileSession::Mode;
using State = ProfileSession::State;
constexpr int kMaxActive = 2;
constexpr int kMaxHistory = 6;
constexpr int kOutputLines = 1024;
constexpr int kLeadMargin = 6;
constexpr int kTrailMargin = 4;
constexpr int kRowMargin = 2;

QString seconds(double value) {
    constexpr int kPrecision = 6;
    return QString::number(value, 'g', kPrecision);
}

QString summary(const ProfileSession& session) {
    if (session.mode() == Mode::Benchmark) {
        const auto stats = benchmarkStats(session.samples());
        return ProfilePanel::tr("Median %1 s   Mean %2 s   Min %3 s   Max %4 s")
            .arg(seconds(stats.median), seconds(stats.mean), seconds(stats.minimum), seconds(stats.maximum));
    }
    const auto& report = session.report();
    // 取樣式分析器只有樣本數，不能稱為呼叫次數 / A sampling profiler reports samples, not calls.
    const auto counts = report.counted ? ProfilePanel::tr("%1 calls   %2 s   %3 functions")
                                       : ProfilePanel::tr("%1 samples   %2 s   %3 functions");
    QString text = profilerLabel(report.profiler) + QStringLiteral("   \u2022   ")
              + counts.arg(QString::number(report.calls), seconds(report.elapsedSeconds),
                           QString::number(report.functions.size()));
    if (report.truncated) {
        text += ProfilePanel::tr("   •   Call graph truncated");
    }
    return text;
}

QWidget* benchmarkView(const QList<double>& samples, QWidget* parent) {
    auto* page = new QWidget(parent);
    auto* layout = new QHBoxLayout(page);
    layout->setContentsMargins(0, 0, 0, 0);
    auto* table = new QTableWidget(static_cast<int>(samples.size()), 2, page);
    ChartSeries series;
    series.xName = ProfilePanel::tr("Run number");
    series.yName = ProfilePanel::tr("Seconds");
    series.total = static_cast<int>(samples.size());
    table->setHorizontalHeaderLabels({series.xName, series.yName});
    table->verticalHeader()->hide();
    table->horizontalHeader()->setSectionResizeMode(QHeaderView::Stretch);
    table->setSelectionBehavior(QAbstractItemView::SelectRows);
    table->setEditTriggers(QAbstractItemView::NoEditTriggers);
    table->setAlternatingRowColors(true);
    for (int i = 0; i < samples.size(); ++i) {
        series.points.append({static_cast<double>(i + 1), samples[i], {}, i + 1});
        table->setItem(i, 0, new QTableWidgetItem(QString::number(i + 1)));
        table->setItem(i, 1, new QTableWidgetItem(seconds(samples[i])));
    }
    auto* chart = new ChartView(page);
    chart->setSeries(std::move(series));
    QObject::connect(chart, &ChartView::pointActivated, table, [table](int row) { table->selectRow(row - 1); });
    layout->addWidget(chart, 3);
    layout->addWidget(table, 1);
    return page;
}

class ProfilePage final : public QWidget {
public:
    ProfilePage(Mode mode, int iterations, ProfilePanel* panel)
        : QWidget(panel), panel_(panel), session_(new ProfileSession(mode, iterations, this)), status_(new QLabel(this)),
          stop_(new QToolButton(this)), console_(new QToolButton(this)), body_(new QStackedWidget(this)),
          output_(new ConsoleOutput(body_)), input_(new QLineEdit(this)) {
        auto* column = new QVBoxLayout(this);
        column->setContentsMargins(0, 0, 0, 0);
        column->setSpacing(0);
        auto* tools = new QHBoxLayout;
        tools->setContentsMargins(scaled(kLeadMargin), scaled(kRowMargin), scaled(kTrailMargin), scaled(kRowMargin));
        status_->setTextFormat(Qt::PlainText);
        status_->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
        stop_->setText(ProfilePanel::tr("Stop"));
        console_->setText(ProfilePanel::tr("Console"));
        console_->setCheckable(true);
        console_->setChecked(true);
        console_->setEnabled(false);
        tools->addWidget(status_, 1);
        tools->addWidget(stop_);
        tools->addWidget(console_);
        column->addLayout(tools);
        body_->addWidget(output_);
        column->addWidget(body_, 1);
        output_->setMaximumBlockCount(kOutputLines);
        input_->setPlaceholderText(ProfilePanel::tr("Input for the program (Enter sends a line)"));
        column->addWidget(input_);
        connect(stop_, &QToolButton::clicked, session_, &ProfileSession::cancel);
        connect(session_, &ProfileSession::changed, this, [this] { updateState(); });
        connect(session_, &ProfileSession::received, output_, &ConsoleOutput::appendBatch);
        connect(input_, &QLineEdit::returnPressed, this, [this] {
            session_->sendInput(input_->text());
            input_->clear();
        });
        connect(console_, &QToolButton::toggled, this, [this](bool show) { body_->setCurrentIndex(show ? 0 : 1); });
    }

    ProfileSession* session() const { return session_; }

private:
    void updateState() {
        stop_->setVisible(session_->active());
        input_->setVisible(session_->state() == State::Running);
        switch (session_->state()) {
        case State::Idle: return;
        case State::Preparing: status_->setText(ProfilePanel::tr("Preparing profiler…")); break;
        case State::Running:
            if (session_->mode() == Mode::Profile) {
                status_->setText(ProfilePanel::tr("Profiling with %1…").arg(profilerLabel(session_->profiler())));
            } else {
                const auto completed = session_->samples().size();
                status_->setText(ProfilePanel::tr("Benchmark run %1 of %2").arg(completed + 1).arg(session_->iterations()));
                output_->appendText(u'\n' + status_->text() + u'\n');
            }
            break;
        case State::Reading: status_->setText(ProfilePanel::tr("Reading profile…")); break;
        case State::Failed:
            status_->setText(session_->error());
            output_->appendText(u'\n' + session_->error(), true);
            break;
        case State::Cancelled: status_->setText(ProfilePanel::tr("Cancelled")); break;
        case State::Finished:
            status_->setText(summary(*session_));
            if (session_->mode() == Mode::Profile) {
                auto* results = new ProfileResults(session_->report(), body_);
                connect(results, &ProfileResults::sourceRequested, panel_, &ProfilePanel::sourceRequested);
                body_->addWidget(results);
            } else {
                body_->addWidget(benchmarkView(session_->samples(), body_));
                auto* note = new QLabel(ProfilePanel::tr("Each sample includes interpreter startup through process exit."), this);
                note->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
                note->setContentsMargins(scaled(kLeadMargin), scaled(kRowMargin), scaled(kLeadMargin), scaled(kRowMargin));
                note->setToolTip(note->text());
                layout()->addWidget(note);
            }
            console_->setEnabled(true);
            console_->setChecked(false);
            break;
        }
        status_->setToolTip(status_->text().toHtmlEscaped());
    }

    ProfilePanel* panel_;
    ProfileSession* session_;
    QLabel* status_;
    QToolButton* stop_;
    QToolButton* console_;
    QStackedWidget* body_;
    ConsoleOutput* output_;
    QLineEdit* input_;
};

}  // namespace

ProfilePanel::ProfilePanel(QWidget* parent) : QWidget(parent), tabs_(new QTabWidget(this)) {
    auto* stack = new QStackedWidget(this);
    auto* prompt = new QLabel(tr("Choose Profile or Benchmark from the Run menu."), stack);
    prompt->setAlignment(Qt::AlignCenter);
    prompt->setWordWrap(true);
    stack->addWidget(prompt);
    stack->addWidget(tabs_);
    tabs_->setTabsClosable(true);
    tabs_->setDocumentMode(true);
    tabs_->setUsesScrollButtons(true);
    auto* layout = new QVBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->addWidget(stack);
    connect(tabs_, &QTabWidget::tabCloseRequested, this, &ProfilePanel::closePage);
    connect(tabs_, &QTabWidget::currentChanged, stack, [stack](int index) { stack->setCurrentIndex(index < 0 ? 0 : 1); });
}

QString ProfilePanel::capacityError() const {
    if (tabs_->count() >= kMaxHistory) {
        return tr("Close a result tab before starting another measurement.");
    }
    int active = 0;
    for (int i = 0; i < tabs_->count(); ++i) {
        if (static_cast<ProfilePage*>(tabs_->widget(i))->session()->active()) {
            ++active;
        }
    }
    return active >= kMaxActive ? tr("Two measurements are running. Stop one to start another.") : QString();
}

ProfileSession* ProfilePanel::run(const RunConfig& config, RunCommand command, const QString& root, Mode mode, int iterations,
                                  ProfilerKind profiler) {
    if (!capacityError().isEmpty()) {
        return nullptr;
    }
    auto* page = new ProfilePage(mode, iterations, this);
    page->session()->setProfiler(profiler);
    const auto name = config.name.isEmpty() ? QFileInfo(config.target).fileName() : config.name;
    tabs_->addTab(page, (mode == Mode::Profile ? tr("Profile %1") : tr("Benchmark %1")).arg(name));
    tabs_->setCurrentWidget(page);
    page->session()->start(config, std::move(command), root);
    return page->session();
}

void ProfilePanel::closePage(int index) {
    if (auto* page = static_cast<ProfilePage*>(tabs_->widget(index))) {
        page->session()->cancel();
        tabs_->removeTab(index);
        delete page;
    }
}

void ProfilePanel::clear() {
    while (tabs_->count() > 0) {
        closePage(tabs_->count() - 1);
    }
}

}  // namespace je
