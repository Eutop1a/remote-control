#pragma once

#include <QObject>
#include <QString>
#include <QList>
#include <QMetaType>

struct ClientRow {
    int     id = 0;
    QString pcName;
    QString userName;
    QString ip;
    bool    online = false;
    QString lastSeen;
};
Q_DECLARE_METATYPE(ClientRow)
Q_DECLARE_METATYPE(QList<ClientRow>)

class ServerController : public QObject {
    Q_OBJECT

public:
    class Impl;  // exposed only so file-local helpers in the .cpp can name it

    explicit ServerController(QObject* parent = nullptr);
    ~ServerController() override;

    bool start(const QString& host, quint16 port);
    void stop();
    bool isRunning() const;

    QList<ClientRow> snapshot() const;

    // All operations are asynchronous; results arrive via commandFinished /
    // commandOutput / screenshotReady signals.
    void remoteCmd(int clientId, const QString& command);
    void upload(int clientId, const QString& localPath, const QString& remotePath);
    void download(int clientId, const QString& remotePath, const QString& localPath);
    void screenshot(int clientId, const QString& savePath);
    void disconnect(int clientId);
    void terminate(int clientId);

signals:
    void started(bool ok, const QString& message);
    void stopped();
    void clientsChanged(const QList<ClientRow>& rows);
    void logMessage(const QString& line);
    void commandFinished(int clientId, const QString& action, bool ok, const QString& detail);
    void commandOutput(int clientId, const QString& text);
    void screenshotReady(int clientId, const QString& path);

private:
    Impl* d;
};
