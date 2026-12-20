#include "MainWindow.h"

#include <QApplication>
#include <QCheckBox>
#include <QColor>
#include <QDateTime>
#include <QFileDialog>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QImage>
#include <QInputDialog>
#include <QIntValidator>
#include <QLabel>
#include <QLineEdit>
#include <QMessageBox>
#include <QPlainTextEdit>
#include <QPixmap>
#include <QPushButton>
#include <QSplitter>
#include <QTabWidget>
#include <QTableWidget>
#include <QTableWidgetItem>
#include <QTextBlock>
#include <QTextCursor>
#include <QVBoxLayout>
#include <QWidget>

MainWindow::MainWindow(QWidget* parent)
    : QMainWindow(parent), m_ctl(new ServerController(this)) {
    setWindowTitle(QStringLiteral("Lab Remote Console - 安全实验版"));
    resize(1280, 800);

    qApp->setStyleSheet(QStringLiteral(
        "QWidget { background:#151922; color:#e6e9ef; font-size:13px; }"
        "QLineEdit, QPlainTextEdit, QTableWidget { background:#1e2430; border:1px solid #2f3746; border-radius:4px; }"
        "QPushButton { background:#2d6cdf; border:none; border-radius:4px; padding:6px 12px; color:white; }"
        "QPushButton:hover { background:#3979e8; }"
        "QPushButton:disabled { background:#39404d; color:#8b93a1; }"
        "QTabWidget::pane { border:1px solid #2f3746; }"
        "QTabBar::tab { background:#202634; padding:6px 14px; border-top-left-radius:4px; border-top-right-radius:4px; }"
        "QTabBar::tab:selected { background:#2d6cdf; color:white; }"
    ));

    auto* root = new QWidget(this);
    setCentralWidget(root);
    auto* rootLayout = new QVBoxLayout(root);

    auto* splitter = new QSplitter(Qt::Horizontal, root);
    rootLayout->addWidget(splitter);

    // ---------------- Left: server + clients ----------------
    auto* left = new QWidget(splitter);
    auto* leftLayout = new QVBoxLayout(left);

    leftLayout->addWidget(new QLabel(QStringLiteral("服务端配置")));
    auto* hostRow = new QHBoxLayout;
    hostRow->addWidget(new QLabel(QStringLiteral("监听地址")));
    m_host = new QLineEdit(QStringLiteral("127.0.0.1"));
    hostRow->addWidget(m_host);
    leftLayout->addLayout(hostRow);

    auto* portRow = new QHBoxLayout;
    portRow->addWidget(new QLabel(QStringLiteral("端口")));
    m_port = new QLineEdit(QStringLiteral("65533"));
    m_port->setValidator(new QIntValidator(1, 65535, this));
    portRow->addWidget(m_port);
    leftLayout->addLayout(portRow);

    m_start = new QPushButton(QStringLiteral("启动服务端"));
    leftLayout->addWidget(m_start);

    m_status = new QLabel(QStringLiteral("未启动"));
    leftLayout->addWidget(m_status);

    m_cmdEnabled = new QCheckBox(QStringLiteral("启用远程命令（实验模式）"));
    m_cmdEnabled->setChecked(true);
    leftLayout->addWidget(m_cmdEnabled);

    leftLayout->addWidget(new QLabel(QStringLiteral("客户端列表")));
    m_clients = new QTableWidget(0, 6, left);
    m_clients->setHorizontalHeaderLabels({
        QStringLiteral("ID"), QStringLiteral("主机名"), QStringLiteral("用户"),
        QStringLiteral("IP"), QStringLiteral("状态"), QStringLiteral("心跳")
    });
    m_clients->horizontalHeader()->setSectionResizeMode(QHeaderView::Stretch);
    m_clients->setSelectionBehavior(QAbstractItemView::SelectRows);
    m_clients->setSelectionMode(QAbstractItemView::SingleSelection);
    m_clients->setEditTriggers(QAbstractItemView::NoEditTriggers);
    leftLayout->addWidget(m_clients, 1);

    // ---------------- Right: sessions + audit ----------------
    auto* right = new QWidget(splitter);
    auto* rightLayout = new QVBoxLayout(right);

    m_sessions = new QTabWidget(right);
    rightLayout->addWidget(m_sessions, 3);

    rightLayout->addWidget(new QLabel(QStringLiteral("审计日志（同时写入 serverui-audit.log）")));
    m_log = new QPlainTextEdit(right);
    m_log->setReadOnly(true);
    rightLayout->addWidget(m_log, 1);

    splitter->addWidget(left);
    splitter->addWidget(right);
    splitter->setStretchFactor(0, 1);
    splitter->setStretchFactor(1, 2);

    connect(m_start, &QPushButton::clicked, this, &MainWindow::onStartStop);
    connect(m_ctl, &ServerController::clientsChanged, this, &MainWindow::onClientsChanged);
    connect(m_ctl, &ServerController::logMessage, this, &MainWindow::onLog);
    connect(m_ctl, &ServerController::commandFinished, this, &MainWindow::onFinished);
    connect(m_ctl, &ServerController::commandOutput, this, &MainWindow::onOutput);
    connect(m_ctl, &ServerController::screenshotReady, this, &MainWindow::onScreenshot);
    connect(m_clients, &QTableWidget::itemSelectionChanged, this, &MainWindow::onSelectionChanged);
    connect(m_clients, &QTableWidget::cellDoubleClicked, this, [this](int row, int) {
        m_clients->selectRow(row);
        const int id = currentClientId();
        if (id > 0) ensureSession(id, QStringLiteral("客户端 %1").arg(id));
    });
    connect(m_ctl, &ServerController::started, this, [this](bool ok, const QString& msg) {
        m_status->setText(ok ? QStringLiteral("运行中") : QStringLiteral("启动失败：") + msg);
        m_start->setText(ok ? QStringLiteral("停止服务端") : QStringLiteral("启动服务端"));
    });
    connect(m_ctl, &ServerController::stopped, this, [this]() {
        m_status->setText(QStringLiteral("已停止"));
        m_start->setText(QStringLiteral("启动服务端"));
    });
}

MainWindow::~MainWindow() = default;

void MainWindow::onStartStop() {
    if (m_ctl->isRunning()) {
        m_ctl->stop();
        return;
    }

    const QString host = m_host->text().trimmed();
    bool ok = false;
    const quint16 port = m_port->text().toUShort(&ok);
    if (!ok || port == 0) {
        QMessageBox::warning(this, QStringLiteral("参数错误"), QStringLiteral("请输入有效端口（1-65535）。"));
        return;
    }

    if (host != QStringLiteral("127.0.0.1") && host != QStringLiteral("localhost")) {
        const auto answer = QMessageBox::question(
            this, QStringLiteral("非空回环地址"),
            QStringLiteral("实验版默认只监听 127.0.0.1。\n"
                           "继续监听 %1 表示你确认目标网络仅限授权实验环境。是否继续？").arg(host),
            QMessageBox::Yes | QMessageBox::No, QMessageBox::No);
        if (answer != QMessageBox::Yes) return;
    }

    m_ctl->start(host, port);
}

void MainWindow::onClientsChanged(const QList<ClientRow>& rows) {
    const int selectedId = currentClientId();

    m_clients->setRowCount(0);
    for (const ClientRow& r : rows) {
        const int row = m_clients->rowCount();
        m_clients->insertRow(row);
        m_clients->setItem(row, 0, new QTableWidgetItem(QString::number(r.id)));
        m_clients->setItem(row, 1, new QTableWidgetItem(r.pcName));
        m_clients->setItem(row, 2, new QTableWidgetItem(r.userName));
        m_clients->setItem(row, 3, new QTableWidgetItem(r.ip));
        m_clients->setItem(row, 4, new QTableWidgetItem(r.online ? QStringLiteral("在线") : QStringLiteral("离线")));
        m_clients->setItem(row, 5, new QTableWidgetItem(r.lastSeen));

        QTableWidgetItem* status = m_clients->item(row, 4);
        status->setForeground(r.online ? QColor(0x5ad18b) : QColor(0xe06c6c));
    }

    if (selectedId > 0) {
        for (int row = 0; row < m_clients->rowCount(); ++row) {
            if (m_clients->item(row, 0) && m_clients->item(row, 0)->text().toInt() == selectedId) {
                m_clients->selectRow(row);
                break;
            }
        }
    }
}

void MainWindow::onLog(const QString& line) {
    m_log->appendPlainText(line);
    while (m_log->document()->blockCount() > 500) {
        QTextBlock block = m_log->document()->firstBlock();
        if (!block.isValid()) break;
        QTextCursor cursor(block);
        cursor.select(QTextCursor::BlockUnderCursor);
        cursor.removeSelectedText();
        cursor.deleteChar();
    }
}

void MainWindow::onFinished(int clientId, const QString& action, bool ok, const QString& detail) {
    const QString ts = QDateTime::currentDateTime().toString(QStringLiteral("HH:mm:ss"));
    appendSessionText(clientId, QStringLiteral("[%1] %2 %3 - %4")
                                   .arg(ts, action, ok ? QStringLiteral("成功") : QStringLiteral("失败"), detail));
}

void MainWindow::onOutput(int clientId, const QString& text) {
    appendSessionText(clientId, text);
}

void MainWindow::onScreenshot(int clientId, const QString& path) {
    QImage image(path);
    if (image.isNull()) {
        appendSessionText(clientId, QStringLiteral("截图文件无法读取：") + path);
        return;
    }
    const QPixmap pixmap = QPixmap::fromImage(image).scaled(
        m_panes.value(clientId).preview->size(),
        Qt::KeepAspectRatio, Qt::SmoothTransformation);
    m_panes.value(clientId).preview->setPixmap(pixmap);
    appendSessionText(clientId, QStringLiteral("截图已保存：") + path);
}

void MainWindow::onSelectionChanged() {
    // Selection is only used when opening a session; no extra state needed.
}

int MainWindow::currentClientId() const {
    const int row = m_clients->currentRow();
    if (row < 0) return 0;
    QTableWidgetItem* item = m_clients->item(row, 0);
    return item ? item->text().toInt() : 0;
}

void MainWindow::confirmDangerous(const QString& message, std::function<void()> action) {
    const auto answer = QMessageBox::question(
        this, QStringLiteral("操作确认"), message,
        QMessageBox::Yes | QMessageBox::No, QMessageBox::No);
    if (answer == QMessageBox::Yes) action();
}

void MainWindow::appendSessionText(int clientId, const QString& text) {
    if (!m_panes.contains(clientId)) return;
    m_panes[clientId].output->appendPlainText(text);
}

void MainWindow::ensureSession(int clientId, const QString& title) {
    if (m_panes.contains(clientId)) {
        m_sessions->setCurrentWidget(m_panes[clientId].root);
        return;
    }

    auto* root = new QWidget(m_sessions);
    auto* layout = new QVBoxLayout(root);
    auto* tools = new QHBoxLayout;

    auto* cmdButton = new QPushButton(QStringLiteral("远程 CMD"));
    auto* uploadButton = new QPushButton(QStringLiteral("上传文件"));
    auto* downloadButton = new QPushButton(QStringLiteral("下载文件"));
    auto* screenshotButton = new QPushButton(QStringLiteral("截图"));
    auto* disconnectButton = new QPushButton(QStringLiteral("断开会话"));
    auto* terminateButton = new QPushButton(QStringLiteral("终止客户端"));

    tools->addWidget(cmdButton);
    tools->addWidget(uploadButton);
    tools->addWidget(downloadButton);
    tools->addWidget(screenshotButton);
    tools->addWidget(disconnectButton);
    tools->addWidget(terminateButton);
    layout->addLayout(tools);

    auto* output = new QPlainTextEdit(root);
    output->setReadOnly(true);
    output->setPlaceholderText(QStringLiteral("命令输出与操作状态"));
    layout->addWidget(output, 3);

    auto* preview = new QLabel(QStringLiteral("截图预览"), root);
    preview->setAlignment(Qt::AlignCenter);
    preview->setMinimumHeight(200);
    layout->addWidget(preview, 2);

    m_sessions->addTab(root, title);
    m_panes.insert(clientId, SessionPane{ root, output, preview });
    m_sessions->setCurrentWidget(root);

    connect(cmdButton, &QPushButton::clicked, this, [this, clientId]() {
        if (!m_cmdEnabled->isChecked()) {
            QMessageBox::information(this, QStringLiteral("已禁用"),
                                     QStringLiteral("请先勾选“启用远程命令（实验模式）”。"));
            return;
        }
        bool ok = false;
        const QString command = QInputDialog::getText(
            this, QStringLiteral("远程 CMD"), QStringLiteral("命令："),
            QLineEdit::Normal, QString(), &ok);
        if (ok && !command.trimmed().isEmpty()) {
            confirmDangerous(QStringLiteral("确定在客户端 #%1 执行：\n%2").arg(clientId).arg(command),
                             [this, clientId, command]() { m_ctl->remoteCmd(clientId, command); });
        }
    });

    connect(uploadButton, &QPushButton::clicked, this, [this, clientId]() {
        const QString local = QFileDialog::getOpenFileName(this, QStringLiteral("选择本地文件"));
        if (local.isEmpty()) return;
        bool ok = false;
        const QString remote = QInputDialog::getText(
            this, QStringLiteral("上传目标路径"), QStringLiteral("客户端目标路径："),
            QLineEdit::Normal, local.mid(local.lastIndexOf('/') + 1), &ok);
        if (ok && !remote.trimmed().isEmpty()) {
            confirmDangerous(QStringLiteral("确定上传 %1 到客户端 #%2 的 %3？").arg(local).arg(clientId).arg(remote),
                             [this, clientId, local, remote]() { m_ctl->upload(clientId, local, remote); });
        }
    });

    connect(downloadButton, &QPushButton::clicked, this, [this, clientId]() {
        bool ok = false;
        const QString remote = QInputDialog::getText(
            this, QStringLiteral("下载源文件"), QStringLiteral("客户端文件路径："),
            QLineEdit::Normal, QString(), &ok);
        if (!ok || remote.trimmed().isEmpty()) return;
        const QString local = QFileDialog::getSaveFileName(this, QStringLiteral("保存到本地"));
        if (local.isEmpty()) return;
        confirmDangerous(QStringLiteral("确定从客户端 #%1 下载 %2 并保存到 %3？")
                             .arg(clientId).arg(remote).arg(local),
                         [this, clientId, remote, local]() { m_ctl->download(clientId, remote, local); });
    });

    connect(screenshotButton, &QPushButton::clicked, this, [this, clientId]() {
        const QString path = QFileDialog::getSaveFileName(
            this, QStringLiteral("截图保存路径"), QStringLiteral("screenshot.bmp"),
            QStringLiteral("BMP (*.bmp)"));
        if (path.isEmpty()) return;
        confirmDangerous(QStringLiteral("确定请求客户端 #%1 截图？").arg(clientId),
                         [this, clientId, path]() { m_ctl->screenshot(clientId, path); });
    });

    connect(disconnectButton, &QPushButton::clicked, this, [this, clientId]() {
        confirmDangerous(QStringLiteral("确定结束客户端 #%1 当前会话？客户端将重新连接。").arg(clientId),
                         [this, clientId]() { m_ctl->disconnect(clientId); });
    });

    connect(terminateButton, &QPushButton::clicked, this, [this, clientId]() {
        confirmDangerous(QStringLiteral("警告：将终止客户端 #%1 进程。\n"
                                       "实验室安全版不会删除任何文件。是否继续？").arg(clientId),
                         [this, clientId]() { m_ctl->terminate(clientId); });
    });
}
