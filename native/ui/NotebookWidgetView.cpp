#include "ui/NotebookWidgetView.h"

#include <QAbstractButton>
#include <QCheckBox>
#include <QComboBox>
#include <QDoubleSpinBox>
#include <QHBoxLayout>
#include <QJsonArray>
#include <QLabel>
#include <QLineEdit>
#include <QPlainTextEdit>
#include <QProgressBar>
#include <QPushButton>
#include <QSignalBlocker>
#include <QSlider>
#include <QSpinBox>
#include <QTextDocumentFragment>
#include <QVBoxLayout>

#include <algorithm>
#include <cmath>

namespace je {

namespace {

constexpr int kMaxDepth = 16;
constexpr int kMaxSliderSteps = 100000;
constexpr int kOutputLines = 12;

const WidgetModel& emptyModel() {
    static const WidgetModel empty;
    return empty;
}

double number(const WidgetModel& model, const char* key, double fallback) {
    return model.state.value(QLatin1String(key)).toDouble(fallback);
}

// 核心送來的數值可能超出範圍或不是數字；轉成整數前先夾住，否則轉型是未定義行為。
// Values from the kernel may be out of range or not numbers; clamp before converting, or the cast
// is undefined behaviour.
int clampedSteps(double steps) {
    if (!std::isfinite(steps)) {
        return 0;
    }
    return static_cast<int>(std::clamp(std::round(steps), 0.0, static_cast<double>(kMaxSliderSteps)));
}

bool isFloat(const WidgetModel& model) {
    return model.name.startsWith(QLatin1String("Float")) || model.name.startsWith(QLatin1String("BoundedFloat"));
}

// HTML 元件只顯示文字：不載入圖片或連結 / HTML widgets show text only: no images or links are loaded.
QString plainHtml(const QString& html) {
    return QTextDocumentFragment::fromHtml(html).toPlainText();
}

QString outputText(const WidgetModel& model) {
    QStringList parts;
    for (const QJsonValue& value : model.state.value("outputs").toArray()) {
        const QJsonObject output = value.toObject();
        const QJsonValue text = output.contains("text") ? output.value("text") : output.value("data").toObject().value("text/plain");
        parts.append(text.isArray() ? text.toVariant().toStringList().join(QString()) : text.toString());
    }
    return parts.join(QString());
}

}  // namespace

NotebookWidgetView::NotebookWidgetView(WidgetStore& store, Sender send, QWidget* parent)
    : QScrollArea(parent), store_(store), send_(std::move(send)) {
    setWidgetResizable(true);
    setAccessibleName(tr("Interactive widgets"));
    setVisible(false);
}

void NotebookWidgetView::showModels(const QStringList& modelIds) {
    roots_ = modelIds;
    rebuild();
}

void NotebookWidgetView::modelChanged(const QString& modelId, WidgetStore::Change change) {
    if (change == WidgetStore::Change::Structure) {
        rebuild();
    } else if (const auto refresh = refresh_.value(modelId)) {
        refresh();
    }
}

void NotebookWidgetView::rebuild() {
    refresh_.clear();
    auto* content = new QWidget;
    auto* layout = new QVBoxLayout(content);
    for (const QString& id : std::as_const(roots_)) {
        if (store_.model(id)) {
            layout->addWidget(build(id, 0));
        }
    }
    layout->addStretch(1);
    setWidget(content);
    setVisible(layout->count() > 1);
}

QWidget* NotebookWidgetView::build(const QString& id, int depth) {
    const WidgetModel* model = store_.model(id);
    if (!model || depth > kMaxDepth) {
        return new QLabel(tr("(missing widget)"));
    }
    if (model->name.endsWith(QLatin1String("BoxModel")) || model->name == QLatin1String("TabModel")
        || model->name == QLatin1String("AccordionModel")) {
        return box(id, *model, depth);
    }
    QWidget* widget = control(id, *model);
    widget->setEnabled(!model->state.value("disabled").toBool());
    return widget;
}

QWidget* NotebookWidgetView::box(const QString& id, const WidgetModel& model, int depth) {
    Q_UNUSED(id)
    auto* widget = new QWidget;
    QBoxLayout* layout = model.name == QLatin1String("HBoxModel") ? static_cast<QBoxLayout*>(new QHBoxLayout(widget))
                                                                  : static_cast<QBoxLayout*>(new QVBoxLayout(widget));
    layout->setContentsMargins(0, 0, 0, 0);
    for (const QString& child : WidgetStore::children(model)) {
        layout->addWidget(build(child, depth + 1));
    }
    return widget;
}

QWidget* NotebookWidgetView::labelled(const WidgetModel& model, QWidget* control) {
    const QString description = model.state.value("description").toString();
    if (description.isEmpty()) {
        return control;
    }
    auto* row = new QWidget;
    auto* layout = new QHBoxLayout(row);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->addWidget(new QLabel(plainHtml(description), row));
    layout->addWidget(control, 1);
    return row;
}

void NotebookWidgetView::change(const QString& id, const QJsonObject& state) {
    store_.setLocal(id, state);
    send_(id, WidgetStore::updateMessage(state));
}

QWidget* NotebookWidgetView::slider(const QString& id, const WidgetModel& model) {
    auto* row = new QWidget;
    auto* layout = new QHBoxLayout(row);
    layout->setContentsMargins(0, 0, 0, 0);
    auto* bar = new QSlider(Qt::Horizontal, row);
    auto* value = new QLabel(row);
    layout->addWidget(bar, 1);
    layout->addWidget(value);
    // 浮點滑桿換成整數格：位置 = (值 - 最小值) / 步長 / A float slider maps to integer steps: (value - min) / step.
    const auto refresh = [this, id, bar, value] {
        const WidgetModel& now = store_.model(id) ? *store_.model(id) : emptyModel();
        const double low = number(now, "min", 0);
        const double step = number(now, "step", 1) > 0 ? number(now, "step", 1) : 1;
        const QSignalBlocker blocker(bar);
        bar->setRange(0, clampedSteps((number(now, "max", 100) - low) / step));
        bar->setValue(clampedSteps((number(now, "value", low) - low) / step));
        value->setText(isFloat(now) ? QString::number(number(now, "value", low)) : QString::number(qRound64(number(now, "value", low))));
    };
    refresh();
    refresh_.insert(id, refresh);
    connect(bar, &QSlider::valueChanged, this, [this, id, value, floating = isFloat(model)](int position) {
        const WidgetModel* now = store_.model(id);
        if (!now) {
            return;
        }
        const double result = number(*now, "min", 0) + position * (number(*now, "step", 1) > 0 ? number(*now, "step", 1) : 1);
        value->setText(QString::number(floating ? result : qRound64(result)));
        change(id, {{"value", floating ? QJsonValue(result) : QJsonValue(qRound64(result))}});
    });
    return labelled(model, row);
}

QWidget* NotebookWidgetView::choice(const QString& id, const WidgetModel& model) {
    auto* box = new QComboBox;
    const auto refresh = [this, id, box] {
        const WidgetModel& now = store_.model(id) ? *store_.model(id) : emptyModel();
        const QSignalBlocker blocker(box);
        box->clear();
        for (const QJsonValue& label : now.state.value("_options_labels").toArray()) {
            box->addItem(label.toString());
        }
        box->setCurrentIndex(now.state.value("index").toInt(-1));
    };
    refresh();
    refresh_.insert(id, refresh);
    connect(box, &QComboBox::currentIndexChanged, this, [this, id](int index) { change(id, {{"index", index}}); });
    return labelled(model, box);
}

QWidget* NotebookWidgetView::control(const QString& id, const WidgetModel& model) {
    const QString& name = model.name;
    const QJsonObject& state = model.state;
    if (name.endsWith(QLatin1String("SliderModel"))) {
        return slider(id, model);
    }
    if (name == QLatin1String("DropdownModel") || name == QLatin1String("RadioButtonsModel") || name == QLatin1String("SelectModel")
        || name == QLatin1String("ToggleButtonsModel")) {
        return choice(id, model);
    }
    if (name.endsWith(QLatin1String("ProgressModel"))) {
        auto* bar = new QProgressBar;
        const auto refresh = [this, id, bar] {
            const WidgetModel& now = store_.model(id) ? *store_.model(id) : emptyModel();
            const double low = number(now, "min", 0);
            const double high = number(now, "max", 100);
            bar->setRange(0, kMaxSliderSteps);
            bar->setValue(high > low ? clampedSteps((number(now, "value", low) - low) / (high - low) * kMaxSliderSteps) : 0);
        };
        refresh();
        refresh_.insert(id, refresh);
        return labelled(model, bar);
    }
    if (name == QLatin1String("CheckboxModel") || name == QLatin1String("ToggleButtonModel")) {
        QAbstractButton* button = name == QLatin1String("CheckboxModel") ? static_cast<QAbstractButton*>(new QCheckBox)
                                                                          : static_cast<QAbstractButton*>(new QPushButton);
        button->setCheckable(true);
        button->setText(plainHtml(state.value("description").toString()));
        const auto refresh = [this, id, button] {
            const QSignalBlocker blocker(button);
            button->setChecked(store_.model(id) && store_.model(id)->state.value("value").toBool());
        };
        refresh();
        refresh_.insert(id, refresh);
        connect(button, &QAbstractButton::toggled, this, [this, id](bool on) { change(id, {{"value", on}}); });
        return button;
    }
    if (name == QLatin1String("ButtonModel")) {
        auto* button = new QPushButton(plainHtml(state.value("description").toString()));
        connect(button, &QPushButton::clicked, this, [this, id] { send_(id, WidgetStore::clickMessage()); });
        return button;
    }
    return textControl(id, model);
}

QWidget* NotebookWidgetView::textControl(const QString& id, const WidgetModel& model) {
    const QString& name = model.name;
    if (name.endsWith(QLatin1String("TextModel")) && (name.contains(QLatin1String("Int")) || name.contains(QLatin1String("Float")))) {
        auto* spin = new QDoubleSpinBox;
        spin->setDecimals(isFloat(model) ? 6 : 0);
        spin->setRange(number(model, "min", -1e15), number(model, "max", 1e15));
        const auto refresh = [this, id, spin] {
            const QSignalBlocker blocker(spin);
            spin->setValue(store_.model(id) ? number(*store_.model(id), "value", 0) : 0);
        };
        refresh();
        refresh_.insert(id, refresh);
        connect(spin, &QDoubleSpinBox::valueChanged, this, [this, id, floating = isFloat(model)](double value) {
            change(id, {{"value", floating ? QJsonValue(value) : QJsonValue(qRound64(value))}});
        });
        return labelled(model, spin);
    }
    if (name == QLatin1String("TextModel") || name == QLatin1String("PasswordModel") || name == QLatin1String("ComboboxModel")) {
        auto* edit = new QLineEdit;
        edit->setEchoMode(name == QLatin1String("PasswordModel") ? QLineEdit::Password : QLineEdit::Normal);
        edit->setPlaceholderText(model.state.value("placeholder").toString());
        const auto refresh = [this, id, edit] {
            const QSignalBlocker blocker(edit);
            edit->setText(store_.model(id) ? store_.model(id)->state.value("value").toString() : QString());
        };
        refresh();
        refresh_.insert(id, refresh);
        connect(edit, &QLineEdit::textEdited, this, [this, id](const QString& text) { change(id, {{"value", text}}); });
        return labelled(model, edit);
    }
    return displayControl(id, model);
}

QWidget* NotebookWidgetView::displayControl(const QString& id, const WidgetModel& model) {
    const QString& name = model.name;
    if (name == QLatin1String("TextareaModel") || name == QLatin1String("OutputModel")) {
        auto* text = new QPlainTextEdit;
        const bool output = name == QLatin1String("OutputModel");
        text->setReadOnly(output);
        text->setMaximumHeight(text->fontMetrics().lineSpacing() * kOutputLines);
        const auto refresh = [this, id, text, output] {
            const WidgetModel& now = store_.model(id) ? *store_.model(id) : emptyModel();
            const QSignalBlocker blocker(text);
            text->setPlainText(output ? outputText(now) : now.state.value("value").toString());
        };
        refresh();
        refresh_.insert(id, refresh);
        if (!output) {
            connect(text, &QPlainTextEdit::textChanged, this, [this, id, text] { change(id, {{"value", text->toPlainText()}}); });
        }
        return labelled(model, text);
    }
    const bool known = name == QLatin1String("LabelModel") || name.startsWith(QLatin1String("HTML"));
    if (!known) {
        return foreignControl(id, model);
    }
    auto* label = new QLabel;
    label->setTextFormat(Qt::PlainText);
    label->setWordWrap(true);
    const auto refresh = [this, id, label] {
        const WidgetModel& now = store_.model(id) ? *store_.model(id) : emptyModel();
        label->setText(plainHtml(now.state.value("value").toString()));
    };
    refresh();
    refresh_.insert(id, refresh);
    return labelled(model, label);
}

// 自帶 JavaScript 的元件（bqplot、地圖…）沒有原生畫法：提供在瀏覽器開啟匯出頁的按鈕
// A widget with its own JavaScript (bqplot, maps…) has no native drawing: offer to open its exported page in the browser.
QWidget* NotebookWidgetView::foreignControl(const QString& id, const WidgetModel& model) {
    auto* row = new QWidget;
    auto* layout = new QHBoxLayout(row);
    layout->setContentsMargins(0, 0, 0, 0);
    auto* label = new QLabel(tr("%1 needs a browser.").arg(model.state.value("_view_name").toString(model.name)), row);
    auto* open = new QPushButton(tr("Open in Browser"), row);
    open->setObjectName(QStringLiteral("widgetOpenInBrowser"));
    layout->addWidget(label);
    if (live_) {
        auto* live = new QPushButton(tr("Open Interactive View"), row);
        live->setObjectName(QStringLiteral("widgetOpenLive"));
        layout->addWidget(live);
        connect(live, &QPushButton::clicked, this, [this, id] { emit openLive(id); });
    }
    layout->addWidget(open);
    layout->addStretch(1);
    connect(open, &QPushButton::clicked, this, [this, id] { emit openInBrowser(id); });
    return row;
}

}  // namespace je
