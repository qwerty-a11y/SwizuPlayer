#pragma once

#include "FileOperations.h"

class WindowsFileOperations : public FileOperations
{
public:
    RecycleCheck recycleAvailability(const QString &path, qint64 bytes) const override;
    bool moveToRecycleBin(const QString &path, QString *error = nullptr) override;
    bool removePermanently(const QString &path, QString *error = nullptr) override;
};
