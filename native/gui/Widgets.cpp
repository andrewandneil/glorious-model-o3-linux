#include "Widgets.h"

#include "Tables.h"

#include <QColorDialog>
#include <QFont>
#include <QHash>
#include <QKeyEvent>
#include <QLabel>
#include <QProgressBar>
#include <QVBoxLayout>

// --- labels -------------------------------------------------------------------------------
// The mouse sends standard USB modifiers; name them the way each platform's keyboards do.
#if defined(Q_OS_MACOS)
#define O3_ALT "Option"
#define O3_META "Cmd"
#elif defined(Q_OS_WIN)
#define O3_ALT "Alt"
#define O3_META "Win"
#else
#define O3_ALT "Alt"
#define O3_META "Meta"
#endif
static const QHash<QString, QString> KEY_PRETTY = {
    {"ctrl", "Ctrl"},          {"shift", "Shift"},          {"alt", O3_ALT},
    {"meta", O3_META},         {"rctrl", "Right Ctrl"},     {"rshift", "Right Shift"},
    {"ralt", "Right " O3_ALT}, {"rmeta", "Right " O3_META}, {"esc", "Esc"},
    {"capslock", "Caps Lock"}, {"pageup", "Page Up"},       {"pagedown", "Page Down"},
    {"printscreen", "Print Screen"}, {"scrolllock", "Scroll Lock"}, {"fn", "Fn"},
};

QString keyLabel(const QString &spec) {
    QStringList out;
    for (const QString &p : spec.split('+')) {
        if (KEY_PRETTY.contains(p))
            out << KEY_PRETTY[p];
        else if (p.size() == 1 || (p.startsWith('f') && p.mid(1).toInt() > 0))
            out << p.toUpper();
        else
            out << p.left(1).toUpper() + p.mid(1);
    }
    return out.join('+');
}

QString actionLabel(const QString &action) {
    if (action.startsWith("key:"))
        return "Key: " + keyLabel(action.mid(4));
    for (const auto &a : ACTIONS)
        if (a.first == action)
            return a.second;
    return action.isEmpty() ? QStringLiteral("unknown") : action;
}

// --- BatteryCard ---------------------------------------------------------------------------
static const char *stateName(int s) {
    switch (s) {
    case 1: return "Charging";
    case 2: return "Discharging";
    case 3: return "Full";
    default: return "Unknown";
    }
}

BatteryCard::BatteryCard(const QString &title, QWidget *parent) : QGroupBox(title, parent) {
    pct_ = new QLabel("–");
    QFont f = pct_->font();
    f.setPointSize(20);
    f.setBold(true);
    pct_->setFont(f);
    bar_ = new QProgressBar;
    bar_->setTextVisible(false);
    bar_->setFixedHeight(8);
    detail_ = new QLabel;
    detail_->setStyleSheet("color: palette(placeholder-text);");
    auto *lay = new QVBoxLayout(this);
    lay->addWidget(pct_);
    lay->addWidget(bar_);
    lay->addWidget(detail_);
    setFixedSize(175, sizeHint().height());  // cards never stretch or change size
}

void BatteryCard::showBattery(const QJsonObject &b) {
    int state = b.value("state").toInt();
    if (b.isEmpty() || state == 0) {
        pct_->setText("Empty");
        bar_->setValue(0);
        detail_->setText("no battery in this slot");
        return;
    }
    int pct = b.value("percent").toInt();
    pct_->setText(QString::number(pct) + "%");
    bar_->setValue(pct);
    detail_->setText(QString("%1 · %2 V").arg(stateName(state))
                         .arg(b.value("millivolts").toInt() / 1000.0, 0, 'f', 2));
}

void BatteryCard::clear() {
    pct_->setText("–");
    bar_->setValue(0);
    detail_->clear();
}

// --- ColourButton --------------------------------------------------------------------------
ColourButton::ColourButton(const QString &rgbHex, QWidget *parent) : QPushButton(parent) {
    setFixedWidth(64);
    setRgb(rgbHex);
    connect(this, &QPushButton::clicked, this, [this] {
        QColor c = QColorDialog::getColor(QColor("#" + rgb_), this, "Choose colour");
        if (c.isValid()) {
            setRgb(c.name().mid(1));
            emit picked(rgb_);
        }
    });
}

void ColourButton::setRgb(const QString &rgbHex) {
    rgb_ = rgbHex.toLower();
    setStyleSheet(QString("background-color: #%1; border: 1px solid palette(mid);"
                          " min-height: 22px; border-radius: 4px;").arg(rgb_));
    setToolTip("#" + rgb_);
}

// --- KeyCaptureDialog ------------------------------------------------------------------------
static const QHash<int, QString> &qtKeys() {
    static QHash<int, QString> m = [] {
        QHash<int, QString> k;
        for (int i = 0; i < 26; ++i)
            k[Qt::Key_A + i] = QString(QChar('a' + i));
        for (int i = 0; i < 10; ++i)
            k[Qt::Key_0 + i] = QString::number(i);
        for (int i = 1; i <= 12; ++i)
            k[Qt::Key_F1 + i - 1] = QString("f%1").arg(i);
        const QList<QPair<int, const char *>> rest = {
            {Qt::Key_Return, "enter"}, {Qt::Key_Enter, "enter"}, {Qt::Key_Escape, "esc"},
            {Qt::Key_Backspace, "backspace"}, {Qt::Key_Tab, "tab"}, {Qt::Key_Backtab, "tab"},
            {Qt::Key_Space, "space"}, {Qt::Key_Minus, "-"}, {Qt::Key_Equal, "="},
            {Qt::Key_BracketLeft, "["}, {Qt::Key_BracketRight, "]"}, {Qt::Key_Backslash, "\\"},
            {Qt::Key_Semicolon, ";"}, {Qt::Key_Apostrophe, "'"}, {Qt::Key_QuoteLeft, "`"},
            {Qt::Key_Comma, ","}, {Qt::Key_Period, "."}, {Qt::Key_Slash, "/"},
            {Qt::Key_CapsLock, "capslock"}, {Qt::Key_Print, "printscreen"},
            {Qt::Key_ScrollLock, "scrolllock"}, {Qt::Key_Pause, "pause"}, {Qt::Key_Insert, "insert"},
            {Qt::Key_Home, "home"}, {Qt::Key_PageUp, "pageup"}, {Qt::Key_Delete, "delete"},
            {Qt::Key_End, "end"}, {Qt::Key_PageDown, "pagedown"}, {Qt::Key_Right, "right"},
            {Qt::Key_Left, "left"}, {Qt::Key_Down, "down"}, {Qt::Key_Up, "up"},
            // what Qt reports for shifted keys on a US layout
            {Qt::Key_Exclam, "1"}, {Qt::Key_At, "2"}, {Qt::Key_NumberSign, "3"}, {Qt::Key_Dollar, "4"},
            {Qt::Key_Percent, "5"}, {Qt::Key_AsciiCircum, "6"}, {Qt::Key_Ampersand, "7"},
            {Qt::Key_Asterisk, "8"}, {Qt::Key_ParenLeft, "9"}, {Qt::Key_ParenRight, "0"},
            {Qt::Key_Underscore, "-"}, {Qt::Key_Plus, "="}, {Qt::Key_BraceLeft, "["},
            {Qt::Key_BraceRight, "]"}, {Qt::Key_Bar, "\\"}, {Qt::Key_Colon, ";"},
            {Qt::Key_QuoteDbl, "'"}, {Qt::Key_AsciiTilde, "`"}, {Qt::Key_Less, ","},
            {Qt::Key_Greater, "."}, {Qt::Key_Question, "/"},
        };
        for (const auto &r : rest)
            k[r.first] = r.second;
        return k;
    }();
    return m;
}

static bool isModifierKey(int key) {
    return key == Qt::Key_Shift || key == Qt::Key_Control || key == Qt::Key_Alt ||
           key == Qt::Key_Meta || key == Qt::Key_Super_L || key == Qt::Key_Super_R ||
           key == Qt::Key_AltGr;
}

// The native key code tells left from right; Qt's key codes don't. Each platform has its own.
static QString modifierName(const QKeyEvent *e) {
#if defined(Q_OS_WIN)
    switch (e->nativeScanCode()) {  // scan code, bit 8 = extended key
    case 0x2A: return "shift";
    case 0x36: return "rshift";
    case 0x1D: return "ctrl";
    case 0x11D: return "rctrl";
    case 0x38: return "alt";
    case 0x138: return "ralt";
    case 0x15B: return "meta";
    case 0x15C: return "rmeta";
    }
#elif defined(Q_OS_MACOS)
    switch (e->nativeVirtualKey()) {  // kVK_* codes
    case 56: return "shift";
    case 60: return "rshift";
    case 59: return "ctrl";
    case 62: return "rctrl";
    case 58: return "alt";    // Option
    case 61: return "ralt";
    case 55: return "meta";   // Command
    case 54: return "rmeta";
    }
#else
    switch (e->nativeScanCode()) {  // xkb keycode = evdev + 8
    case 50: return "shift";
    case 62: return "rshift";
    case 37: return "ctrl";
    case 105: return "rctrl";
    case 64: return "alt";
    case 108: return "ralt";
    case 133: return "meta";
    case 134: return "rmeta";
    }
#endif
    switch (e->key()) {  // fallback when the native code is unknown
    case Qt::Key_Shift: return "shift";
#ifdef Q_OS_MACOS
    case Qt::Key_Control: return "meta";  // swapped on macOS: Key_Control is ⌘
    case Qt::Key_Meta: return "ctrl";     // and Key_Meta is ⌃
#else
    case Qt::Key_Control: return "ctrl";
#endif
    case Qt::Key_Alt: return "alt";
    case Qt::Key_AltGr: return "ralt";
    case Qt::Key_Super_R: return "rmeta";
    default: return "meta";
    }
}

KeyCaptureDialog::KeyCaptureDialog(QWidget *parent, const QString &buttonName) : QDialog(parent) {
    setWindowTitle("Choose a key");
    auto *lay = new QVBoxLayout(this);
    lay->addWidget(new QLabel(
        QString("Press the key or key combination the %1 should send.\n"
                "Press and release a modifier on its own (e.g. Right Shift) to map just that.")
            .arg(buttonName.toLower())));
    label_ = new QLabel;
    lay->addWidget(label_);
    auto *cancel = new QPushButton("Cancel");
    cancel->setFocusPolicy(Qt::NoFocus);
    connect(cancel, &QPushButton::clicked, this, &QDialog::reject);
    lay->addWidget(cancel);
}

void KeyCaptureDialog::keyPressEvent(QKeyEvent *e) {
    if (e->isAutoRepeat())
        return;
    if (isModifierKey(e->key())) {
        loneMod_ = modifierName(e);
        label_->setText(keyLabel(loneMod_) + " + …");
        return;
    }
    loneMod_.clear();
    auto it = qtKeys().find(e->key());
    if (it == qtKeys().end()) {
        label_->setText("That key isn't supported — try a letter, number, F-key or arrow.");
        return;
    }
    QStringList parts;
    Qt::KeyboardModifiers m = e->modifiers();
#ifdef Q_OS_MACOS
    // Qt swaps these on macOS so shortcuts read "Ctrl" for ⌘: ControlModifier is ⌘ (USB GUI /
    // "meta") and MetaModifier is ⌃ (USB "ctrl"). Swapped here rather than app-wide, so the
    // app's own ⌘Q / ⌘R shortcuts keep working.
    const Qt::KeyboardModifier ctrlFlag = Qt::MetaModifier, metaFlag = Qt::ControlModifier;
#else
    const Qt::KeyboardModifier ctrlFlag = Qt::ControlModifier, metaFlag = Qt::MetaModifier;
#endif
    if (m & ctrlFlag) parts << "ctrl";
    if (m & Qt::ShiftModifier) parts << "shift";
    if (m & Qt::AltModifier) parts << "alt";
    if (m & metaFlag) parts << "meta";
    parts << it.value();
    key_ = parts.join('+');
    accept();
}

void KeyCaptureDialog::keyReleaseEvent(QKeyEvent *e) {
    if (!e->isAutoRepeat() && isModifierKey(e->key()) && !loneMod_.isEmpty()) {
        key_ = loneMod_;
        accept();
    }
}

QString KeyCaptureDialog::ask(QWidget *parent, const QString &buttonName) {
    KeyCaptureDialog d(parent, buttonName);
    return d.exec() == QDialog::Accepted ? d.key_ : QString();
}
