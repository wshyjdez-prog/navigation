#pragma once
// 离线包来源读取器实现：本地镜像目录 / file:// URL（完全离线，无网络依赖）。
//
// G7/X07 的下载协议交付后，新增一个 PackageSourceReader 实现即可替换本类，
// OfflineStore::planUpdate()/updateFromSource() 与调用方代码都不需要改。
// 本类只读：不写来源目录，不在来源目录上做任何暂存。

#include "contracts/StorageAdapter.h"
#include "contracts/StorageTypes.h"

#include <QHash>
#include <QString>
#include <QVector>

#include <memory>
#include <mutex>

namespace p1::storage {

class LocalMirrorPackageSource final : public p1::contracts::PackageSourceReader {
public:
    explicit LocalMirrorPackageSource(QString rootDirectory);

    // 接受本地目录路径、file:///abs/path、file://localhost/abs/path。
    // http(s)/ftp 等网络来源返回 InvalidArgument（G7 协议未确认，本轮不引入网络依赖）；
    // 目录不存在返回 NotFound。
    static std::shared_ptr<LocalMirrorPackageSource> fromLocation(
        const QString& location, p1::contracts::StorageError* error = nullptr);

    QString describe() const override;
    QVector<p1::contracts::OfflinePackageInfo> listPackages(
        QStringList* problems = nullptr, p1::contracts::StorageError* error = nullptr) const override;
    bool packageInfo(const QString& packageId, p1::contracts::OfflinePackageInfo* info,
                     p1::contracts::StorageError* error = nullptr) const override;
    qint64 readRange(const QString& packageId, const QString& relativePath, qint64 offset,
                     QIODevice* destination, const p1::contracts::StorageCallbacks& callbacks,
                     int progressFrom, int progressTo,
                     p1::contracts::StorageError* error = nullptr) const override;

    const QString& rootDirectory() const { return root_; }

private:
    QString root_;
    // 清单缓存：镜像内容视为不可变，避免同一文件反复解析 manifest.json。
    mutable std::mutex mutex_;
    mutable QHash<QString, p1::contracts::OfflinePackageInfo> cache_;
};

} // namespace p1::storage
