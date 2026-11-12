#pragma once

#include "core/EngineConfig.h"

#include <QObject>
#include <QVariant>

/*! 界面偏好的持久化。

    themeMode、density、fadeMode 这类只跟观感有关的键都走这里，
    存在 QSettings 的 ui/ 组下。业务层不该知道它们的存在——
    需要某项设置时由组合根取出来传下去，而不是自己去读。 */
class UiSettings : public QObject
{
    Q_OBJECT
    Q_PROPERTY(bool recursiveScan READ recursiveScan WRITE setRecursiveScan
               NOTIFY recursiveScanChanged)
public:
    explicit UiSettings(QObject *parent = nullptr);

    Q_INVOKABLE QVariant value(const QString &key, const QVariant &defaultValue = {}) const;
    Q_INVOKABLE void setValue(const QString &key, const QVariant &value);

    /*! 导入时是否递归子目录。这一项跟文件扫描有关，存在 EngineConfig 里 */
    bool recursiveScan() const;
    void setRecursiveScan(bool on);

signals:
    void recursiveScanChanged();

private:
    bool m_recursiveScan = true;
};
