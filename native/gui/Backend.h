// Qt wrapper around the Rust backend: JSON events arrive as a signal on the GUI thread.
#pragma once

#include <QJsonObject>
#include <QObject>

class Backend : public QObject {
    Q_OBJECT
public:
    explicit Backend(QObject *parent = nullptr);
    ~Backend() override;

    void start();                       // after connecting to event()
    void send(const QJsonObject &cmd);  // {"cmd": "...", ...}
    void command(const QString &name, QJsonObject args = {});
    void stop();

signals:
    void event(const QJsonObject &e);

private:
    static void callback(const char *json, void *user);
    void *handle_ = nullptr;
};
