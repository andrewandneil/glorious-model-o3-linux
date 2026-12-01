// Glorious Model O 3 — C++/Qt GUI on a Rust backend.
#include "Backend.h"
#include "MainWindow.h"

#include <QApplication>
#include <QComboBox>
#include <QJsonDocument>
#include <QTabWidget>
#include <QTimer>

#ifdef Q_OS_MACOS
#include <IOKit/hid/IOHIDLib.h>
#include <QDesktopServices>
#include <QMessageBox>
#include <QPushButton>
#include <QUrl>

// macOS only lets an app open the mouse's HID device with Input Monitoring permission, which
// an app started from Finder doesn't inherit from Terminal. Ask for it up front: the first time
// this shows the system prompt; if it was refused earlier, point to the setting instead.
static void ensureInputMonitoring(QWidget *parent) {
    switch (IOHIDCheckAccess(kIOHIDRequestTypeListenEvent)) {
    case kIOHIDAccessTypeGranted:
        return;
    case kIOHIDAccessTypeUnknown:
        IOHIDRequestAccess(kIOHIDRequestTypeListenEvent);  // system prompt
        return;
    default:  // denied
        break;
    }
    QMessageBox box(QMessageBox::Information, "Input Monitoring permission needed",
                    "macOS only lets this app talk to the mouse with Input Monitoring permission.\n\n"
                    "Turn on “Glorious Model O 3” under System Settings → Privacy & Security → "
                    "Input Monitoring, then reopen the app.",
                    QMessageBox::Close, parent);
    QPushButton *open = box.addButton("Open System Settings", QMessageBox::AcceptRole);
    box.setDefaultButton(open);
    box.exec();
    if (box.clickedButton() == open)
        QDesktopServices::openUrl(
            QUrl("x-apple.systempreferences:com.apple.preference.security?Privacy_ListenEvent"));
}
#endif

int main(int argc, char **argv) {
    QApplication app(argc, argv);
    QApplication::setApplicationName("o3-native");
    QApplication::setDesktopFileName("o3-native");
    Backend backend;
    MainWindow win(&backend);
    win.show();
#ifdef Q_OS_MACOS
    ensureInputMonitoring(&win);
#endif
    backend.start();  // after the window is connected, so no event is missed

    // Testing aid: O3_SNAPSHOT=<dir> saves a screenshot of every tab after 4 s, then quits.
    const QString snap = qEnvironmentVariable("O3_SNAPSHOT");
    if (!snap.isEmpty()) {
        QTimer::singleShot(4000, &win, [&win, &backend, snap] {
            // O3_SNAPSHOT_FAKE=1: show sample data instead of whatever the mouse reports
            if (qEnvironmentVariableIsSet("O3_SNAPSHOT_FAKE")) {
                const char *fake[] = {
                    R"({"type":"state","message":"Connected to MOUSE_O3_WIRELESS via receiver","connected":true})",
                    R"({"type":"batteries","mouse":[{"state":2,"percent":84,"millivolts":4244},{"state":2,"percent":100,"millivolts":4298}],"dock":{"state":1,"percent":100,"millivolts":4401}})",
                    R"({"type":"settings","stages":[{"idx":0,"dpi":400,"rgb":"ffff00"},{"idx":1,"dpi":800,"rgb":"0000ff"},{"idx":2,"dpi":1600,"rgb":"ff0000"},{"idx":3,"dpi":3200,"rgb":"00ff00"}],"current":2,"default":1,"poll_wired":1000,"poll_wireless":1000,"liftoff":0,"motion_sync":true,"debounce_lr":0,"debounce_other":2,"standby_ms":420000,"lighting":{"mode":1,"wired":100,"wireless":50,"speed":50,"rgb":null},"buttons":{"left":"left","right":"right","middle":"middle","forward":"forward","back":"back","dpi":"dpi-up","dock":"key:ctrl+shift+t"}})",
                };
                backend.stop();
                QApplication::processEvents();  // deliver real events still queued, then override
                for (const char *j : fake)
                    emit backend.event(QJsonDocument::fromJson(j).object());
                QApplication::processEvents();
            }
            auto *tabs = win.findChild<QTabWidget *>();
            auto shoot = [&](const QString &tag) {
                for (int i = 0; tabs && i < tabs->count(); ++i) {
                    tabs->setCurrentIndex(i);
                    QApplication::processEvents();
                    win.grab().save(QString("%1/native-%2-%3.png").arg(snap, tag).arg(i));
                }
            };
            shoot("normal");
            // lighting tab: one shot per effect, to check nothing shifts
            if (tabs) {
                tabs->setCurrentIndex(2);
                auto *effect = tabs->widget(2)->findChild<QComboBox *>();
                for (int e = 0; effect && e < effect->count(); ++e) {
                    effect->setCurrentIndex(e);
                    QApplication::processEvents();
                    win.grab().save(QString("%1/native-light-%2.png").arg(snap).arg(e));
                }
            }
            win.resize(1100, 800);
            QApplication::processEvents();
            shoot("large");
            QApplication::quit();
        });
    }
    int rc = app.exec();
    backend.stop();
    return rc;
}
