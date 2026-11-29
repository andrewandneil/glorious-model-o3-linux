#include "Backend.h"

#include "o3_backend.h"

#include <QJsonDocument>
#include <QMetaObject>

Backend::Backend(QObject *parent) : QObject(parent) {}

Backend::~Backend() { stop(); }

void Backend::start() {
    if (!handle_)
        handle_ = o3_start(&Backend::callback, this);
}

void Backend::stop() {
    if (handle_) {
        o3_stop(handle_);  // joins the worker, so no callback can touch `this` afterwards
        handle_ = nullptr;
    }
}

void Backend::send(const QJsonObject &cmd) {
    if (handle_)
        o3_send(handle_, QJsonDocument(cmd).toJson(QJsonDocument::Compact).constData());
}

void Backend::command(const QString &name, QJsonObject args) {
    args.insert("cmd", name);
    send(args);
}

// Runs on the Rust worker thread: copy the JSON and hop to the GUI thread.
void Backend::callback(const char *json, void *user) {
    auto *self = static_cast<Backend *>(user);
    QByteArray data(json);
    QMetaObject::invokeMethod(
        self, [self, data] { emit self->event(QJsonDocument::fromJson(data).object()); },
        Qt::QueuedConnection);
}
