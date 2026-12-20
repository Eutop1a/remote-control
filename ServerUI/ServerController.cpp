#include "ServerController.h"

#include "../Server/MyServer.h"
#include "../Common/Protocol.h"
#include "../Common/Command.h"

#include <QCoreApplication>
#include <QDateTime>
#include <QFile>
#include <QHash>
#include <QList>
#include <QMutexLocker>
#include <QMetaObject>
#include <QByteArray>

#include <algorithm>
#include <atomic>
#include <functional>
#include <memory>
#include <string>

#define HEARTBEAT_TIME 30000  // ms, must match client

struct ClientEntry {
    int             id = 0;
    MySocket*       socket = nullptr;
    PCMsg           msg = {};
    std::atomic_bool alive{ true };
    std::atomic_bool busy{ false };
    HANDLE          stopEvent = nullptr;
    HANDLE          hbThread = nullptr;
    qint64          lastSeenMs = 0;

    ~ClientEntry() {
        if (stopEvent) CloseHandle(stopEvent);
        if (hbThread) CloseHandle(hbThread);
        delete socket;
    }
};

using ClientPtr = std::shared_ptr<ClientEntry>;

struct ThreadCtx {
    ServerController* q = nullptr;
    ServerController::Impl* d = nullptr;
    ClientPtr         client;
};

struct CommandCtx {
    ServerController* q = nullptr;
    ServerController::Impl* d = nullptr;
    int               id = 0;
    QString           action;
    ClientPtr         client;
    std::function<bool(ClientEntry*, QString&)> work;
};

class ServerController::Impl {
public:
    CRITICAL_SECTION      cs = {};
    bool                  csInitialized = false;
    MySocket*             listener = nullptr;
    std::atomic_bool      running{ false };
    HANDLE                acceptThread = nullptr;
    QMutex                mutex;
    QHash<int, ClientPtr> clients;
    std::atomic<int>      nextId{ 0 };
    QString               auditPath;
};

static void spawnThread(LPTHREAD_START_ROUTINE fn, LPVOID ctx) {
    HANDLE h = CreateThread(NULL, 0, fn, ctx, 0, NULL);
    if (h) CloseHandle(h);
}

static QString nowString() {
    return QDateTime::currentDateTime().toString(QStringLiteral("yyyy-MM-dd HH:mm:ss.zzz"));
}

static void emitClientsChanged(ServerController* q) {
    QMetaObject::invokeMethod(q, [q]() {
        emit q->clientsChanged(q->snapshot());
    }, Qt::QueuedConnection);
}

static void writeAudit(ServerController::Impl* d, ServerController* q,
                       const QString& who, const QString& action,
                       bool ok, const QString& detail) {
    const QString line = QStringLiteral("[%1] %2 | %3 | %4 | %5")
        .arg(nowString())
        .arg(who)
        .arg(action)
        .arg(ok ? QStringLiteral("OK") : QStringLiteral("FAIL"))
        .arg(detail);

    QMetaObject::invokeMethod(q, [q, line]() {
        emit q->logMessage(line);
    }, Qt::QueuedConnection);

    QFile f(d->auditPath);
    if (f.open(QIODevice::Append | QIODevice::Text)) {
        f.write((line + QStringLiteral("\n")).toUtf8());
        f.close();
    }
}

static DWORD WINAPI HeartBeatThread(LPVOID p) {
    std::unique_ptr<ThreadCtx> guard(static_cast<ThreadCtx*>(p));
    ServerController* q = guard->q;
    ServerController::Impl* d = guard->d;
    ClientPtr e = guard->client;

    while (e->alive.load() && d->running.load()) {
        if (WaitForSingleObject(e->stopEvent, HEARTBEAT_TIME) == WAIT_OBJECT_0) break;
        if (e->busy.load()) continue;

        UINT32 magic = 0;
        const bool ok = Protocol::RecvUint32(
            e->socket->GetConn(), e->socket->GetCS(), &magic);
        if (!ok || magic != PACKET_MAGIC) {
            e->alive = false;
            e->lastSeenMs = QDateTime::currentMSecsSinceEpoch();
            emitClientsChanged(q);
            writeAudit(d, q, QStringLiteral("client#%1").arg(e->id),
                       QStringLiteral("HEARTBEAT_LOST"), false,
                       QStringLiteral("connection closed"));
            break;
        }

        e->lastSeenMs = QDateTime::currentMSecsSinceEpoch();
        emitClientsChanged(q);
    }
    return 0;
}

static DWORD WINAPI AcceptThread(LPVOID p) {
    std::unique_ptr<ThreadCtx> guard(static_cast<ThreadCtx*>(p));
    ServerController* q = guard->q;
    ServerController::Impl* d = guard->d;

    while (d->running.load()) {
        SOCKET clientSock = INVALID_SOCKET;
        sockaddr_in remote = {};
        if (!d->listener || !d->listener->Accept(&clientSock, &remote)) continue;

        MySocket* sock = new MySocket;
        sock->InitFromClientSocket(d->cs, clientSock);

        PCMsg msg = {};
        if (!sock->RecvMsg(&msg)) {
            delete sock;
            continue;
        }

        ClientPtr e = std::make_shared<ClientEntry>();
        e->id = d->nextId.fetch_add(1) + 1;
        e->socket = sock;
        e->msg = msg;
        e->lastSeenMs = QDateTime::currentMSecsSinceEpoch();
        e->stopEvent = CreateEventW(NULL, TRUE, FALSE, NULL);

        {
            QMutexLocker locker(&d->mutex);
            d->clients.insert(e->id, e);
        }

        e->hbThread = CreateThread(NULL, 0, HeartBeatThread,
                                   new ThreadCtx{ q, d, e }, 0, NULL);

        emitClientsChanged(q);
        writeAudit(d, q, QStringLiteral("client#%1").arg(e->id),
                   QStringLiteral("CONNECT"), true,
                   QString::fromUtf8(msg.IP));
    }
    return 0;
}

static DWORD WINAPI CommandThread(LPVOID p) {
    std::unique_ptr<CommandCtx> guard(static_cast<CommandCtx*>(p));
    ServerController* q = guard->q;
    ServerController::Impl* d = guard->d;
    const int id = guard->id;
    const QString action = guard->action;
    ClientPtr e = guard->client;

    QString detail;
    bool ok = false;
    e->busy = true;
    try {
        ok = guard->work(e.get(), detail);
    }
    catch (...) {
        ok = false;
        detail = QStringLiteral("unexpected exception");
    }
    e->busy = false;

    QMetaObject::invokeMethod(q, [q, id, action, ok, detail]() {
        emit q->commandFinished(id, action, ok, detail);
    }, Qt::QueuedConnection);

    writeAudit(d, q, QStringLiteral("client#%1").arg(id), action, ok, detail);
    return 0;
}

static ClientPtr findClient(ServerController::Impl* d, int id) {
    QMutexLocker locker(&d->mutex);
    return d->clients.value(id);
}

ServerController::ServerController(QObject* parent)
    : QObject(parent), d(new Impl) {
    qRegisterMetaType<ClientRow>("ClientRow");
    qRegisterMetaType<QList<ClientRow>>("QList<ClientRow>");
    d->auditPath = QCoreApplication::applicationDirPath()
                   + QStringLiteral("/serverui-audit.log");
}

ServerController::~ServerController() {
    stop();
    delete d;
}

bool ServerController::isRunning() const {
    return d->running.load();
}

bool ServerController::start(const QString& host, quint16 port) {
    if (d->running.load()) return false;

    const QByteArray hostBytes = host.toUtf8();
    InitializeCriticalSection(&d->cs);
    d->csInitialized = true;

    d->listener = new MySocket;
    if (!d->listener->SocketInit(d->cs)
        || !d->listener->Listen(port, hostBytes.constData())) {
        const QString msg = QStringLiteral("无法监听 %1:%2，请检查端口占用或绑定地址")
                                .arg(host).arg(port);
        delete d->listener;
        d->listener = nullptr;
        DeleteCriticalSection(&d->cs);
        d->csInitialized = false;
        QMetaObject::invokeMethod(this, [this, msg]() {
            emit started(false, msg);
        }, Qt::QueuedConnection);
        return false;
    }

    d->running = true;
    d->acceptThread = CreateThread(NULL, 0, AcceptThread,
                                   new ThreadCtx{ this, d, nullptr }, 0, NULL);

    writeAudit(d, this, QStringLiteral("SERVER"), QStringLiteral("START"), true,
               host + QStringLiteral(":") + QString::number(port));
    QMetaObject::invokeMethod(this, [this]() {
        emit started(true, QStringLiteral("服务端已启动"));
    }, Qt::QueuedConnection);
    return true;
}

void ServerController::stop() {
    if (!d->running.load() && !d->listener) return;

    d->running = false;
    if (d->listener) {
        d->listener->Free();
        delete d->listener;
        d->listener = nullptr;
    }
    if (d->acceptThread) {
        WaitForSingleObject(d->acceptThread, 2000);
        CloseHandle(d->acceptThread);
        d->acceptThread = nullptr;
    }

    {
        QMutexLocker locker(&d->mutex);
        for (auto it = d->clients.begin(); it != d->clients.end(); ++it) {
            ClientPtr e = it.value();
            e->alive = false;
            if (e->stopEvent) SetEvent(e->stopEvent);
            if (e->hbThread) {
                WaitForSingleObject(e->hbThread, 2000);
                CloseHandle(e->hbThread);
                e->hbThread = nullptr;
            }
            delete e->socket;
            e->socket = nullptr;
        }
        d->clients.clear();
    }

    if (d->csInitialized) {
        DeleteCriticalSection(&d->cs);
        d->csInitialized = false;
    }

    emitClientsChanged(this);
    writeAudit(d, this, QStringLiteral("SERVER"), QStringLiteral("STOP"), true,
               QStringLiteral("listener closed"));
    QMetaObject::invokeMethod(this, [this]() {
        emit stopped();
    }, Qt::QueuedConnection);
}

QList<ClientRow> ServerController::snapshot() const {
    QMutexLocker locker(&d->mutex);
    QList<ClientRow> rows;
    for (auto it = d->clients.constBegin(); it != d->clients.constEnd(); ++it) {
        ClientPtr e = it.value();
        ClientRow r;
        r.id = e->id;
        r.pcName = QString::fromUtf8(e->msg.PCName);
        r.userName = QString::fromUtf8(e->msg.UserName);
        r.ip = QString::fromUtf8(e->msg.IP);
        r.online = e->alive.load();
        r.lastSeen = QDateTime::fromMSecsSinceEpoch(e->lastSeenMs)
                         .toString(QStringLiteral("HH:mm:ss"));
        rows.append(r);
    }
    std::sort(rows.begin(), rows.end(), [](const ClientRow& a, const ClientRow& b) {
        return a.id < b.id;
    });
    return rows;
}

void ServerController::remoteCmd(int clientId, const QString& command) {
    ClientPtr e = findClient(d, clientId);
    if (!e) return;

    auto* ctx = new CommandCtx{
        this, d, clientId, QStringLiteral("REMOTE_CMD"), e,
        [this, command](ClientEntry* c, QString& detail) -> bool {
            const std::wstring ws = command.toStdWString();
            if (!c->socket->SendUint32((UINT32)CMD)) {
                detail = QStringLiteral("发送命令失败");
                return false;
            }
            if (!c->socket->SendString(ws.c_str())) {
                detail = QStringLiteral("发送命令内容失败");
                return false;
            }

            wchar_t* err = nullptr;
            if (!c->socket->RecvStatus(&err)) {
                if (err) {
                    detail = QString::fromWCharArray(err);
                    delete[] err;
                }
                else {
                    detail = QStringLiteral("网络错误：未收到状态");
                }
                return false;
            }

            wchar_t* result = nullptr;
            if (!c->socket->RecvString(&result)) {
                detail = QStringLiteral("接收命令输出失败");
                return false;
            }
            const QString output = QString::fromWCharArray(result);
            delete[] result;

            QMetaObject::invokeMethod(this, [this, id = c->id, output]() {
                emit commandOutput(id, output);
            }, Qt::QueuedConnection);

            detail = QStringLiteral("ok");
            return true;
        }
    };
    spawnThread(CommandThread, ctx);
}

void ServerController::upload(int clientId, const QString& localPath, const QString& remotePath) {
    ClientPtr e = findClient(d, clientId);
    if (!e) return;

    auto* ctx = new CommandCtx{
        this, d, clientId, QStringLiteral("UPLOAD"), e,
        [localPath, remotePath](ClientEntry* c, QString& detail) -> bool {
            const std::wstring remote = remotePath.toStdWString();
            const std::wstring local = localPath.toStdWString();

            if (!c->socket->SendUint32((UINT32)UPLOAD)
                || !c->socket->SendString(remote.c_str())) {
                detail = QStringLiteral("发送上传指令失败");
                return false;
            }

            wchar_t err[512] = {};
            if (!c->socket->SendFileFromDisk(local.c_str(), err, 512)) {
                detail = QString::fromWCharArray(err);
                return false;
            }

            wchar_t* remoteErr = nullptr;
            if (!c->socket->RecvStatus(&remoteErr)) {
                if (remoteErr) {
                    detail = QString::fromWCharArray(remoteErr);
                    delete[] remoteErr;
                }
                else {
                    detail = QStringLiteral("客户端未确认上传");
                }
                return false;
            }

            detail = localPath;
            return true;
        }
    };
    spawnThread(CommandThread, ctx);
}

void ServerController::download(int clientId, const QString& remotePath, const QString& localPath) {
    ClientPtr e = findClient(d, clientId);
    if (!e) return;

    auto* ctx = new CommandCtx{
        this, d, clientId, QStringLiteral("DOWNLOAD"), e,
        [remotePath, localPath](ClientEntry* c, QString& detail) -> bool {
            const std::wstring remote = remotePath.toStdWString();
            const std::wstring local = localPath.toStdWString();

            if (!c->socket->SendUint32((UINT32)DOWNLOAD)
                || !c->socket->SendString(remote.c_str())) {
                detail = QStringLiteral("发送下载指令失败");
                return false;
            }

            wchar_t* err = nullptr;
            if (!c->socket->RecvStatus(&err)) {
                if (err) {
                    detail = QString::fromWCharArray(err);
                    delete[] err;
                }
                else {
                    detail = QStringLiteral("网络错误");
                }
                return false;
            }

            wchar_t saveErr[512] = {};
            if (!c->socket->RecvFileToDisk(local.c_str(), saveErr, 512)) {
                detail = QString::fromWCharArray(saveErr);
                return false;
            }

            detail = localPath;
            return true;
        }
    };
    spawnThread(CommandThread, ctx);
}

void ServerController::screenshot(int clientId, const QString& savePath) {
    ClientPtr e = findClient(d, clientId);
    if (!e) return;

    auto* ctx = new CommandCtx{
        this, d, clientId, QStringLiteral("SCREENSHOT"), e,
        [this, savePath](ClientEntry* c, QString& detail) -> bool {
            if (!c->socket->SendUint32((UINT32)SCREENSHOT)) {
                detail = QStringLiteral("发送截图指令失败");
                return false;
            }

            wchar_t* err = nullptr;
            if (!c->socket->RecvStatus(&err)) {
                if (err) {
                    detail = QString::fromWCharArray(err);
                    delete[] err;
                }
                else {
                    detail = QStringLiteral("网络错误");
                }
                return false;
            }

            const std::wstring local = savePath.toStdWString();
            wchar_t saveErr[512] = {};
            if (!c->socket->RecvFileToDisk(local.c_str(), saveErr, 512)) {
                detail = QString::fromWCharArray(saveErr);
                return false;
            }

            QMetaObject::invokeMethod(this, [this, id = c->id, savePath]() {
                emit screenshotReady(id, savePath);
            }, Qt::QueuedConnection);

            detail = savePath;
            return true;
        }
    };
    spawnThread(CommandThread, ctx);
}

void ServerController::disconnect(int clientId) {
    ClientPtr e = findClient(d, clientId);
    if (!e) return;

    auto* ctx = new CommandCtx{
        this, d, clientId, QStringLiteral("DISCONNECT"), e,
        [](ClientEntry* c, QString& detail) -> bool {
            if (!c->socket->SendUint32((UINT32)SUICIDE)) {
                detail = QStringLiteral("发送断开指令失败");
                return false;
            }
            detail = QStringLiteral("session ended");
            return true;
        }
    };
    spawnThread(CommandThread, ctx);
}

void ServerController::terminate(int clientId) {
    ClientPtr e = findClient(d, clientId);
    if (!e) return;

    auto* ctx = new CommandCtx{
        this, d, clientId, QStringLiteral("TERMINATE"), e,
        [](ClientEntry* c, QString& detail) -> bool {
            if (!c->socket->SendUint32((UINT32)KILL)) {
                detail = QStringLiteral("发送终止指令失败");
                return false;
            }
            c->alive = false;
            detail = QStringLiteral("client process terminated (no files deleted)");
            return true;
        }
    };
    spawnThread(CommandThread, ctx);
}
