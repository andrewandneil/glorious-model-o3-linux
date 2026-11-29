// Labels and option lists for the UI. Names match the Rust backend / o3.py.
#pragma once

#include <QList>
#include <QPair>
#include <QSet>
#include <QString>

using Pair = QPair<QString, QString>;

inline const QList<Pair> BUTTONS = {
    {"left", "Left button"},     {"right", "Right button"}, {"middle", "Middle (wheel) button"},
    {"forward", "Forward button"}, {"back", "Back button"}, {"dpi", "DPI button"},
    {"dock", "Dock button"},
};

inline const QList<Pair> ACTIONS = {
    {"left", "Left click"},
    {"right", "Right click"},
    {"middle", "Middle click"},
    {"back", "Back"},
    {"forward", "Forward"},
    {"dpi-up", "DPI cycle up"},
    {"dpi-down", "DPI cycle down"},
    {"cycle-lighting", "Cycle lighting effect"},
    {"battery-check", "Battery status check"},
    {"media-player", "Open media player"},
    {"play-pause", "Play / pause"},
    {"stop", "Media stop"},
    {"mute", "Mute"},
    {"volume-up", "Volume up"},
    {"volume-down", "Volume down"},
    {"next-track", "Next track"},
    {"previous-track", "Previous track"},
    {"none", "Disabled"},
};

struct Effect {
    int mode;
    QString label;
    QSet<QString> controls;  // colour, wired, wireless, speed
};

inline const QList<Effect> EFFECTS = {
    {0x00, "Off", {}},
    {0x01, "Glorious Mode", {"wired", "wireless", "speed"}},
    {0x02, "Breathing (single colour)", {"colour", "wired", "wireless", "speed"}},
    {0x03, "Breathing", {"wired", "wireless", "speed"}},
    {0x04, "Seamless breathing", {"wired", "wireless", "speed"}},
    {0x05, "Normally on", {"colour", "wired", "wireless"}},
    {0x06, "Fairies", {"wired", "wireless", "speed"}},
    {0x07, "Ghost", {"colour", "wired", "wireless", "speed"}},
    {0x08, "Cascade", {"colour", "wired", "wireless", "speed"}},
    {0x09, "Prismatic", {"colour", "wired", "wireless", "speed"}},
    {0x0A, "Wave", {"wired", "wireless", "speed"}},
    {0x0B, "Ripple", {"wired", "wireless", "speed"}},
};

// the wired connection tops out at 1000 Hz
inline const QList<int> POLLING_RATES_WIRED = {125, 250, 500, 1000};
inline const QList<int> POLLING_RATES_WIRELESS = {125, 250, 500, 1000, 2000, 4000, 8000};
inline const QList<QPair<int, QString>> LIFTOFF = {{0, "0.7 mm"}, {1, "1.0 mm"}};

constexpr int DPI_SLOTS = 6;
constexpr int DEBOUNCE_MAX = 16;
constexpr int STANDBY_MAX_MIN = 60;
constexpr int SPEED_MIN = 10;

// Suggested DPI / colour for a slot that has never been enabled
inline const QList<QPair<int, QString>> SLOT_DEFAULTS = {
    {400, "641900"}, {800, "0000ff"}, {1600, "ff0000"}, {3200, "00ff00"}, {6400, "5500ff"}, {12800, "00ffff"},
};

QString keyLabel(const QString &spec);      // "ctrl+shift+a" -> "Ctrl+Shift+A"
QString actionLabel(const QString &action); // "dpi-up" -> "DPI cycle up", "key:j" -> "Key: J"
