#pragma once

#include <QString>

#include <memory>

/*! 文件系统操作的平台接口。

    删除、回收站能力判断、卷标识这些语义各平台不同，调用方只依赖这里。
    约束：moveToRecycleBin 只允许把文件送进系统回收站；做不到时返回 false，
    绝不重试成永久删除。只有用户明确选择以后才调用 removePermanently。 */
struct RecycleCheck {
    enum State { Available, Unavailable, Unknown };

    State state = Unknown;
    QString volumeId;     //!< 稳定的卷标识，用来把同一介质的提示合并成一次
    QString volumeLabel;  //!< 给界面看的卷名，例如 G 盘
    QString reason;       //!< 为什么不能安全回收

    bool available() const { return state == Available; }
};

class FileOperations
{
public:
    virtual ~FileOperations() = default;

    /*! 检查该文件所在卷当前能否可靠地送入系统回收站。
        只读检查，不修改系统回收站设置。 */
    virtual RecycleCheck recycleAvailability(const QString &path, qint64 bytes) const = 0;

    /*! 只做回收语义的移动。失败时文件应留在原处。 */
    virtual bool moveToRecycleBin(const QString &path, QString *error = nullptr) = 0;

    /*! 永久删除。仅用于用户明确选择的介质/文件，不属于普通查重清理路径。 */
    virtual bool removePermanently(const QString &path, QString *error = nullptr) = 0;

    static std::unique_ptr<FileOperations> create();
};
