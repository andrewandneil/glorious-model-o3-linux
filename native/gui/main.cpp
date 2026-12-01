// Glorious Model O 3 — C++/Qt GUI on a Rust backend.
#include "Backend.h"
#include "MainWindow.h"

#include <QApplication>
#include <QComboBox>
#include <QJsonDocument>
#include <QTabWidget>
#include <QTimer>
#include <memory>

#ifdef Q_OS_MACOS
#include <IOKit/hidsystem/IOHIDLib.h>
#include <QCoreApplication>
#include <QDesktopServices>
#include <QDir>
#include <QJsonObject>
#include <QMessageBox>
#include <QProcess>
#include <QPushButton>
#include <QUrl>

// macOS only lets an app open the mouse's HID device with Input Monitoring permission, which
// an app started from Finder doesn't inherit from Terminal.
static const char *BUNDLE_ID = "local.glorious.o3native";

static void showStatus(Backend &backend, const QString &message) {
    emit backend.event(QJsonObject{{"type", "state"}, {"message", message}, {"connected", false}});
}

// Refused earlier. macOS often doesn't list the app in Input Monitoring then (e.g. after a
// rebuild changed the signature), so offer to reset its permission record and restart, which
// makes macOS ask again.
static void explainDenied(QWidget *parent) {
    QMessageBox box(QMessageBox::Information, "Input Monitoring permission needed",
                    "macOS has refused this app access to the mouse (Input Monitoring).\n\n"
                    "If “Glorious Model O 3” is listed under System Settings → Privacy & Security → "
                    "Input Monitoring, turn it on and reopen the app.\n\n"
                    "If it isn't listed, choose Reset Permission: the app restarts and macOS asks "
                    "again.",
                    QMessageBox::Close, parent);
    QPushButton *reset = box.addButton("Reset Permission", QMessageBox::ActionRole);
    QPushButton *open = box.addButton("Open System Settings", QMessageBox::AcceptRole);
    box.setDefaultButton(reset);
    box.exec();
    if (box.clickedButton() == open) {
        QDesktopServices::openUrl(
            QUrl("x-apple.systempreferences:com.apple.preference.security?Privacy_ListenEvent"));
    } else if (box.clickedButton() == reset) {
        if (QProcess::execute("tccutil", {"reset", "ListenEvent", BUNDLE_ID}) != 0) {
            QMessageBox::warning(parent, "Reset Permission",
                                 QString("Couldn't reset the permission. In Terminal, run:\n\n"
                                         "tccutil reset ListenEvent %1\n\nthen reopen the app.")
                                     .arg(BUNDLE_ID));
            return;
        }
        // relaunch the bundle (…/o3-native.app/Contents/MacOS/o3-native -> …/o3-native.app)
        QString bundle = QDir(QCoreApplication::applicationDirPath() + "/../..").canonicalPath();
        QProcess::startDetached("open", {"-n", bundle});
        QCoreApplication::exit(0);
    }
}

// Start the backend once the app may open the mouse. The first time, this shows the system
// prompt and waits for the answer instead of failing straight away.
static void startWhenPermitted(Backend &backend, QWidget *win) {
    switch (IOHIDCheckAccess(kIOHIDRequestTypeListenEvent)) {
    case kIOHIDAccessTypeGranted:
        backend.start();
        return;
    case kIOHIDAccessTypeDenied:
        explainDenied(win);
        backend.start();  // shows the permission hint, and connects if it's granted later
        return;
    default:  // unknown: never asked
        break;
    }
    IOHIDRequestAccess(kIOHIDRequestTypeListenEvent);  // shows the system prompt, returns at once
    showStatus(backend, "Waiting for Input Monitoring permission — allow it in the macOS prompt");
    auto *timer = new QTimer(win);
    auto waited = std::make_shared<int>(0);
    QObject::connect(timer, &QTimer::timeout, win, [timer, waited, &backend, win] {
        IOHIDAccessType access = IOHIDCheckAccess(kIOHIDRequestTypeListenEvent);
        if (access == kIOHIDAccessTypeUnknown && ++*waited < 120)
            return;  // still deciding (give up waiting after 2 minutes)
        timer->stop();
        timer->deleteLater();
        if (access == kIOHIDAccessTypeDenied)
            explainDenied(win);
        backend.start();
    });
    timer->start(1000);
}
#endif

int main(int argc, char **argv) {
    QApplication app(argc, argv);
    QApplication::setApplicationName("o3-native");
    QApplication::setDesktopFileName("o3-native");
    Backend backend;
    MainWindow win(&backend);
    win.show();
    // start after the window is connected, so no event is missed
#ifdef Q_OS_MACOS
    // once the event loop runs, so "Reset Permission" can quit this instance after relaunching
    QTimer::singleShot(0, &win, [&backend, &win] { startWhenPermitted(backend, &win); });
#else
    backend.start();
#endif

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
