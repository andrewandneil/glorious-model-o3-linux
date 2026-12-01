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
#include <QDialog>
#include <QDir>
#include <QHBoxLayout>
#include <QJsonObject>
#include <QLabel>
#include <QMessageBox>
#include <QProcess>
#include <QPushButton>
#include <QUrl>
#include <QVBoxLayout>

// macOS only lets an app open the mouse's HID device with Input Monitoring permission, which
// an app started from Finder doesn't inherit from Terminal.
static const char *BUNDLE_ID = "local.glorious.o3native";

static void showStatus(Backend &backend, const QString &message) {
    emit backend.event(QJsonObject{{"type", "state"}, {"message", message}, {"connected", false}});
}

static QString bundlePath() {  // …/o3-native.app/Contents/MacOS -> …/o3-native.app
    return QDir(QCoreApplication::applicationDirPath() + "/../..").canonicalPath();
}

// Refused (or never granted). On some Macs, e.g. with a managed privacy profile, macOS never
// shows its prompt and doesn't list the app, so adding it by hand with "+" is the reliable way.
// A rebuild with an ad-hoc signature also invalidates an existing grant.
static void explainDenied(QWidget *parent) {
    const QString bundle = bundlePath();
    QDialog dlg(parent);
    dlg.setWindowTitle("Input Monitoring permission needed");
    auto *lay = new QVBoxLayout(&dlg);
    auto *text = new QLabel(QString(
        "<p>macOS hasn't given this app access to the mouse (Input Monitoring).</p>"
        "<ol><li>Open System Settings → Privacy &amp; Security → Input Monitoring.</li>"
        "<li>Click <b>+</b> and choose the app:<br><code>%1</code></li>"
        "<li>Make sure its switch is on, then reopen this app.</li></ol>"
        "<p>If the app is already listed and switched on (for example after rebuilding it), "
        "remove it with <b>−</b> and add it again with <b>+</b>.</p>"
        "<p><i>Reset Permission</i> removes the app's current permission so macOS asks again. "
        "That doesn't work on every Mac.</p>").arg(bundle.toHtmlEscaped()));
    text->setWordWrap(true);
    text->setTextInteractionFlags(Qt::TextSelectableByMouse);
    text->setMinimumWidth(460);
    lay->addWidget(text);

    auto *row = new QHBoxLayout;
    auto *open = new QPushButton("Open System Settings");
    auto *finder = new QPushButton("Show App in Finder");
    auto *reset = new QPushButton("Reset Permission");
    auto *close = new QPushButton("Close");
    open->setDefault(true);
    for (QPushButton *b : {open, finder, reset, close})
        row->addWidget(b);
    lay->addLayout(row);

    bool doReset = false;
    // Open / Show keep the dialog up, so the steps stay visible while following them
    QObject::connect(open, &QPushButton::clicked, &dlg, [] {
        QDesktopServices::openUrl(
            QUrl("x-apple.systempreferences:com.apple.preference.security?Privacy_ListenEvent"));
    });
    QObject::connect(finder, &QPushButton::clicked, &dlg,
                     [bundle] { QProcess::startDetached("open", {"-R", bundle}); });
    QObject::connect(reset, &QPushButton::clicked, &dlg, [&dlg, &doReset] {
        doReset = true;
        dlg.accept();
    });
    QObject::connect(close, &QPushButton::clicked, &dlg, &QDialog::reject);
    dlg.exec();

    if (!doReset)
        return;
    if (QProcess::execute("tccutil", {"reset", "ListenEvent", BUNDLE_ID}) != 0) {
        QMessageBox::warning(parent, "Reset Permission",
                             QString("Couldn't reset the permission. In Terminal, run:\n\n"
                                     "tccutil reset ListenEvent %1\n\nthen reopen the app.")
                                 .arg(BUNDLE_ID));
        return;
    }
    QProcess::startDetached("open", {"-n", bundle});  // relaunch, so macOS asks again
    QCoreApplication::exit(0);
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
