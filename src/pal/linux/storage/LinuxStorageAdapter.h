#pragma once
// StorageAdapter 的 Linux 实现：SQLite（用户数据）+ 本地文件系统（离线包）。
// 组合 OfflinePackageStore 与 UserDataStore；生命周期与线程约定见
// include/contracts/StorageAdapter.h。

#include "contracts/StorageAdapter.h"
#include "contracts/StorageTypes.h"

#include <memory>
#include <mutex>

namespace p1::storage {

class SqliteDatabase;
class UserDataStore;
class OfflinePackageStore;

class LinuxStorageAdapter final : public p1::contracts::StorageAdapter {
public:
    explicit LinuxStorageAdapter(p1::contracts::StoragePaths paths);
    ~LinuxStorageAdapter() override;
    LinuxStorageAdapter(const LinuxStorageAdapter&) = delete;
    LinuxStorageAdapter& operator=(const LinuxStorageAdapter&) = delete;

    // QStandardPaths 默认布局（见 StoragePaths::resolve）。
    static p1::contracts::StoragePaths defaultPaths();

    bool open(p1::contracts::StorageError* error = nullptr) override;
    void close() override;
    bool isOpen() const override;

    const p1::contracts::StoragePaths& paths() const override;
    p1::contracts::OfflineStore& offline() override;
    const p1::contracts::OfflineStore& offline() const override;
    p1::contracts::UserStore& user() override;
    const p1::contracts::UserStore& user() const override;
    p1::contracts::StorageError lastError() const override;

    // 供 CLI/诊断与测试使用；不属于公共契约。
    SqliteDatabase& database();
    const SqliteDatabase& database() const;

private:
    p1::contracts::StoragePaths paths_;
    mutable std::mutex mutex_;
    std::unique_ptr<SqliteDatabase> database_;
    std::unique_ptr<UserDataStore> user_;
    std::unique_ptr<OfflinePackageStore> offline_;
    p1::contracts::StorageError lastError_;
    bool opened_ = false;
};

// 便捷工厂：paths 无效时使用 defaultPaths()。
std::unique_ptr<p1::contracts::StorageAdapter> createLinuxStorageAdapter(
    const p1::contracts::StoragePaths& paths = p1::contracts::StoragePaths());

} // namespace p1::storage
