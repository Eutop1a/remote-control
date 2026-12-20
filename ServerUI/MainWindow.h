#pragma once

#include <QMainWindow>
#include <QList>
#include <QMap>
#include <functional>

#include "ServerController.h"

class QTableWidget;
class QPlainTextEdit;
class QLineEdit;
class QLabel;
class QPushButton;
class QCheckBox;
class QTabWidget;

struct SessionPane {
    QWidget*        root = nullptr;
    QPlainTextEdit* output = nullptr;
    QLabel*         preview = nullptr;
};

class MainWindow : public QMainWindow {
    Q_OBJECT

public:
    explicit MainWindow(QWidget* parent = nullptr);
    ~MainWindow() override;

private slots:
    void onStartStop();
    void onClientsChanged(const QList<ClientRow>& rows);
    void onLog(const QString& line);
    void onFinished(int clientId, const QString& action, bool ok, const QString& detail);
    void onOutput(int clientId, const QString& text);
    void onScreenshot(int clientId, const QString& path);
    void onSelectionChanged();

private:
    void ensureSession(int clientId, const QString& title);
    void appendSessionText(int clientId, const QString& text);
    int  currentClientId() const;
    void confirmDangerous(const QString& message, std::function<void()> action);

    ServerController*     m_ctl = nullptr;
    QLineEdit*            m_host = nullptr;
    QLineEdit*            m_port = nullptr;
    QPushButton*          m_start = nullptr;
    QLabel*               m_status = nullptr;
    QCheckBox*            m_cmdEnabled = nullptr;
    QTableWidget*         m_clients = nullptr;
    QTabWidget*           m_sessions = nullptr;
    QPlainTextEdit*       m_log = nullptr;
    QMap<int, SessionPane> m_panes;
};
