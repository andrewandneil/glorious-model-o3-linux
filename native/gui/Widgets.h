#pragma once

#include <QDialog>
#include <QGroupBox>
#include <QJsonObject>
#include <QPushButton>

class QLabel;
class QProgressBar;

// One battery: big percentage, bar, state + voltage.
class BatteryCard : public QGroupBox {
    Q_OBJECT
public:
    explicit BatteryCard(const QString &title, QWidget *parent = nullptr);
    void showBattery(const QJsonObject &b);  // empty object / state 0 -> "Empty"
    void clear();

private:
    QLabel *pct_;
    QProgressBar *bar_;
    QLabel *detail_;
};

// Colour swatch button; emits picked() after the user chooses a colour.
class ColourButton : public QPushButton {
    Q_OBJECT
public:
    explicit ColourButton(const QString &rgbHex = "ff0000", QWidget *parent = nullptr);
    void setRgb(const QString &rgbHex);
    QString rgb() const { return rgb_; }

signals:
    void picked(const QString &rgbHex);

private:
    QString rgb_;
};

// Press a key, a combo (Ctrl+A) or a lone modifier (Right Shift).
// Returns an o3 key spec such as "j", "ctrl+shift+a" or "rshift".
class KeyCaptureDialog : public QDialog {
    Q_OBJECT
public:
    static QString ask(QWidget *parent, const QString &buttonName);  // empty = cancelled

protected:
    void keyPressEvent(QKeyEvent *e) override;
    void keyReleaseEvent(QKeyEvent *e) override;

private:
    KeyCaptureDialog(QWidget *parent, const QString &buttonName);
    QString key_;
    QString loneMod_;
    QLabel *label_;
};
