#include "UiSettings.h"

#include <QSettings>

UiSettings::UiSettings(QObject *parent)
    : QObject(parent)
    , m_recursiveScan(EngineConfig::instance().import.recursiveScan)
{
}

QVariant UiSettings::value(const QString &key, const QVariant &defaultValue) const
{
    QSettings s;
    return s.value(QStringLiteral("ui/") + key, defaultValue);
}

void UiSettings::setValue(const QString &key, const QVariant &value)
{
    QSettings s;
    s.setValue(QStringLiteral("ui/") + key, value);
    s.sync();
}

bool UiSettings::recursiveScan() const
{
    return m_recursiveScan;
}

void UiSettings::setRecursiveScan(bool on)
{
    if (m_recursiveScan == on)
        return;

    m_recursiveScan = on;
    EngineConfig &cfg = EngineConfig::instance();
    cfg.import.recursiveScan = on;
    cfg.save();
    emit recursiveScanChanged();
}
