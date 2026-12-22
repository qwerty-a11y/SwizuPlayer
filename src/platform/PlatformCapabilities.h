#pragma once

#include <QObject>
#include <QString>

/*! 运行环境能力探测。

    QML 用它隐藏/禁用当前窗口系统或桌面环境明确不支持的功能，C++ 平台后端
    用它决定是否发起请求。所有不支持的原因都带可读文本并写入日志，便于排查。 */
class PlatformCapabilities : public QObject
{
    Q_OBJECT
    Q_PROPERTY(QString platformName READ platformName CONSTANT)
    Q_PROPERTY(bool isWayland READ isWayland CONSTANT)
    Q_PROPERTY(bool isX11 READ isX11 CONSTANT)
    Q_PROPERTY(bool layerShellAvailable READ layerShellAvailable CONSTANT)
    Q_PROPERTY(QString layerShellUnavailableReason READ layerShellUnavailableReason CONSTANT)
    Q_PROPERTY(bool blurAvailable READ blurAvailable CONSTANT)
    Q_PROPERTY(QString blurUnavailableReason READ blurUnavailableReason CONSTANT)
    Q_PROPERTY(QString blurBackend READ blurBackend CONSTANT)

public:
    static PlatformCapabilities *instance();

    QString platformName() const { return m_platformName; }
    bool isWayland() const { return m_isWayland; }
    bool isX11() const { return m_isX11; }
    bool layerShellAvailable() const { return m_layerShellAvailable; }
    QString layerShellUnavailableReason() const { return m_layerShellUnavailableReason; }
    bool blurAvailable() const { return m_blurAvailable; }
    QString blurUnavailableReason() const { return m_blurUnavailableReason; }
    QString blurBackend() const { return m_blurBackend; }

private:
    explicit PlatformCapabilities(QObject *parent = nullptr);
    void detect();

    QString m_platformName;
    bool m_isWayland = false;
    bool m_isX11 = false;
    bool m_layerShellAvailable = false;
    QString m_layerShellUnavailableReason;
    bool m_blurAvailable = false;
    QString m_blurUnavailableReason;
    QString m_blurBackend;
};
