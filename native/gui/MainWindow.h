#pragma once

#include "Backend.h"

#include <QHash>
#include <QJsonObject>
#include <QMainWindow>

class BatteryCard;
class ColourButton;
class QButtonGroup;
class QCheckBox;
class QComboBox;
class QFormLayout;
class QLabel;
class QRadioButton;
class QSlider;
class QSpinBox;
class QTabWidget;
class QTimer;

class MainWindow : public QMainWindow {
    Q_OBJECT
public:
    explicit MainWindow(Backend *backend);

private:
    struct DpiRow {
        QCheckBox *enable;
        QSpinBox *dpi;
        ColourButton *colour;
        QRadioButton *isDefault;
        QLabel *current;
    };

    QWidget *buildDpiTab();
    QWidget *buildPerformanceTab();
    QWidget *buildLightingTab();
    QWidget *buildButtonsTab();
    QWidget *buildPowerTab();

    void onEvent(const QJsonObject &e);
    void onState(const QJsonObject &e);
    void onBatteries(const QJsonObject &e);
    void onSettings(const QJsonObject &s);
    void onCurrent(int stage);
    void showInfo();

    void apply(const QString &cmd, QJsonObject args = {});
    void setDpi(int idx, const QString &rgb = {});
    void toggleStage(int idx, bool on);
    void showCurrent();
    void effectChanged();
    void applyLighting();
    void showButton(const QString &button, const QString &action);
    void buttonChosen(const QString &button);
    void tick();
    QJsonObject enabledStage(int idx) const;

    Backend *be_;
    QJsonObject settings_;
    QJsonObject info_;
    bool loading_ = false;
    int ticks_ = 0;

    BatteryCard *cardSwap_, *cardBuiltin_, *cardDock_;
    QLabel *status_;
    QTabWidget *tabs_;
    QTimer *timer_;

    QList<DpiRow> dpiRows_;
    QButtonGroup *defaultGroup_;

    QComboBox *pollWired_, *pollWireless_, *liftoff_;
    QCheckBox *motionSync_;
    QSpinBox *debLr_, *debOther_;

    QComboBox *effect_;
    ColourButton *lightColour_;
    QHash<QString, QSlider *> sliders_;
    QHash<QString, QPair<QWidget *, QWidget *>> lightRows_;  // control -> (label, field)

    QHash<QString, QComboBox *> buttonCombos_;
    QSpinBox *standby_;
};
