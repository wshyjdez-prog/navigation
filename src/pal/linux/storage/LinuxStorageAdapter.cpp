#include "LinuxStorageAdapter.h"

#include "OfflinePackageStore.h"
#include "SqliteDatabase.h"
#include "UserDataStore.h"

#include <utility>

namespace p1::storage {
namespace contracts = p1::contracts;
using contracts::StorageError;

LinuxStorageAdapter::LinuxStorageAdapter(contracts::StoragePaths paths)
    : paths_(std::move(paths)),
      database_(std::make_unique<SqliteDatabase>()),
      user_(std::make_unique<UserDataStore>(*database_)),
      offline_(std::make_unique<OfflinePackageStore>(paths_)) {}

LinuxStorageAdapter::~LinuxStorageAdapter() {
    close();
}

contracts::StoragePaths LinuxStorageAdapter::defaultPaths() {
    return contracts::StoragePaths::resolve();
}

bool LinuxStorageAdapter::open(contracts::StorageError* error) {
    std::lock_guard<std::mutex> lock(mutex_);
    if (opened_) return true;
    StorageError local;
    StorageError* target = error ? error : &local;
    target->clear();
    if (!paths_.isValid()) {
        *target = contracts::makeStorageError(contracts::StorageErrorCode::InvalidArgument,
                                              QStringLiteral("存储路径未初始化"));
        lastError_ = *target;
        return false;
    }
    if (!paths_.ensureDirectories(target)) {
        lastError_ = *target;
        return false;
    }
    if (!database_->open(paths_.databaseFile, target)) {
        lastError_ = *target;
        return false;
    }
    if (!user_->initialize(target)) {
        database_->close();
        lastError_ = *target;
        return false;
    }
    opened_ = true;
    lastError_.clear();
    return true;
}

void LinuxStorageAdapter::close() {
    std::lock_guard<std::mutex> lock(mutex_);
    opened_ = false;
    database_->close();
}

bool LinuxStorageAdapter::isOpen() const {
    std::lock_guard<std::mutex> lock(mutex_);
    return opened_;
}

const contracts::StoragePaths& LinuxStorageAdapter::paths() const {
    return paths_;
}

contracts::OfflineStore& LinuxStorageAdapter::offline() {
    return *offline_;
}

const contracts::OfflineStore& LinuxStorageAdapter::offline() const {
    return *offline_;
}

contracts::UserStore& LinuxStorageAdapter::user() {
    return *user_;
}

const contracts::UserStore& LinuxStorageAdapter::user() const {
    return *user_;
}

contracts::StorageError LinuxStorageAdapter::lastError() const {
    std::lock_guard<std::mutex> lock(mutex_);
    return lastError_;
}

SqliteDatabase& LinuxStorageAdapter::database() {
    return *database_;
}

const SqliteDatabase& LinuxStorageAdapter::database() const {
    return *database_;
}

std::unique_ptr<contracts::StorageAdapter> createLinuxStorageAdapter(
    const contracts::StoragePaths& paths) {
    const contracts::StoragePaths effective =
        paths.isValid() ? paths : LinuxStorageAdapter::defaultPaths();
    return std::make_unique<LinuxStorageAdapter>(effective);
}

} // namespace p1::storage
