#include "MainWindow.h"

#include "Tables.h"
#include "Widgets.h"

#include <QAction>
#include <algorithm>
#include <QButtonGroup>
#include <QCheckBox>
#include <QComboBox>
#include <QFormLayout>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QIcon>
#include <QJsonArray>
#include <QKeySequence>
#include <QLabel>
#include <QMenuBar>
#include <QMessageBox>
#include <QPushButton>
#include <QRadioButton>
#include <QSignalBlocker>
#include <QSlider>
#include <QSpinBox>
#include <QTabWidget>
#include <QTimer>
#include <QToolTip>
#include <QVBoxLayout>

static constexpr int TICK_MS = 1500;          // DPI tab re-reads the current stage this often
static constexpr int BATTERY_EVERY_TICKS = 2;  // batteries every 3 s while visible
static const char *KEY_PICK = "__pick_key__";

static QLabel *hint(const QString &text) {
    auto *l = new QLabel(text);
    l->setWordWrap(true);
    l->setStyleSheet("color: palette(placeholder-text);");
    return l;
}

static void selectData(QComboBox *c, const QVariant &v) { c->setCurrentIndex(c->findData(v)); }

// --- layout helpers: every page is a fixed-width column, centred and pinned to the top ------
static constexpr int PAGE_WIDTH = 470;
static constexpr int FIELD_WIDTH = 230;

static QWidget *centredPage(QWidget *content) {
    content->setFixedWidth(PAGE_WIDTH);
    auto *page = new QWidget;
    auto *v = new QVBoxLayout(page);
    auto *h = new QHBoxLayout;
    h->addStretch(1);
    h->addWidget(content);
    h->addStretch(1);
    v->addLayout(h);
    v->addStretch(1);
    return page;
}

static QFormLayout *fixedForm(QWidget *w) {
    auto *f = new QFormLayout(w);
    f->setFieldGrowthPolicy(QFormLayout::FieldsStayAtSizeHint);
    f->setLabelAlignment(Qt::AlignRight | Qt::AlignVCenter);
    f->setFormAlignment(Qt::AlignHCenter | Qt::AlignTop);
    return f;
}

template <typename W> static W *fixedWidth(W *w, int width = FIELD_WIDTH) {
    w->setFixedWidth(width);
    return w;
}

static void retainSpaceWhenHidden(QWidget *w) {
    QSizePolicy p = w->sizePolicy();
    p.setRetainSizeWhenHidden(true);
    w->setSizePolicy(p);
}

MainWindow::MainWindow(Backend *backend) : be_(backend) {
    setWindowTitle("Glorious Model O 3");
    setWindowIcon(QIcon::fromTheme("input-mouse"));

    QMenu *dev = menuBar()->addMenu("&Device");
    dev->addAction("&Refresh", QKeySequence::Refresh, this, [this] { be_->command("refresh"); });
    dev->addAction("Device &information…", this, &MainWindow::showInfo);
    dev->addSeparator();
    dev->addAction("&Quit", QKeySequence::Quit, this, &QWidget::close);

    // batteries — always visible above the tabs
    cardSwap_ = new BatteryCard("Battery");
    cardBuiltin_ = new BatteryCard("Built-in reserve");
    cardDock_ = new BatteryCard("Dock");
    auto *bats = new QHBoxLayout;
    bats->addStretch(1);
    bats->addWidget(cardSwap_);
    bats->addWidget(cardBuiltin_);
    bats->addWidget(cardDock_);
    bats->addStretch(1);
    status_ = new QLabel("Connecting…");
    status_->setWordWrap(true);
    status_->setAlignment(Qt::AlignCenter);
    status_->setFixedHeight(status_->fontMetrics().lineSpacing() * 2 + 4);  // never pushes the tabs

    tabs_ = new QTabWidget;
    tabs_->addTab(buildDpiTab(), "DPI");
    tabs_->addTab(buildPerformanceTab(), "Performance");
    tabs_->addTab(buildLightingTab(), "Lighting");
    tabs_->addTab(buildButtonsTab(), "Buttons");
    tabs_->addTab(buildPowerTab(), "Power");
    tabs_->setEnabled(false);

    auto *central = new QWidget;
    auto *lay = new QVBoxLayout(central);
    lay->addLayout(bats);
    lay->addWidget(status_);
    lay->addWidget(tabs_, 1);
    setCentralWidget(central);
    resize(600, 540);
    setMinimumSize(minimumSizeHint());

    connect(be_, &Backend::event, this, &MainWindow::onEvent);
    timer_ = new QTimer(this);
    timer_->setInterval(TICK_MS);
    connect(timer_, &QTimer::timeout, this, &MainWindow::tick);
    timer_->start();
}

// --- tabs ----------------------------------------------------------------------------------
QWidget *MainWindow::buildDpiTab() {
    auto *w = new QWidget;
    auto *outer = new QVBoxLayout(w);
    auto *grid = new QGridLayout;
    // column 1 = current-stage dot, 2-5 = the table; stretchy columns 0 and 6 keep it centred
    const QStringList heads = {"Stage", "DPI", "Colour", "Default"};
    for (int c = 0; c < heads.size(); ++c)
        grid->addWidget(new QLabel("<b>" + heads[c] + "</b>"), 0, c + 2,
                        c == 3 ? Qt::AlignHCenter : Qt::AlignLeft);
    defaultGroup_ = new QButtonGroup(this);
    connect(defaultGroup_, &QButtonGroup::idClicked, this,
            [this](int idx) { apply("set_default_stage", {{"idx", idx}}); });
    for (int i = 0; i < DPI_SLOTS; ++i) {
        DpiRow r;
        r.enable = fixedWidth(new QCheckBox(QString("Stage %1").arg(i + 1)), 90);
        connect(r.enable, &QCheckBox::toggled, this, [this, i](bool on) { toggleStage(i, on); });
        r.dpi = fixedWidth(new QSpinBox, 100);
        r.dpi->setRange(100, 26000);
        r.dpi->setSingleStep(50);
        r.dpi->setKeyboardTracking(false);
        r.dpi->setValue(SLOT_DEFAULTS[i].first);
        connect(r.dpi, &QSpinBox::editingFinished, this, [this, i] { setDpi(i); });
        r.colour = new ColourButton(SLOT_DEFAULTS[i].second);
        connect(r.colour, &ColourButton::picked, this, [this, i](const QString &rgb) { setDpi(i, rgb); });
        r.isDefault = new QRadioButton;
        defaultGroup_->addButton(r.isDefault, i);
        // current-stage marker: a small dot in the theme's accent colour; keeps its space
        // when hidden so the table never shifts
        r.current = new QLabel;
        r.current->setFixedSize(12, 12);
        r.current->setStyleSheet("background-color: palette(highlight); border-radius: 6px;");
        r.current->setToolTip("Current stage (follows the DPI button)");
        retainSpaceWhenHidden(r.current);
        r.current->hide();
        grid->addWidget(r.current, i + 1, 1, Qt::AlignCenter);
        QWidget *cells[] = {r.enable, r.dpi, r.colour, r.isDefault};
        for (int c = 0; c < 4; ++c)
            grid->addWidget(cells[c], i + 1, c + 2, c == 3 ? Qt::AlignHCenter : Qt::AlignLeft);
        dpiRows_ << r;
    }
    grid->setColumnStretch(0, 1);
    grid->setColumnStretch(6, 1);
    outer->addLayout(grid);
    outer->addWidget(hint("Tick a stage to enable it. The current stage (dot) follows the DPI button. The mouse "
                          "can't report its default stage, so the default shown is the last one set "
                          "from this app or the o3 CLI."));
    return centredPage(w);
}

QWidget *MainWindow::buildPerformanceTab() {
    auto *w = new QWidget;
    auto *f = fixedForm(w);
    auto rates = [](const QList<int> &list) {
        auto *c = fixedWidth(new QComboBox);
        for (int r : list)
            c->addItem(QString("%1 Hz").arg(r), r);
        return c;
    };
    pollWired_ = rates(POLLING_RATES_WIRED);
    pollWireless_ = rates(POLLING_RATES_WIRELESS);
    connect(pollWired_, &QComboBox::currentIndexChanged, this, [this] {
        apply("set_polling", {{"wireless", false}, {"hz", pollWired_->currentData().toInt()}});
    });
    connect(pollWireless_, &QComboBox::currentIndexChanged, this, [this] {
        apply("set_polling", {{"wireless", true}, {"hz", pollWireless_->currentData().toInt()}});
    });
    liftoff_ = fixedWidth(new QComboBox);
    for (const auto &l : LIFTOFF)
        liftoff_->addItem(l.second, l.first);
    connect(liftoff_, &QComboBox::currentIndexChanged, this,
            [this] { apply("set_liftoff", {{"code", liftoff_->currentData().toInt()}}); });
    motionSync_ = fixedWidth(new QCheckBox("Enabled"));
    connect(motionSync_, &QCheckBox::toggled, this, [this](bool on) { apply("set_motion_sync", {{"on", on}}); });
    auto ms = [this](const QString &which) {
        auto *s = fixedWidth(new QSpinBox);
        s->setRange(0, DEBOUNCE_MAX);
        s->setSuffix(" ms");
        s->setKeyboardTracking(false);
        connect(s, &QSpinBox::valueChanged, this,
                [this, which](int v) { apply("set_debounce", {{"which", which}, {"ms", v}}); });
        return s;
    };
    debLr_ = ms("lr");
    debOther_ = ms("other");
    f->addRow("Polling rate (wired):", pollWired_);
    f->addRow("Polling rate (wireless):", pollWireless_);
    f->addRow("Lift-off distance:", liftoff_);
    f->addRow("Motion sync:", motionSync_);
    f->addRow("Debounce, left && right:", debLr_);  // && = literal & in a label
    f->addRow("Debounce, other buttons:", debOther_);
    return centredPage(w);
}

QWidget *MainWindow::buildLightingTab() {
    // A grid rather than a form layout: QFormLayout collapses hidden rows, a grid can keep
    // their space, so nothing moves when the effect changes. Outer stretch columns centre it.
    auto *w = new QWidget;
    auto *grid = new QGridLayout(w);
    grid->setColumnStretch(0, 1);
    grid->setColumnStretch(3, 1);
    int row = 0;
    auto addRow = [&](const QString &text, QWidget *field) {
        auto *label = new QLabel(text);
        grid->addWidget(label, row, 1, Qt::AlignRight | Qt::AlignVCenter);
        grid->addWidget(field, row, 2, Qt::AlignLeft | Qt::AlignVCenter);
        ++row;
        return label;
    };
    effect_ = fixedWidth(new QComboBox);
    for (const auto &e : EFFECTS)
        effect_->addItem(e.label, e.mode);
    connect(effect_, &QComboBox::currentIndexChanged, this, &MainWindow::effectChanged);
    addRow("Effect:", effect_);
    lightColour_ = new ColourButton;
    lightRows_["colour"] = {addRow("Colour:", lightColour_), lightColour_};
    const QList<Pair> sliders = {{"wired", "Brightness (wired):"},
                                 {"wireless", "Brightness (wireless):"},
                                 {"speed", "Speed:"}};
    for (const auto &[key, label] : sliders) {
        auto *s = new QSlider(Qt::Horizontal);
        s->setRange(key == "speed" ? SPEED_MIN : 0, 100);
        auto *val = new QLabel("0");
        val->setFixedWidth(28);
        connect(s, &QSlider::valueChanged, val, [val](int v) { val->setText(QString::number(v)); });
        auto *field = fixedWidth(new QWidget);
        auto *h = new QHBoxLayout(field);
        h->setContentsMargins(0, 0, 0, 0);
        h->addWidget(s, 1);
        h->addWidget(val);
        lightRows_[key] = {addRow(label, field), field};
        sliders_[key] = s;
    }
    for (const auto &r : std::as_const(lightRows_)) {
        retainSpaceWhenHidden(r.first);
        retainSpaceWhenHidden(r.second);
    }
    auto *applyBtn = fixedWidth(new QPushButton("Apply"), 110);
    connect(applyBtn, &QPushButton::clicked, this, &MainWindow::applyLighting);
    grid->addWidget(applyBtn, row, 2, Qt::AlignLeft);
    effectChanged();  // the first effect is already selected, so no change signal fires for it
    return centredPage(w);
}

QWidget *MainWindow::buildButtonsTab() {
    auto *w = new QWidget;
    auto *f = fixedForm(w);
    for (const auto &[name, label] : BUTTONS) {
        auto *c = fixedWidth(new QComboBox);
        for (const auto &a : ACTIONS)
            c->addItem(a.second, a.first);
        c->insertSeparator(c->count());
        c->addItem("Keyboard key…", KEY_PICK);
        connect(c, &QComboBox::activated, this, [this, name = name] { buttonChosen(name); });
        f->addRow(label + ":", c);
        buttonCombos_[name] = c;
    }
    f->addRow(hint("Every button can take any action, including keys, key combinations (Ctrl+A) "
                   "and lone modifiers (Right Shift)."));
    return centredPage(w);
}

QWidget *MainWindow::buildPowerTab() {
    auto *w = new QWidget;
    auto *f = fixedForm(w);
    standby_ = fixedWidth(new QSpinBox);
    standby_->setRange(0, STANDBY_MAX_MIN);
    standby_->setSuffix(" min");
    standby_->setSpecialValueText("Disabled");
    standby_->setKeyboardTracking(false);
    connect(standby_, &QSpinBox::valueChanged, this, [this](int v) { apply("set_standby", {{"minutes", v}}); });
    f->addRow("Standby after:", standby_);
    return centredPage(w);
}

// --- actions ---------------------------------------------------------------------------------
void MainWindow::apply(const QString &cmd, QJsonObject args) {
    if (!loading_)
        be_->command(cmd, std::move(args));
}

QJsonObject MainWindow::enabledStage(int idx) const {
    for (const auto &v : settings_.value("stages").toArray())
        if (v.toObject().value("idx").toInt() == idx)
            return v.toObject();
    return {};
}

static int roundDpi(int v) { return std::max(100, v - v % 50); }

void MainWindow::setDpi(int idx, const QString &rgb) {
    QJsonObject st = enabledStage(idx);
    if (loading_ || st.isEmpty())  // disabled slot: values are used when it's enabled
        return;
    int value = roundDpi(dpiRows_[idx].dpi->value());
    if (rgb.isEmpty() && value == st.value("dpi").toInt())
        return;
    QJsonObject args{{"idx", idx}, {"dpi", value}};
    if (!rgb.isEmpty())
        args["rgb"] = rgb;
    be_->command("set_dpi", args);
}

void MainWindow::toggleStage(int idx, bool on) {
    if (loading_)
        return;
    if (!on) {
        // the current stage and the last enabled one can't be disabled: tick it back and say why
        const int current = settings_.value("current").toInt(-1);
        const int enabled = settings_.value("stages").toArray().size();
        if (idx == current || enabled <= 1) {
            QCheckBox *box = dpiRows_[idx].enable;
            {
                QSignalBlocker block(box);
                box->setChecked(true);
            }
            QToolTip::showText(box->mapToGlobal(QPoint(0, box->height())),
                               idx == current
                                   ? "The current stage can't be disabled — switch with the DPI button first"
                                   : "At least one stage must stay enabled",
                               box);
            return;
        }
    }
    if (on)
        be_->command("set_dpi", {{"idx", idx}, {"dpi", roundDpi(dpiRows_[idx].dpi->value())},
                                 {"rgb", dpiRows_[idx].colour->rgb()}});
    else
        be_->command("disable_stage", {{"idx", idx}});
}

void MainWindow::showCurrent() {
    const int current = settings_.value("current").toInt(-1);
    for (int i = 0; i < dpiRows_.size(); ++i) {
        DpiRow &r = dpiRows_[i];
        r.current->setVisible(i == current);
        QFont f = r.enable->font();
        f.setBold(i == current);
        r.enable->setFont(f);
    }
}

void MainWindow::effectChanged() {
    QSet<QString> shown;
    for (const auto &e : EFFECTS)
        if (e.mode == effect_->currentData().toInt())
            shown = e.controls;
    for (auto it = lightRows_.cbegin(); it != lightRows_.cend(); ++it) {
        it.value().first->setVisible(shown.contains(it.key()));
        it.value().second->setVisible(shown.contains(it.key()));
    }
}

void MainWindow::applyLighting() {
    int mode = effect_->currentData().toInt();
    QJsonObject args{{"mode", mode}, {"wired", sliders_["wired"]->value()},
                     {"wireless", sliders_["wireless"]->value()}, {"speed", sliders_["speed"]->value()}};
    for (const auto &e : EFFECTS)
        if (e.mode == mode && e.controls.contains("colour"))
            args["rgb"] = lightColour_->rgb();
    be_->command("set_lighting", args);
}

void MainWindow::showButton(const QString &button, const QString &action) {
    QComboBox *c = buttonCombos_.value(button);
    if (!c)
        return;
    QSignalBlocker block(c);
    for (int i = c->count() - 1; i >= 0; --i) {  // drop a previous "Key: X" entry
        QString d = c->itemData(i).toString();
        if (d.startsWith("key:") || d.startsWith("raw:"))
            c->removeItem(i);
    }
    if (action.startsWith("key:") || action.startsWith("raw:"))
        c->addItem(actionLabel(action), action);
    c->setCurrentIndex(c->findData(action));
}

void MainWindow::buttonChosen(const QString &button) {
    QComboBox *c = buttonCombos_[button];
    QString action = c->currentData().toString();
    const QString old = settings_.value("buttons").toObject().value(button).toString();
    QString label;
    for (const auto &b : BUTTONS)
        if (b.first == button)
            label = b.second;
    if (action == KEY_PICK) {
        QString key = KeyCaptureDialog::ask(this, label);
        if (key.isEmpty()) {
            showButton(button, old);
            return;
        }
        action = "key:" + key;
    }
    if (action == old)
        return;
    if (button == "left" && action != "left") {
        auto r = QMessageBox::question(
            this, "Remap left button?",
            QString("Make the left button do “%1”?\n\nYou'll need another button or the keyboard to "
                    "click until you set it back.").arg(actionLabel(action)));
        if (r != QMessageBox::Yes) {
            showButton(button, old);
            return;
        }
    }
    be_->command("set_button", {{"button", button}, {"action", action}});
}

void MainWindow::tick() {
    if (!isVisible() || isMinimized() || !tabs_->isEnabled())
        return;  // hidden: the backend's 30 s fallback poll is enough
    if (++ticks_ % BATTERY_EVERY_TICKS == 0)
        be_->command("poll_batteries");
    else if (tabs_->currentIndex() == 0)
        be_->command("poll_current");
}

void MainWindow::showInfo() {
    if (info_.isEmpty()) {
        QMessageBox::information(this, "Device information", "Not connected.");
        return;
    }
    QJsonObject fw = info_.value("firmware").toObject();
    auto orDash = [](const QJsonValue &v) { return v.isString() ? v.toString() : QStringLiteral("—"); };
    const QList<Pair> rows = {
        {"Model", info_.value("model").toString()},
        {"Connection", info_.value("connection").toString()},
        {"Mouse firmware", orDash(fw.value("mouse"))},
        {"Receiver firmware", orDash(fw.value("receiver"))},
        {"Dock firmware", orDash(fw.value("dock"))},
        {"Device", info_.value("path").toString()},
        {"Backend", "Rust (libo3_backend), " + info_.value("backend").toString("hidraw")},
    };
    QString html = "<table>";
    for (const auto &[k, v] : rows)
        html += QString("<tr><td><b>%1</b>&nbsp;&nbsp;</td><td>%2</td></tr>").arg(k, v.toHtmlEscaped());
    QMessageBox::information(this, "Device information", html + "</table>");
}

// --- backend events --------------------------------------------------------------------------
void MainWindow::onEvent(const QJsonObject &e) {
    const QString type = e.value("type").toString();
    if (type == "state")
        onState(e);
    else if (type == "batteries")
        onBatteries(e);
    else if (type == "settings")
        onSettings(e);
    else if (type == "current")
        onCurrent(e.value("stage").toInt());
    else if (type == "info")
        info_ = e;
    else if (type == "error")
        QMessageBox::warning(this, "Glorious Model O 3", e.value("message").toString());
}

void MainWindow::onState(const QJsonObject &e) {
    status_->setText(e.value("message").toString());
    bool connected = e.value("connected").toBool();
    tabs_->setEnabled(connected);
    if (!connected) {
        cardSwap_->clear();
        cardBuiltin_->clear();
        cardDock_->clear();
    }
}

void MainWindow::onBatteries(const QJsonObject &e) {
    QJsonArray mouse = e.value("mouse").toArray();
    cardSwap_->showBattery(mouse.size() > 0 ? mouse[0].toObject() : QJsonObject{});
    cardBuiltin_->showBattery(mouse.size() > 1 ? mouse[1].toObject() : QJsonObject{});
    bool dock = e.value("dock").isObject();
    cardDock_->setVisible(dock);
    if (dock)
        cardDock_->showBattery(e.value("dock").toObject());
    // the dock's button can only be remapped while the dock is connected
    if (QComboBox *c = buttonCombos_.value("dock")) {
        c->setEnabled(dock);
        c->setToolTip(dock ? QString() : QStringLiteral("The dock isn't connected, so its button can't be remapped"));
    }
}

void MainWindow::onCurrent(int stage) {
    if (!settings_.isEmpty() && settings_.value("current").toInt() != stage) {
        settings_["current"] = stage;
        showCurrent();
    }
}

void MainWindow::onSettings(const QJsonObject &s) {
    settings_ = s;
    loading_ = true;
    // DPI
    QHash<int, QJsonObject> byIdx;
    for (const auto &v : s.value("stages").toArray())
        byIdx[v.toObject().value("idx").toInt()] = v.toObject();
    const int def = s.value("default").isDouble() ? s.value("default").toInt() : -1;
    defaultGroup_->setExclusive(false);
    for (int i = 0; i < dpiRows_.size(); ++i) {
        DpiRow &r = dpiRows_[i];
        bool on = byIdx.contains(i);
        r.enable->setChecked(on);
        if (on) {
            r.dpi->setValue(byIdx[i].value("dpi").toInt());
            r.colour->setRgb(byIdx[i].value("rgb").toString());
        }
        r.isDefault->setEnabled(on);
        r.isDefault->setChecked(on && i == def);
    }
    defaultGroup_->setExclusive(true);
    showCurrent();
    // performance
    selectData(pollWired_, s.value("poll_wired").toInt());
    selectData(pollWireless_, s.value("poll_wireless").toInt());
    selectData(liftoff_, s.value("liftoff").toInt());
    motionSync_->setChecked(s.value("motion_sync").toBool());
    debLr_->setValue(s.value("debounce_lr").toInt());
    debOther_->setValue(s.value("debounce_other").toInt());
    // lighting
    QJsonObject li = s.value("lighting").toObject();
    selectData(effect_, li.value("mode").toInt());
    if (li.value("rgb").isString())
        lightColour_->setRgb(li.value("rgb").toString());
    for (const char *k : {"wired", "wireless", "speed"})
        sliders_[k]->setValue(li.value(k).toInt());
    effectChanged();
    // buttons, power
    QJsonObject buttons = s.value("buttons").toObject();
    for (auto it = buttons.begin(); it != buttons.end(); ++it)
        showButton(it.key(), it.value().toString());
    standby_->setValue(s.value("standby_ms").toInt() / 60000);
    loading_ = false;
}
