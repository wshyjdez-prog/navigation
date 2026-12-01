#pragma once
// StorageAdapter 内部文件系统工具：流式哈希/复制、原子写、路径安全与目录管理。
// 不属于公共契约，仅供 src/pal/linux/storage/ 与测试使用。

#include "contracts/StorageTypes.h"

#include <QByteArray>
#include <QString>
#include <QStringList>

namespace p1::storage {

using p1::contracts::StorageCallbacks;
using p1::contracts::StorageError;
using p1::contracts::StorageErrorCode;
using p1::contracts::makeStorageError;

constexpr int kStorageMaxRelativePathBytes = 4096;
constexpr int kStorageMaxPathSegmentBytes = 255;
constexpr qint64 kStorageReadChunkBytes = 1024 * 1024;

QString sha256Hex(const QByteArray& data);
QString currentUtcIso8601();

// 小写十六进制 SHA-256；失败返回空字符串并写 error。
QString sha256File(const QString& path, qint64* bytes, const StorageCallbacks& callbacks,
                   int progressFrom, int progressTo, StorageError* error);

struct CopyFileRequest {
    QString source;
    QString destination;
    QString label;       // 进度/错误中展示的包内路径
    QString expectedSha256;
    qint64 expectedBytes = -1; // <0 表示不校验长度
    int progressFrom = 0;
    int progressTo = 100;
};

// 单遍读源文件：同时写目标、计算 SHA-256、按字节报告进度并轮询取消。
// 任何失败都会删除不完整的目标文件。actualSha256 返回实际写入内容的哈希。
bool copyFileHashed(const CopyFileRequest& request, const StorageCallbacks& callbacks,
                    qint64* copiedBytes, QString* actualSha256, StorageError* error);

// QSaveFile 原子写；覆盖已有文件时要么得到新内容，要么保留旧内容。
bool writeFileAtomic(const QString& path, const QByteArray& data, StorageError* error);

bool ensureDirectory(const QString& path, StorageError* error);
bool removeTree(const QString& path, StorageError* error);

// 原子发布：staging 与 target 必须同一父目录。target 已存在时：
// replaceExisting=false 返回 AlreadyExists 并删除 staging；
// true 先把 target 改名为隐藏备份，再把 staging 改名为 target，失败则回滚。
bool publishDirectory(const QString& staging, const QString& target, bool replaceExisting,
                      StorageError* error);

// 相对路径规则：1..4096 字节、'/' 分隔、禁止绝对路径/反斜杠/盘符/控制字符/
// 空段/"."/".."/Windows 保留名，段长 <=255。
bool isSafeRelativePath(const QString& path, QString* reason = nullptr);

// 词法包含检查（目标可以尚不存在）；两侧都先 absoluteFilePath + cleanPath。
bool isPathInsideLexical(const QString& root, const QString& candidate);
// 真实路径包含检查（目标必须存在）；符号链接会被解析，用于读取前的兜底。
bool isPathInsideCanonical(const QString& root, const QString& candidate);

QString uniqueSuffix();
qint64 currentTimeMs();

} // namespace p1::storage
