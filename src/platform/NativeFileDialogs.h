#pragma once

#include <QList>
#include <QObject>
#include <QString>
#include <QUrl>

/*! Linux 下调用系统原生文件对话框（Qt Widgets QFileDialog，经 KDE 平台主题 /
   portal 或 GTK 原生实现）；其他平台返回空值，由 QML 继续使用 QtQuick.Dialogs。 */
class NativeFileDialogs : public QObject
{
    Q_OBJECT
public:
    explicit NativeFileDialogs(QObject *parent = nullptr);

    Q_INVOKABLE QUrl openImage(const QString &title);
    Q_INVOKABLE QUrl openFile(const QString &title, const QString &filter);
    Q_INVOKABLE QList<QUrl> openFiles(const QString &title, const QString &filter);
    Q_INVOKABLE QUrl openDirectory(const QString &title);
};
