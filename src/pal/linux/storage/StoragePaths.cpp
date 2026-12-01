#include "contracts/StorageTypes.h"

#include "StorageIo.h"

#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QStandardPaths>
#include <QStringList>

namespace p1::contracts {
namespace {

QString cleanAbsolutePath(const QString& path) {
    if (path.isEmpty()) return QString();
    return QDir::cleanPath(QDir::fromNativeSeparators(path));
}

Qt::CaseSensitivity pathCaseSensitivity() {
#ifdef Q_OS_WIN
    return Qt::CaseInsensitive;
#else
    return Qt::CaseSensitive;
#endif
}

void appendUnique(QStringList* list, const QString& path) {
    const QString cleaned = cleanAbsolutePath(path);
    if (cleaned.isEmpty()) return;
    for (const QString& existing : *list) {
        if (existing.compare(cleaned, pathCaseSensitivity()) == 0) return;
    }
    list->append(cleaned);
}

void tightenDirectoryPermissions(const QString& path) {
#ifdef Q_OS_UNIX
    QFile::setPermissions(path, QFileDevice::ReadOwner | QFileDevice::WriteOwner | QFileDevice::ExeOwner);
#else
    Q_UNUSED(path);
#endif
}

} // namespace

StoragePaths StoragePaths::resolve(const QString& dataRootOverride, const QStringList& extraBundledRoots) {
    StoragePaths paths;
    QString root = dataRootOverride;
    if (root.isEmpty()) root = qEnvironmentVariable("P1_STORAGE_DATA_DIR");
    if (root.isEmpty()) root = QStandardPaths::writableLocation(QStandardPaths::AppLocalDataLocation);
    if (root.isEmpty()) root = QDir::homePath() + QStringLiteral("/.local/share/p1-navigation");
    paths.dataRoot = cleanAbsolutePath(root);
    paths.databaseFile = paths.dataRoot + QStringLiteral("/storage.db");
    paths.userPackageRoot = paths.dataRoot + QStringLiteral("/offline");

    QString cache = QStandardPaths::writableLocation(QStandardPaths::CacheLocation);
    if (cache.isEmpty()) cache = paths.dataRoot + QStringLiteral("/cache");
    paths.cacheRoot = cleanAbsolutePath(cache + QStringLiteral("/storage"));

    // 搜索顺序：环境变量显式覆盖 → 安装布局 share/ → 便携布局 appDir/ → 开发树 → 调用方追加。
    const QString environmentRoot = qEnvironmentVariable("P1_STORAGE_BUNDLED_DIR");
    if (!environmentRoot.isEmpty()) appendUnique(&paths.bundledPackageRoots, environmentRoot);

    const QString applicationDir = QCoreApplication::applicationDirPath();
    if (!applicationDir.isEmpty()) {
        appendUnique(&paths.bundledPackageRoots,
                     applicationDir + QStringLiteral("/../share/p1-navigation/offline"));
        appendUnique(&paths.bundledPackageRoots, applicationDir + QStringLiteral("/offline"));
    }
#ifdef P1_STORAGE_DEV_OFFLINE_DIR
    appendUnique(&paths.bundledPackageRoots, QString::fromUtf8(P1_STORAGE_DEV_OFFLINE_DIR));
#endif
    for (const QString& extra : extraBundledRoots) appendUnique(&paths.bundledPackageRoots, extra);
    return paths;
}

bool StoragePaths::ensureDirectories(StorageError* error) const {
    if (!isValid()) {
        if (error) {
            *error = makeStorageError(StorageErrorCode::InvalidArgument,
                                      QStringLiteral("存储路径未初始化（dataRoot/databaseFile 为空）"));
        }
        return false;
    }
    for (const QString& directory : {dataRoot, userPackageRoot, cacheRoot}) {
        if (!p1::storage::ensureDirectory(directory, error)) return false;
        tightenDirectoryPermissions(directory);
    }
    return true;
}

} // namespace p1::contracts
