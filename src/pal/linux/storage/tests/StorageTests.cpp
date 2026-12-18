#include <QtTest>

#include "AsyncStorageService.h"
#include "LinuxStorageAdapter.h"
#include "OfflinePackage.h"
#include "OfflinePackageStore.h"
#include "PackageSource.h"
#include "PackageUpdate.h"
#include "SqliteDatabase.h"
#include "StorageIo.h"
#include "UserDataStore.h"

#include "contracts/StorageAdapter.h"
#include "contracts/StorageTypes.h"

#include <QBuffer>
#include <QCryptographicHash>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QMap>
#include <QSemaphore>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QThread>
#include <QUrl>

#include <algorithm>
#include <atomic>
#include <functional>
#include <memory>
#include <mutex>
#include <thread>
#include <vector>

using namespace p1;
using p1::storage::LinuxStorageAdapter;
using contracts::OfflinePackageInfo;
using contracts::StorageError;
using contracts::StorageErrorCode;
using contracts::StoragePaths;

namespace {

#ifdef P1_STORAGE_SAMPLE_DIR
const QString kSampleDirectory = QString::fromUtf8(P1_STORAGE_SAMPLE_DIR);
#endif

QByteArray sha256(const QByteArray& data) {
    return QCryptographicHash::hash(data, QCryptographicHash::Sha256).toHex();
}

// 可控的离线包来源（G7 传输缝的测试替身）：
//   - 清单来自真实建包结果，保证长度/哈希与生产链路一致；
//   - 记录每次 readRange 的 offset，用于验证续传与“只传变化文件”；
//   - onRead 钩子可阻塞，用于确定性地测试取消；
//   - lastReadThread 记录实际执行读取的线程，用于验证不阻塞 GUI 线程。
class MemoryPackageSource final : public p1::contracts::PackageSourceReader {
public:
    p1::contracts::OfflinePackageInfo package;
    QMap<QString, QByteArray> payloads;
    std::function<void()> onRead;

    QString describe() const override { return QStringLiteral("memory-source"); }

    // 跨线程观察点：读取发生在工作线程，必须加锁后读取，避免数据竞争。
    QVector<qint64> readOffsets(const QString& relativePath) const {
        std::lock_guard<std::mutex> lock(mutex_);
        return offsetsByPath_.value(relativePath);
    }
    bool hasAnyRead() const {
        std::lock_guard<std::mutex> lock(mutex_);
        return !offsetsByPath_.isEmpty();
    }
    void resetOffsets() {
        std::lock_guard<std::mutex> lock(mutex_);
        offsetsByPath_.clear();
    }
    QThread* readThread() const {
        std::lock_guard<std::mutex> lock(mutex_);
        return lastReadThread_;
    }

    QVector<p1::contracts::OfflinePackageInfo> listPackages(
        QStringList* problems, p1::contracts::StorageError* error) const override {
        if (problems) problems->clear();
        if (error) error->clear();
        return {package};
    }

    bool packageInfo(const QString& packageId, p1::contracts::OfflinePackageInfo* info,
                     p1::contracts::StorageError* error) const override {
        if (error) error->clear();
        if (!info) return false;
        if (packageId != package.id) {
            if (error) {
                *error = p1::contracts::makeStorageError(
                    p1::contracts::StorageErrorCode::NotFound, QStringLiteral("来源没有该包"));
            }
            return false;
        }
        *info = package;
        return true;
    }

    qint64 readRange(const QString& packageId, const QString& relativePath, qint64 offset,
                     QIODevice* destination, const p1::contracts::StorageCallbacks& callbacks,
                     int progressFrom, int progressTo,
                     p1::contracts::StorageError* error) const override {
        Q_UNUSED(packageId);
        {
            std::lock_guard<std::mutex> lock(mutex_);
            offsetsByPath_[relativePath].append(offset);
            lastReadThread_ = QThread::currentThread();
        }
        if (onRead) onRead();
        const auto it = payloads.find(relativePath);
        if (it == payloads.end()) {
            if (error) {
                *error = p1::contracts::makeStorageError(
                    p1::contracts::StorageErrorCode::NotFound,
                    QStringLiteral("来源没有该资源"), relativePath);
            }
            return -1;
        }
        const QByteArray& data = it.value();
        if (offset < 0 || offset > data.size()) {
            if (error) {
                *error = p1::contracts::makeStorageError(
                    p1::contracts::StorageErrorCode::InvalidArgument,
                    QStringLiteral("续传偏移非法"), relativePath);
            }
            return -1;
        }
        qint64 written = 0;
        while (offset + written < data.size()) {
            if (callbacks.cancelled && callbacks.cancelled()) {
                if (error) {
                    *error = p1::contracts::makeStorageError(
                        p1::contracts::StorageErrorCode::Cancelled,
                        QStringLiteral("来源读取已取消"), relativePath);
                }
                return -1;
            }
            const qint64 remaining = data.size() - offset - written;
            const int chunk = static_cast<int>(std::min<qint64>(remaining, 32 * 1024));
            if (destination->write(data.constData() + offset + written, chunk) != chunk) {
                if (error) {
                    *error = p1::contracts::makeStorageError(
                        p1::contracts::StorageErrorCode::IoError,
                        QStringLiteral("写入下载目标失败"), relativePath);
                }
                return -1;
            }
            written += chunk;
            if (callbacks.progress && !data.isEmpty()) {
                const int percent = progressFrom + static_cast<int>(
                                                      (static_cast<qint64>(progressTo - progressFrom) *
                                                       (offset + written)) /
                                                      data.size());
                callbacks.progress(std::clamp(percent, 0, 100), QStringLiteral("memory-read"));
            }
        }
        return written;
    }

private:
    mutable std::mutex mutex_;
    mutable QMap<QString, QVector<qint64>> offsetsByPath_;
    mutable QThread* lastReadThread_ = nullptr;
};

} // namespace

class StorageTests final : public QObject {
    Q_OBJECT

private slots:
    void init();
    void cleanup();

    void pathsResolveAndEnsure();
    void versionCodeFromString();
    void relativePathAndIdRules();
    void manifestParseAndValidation();
    void openSchemaAndReopen();
    void preferencesCrud();
    void favoritesCrud();
    void historyCrud();
    void concurrentPreferences();

    void packageBuildInstallReadRemove();
    void installRejectsTamperedSource();
    void installCancelledLeavesNothing();
    void installReplaceExisting();
    void verifyDetectsTamperedInstall();
    void readRejectsUnlistedResource();
    void corruptManifestIsSkipped();
    void bundledPackageIsReadOnly();
    void brokenDatabaseIsRejected();

    // 版本比对、G7 本地镜像来源、增量更新与异步服务
    void versionRelationAndUpdatePlan();
    void localMirrorSourceListsAndReads();
    void updateFromSourceUsesIncrementalPlan();
    void updateFromSourceBlocksDowngrade();
    void updateFromSourceRejectsTamperedSource();
    void updateFromSourceResumesPartialFile();
    void asyncUpdateRunsOffGuiThread();
    void asyncCancelReportsCancelled();

private:
    StoragePaths isolatedPaths() const;
    QString buildPackage(const QString& outputName, const QString& id, const QString& version,
                         const QByteArray& content, const QString& fileName) const;
    // 用真实建包结果装配一个可控来源；packageDirectory 返回生成的真实包目录。
    std::unique_ptr<MemoryPackageSource> memorySource(const QString& label, const QString& id,
                                                      const QString& version,
                                                      const QMap<QString, QByteArray>& files,
                                                      QString* packageDirectory) const;
    bool openAdapter(LinuxStorageAdapter& adapter, QString* message) const;

    std::unique_ptr<QTemporaryDir> temporary_;
};

void StorageTests::init() {
    temporary_ = std::make_unique<QTemporaryDir>();
    QVERIFY(temporary_->isValid());
}

void StorageTests::cleanup() {
    temporary_.reset();
}

StoragePaths StorageTests::isolatedPaths() const {
    StoragePaths paths = StoragePaths::resolve(temporary_->path() + QStringLiteral("/data"));
    paths.bundledPackageRoots.clear();
    // 缓存也放进临时目录，避免测试互相污染真实用户缓存。
    paths.cacheRoot = temporary_->path() + QStringLiteral("/cache/storage");
    return paths;
}

bool StorageTests::openAdapter(LinuxStorageAdapter& adapter, QString* message) const {
    StorageError error;
    if (adapter.open(&error)) return true;
    if (message) *message = error.toString();
    return false;
}

QString StorageTests::buildPackage(const QString& outputName, const QString& id,
                                   const QString& version, const QByteArray& content,
                                   const QString& fileName) const {
    const QString source = temporary_->path() + QStringLiteral("/source-") + outputName;
    const QString filePath = source + QLatin1Char('/') + fileName;
    if (!QDir().mkpath(QFileInfo(filePath).absolutePath())) return QString();
    QFile file(filePath);
    if (!file.open(QIODevice::WriteOnly) || file.write(content) != content.size()) return QString();
    file.close();
    p1::storage::PackageBuildSpec spec;
    spec.id = id;
    spec.name = QStringLiteral("测试包 ") + id;
    spec.version = version;
    spec.format = QStringLiteral("p1-json");
    const QString output = temporary_->path() + QStringLiteral("/repo/") + outputName;
    StorageError error;
    if (!p1::storage::OfflinePackage::build(source, output, spec, {}, true, &error)) {
        qWarning() << "build failed:" << error.toString();
        return QString();
    }
    return output;
}

std::unique_ptr<MemoryPackageSource> StorageTests::memorySource(
    const QString& label, const QString& id, const QString& version,
    const QMap<QString, QByteArray>& files, QString* packageDirectory) const {
    const QString sourceDirectory = temporary_->path() + QStringLiteral("/memory-src-") + label;
    for (auto it = files.constBegin(); it != files.constEnd(); ++it) {
        const QString path = sourceDirectory + QLatin1Char('/') + it.key();
        if (!QDir().mkpath(QFileInfo(path).absolutePath())) return nullptr;
        QFile file(path);
        if (!file.open(QIODevice::WriteOnly)) return nullptr;
        if (file.write(it.value()) != it.value().size()) return nullptr;
        file.close();
    }
    p1::storage::PackageBuildSpec spec;
    spec.id = id;
    spec.name = QStringLiteral("测试包 ") + id;
    spec.version = version;
    spec.format = QStringLiteral("p1-json");
    const QString output = temporary_->path() + QStringLiteral("/memory-repo-") + label +
                           QLatin1Char('/') + id;
    StorageError error;
    if (!p1::storage::OfflinePackage::build(sourceDirectory, output, spec, {}, true, &error)) {
        qWarning() << "memorySource build failed:" << error.toString();
        return nullptr;
    }
    OfflinePackageInfo info;
    if (!p1::storage::OfflinePackage::readManifest(output, &info, &error)) {
        qWarning() << "memorySource manifest failed:" << error.toString();
        return nullptr;
    }
    info.source = p1::contracts::PackageSource::Remote;
    auto source = std::make_unique<MemoryPackageSource>();
    source->package = info;
    source->payloads = files;
    if (packageDirectory) *packageDirectory = output;
    return source;
}

void StorageTests::pathsResolveAndEnsure() {
    const StoragePaths paths = isolatedPaths();
    QVERIFY(paths.isValid());
    QVERIFY(paths.dataRoot.startsWith(temporary_->path()));
    QVERIFY(paths.databaseFile.endsWith(QStringLiteral("storage.db")));
    QVERIFY(paths.userPackageRoot.endsWith(QStringLiteral("offline")));
    QVERIFY(!paths.cacheRoot.isEmpty());
    StorageError error;
    QVERIFY2(paths.ensureDirectories(&error), qPrintable(error.toString()));
    QVERIFY(QFileInfo(paths.dataRoot).isDir());
    QVERIFY(QFileInfo(paths.userPackageRoot).isDir());
    QVERIFY(QFileInfo(paths.cacheRoot).isDir());
}

void StorageTests::versionCodeFromString() {
    QCOMPARE(p1::storage::OfflinePackage::versionCodeFromString(QStringLiteral("1.2.3")), 10203);
    QCOMPARE(p1::storage::OfflinePackage::versionCodeFromString(QStringLiteral("2.0")), 20000);
    QCOMPARE(p1::storage::OfflinePackage::versionCodeFromString(QStringLiteral("v10.4.1-beta")),
             100401);
    QCOMPARE(p1::storage::OfflinePackage::versionCodeFromString(QStringLiteral("dev")), 0);
}

void StorageTests::relativePathAndIdRules() {
    using p1::storage::isSafeRelativePath;
    QVERIFY(isSafeRelativePath(QStringLiteral("data/roads.json")));
    QVERIFY(isSafeRelativePath(QStringLiteral("data/中文.json")));
    QVERIFY(!isSafeRelativePath(QStringLiteral("../evil.json")));
    QVERIFY(!isSafeRelativePath(QStringLiteral("/etc/passwd")));
    QVERIFY(!isSafeRelativePath(QStringLiteral("data\\roads.json")));
    QVERIFY(!isSafeRelativePath(QStringLiteral("C:roads.json")));
    QVERIFY(!isSafeRelativePath(QStringLiteral("data//roads.json")));
    QVERIFY(!isSafeRelativePath(QStringLiteral("data/")));
    QVERIFY(!isSafeRelativePath(QStringLiteral("data/.")));
    QVERIFY(!isSafeRelativePath(QStringLiteral("CON.txt")));

    QVERIFY(p1::storage::OfflinePackage::isSafePackageId(QStringLiteral("base-map_1")));
    QVERIFY(!p1::storage::OfflinePackage::isSafePackageId(QStringLiteral("../x")));
    QVERIFY(!p1::storage::OfflinePackage::isSafePackageId(QStringLiteral(".hidden")));
    QVERIFY(!p1::storage::OfflinePackage::isSafePackageId(QStringLiteral("a b")));
    QVERIFY(!p1::storage::OfflinePackage::isSafePackageId(QStringLiteral("CON")));
}

void StorageTests::manifestParseAndValidation() {
    const QByteArray payload = QByteArrayLiteral("{\"roads\":[]}");
    QJsonObject file;
    file.insert(QStringLiteral("path"), QStringLiteral("data/roads.json"));
    file.insert(QStringLiteral("bytes"), payload.size());
    file.insert(QStringLiteral("sha256"), QString::fromLatin1(sha256(payload)));
    file.insert(QStringLiteral("role"), QStringLiteral("map"));
    QJsonArray files;
    files.append(file);
    QJsonObject root;
    root.insert(QStringLiteral("schema"), QStringLiteral("p1-offline-package/1"));
    root.insert(QStringLiteral("id"), QStringLiteral("unit-package"));
    root.insert(QStringLiteral("name"), QStringLiteral("单元测试包"));
    root.insert(QStringLiteral("version"), QStringLiteral("1.2.3"));
    root.insert(QStringLiteral("format"), QStringLiteral("p1-json"));
    root.insert(QStringLiteral("files"), files);
    QByteArray json = QJsonDocument(root).toJson(QJsonDocument::Compact);

    OfflinePackageInfo info;
    StorageError error;
    QVERIFY2(p1::storage::OfflinePackage::parseManifest(json, &info, &error),
             qPrintable(error.toString()));
    QCOMPARE(info.id, QStringLiteral("unit-package"));
    QCOMPARE(info.versionCode, 10203);
    QCOMPARE(info.files.size(), 1);
    QCOMPARE(info.totalBytes, static_cast<qint64>(payload.size()));

    // 未知字段向前兼容。
    root.insert(QStringLiteral("futureField"), QStringLiteral("ignored"));
    QVERIFY(p1::storage::OfflinePackage::parseManifest(QJsonDocument(root).toJson(), &info, &error));

    // schema 不匹配。
    QJsonObject wrongSchema = root;
    wrongSchema.insert(QStringLiteral("schema"), QStringLiteral("p1-offline-package/2"));
    QVERIFY(!p1::storage::OfflinePackage::parseManifest(QJsonDocument(wrongSchema).toJson(), &info,
                                                        &error));
    QCOMPARE(error.code, StorageErrorCode::UnsupportedVersion);

    // 路径穿越。
    QJsonArray traversal;
    QJsonObject badFile = file;
    badFile.insert(QStringLiteral("path"), QStringLiteral("../evil.json"));
    traversal.append(badFile);
    QJsonObject traversalRoot = root;
    traversalRoot.insert(QStringLiteral("files"), traversal);
    QVERIFY(!p1::storage::OfflinePackage::parseManifest(QJsonDocument(traversalRoot).toJson(), &info,
                                                        &error));
    QCOMPARE(error.code, StorageErrorCode::InvalidArgument);

    // 哈希长度错误。
    QJsonArray badHash;
    QJsonObject badHashFile = file;
    badHashFile.insert(QStringLiteral("sha256"), QStringLiteral("abc"));
    badHash.append(badHashFile);
    QJsonObject badHashRoot = root;
    badHashRoot.insert(QStringLiteral("files"), badHash);
    QVERIFY(!p1::storage::OfflinePackage::parseManifest(QJsonDocument(badHashRoot).toJson(), &info,
                                                        &error));

    // 空文件表。
    QJsonObject emptyRoot = root;
    emptyRoot.insert(QStringLiteral("files"), QJsonArray());
    QVERIFY(!p1::storage::OfflinePackage::parseManifest(QJsonDocument(emptyRoot).toJson(), &info,
                                                        &error));

    // 非法边界。
    QJsonObject badBounds = root;
    QJsonObject bounds;
    bounds.insert(QStringLiteral("minLat"), 95.0);
    bounds.insert(QStringLiteral("minLon"), 0.0);
    bounds.insert(QStringLiteral("maxLat"), 96.0);
    bounds.insert(QStringLiteral("maxLon"), 1.0);
    badBounds.insert(QStringLiteral("bounds"), bounds);
    QVERIFY(!p1::storage::OfflinePackage::parseManifest(QJsonDocument(badBounds).toJson(), &info,
                                                        &error));
}

void StorageTests::openSchemaAndReopen() {
    LinuxStorageAdapter adapter(isolatedPaths());
    QString message;
    QVERIFY2(openAdapter(adapter, &message), qPrintable(message));
    QVERIFY(adapter.isOpen());
    StorageError error;
    int version = -1;
    QVERIFY(adapter.database().userVersion(&version, &error));
    QCOMPARE(version, p1::storage::kUserDataSchemaVersion);
    QString report;
    QVERIFY2(adapter.database().integrityCheck(&report, true, &error), qPrintable(error.toString()));
    QCOMPARE(report, QStringLiteral("ok"));

    QVERIFY(adapter.user().setPreference(QStringLiteral("app"), QStringLiteral("theme"),
                                         QStringLiteral("dark"), &error));
    adapter.close();
    QVERIFY(!adapter.isOpen());
    QVERIFY(adapter.open(&error));
    QString value;
    bool found = false;
    QVERIFY(adapter.user().preference(QStringLiteral("app"), QStringLiteral("theme"), &value,
                                      &found, &error));
    QVERIFY(found);
    QCOMPARE(value, QStringLiteral("dark"));
}

void StorageTests::preferencesCrud() {
    LinuxStorageAdapter adapter(isolatedPaths());
    QVERIFY(adapter.open());
    StorageError error;
    QVERIFY(adapter.user().setPreference(QStringLiteral("map"), QStringLiteral("clarity"),
                                         QStringLiteral("高"), &error));
    QVERIFY(adapter.user().setPreference(QStringLiteral("map"), QStringLiteral("clarity"),
                                         QStringLiteral("中"), &error));
    QVERIFY(adapter.user().setPreference(QStringLiteral("nav"), QStringLiteral("voice"),
                                         QStringLiteral("true"), &error));
    QString value;
    bool found = false;
    QVERIFY(adapter.user().preference(QStringLiteral("map"), QStringLiteral("clarity"), &value,
                                      &found, &error));
    QVERIFY(found);
    QCOMPARE(value, QStringLiteral("中"));

    const auto mapEntries = adapter.user().preferences(QStringLiteral("map"), &error);
    QCOMPARE(mapEntries.size(), 1);
    QCOMPARE(mapEntries.first().key, QStringLiteral("clarity"));
    const auto allEntries = adapter.user().preferences(QString(), &error);
    QCOMPARE(allEntries.size(), 2);

    QVERIFY(adapter.user().removePreference(QStringLiteral("map"), QStringLiteral("clarity"), &error));
    QVERIFY(adapter.user().preference(QStringLiteral("map"), QStringLiteral("clarity"), &value,
                                      &found, &error));
    QVERIFY(!found);
    QVERIFY(!adapter.user().setPreference(QString(), QStringLiteral("k"), QStringLiteral("v"),
                                          &error));
    QCOMPARE(error.code, StorageErrorCode::InvalidArgument);
}

void StorageTests::favoritesCrud() {
    LinuxStorageAdapter adapter(isolatedPaths());
    QVERIFY(adapter.open());
    StorageError error;
    contracts::FavoritePlace place;
    place.name = QStringLiteral("黄鹤楼");
    place.address = QStringLiteral("武昌");
    place.lat = 30.5449;
    place.lon = 114.3026;
    const qint64 id = adapter.user().addFavorite(place, &error);
    QVERIFY2(id > 0, qPrintable(error.toString()));

    auto favorites = adapter.user().favorites(&error);
    QCOMPARE(favorites.size(), 1);
    QCOMPARE(favorites.first().name, QStringLiteral("黄鹤楼"));
    QVERIFY(qAbs(favorites.first().lat - 30.5449) < 1e-9);

    // 单条查询（收藏详情页/编辑前回填）。
    contracts::FavoritePlace single;
    QVERIFY2(adapter.user().favorite(id, &single, &error), qPrintable(error.toString()));
    QCOMPARE(single.id, id);
    QCOMPARE(single.address, QStringLiteral("武昌"));
    QVERIFY(!adapter.user().favorite(id + 999, &single, &error));
    QCOMPARE(error.code, StorageErrorCode::NotFound);

    contracts::FavoritePlace updated = favorites.first();
    updated.note = QStringLiteral("夜景");
    QVERIFY(adapter.user().updateFavorite(updated, &error));
    favorites = adapter.user().favorites(&error);
    QCOMPARE(favorites.first().note, QStringLiteral("夜景"));

    QVERIFY(adapter.user().removeFavorite(id, &error));
    QVERIFY(!adapter.user().removeFavorite(id, &error));
    QCOMPARE(error.code, StorageErrorCode::NotFound);

    contracts::FavoritePlace invalid;
    invalid.name = QStringLiteral("bad");
    invalid.lat = 91.0;
    invalid.lon = 0.0;
    QCOMPARE(adapter.user().addFavorite(invalid, &error), qint64(-1));
    QCOMPARE(error.code, StorageErrorCode::InvalidArgument);
}

void StorageTests::historyCrud() {
    LinuxStorageAdapter adapter(isolatedPaths());
    QVERIFY(adapter.open());
    StorageError error;
    for (int i = 0; i < 3; ++i) {
        contracts::HistoryEntry entry;
        entry.kind = QStringLiteral("search");
        entry.label = QStringLiteral("查询 %1").arg(i);
        entry.hasPosition = i == 1;
        entry.lat = 30.5;
        entry.lon = 114.3;
        entry.occurredAtMs = 1000 + i;
        QVERIFY(adapter.user().addHistory(entry, &error) > 0);
    }
    const auto all = adapter.user().history(0, &error);
    QCOMPARE(all.size(), 3);
    QCOMPARE(all.first().label, QStringLiteral("查询 2"));
    QVERIFY(!all.first().hasPosition);
    QCOMPARE(all.at(1).lat, 30.5);

    const auto limited = adapter.user().history(2, &error);
    QCOMPARE(limited.size(), 2);
    // 单条删除（历史列表逐条删除）。
    const qint64 removable = limited.first().id;
    QVERIFY2(adapter.user().removeHistory(removable, &error), qPrintable(error.toString()));
    QCOMPARE(adapter.user().history(0, &error).size(), 2);
    QVERIFY(!adapter.user().removeHistory(removable, &error));
    QCOMPARE(error.code, StorageErrorCode::NotFound);
    QCOMPARE(adapter.user().trimHistory(1, &error), 1);
    QCOMPARE(adapter.user().history(0, &error).size(), 1);
    QVERIFY(adapter.user().clearHistory(&error));
    QCOMPARE(adapter.user().history(0, &error).size(), 0);

    contracts::HistoryEntry invalid;
    invalid.kind = QString();
    invalid.label = QStringLiteral("x");
    QCOMPARE(adapter.user().addHistory(invalid, &error), qint64(-1));
    QCOMPARE(error.code, StorageErrorCode::InvalidArgument);
}

void StorageTests::concurrentPreferences() {
    LinuxStorageAdapter adapter(isolatedPaths());
    QVERIFY(adapter.open());
    std::atomic<int> failures{0};
    std::vector<std::thread> threads;
    threads.reserve(4);
    for (int thread = 0; thread < 4; ++thread) {
        threads.emplace_back([&adapter, &failures, thread]() {
            for (int i = 0; i < 50; ++i) {
                const QString key = QStringLiteral("t%1-%2").arg(thread).arg(i);
                StorageError error;
                if (!adapter.user().setPreference(QStringLiteral("concurrent"), key,
                                                  QString::number(i), &error)) {
                    ++failures;
                }
            }
        });
    }
    for (std::thread& thread : threads) thread.join();
    QCOMPARE(failures.load(), 0);
    StorageError error;
    const auto entries = adapter.user().preferences(QStringLiteral("concurrent"), &error);
    QCOMPARE(entries.size(), 200);
}

void StorageTests::packageBuildInstallReadRemove() {
    const QByteArray content = QByteArrayLiteral("{\"roads\":[{\"id\":1}]}");
    const QString packageDirectory =
        buildPackage(QStringLiteral("pkg-a"), QStringLiteral("pkg-a"), QStringLiteral("1.0.0"),
                     content, QStringLiteral("data/roads.json"));
    QVERIFY(!packageDirectory.isEmpty());

    OfflinePackageInfo info;
    StorageError error;
    QVERIFY2(p1::storage::OfflinePackage::readManifest(packageDirectory, &info, &error),
             qPrintable(error.toString()));
    QCOMPARE(info.id, QStringLiteral("pkg-a"));
    QCOMPARE(info.versionCode, 10000);
    QCOMPARE(info.files.size(), 1);
    QCOMPARE(info.files.first().path, QStringLiteral("data/roads.json"));
    QCOMPARE(info.files.first().role, QStringLiteral("data"));

    LinuxStorageAdapter adapter(isolatedPaths());
    QVERIFY2(openAdapter(adapter, nullptr), "adapter open failed");
    QVector<int> progressValues;
    contracts::StorageCallbacks callbacks;
    callbacks.progress = [&](int percent, const QString&) { progressValues.append(percent); };
    QVERIFY2(adapter.offline().installPackage(packageDirectory, {}, callbacks, &error),
             qPrintable(error.toString()));
    QVERIFY(!progressValues.isEmpty());
    QCOMPARE(progressValues.last(), 100);
    for (qsizetype i = 1; i < progressValues.size(); ++i) {
        QVERIFY2(progressValues.at(i) >= progressValues.at(i - 1),
                 qPrintable(QStringLiteral("进度回退: %1 -> %2")
                                .arg(progressValues.at(i - 1))
                                .arg(progressValues.at(i))));
    }

    QStringList problems;
    auto packages = adapter.offline().listPackages(&problems, &error);
    QVERIFY2(error.isOk(), qPrintable(error.toString()));
    QCOMPARE(packages.size(), 1);
    QCOMPARE(packages.first().source, contracts::PackageSource::Installed);
    QVERIFY(problems.isEmpty());

    QByteArray read;
    QVERIFY2(adapter.offline().readResource(QStringLiteral("pkg-a"), QStringLiteral("data/roads.json"),
                                            &read, &error),
             qPrintable(error.toString()));
    QCOMPARE(read, content);
    const QString path =
        adapter.offline().resourcePath(QStringLiteral("pkg-a"), QStringLiteral("data/roads.json"),
                                       &error);
    QVERIFY(!path.isEmpty());
    QVERIFY(QFileInfo(path).isFile());

    problems.clear();
    QVERIFY(adapter.offline().verifyPackage(QStringLiteral("pkg-a"), &problems, {}, &error));
    QVERIFY(problems.isEmpty());

    QVERIFY(adapter.offline().removePackage(QStringLiteral("pkg-a"), &error));
    packages = adapter.offline().listPackages(&problems, &error);
    QCOMPARE(packages.size(), 0);
    QVERIFY(!adapter.offline().removePackage(QStringLiteral("pkg-a"), &error));
    QCOMPARE(error.code, StorageErrorCode::NotFound);
}

void StorageTests::installRejectsTamperedSource() {
    const QByteArray content = QByteArrayLiteral("original payload");
    const QString packageDirectory =
        buildPackage(QStringLiteral("tampered"), QStringLiteral("tampered"),
                     QStringLiteral("1.0.0"), content, QStringLiteral("data/blob.bin"));
    QVERIFY(!packageDirectory.isEmpty());
    QFile payload(packageDirectory + QStringLiteral("/data/blob.bin"));
    QVERIFY(payload.open(QIODevice::Append));
    payload.write("extra");
    payload.close();

    LinuxStorageAdapter adapter(isolatedPaths());
    QVERIFY(adapter.open());
    StorageError error;
    QVERIFY(!adapter.offline().installPackage(packageDirectory, {}, {}, &error));
    QCOMPARE(error.code, StorageErrorCode::CorruptData);
    QStringList problems;
    QCOMPARE(adapter.offline().listPackages(&problems, &error).size(), 0);
    QVERIFY(!QFileInfo(adapter.paths().userPackageRoot + QStringLiteral("/tampered")).exists());
}

void StorageTests::installCancelledLeavesNothing() {
    const QString packageDirectory =
        buildPackage(QStringLiteral("cancelled"), QStringLiteral("cancelled"),
                     QStringLiteral("1.0.0"), QByteArrayLiteral("payload"),
                     QStringLiteral("data/blob.bin"));
    QVERIFY(!packageDirectory.isEmpty());
    LinuxStorageAdapter adapter(isolatedPaths());
    QVERIFY(adapter.open());
    contracts::StorageCallbacks callbacks;
    callbacks.cancelled = []() { return true; };
    StorageError error;
    QVERIFY(!adapter.offline().installPackage(packageDirectory, {}, callbacks, &error));
    QCOMPARE(error.code, StorageErrorCode::Cancelled);
    QStringList problems;
    QCOMPARE(adapter.offline().listPackages(&problems, &error).size(), 0);
    const QDir userRoot(adapter.paths().userPackageRoot);
    const auto entries =
        userRoot.entryInfoList(QDir::Dirs | QDir::NoDotAndDotDot | QDir::Hidden, QDir::Name);
    QCOMPARE(entries.size(), 0);
}

void StorageTests::installReplaceExisting() {
    const QString first =
        buildPackage(QStringLiteral("replace-v1"), QStringLiteral("replace"),
                     QStringLiteral("1.0.0"), QByteArrayLiteral("one"),
                     QStringLiteral("data/blob.bin"));
    const QString second =
        buildPackage(QStringLiteral("replace-v2"), QStringLiteral("replace"),
                     QStringLiteral("2.0.0"), QByteArrayLiteral("two"),
                     QStringLiteral("data/blob.bin"));
    QVERIFY(!first.isEmpty());
    QVERIFY(!second.isEmpty());
    LinuxStorageAdapter adapter(isolatedPaths());
    QVERIFY(adapter.open());
    StorageError error;
    QVERIFY(adapter.offline().installPackage(first, {}, {}, &error));
    QVERIFY(!adapter.offline().installPackage(second, {}, {}, &error));
    QCOMPARE(error.code, StorageErrorCode::AlreadyExists);

    contracts::PackageInstallOptions options;
    options.replaceExisting = true;
    QVERIFY2(adapter.offline().installPackage(second, options, {}, &error), qPrintable(error.toString()));
    QByteArray read;
    QVERIFY(adapter.offline().readResource(QStringLiteral("replace"), QStringLiteral("data/blob.bin"),
                                           &read, &error));
    QCOMPARE(read, QByteArrayLiteral("two"));
    OfflinePackageInfo info;
    QVERIFY(adapter.offline().packageInfo(QStringLiteral("replace"), &info, &error));
    QCOMPARE(info.version, QStringLiteral("2.0.0"));
    const QDir userRoot(adapter.paths().userPackageRoot);
    const auto backups =
        userRoot.entryInfoList(QDir::Dirs | QDir::Hidden, QDir::Name);
    for (const QFileInfo& entry : backups) {
        QVERIFY2(!entry.fileName().contains(QStringLiteral(".backup-")),
                 qPrintable(entry.absoluteFilePath()));
    }
}

void StorageTests::verifyDetectsTamperedInstall() {
    const QString packageDirectory =
        buildPackage(QStringLiteral("verify"), QStringLiteral("verify"),
                     QStringLiteral("1.0.0"), QByteArrayLiteral("trusted"),
                     QStringLiteral("data/blob.bin"));
    QVERIFY(!packageDirectory.isEmpty());
    LinuxStorageAdapter adapter(isolatedPaths());
    QVERIFY(adapter.open());
    StorageError error;
    QVERIFY(adapter.offline().installPackage(packageDirectory, {}, {}, &error));
    const QString installed =
        adapter.paths().userPackageRoot + QStringLiteral("/verify/data/blob.bin");
    QFile file(installed);
    QVERIFY(file.open(QIODevice::WriteOnly | QIODevice::Truncate));
    file.write("changed"); // 与 "trusted" 等长，触发哈希不一致而不是长度不一致
    file.close();
    QStringList problems;
    QVERIFY(!adapter.offline().verifyPackage(QStringLiteral("verify"), &problems, {}, &error));
    QCOMPARE(problems.size(), 1);
    QVERIFY(problems.first().contains(QStringLiteral("SHA-256")));
}

void StorageTests::readRejectsUnlistedResource() {
    const QString packageDirectory =
        buildPackage(QStringLiteral("unlisted"), QStringLiteral("unlisted"),
                     QStringLiteral("1.0.0"), QByteArrayLiteral("x"), QStringLiteral("data/a.bin"));
    QVERIFY(!packageDirectory.isEmpty());
    LinuxStorageAdapter adapter(isolatedPaths());
    QVERIFY(adapter.open());
    StorageError error;
    QVERIFY(adapter.offline().installPackage(packageDirectory, {}, {}, &error));
    QByteArray bytes;
    QVERIFY(!adapter.offline().readResource(QStringLiteral("unlisted"), QStringLiteral("data/b.bin"),
                                            &bytes, &error));
    QCOMPARE(error.code, StorageErrorCode::NotFound);
    QVERIFY(adapter.offline()
                .resourcePath(QStringLiteral("unlisted"), QStringLiteral("../a.bin"), &error)
                .isEmpty());
    QCOMPARE(error.code, StorageErrorCode::InvalidArgument);
}

void StorageTests::corruptManifestIsSkipped() {
    LinuxStorageAdapter adapter(isolatedPaths());
    QVERIFY(adapter.open());
    StorageError error;
    const QString badDirectory = adapter.paths().userPackageRoot + QStringLiteral("/badpkg");
    QVERIFY(QDir().mkpath(badDirectory));
    QFile manifest(badDirectory + QStringLiteral("/manifest.json"));
    QVERIFY(manifest.open(QIODevice::WriteOnly));
    manifest.write("{not json");
    manifest.close();

    const QString good =
        buildPackage(QStringLiteral("good"), QStringLiteral("good"), QStringLiteral("1.0.0"),
                     QByteArrayLiteral("ok"), QStringLiteral("data/a.bin"));
    QVERIFY(adapter.offline().installPackage(good, {}, {}, &error));

    QStringList problems;
    const auto packages = adapter.offline().listPackages(&problems, &error);
    QVERIFY(error.isOk());
    QCOMPARE(packages.size(), 1);
    QCOMPARE(packages.first().id, QStringLiteral("good"));
    QVERIFY(!problems.isEmpty());
}

void StorageTests::bundledPackageIsReadOnly() {
#ifdef P1_STORAGE_SAMPLE_DIR
    const QFileInfo manifest(kSampleDirectory + QStringLiteral("/demo-basemap/manifest.json"));
    if (!manifest.isFile()) QSKIP("resources/offline/demo-basemap 未生成");
    StoragePaths paths = isolatedPaths();
    paths.bundledPackageRoots = {kSampleDirectory};
    LinuxStorageAdapter adapter(paths);
    QVERIFY2(openAdapter(adapter, nullptr), "adapter open failed");
    StorageError error;
    OfflinePackageInfo info;
    QVERIFY2(adapter.offline().packageInfo(QStringLiteral("demo-basemap"), &info, &error),
             qPrintable(error.toString()));
    QCOMPARE(info.source, contracts::PackageSource::Bundled);
    QStringList problems;
    const auto packages = adapter.offline().listPackages(&problems, &error);
    QCOMPARE(packages.size(), 1);
    QVERIFY(problems.isEmpty());
    QByteArray bytes;
    QVERIFY2(adapter.offline().readResource(QStringLiteral("demo-basemap"),
                                            QStringLiteral("data/roads.json"), &bytes, &error),
             qPrintable(error.toString()));
    QVERIFY(!bytes.isEmpty());
    QVERIFY(!adapter.offline().removePackage(QStringLiteral("demo-basemap"), &error));
    QCOMPARE(error.code, StorageErrorCode::PermissionDenied);
#else
    QSKIP("未定义 P1_STORAGE_SAMPLE_DIR");
#endif
}

void StorageTests::brokenDatabaseIsRejected() {
    const QString path = temporary_->path() + QStringLiteral("/broken.db");
    QFile file(path);
    QVERIFY(file.open(QIODevice::WriteOnly));
    file.write("this is definitely not a sqlite database");
    file.close();

    StoragePaths paths = isolatedPaths();
    paths.databaseFile = path;
    LinuxStorageAdapter adapter(paths);
    StorageError error;
    QVERIFY(!adapter.open(&error));
    QCOMPARE(error.code, StorageErrorCode::CorruptData);
    QVERIFY(!adapter.lastError().isOk());
}

void StorageTests::versionRelationAndUpdatePlan() {
    using p1::contracts::PackageUpdateAction;
    using p1::contracts::PackageUpdateOptions;
    using p1::contracts::PackageVersionRelation;
    using p1::contracts::relatePackageVersions;

    QCOMPARE(int(relatePackageVersions(QStringLiteral("1.0.0"), 10000, QStringLiteral("1.1.0"), 10100)),
             int(PackageVersionRelation::Newer));
    QCOMPARE(int(relatePackageVersions(QStringLiteral("1.1.0"), 10100, QStringLiteral("1.0.0"), 10000)),
             int(PackageVersionRelation::Older));
    QCOMPARE(int(relatePackageVersions(QStringLiteral("1.1.0"), 10100, QStringLiteral("1.1.0"), 10100)),
             int(PackageVersionRelation::Same));
    // versionCode 缺省时退回点分数字段比较："1.10" 比 "1.2" 新。
    QCOMPARE(int(relatePackageVersions(QStringLiteral("1.2"), 0, QStringLiteral("1.10"), 0)),
             int(PackageVersionRelation::Newer));
    QCOMPARE(int(relatePackageVersions(QStringLiteral("1.0"), 0, QStringLiteral("1.0.0"), 0)),
             int(PackageVersionRelation::Same));
    QCOMPARE(int(relatePackageVersions(QString(), 0, QStringLiteral("1.0.0"), 0)),
             int(PackageVersionRelation::Invalid));
    QCOMPARE(int(relatePackageVersions(QStringLiteral("1.0.0"), 0, QString(), 0)),
             int(PackageVersionRelation::Invalid));

    QMap<QString, QByteArray> v1;
    v1.insert(QStringLiteral("data/a.bin"), QByteArrayLiteral("a"));
    QMap<QString, QByteArray> v2 = v1;
    auto sourceV1 = memorySource(QStringLiteral("plan-v1"), QStringLiteral("plan-pkg"),
                                 QStringLiteral("1.0.0"), v1, nullptr);
    auto sourceV2 = memorySource(QStringLiteral("plan-v2"), QStringLiteral("plan-pkg"),
                                 QStringLiteral("2.0.0"), v2, nullptr);
    QVERIFY(sourceV1 != nullptr);
    QVERIFY(sourceV2 != nullptr);

    const PackageUpdateOptions options;
    // 未安装：全部文件都是新增。
    const auto installPlan = p1::storage::buildPackageUpdatePlan(nullptr, sourceV1->package, options);
    QCOMPARE(int(installPlan.action), int(PackageUpdateAction::Install));
    QCOMPARE(installPlan.addedCount, 1);
    QVERIFY(!installPlan.installed);

    // 版本更新但内容相同：不需要传输任何字节。
    const auto updatePlan =
        p1::storage::buildPackageUpdatePlan(&sourceV1->package, sourceV2->package, options);
    QCOMPARE(int(updatePlan.action), int(PackageUpdateAction::Update));
    QCOMPARE(int(updatePlan.relation), int(PackageVersionRelation::Newer));
    QCOMPARE(updatePlan.unchangedCount, 1);
    QCOMPARE(updatePlan.changes.size(), 0);
    QCOMPARE(updatePlan.transferBytes(), qint64(0));
    QVERIFY(updatePlan.summary().contains(QStringLiteral("2.0.0")));

    // 版本相同、内容不同：按修复处理。
    QMap<QString, QByteArray> changed = v1;
    changed.insert(QStringLiteral("data/a.bin"), QByteArrayLiteral("b"));
    auto sourceChanged = memorySource(QStringLiteral("plan-changed"), QStringLiteral("plan-pkg"),
                                      QStringLiteral("1.0.0"), changed, nullptr);
    QVERIFY(sourceChanged != nullptr);
    const auto reinstallPlan =
        p1::storage::buildPackageUpdatePlan(&sourceV1->package, sourceChanged->package, options);
    QCOMPARE(int(reinstallPlan.action), int(PackageUpdateAction::Reinstall));
    QCOMPARE(reinstallPlan.modifiedCount, 1);

    // 版本与内容都相同：无操作。
    const auto samePlan =
        p1::storage::buildPackageUpdatePlan(&sourceV1->package, sourceV1->package, options);
    QCOMPARE(int(samePlan.action), int(PackageUpdateAction::UpToDate));
    QVERIFY(!samePlan.summary().isEmpty());

    // 候选更旧：默认阻止，允许降级时动作变为 Downgrade。
    PackageUpdateOptions allowDowngrade;
    allowDowngrade.allowDowngrade = true;
    const auto blockedPlan =
        p1::storage::buildPackageUpdatePlan(&sourceV2->package, sourceV1->package, options);
    QCOMPARE(int(blockedPlan.action), int(PackageUpdateAction::Blocked));
    const auto downgradePlan =
        p1::storage::buildPackageUpdatePlan(&sourceV2->package, sourceV1->package, allowDowngrade);
    QCOMPARE(int(downgradePlan.action), int(PackageUpdateAction::Downgrade));
}

void StorageTests::localMirrorSourceListsAndReads() {
    QMap<QString, QByteArray> files;
    files.insert(QStringLiteral("data/a.bin"), QByteArrayLiteral("alpha"));
    files.insert(QStringLiteral("data/b.bin"), QByteArray(70000, 'b')); // 跨多个读取块
    QString packageDirectory;
    auto source = memorySource(QStringLiteral("mirror"), QStringLiteral("mirror-pkg"),
                               QStringLiteral("1.0.0"), files, &packageDirectory);
    QVERIFY(source != nullptr);
    // 仓库根目录的每个子目录就是一个包；这里用建包输出目录的父目录当仓库根。
    const QString repositoryRoot = QFileInfo(packageDirectory).absolutePath();

    StorageError error;
    auto mirror = p1::storage::LocalMirrorPackageSource::fromLocation(repositoryRoot, &error);
    QVERIFY2(mirror != nullptr, qPrintable(error.toString()));
    QStringList problems;
    const auto packages = mirror->listPackages(&problems, &error);
    QVERIFY(error.isOk());
    QCOMPARE(packages.size(), 1);
    QCOMPARE(packages.first().id, QStringLiteral("mirror-pkg"));
    QCOMPARE(int(packages.first().source), int(p1::contracts::PackageSource::Remote));
    QVERIFY(problems.isEmpty());

    // file:// URL 与目录路径指向同一来源。
    auto byUrl = p1::storage::LocalMirrorPackageSource::fromLocation(
        QUrl::fromLocalFile(repositoryRoot).toString(), &error);
    QVERIFY2(byUrl != nullptr, qPrintable(error.toString()));
    QCOMPARE(byUrl->rootDirectory(), mirror->rootDirectory());

    // 网络来源在 G7 协议确认前必须被拒绝（不允许隐式联网）。
    QVERIFY(p1::storage::LocalMirrorPackageSource::fromLocation(
                QStringLiteral("https://example.invalid/offline"), &error) == nullptr);
    QCOMPARE(int(error.code), int(StorageErrorCode::InvalidArgument));

    const QByteArray expected = files.value(QStringLiteral("data/b.bin"));
    p1::contracts::StorageCallbacks callbacks;
    QByteArray full;
    QBuffer fullBuffer(&full);
    QVERIFY(fullBuffer.open(QIODevice::WriteOnly));
    QCOMPARE(mirror->readRange(QStringLiteral("mirror-pkg"), QStringLiteral("data/b.bin"), 0,
                               &fullBuffer, callbacks, 0, 100, &error),
             static_cast<qint64>(expected.size()));
    QCOMPARE(full, expected);

    const qint64 offset = 40000;
    QByteArray tail;
    QBuffer tailBuffer(&tail);
    QVERIFY(tailBuffer.open(QIODevice::WriteOnly));
    QCOMPARE(mirror->readRange(QStringLiteral("mirror-pkg"), QStringLiteral("data/b.bin"), offset,
                               &tailBuffer, callbacks, 0, 100, &error),
             static_cast<qint64>(expected.size()) - offset);
    QCOMPARE(tail, expected.mid(offset));

    QByteArray ignored;
    QBuffer ignoredBuffer(&ignored);
    QVERIFY(ignoredBuffer.open(QIODevice::WriteOnly));
    QVERIFY(mirror->readRange(QStringLiteral("mirror-pkg"), QStringLiteral("data/missing.bin"), 0,
                              &ignoredBuffer, callbacks, 0, 100, &error) < 0);
    QCOMPARE(int(error.code), int(StorageErrorCode::NotFound));
    QVERIFY(mirror->readRange(QStringLiteral("mirror-pkg"), QStringLiteral("data/b.bin"),
                              expected.size() + 1, &ignoredBuffer, callbacks, 0, 100, &error) < 0);
    QCOMPARE(int(error.code), int(StorageErrorCode::InvalidArgument));
}

void StorageTests::updateFromSourceUsesIncrementalPlan() {
    QMap<QString, QByteArray> v1;
    v1.insert(QStringLiteral("data/same.bin"), QByteArrayLiteral("same"));
    v1.insert(QStringLiteral("data/changed.bin"), QByteArrayLiteral("v1"));
    v1.insert(QStringLiteral("data/gone.bin"), QByteArrayLiteral("bye"));
    QMap<QString, QByteArray> v2;
    v2.insert(QStringLiteral("data/same.bin"), QByteArrayLiteral("same"));
    v2.insert(QStringLiteral("data/changed.bin"), QByteArrayLiteral("v2-longer"));
    v2.insert(QStringLiteral("data/added.bin"), QByteArrayLiteral("new"));

    QString v1Directory;
    auto sourceV1 = memorySource(QStringLiteral("inc-v1"), QStringLiteral("incremental"),
                                 QStringLiteral("1.0.0"), v1, &v1Directory);
    auto sourceV2 = memorySource(QStringLiteral("inc-v2"), QStringLiteral("incremental"),
                                 QStringLiteral("2.0.0"), v2, nullptr);
    QVERIFY(sourceV1 != nullptr);
    QVERIFY(sourceV2 != nullptr);

    LinuxStorageAdapter adapter(isolatedPaths());
    QVERIFY2(openAdapter(adapter, nullptr), "adapter open failed");
    StorageError error;
    QVERIFY2(adapter.offline().installPackage(v1Directory, {}, {}, &error),
             qPrintable(error.toString()));

    const p1::contracts::PackageUpdateOptions options;
    p1::contracts::PackageUpdatePlan plan;
    QVERIFY2(adapter.offline().planUpdate(*sourceV2, QStringLiteral("incremental"), options, &plan,
                                          &error),
             qPrintable(error.toString()));
    QCOMPARE(int(plan.action), int(p1::contracts::PackageUpdateAction::Update));
    QCOMPARE(plan.addedCount, 1);
    QCOMPARE(plan.modifiedCount, 1);
    QCOMPARE(plan.removedCount, 1);
    QCOMPARE(plan.unchangedCount, 1);
    QCOMPARE(plan.changes.size(), 3);
    QCOMPARE(plan.transferBytes(), static_cast<qint64>(QByteArrayLiteral("v2-longer").size() +
                                                       QByteArrayLiteral("new").size()));
    // 只做检查，不传数据。
    QVERIFY(!sourceV2->hasAnyRead());

    QVector<int> progressValues;
    p1::contracts::StorageCallbacks callbacks;
    callbacks.progress = [&](int percent, const QString&) { progressValues.append(percent); };
    p1::contracts::PackageUpdatePlan applied;
    QVERIFY2(adapter.offline().updateFromSource(*sourceV2, QStringLiteral("incremental"), options,
                                                callbacks, &applied, &error),
             qPrintable(error.toString()));
    // 未变化的文件来自本地复用，源只被要求传输新增/修改的文件。
    QVERIFY(sourceV2->readOffsets(QStringLiteral("data/same.bin")).isEmpty());
    QVERIFY(!sourceV2->readOffsets(QStringLiteral("data/changed.bin")).isEmpty());
    QVERIFY(!sourceV2->readOffsets(QStringLiteral("data/added.bin")).isEmpty());
    QVERIFY(!progressValues.isEmpty());
    QCOMPARE(progressValues.last(), 100);
    for (qsizetype i = 1; i < progressValues.size(); ++i) {
        QVERIFY2(progressValues.at(i) >= progressValues.at(i - 1),
                 qPrintable(QStringLiteral("进度回退: %1 -> %2")
                                .arg(progressValues.at(i - 1))
                                .arg(progressValues.at(i))));
    }

    QByteArray read;
    QVERIFY(adapter.offline().readResource(QStringLiteral("incremental"),
                                           QStringLiteral("data/same.bin"), &read, &error));
    QCOMPARE(read, QByteArrayLiteral("same"));
    QVERIFY(adapter.offline().readResource(QStringLiteral("incremental"),
                                           QStringLiteral("data/changed.bin"), &read, &error));
    QCOMPARE(read, QByteArrayLiteral("v2-longer"));
    QVERIFY(adapter.offline().readResource(QStringLiteral("incremental"),
                                           QStringLiteral("data/added.bin"), &read, &error));
    QCOMPARE(read, QByteArrayLiteral("new"));
    QVERIFY(!adapter.offline().readResource(QStringLiteral("incremental"),
                                            QStringLiteral("data/gone.bin"), &read, &error));

    OfflinePackageInfo info;
    QVERIFY(adapter.offline().packageInfo(QStringLiteral("incremental"), &info, &error));
    QCOMPARE(info.version, QStringLiteral("2.0.0"));
    QStringList problems;
    QVERIFY(adapter.offline().verifyPackage(QStringLiteral("incremental"), &problems, {}, &error));
    QVERIFY(problems.isEmpty());
    // 不留下暂存目录。
    const QDir userRoot(adapter.paths().userPackageRoot);
    const auto leftovers =
        userRoot.entryInfoList(QDir::Dirs | QDir::NoDotAndDotDot | QDir::Hidden, QDir::Name);
    for (const QFileInfo& entry : leftovers) {
        QVERIFY2(!entry.fileName().contains(QStringLiteral(".staging-")),
                 qPrintable(entry.fileName()));
    }
    // 更新完成后下载缓存已清理。
    QVERIFY(!QFileInfo(adapter.paths().cacheRoot + QStringLiteral("/downloads/incremental"))
                 .exists());
}

void StorageTests::updateFromSourceBlocksDowngrade() {
    QMap<QString, QByteArray> newer;
    newer.insert(QStringLiteral("data/blob.bin"), QByteArrayLiteral("v2"));
    newer.insert(QStringLiteral("data/extra.bin"), QByteArrayLiteral("only-in-v2"));
    QMap<QString, QByteArray> older;
    older.insert(QStringLiteral("data/blob.bin"), QByteArrayLiteral("v1"));

    QString newerDirectory;
    auto sourceNewer = memorySource(QStringLiteral("down-v2"), QStringLiteral("downgrade"),
                                    QStringLiteral("2.0.0"), newer, &newerDirectory);
    auto sourceOlder = memorySource(QStringLiteral("down-v1"), QStringLiteral("downgrade"),
                                    QStringLiteral("1.0.0"), older, nullptr);
    QVERIFY(sourceNewer != nullptr);
    QVERIFY(sourceOlder != nullptr);

    LinuxStorageAdapter adapter(isolatedPaths());
    QVERIFY2(openAdapter(adapter, nullptr), "adapter open failed");
    StorageError error;
    QVERIFY2(adapter.offline().installPackage(newerDirectory, {}, {}, &error),
             qPrintable(error.toString()));

    const p1::contracts::PackageUpdateOptions options;
    p1::contracts::PackageUpdatePlan plan;
    QVERIFY(adapter.offline().planUpdate(*sourceOlder, QStringLiteral("downgrade"), options, &plan,
                                         &error));
    QCOMPARE(int(plan.action), int(p1::contracts::PackageUpdateAction::Blocked));
    QVERIFY(!adapter.offline().updateFromSource(*sourceOlder, QStringLiteral("downgrade"), options,
                                                {}, nullptr, &error));
    QCOMPARE(int(error.code), int(StorageErrorCode::VersionConflict));

    p1::contracts::PackageUpdateOptions allowDowngrade;
    allowDowngrade.allowDowngrade = true;
    QVERIFY2(adapter.offline().updateFromSource(*sourceOlder, QStringLiteral("downgrade"),
                                                allowDowngrade, {}, &plan, &error),
             qPrintable(error.toString()));
    QCOMPARE(int(plan.action), int(p1::contracts::PackageUpdateAction::Downgrade));
    OfflinePackageInfo info;
    QVERIFY(adapter.offline().packageInfo(QStringLiteral("downgrade"), &info, &error));
    QCOMPARE(info.version, QStringLiteral("1.0.0"));
    // 只在 2.0.0 中存在的文件必须随降级被移除。
    QByteArray read;
    QVERIFY(!adapter.offline().readResource(QStringLiteral("downgrade"),
                                            QStringLiteral("data/extra.bin"), &read, &error));
    QVERIFY(adapter.offline().readResource(QStringLiteral("downgrade"),
                                           QStringLiteral("data/blob.bin"), &read, &error));
    QCOMPARE(read, QByteArrayLiteral("v1"));
}

void StorageTests::updateFromSourceRejectsTamperedSource() {
    QMap<QString, QByteArray> v1;
    v1.insert(QStringLiteral("data/blob.bin"), QByteArrayLiteral("trusted"));
    // 清单声明 "changed"，来源实际返回等长的 "tamperd"：必须被哈希校验拦下。
    QMap<QString, QByteArray> v2;
    v2.insert(QStringLiteral("data/blob.bin"), QByteArrayLiteral("changed"));

    QString v1Directory;
    auto sourceV1 = memorySource(QStringLiteral("tamper-v1"), QStringLiteral("tamper"),
                                 QStringLiteral("1.0.0"), v1, &v1Directory);
    auto sourceV2 = memorySource(QStringLiteral("tamper-v2"), QStringLiteral("tamper"),
                                 QStringLiteral("2.0.0"), v2, nullptr);
    QVERIFY(sourceV1 != nullptr);
    QVERIFY(sourceV2 != nullptr);
    QCOMPARE(QByteArrayLiteral("tamperd").size(), QByteArrayLiteral("changed").size());
    sourceV2->payloads.insert(QStringLiteral("data/blob.bin"), QByteArrayLiteral("tamperd"));

    LinuxStorageAdapter adapter(isolatedPaths());
    QVERIFY2(openAdapter(adapter, nullptr), "adapter open failed");
    StorageError error;
    QVERIFY2(adapter.offline().installPackage(v1Directory, {}, {}, &error),
             qPrintable(error.toString()));

    QVERIFY(!adapter.offline().updateFromSource(*sourceV2, QStringLiteral("tamper"), {}, {},
                                                nullptr, &error));
    QCOMPARE(int(error.code), int(StorageErrorCode::CorruptData));
    // 旧版本必须仍然可用。
    OfflinePackageInfo info;
    QVERIFY(adapter.offline().packageInfo(QStringLiteral("tamper"), &info, &error));
    QCOMPARE(info.version, QStringLiteral("1.0.0"));
    QByteArray read;
    QVERIFY(adapter.offline().readResource(QStringLiteral("tamper"),
                                           QStringLiteral("data/blob.bin"), &read, &error));
    QCOMPARE(read, QByteArrayLiteral("trusted"));
    // 失败不留下暂存目录。
    const QDir userRoot(adapter.paths().userPackageRoot);
    const auto leftovers =
        userRoot.entryInfoList(QDir::Dirs | QDir::NoDotAndDotDot | QDir::Hidden, QDir::Name);
    for (const QFileInfo& entry : leftovers) {
        QVERIFY2(!entry.fileName().contains(QStringLiteral(".staging-")),
                 qPrintable(entry.fileName()));
    }
}

void StorageTests::updateFromSourceResumesPartialFile() {
    QMap<QString, QByteArray> v1;
    v1.insert(QStringLiteral("data/blob.bin"), QByteArrayLiteral("old"));
    const QByteArray v2Content = QByteArrayLiteral("0123456789abcdef");
    QMap<QString, QByteArray> v2;
    v2.insert(QStringLiteral("data/blob.bin"), v2Content);

    QString v1Directory;
    auto sourceV1 = memorySource(QStringLiteral("resume-v1"), QStringLiteral("resume"),
                                 QStringLiteral("1.0.0"), v1, &v1Directory);
    auto sourceV2 = memorySource(QStringLiteral("resume-v2"), QStringLiteral("resume"),
                                 QStringLiteral("2.0.0"), v2, nullptr);
    QVERIFY(sourceV1 != nullptr);
    QVERIFY(sourceV2 != nullptr);

    LinuxStorageAdapter adapter(isolatedPaths());
    QVERIFY2(openAdapter(adapter, nullptr), "adapter open failed");
    StorageError error;
    QVERIFY2(adapter.offline().installPackage(v1Directory, {}, {}, &error),
             qPrintable(error.toString()));

    // 预置“上次传输前 6 字节后中断”的缓存，验证从偏移 6 续传。
    const qint64 reusedBytes = 6;
    const QString partial = adapter.paths().cacheRoot +
                            QStringLiteral("/downloads/resume/data/blob.bin");
    QVERIFY(QDir().mkpath(QFileInfo(partial).absolutePath()));
    {
        QFile partialFile(partial);
        QVERIFY(partialFile.open(QIODevice::WriteOnly | QIODevice::Truncate));
        QVERIFY(partialFile.write(v2Content.left(reusedBytes)) == reusedBytes);
    }

    QVERIFY2(adapter.offline().updateFromSource(*sourceV2, QStringLiteral("resume"), {}, {}, nullptr,
                                                &error),
             qPrintable(error.toString()));
    const QVector<qint64> offsets = sourceV2->readOffsets(QStringLiteral("data/blob.bin"));
    QCOMPARE(offsets.size(), 1);
    QCOMPARE(offsets.first(), reusedBytes);
    QByteArray read;
    QVERIFY(adapter.offline().readResource(QStringLiteral("resume"),
                                           QStringLiteral("data/blob.bin"), &read, &error));
    QCOMPARE(read, v2Content);
    QVERIFY(!QFileInfo(partial).exists());

    // 损坏的部分文件（长度超过清单）必须被丢弃并完整重传。
    sourceV2->resetOffsets();
    QVERIFY(QDir().mkpath(QFileInfo(partial).absolutePath()));
    {
        QFile partialFile(partial);
        QVERIFY(partialFile.open(QIODevice::WriteOnly | QIODevice::Truncate));
        QVERIFY(partialFile.write(QByteArray(v2Content.size() + 8, 'x')) ==
                v2Content.size() + 8);
    }
    QMap<QString, QByteArray> v3;
    v3.insert(QStringLiteral("data/blob.bin"), QByteArrayLiteral("third-version"));
    auto sourceV3 = memorySource(QStringLiteral("resume-v3"), QStringLiteral("resume"),
                                 QStringLiteral("3.0.0"), v3, nullptr);
    QVERIFY(sourceV3 != nullptr);
    QVERIFY2(adapter.offline().updateFromSource(*sourceV3, QStringLiteral("resume"), {}, {}, nullptr,
                                                &error),
             qPrintable(error.toString()));
    const QVector<qint64> v3Offsets = sourceV3->readOffsets(QStringLiteral("data/blob.bin"));
    QCOMPARE(v3Offsets.size(), 1);
    QCOMPARE(v3Offsets.first(), qint64(0));
    QVERIFY(adapter.offline().readResource(QStringLiteral("resume"),
                                           QStringLiteral("data/blob.bin"), &read, &error));
    QCOMPARE(read, QByteArrayLiteral("third-version"));
}

void StorageTests::asyncUpdateRunsOffGuiThread() {
    QMap<QString, QByteArray> v1;
    v1.insert(QStringLiteral("data/blob.bin"), QByteArrayLiteral("async-v1"));
    QMap<QString, QByteArray> v2;
    v2.insert(QStringLiteral("data/blob.bin"), QByteArrayLiteral("async-v2"));

    QString v1Directory;
    auto sourceV1 = memorySource(QStringLiteral("async-v1"), QStringLiteral("async-pkg"),
                                 QStringLiteral("1.0.0"), v1, &v1Directory);
    auto sourceV2 = memorySource(QStringLiteral("async-v2"), QStringLiteral("async-pkg"),
                                 QStringLiteral("2.0.0"), v2, nullptr);
    QVERIFY(sourceV1 != nullptr);
    QVERIFY(sourceV2 != nullptr);

    LinuxStorageAdapter adapter(isolatedPaths());
    QVERIFY2(openAdapter(adapter, nullptr), "adapter open failed");
    StorageError error;
    QVERIFY2(adapter.offline().installPackage(v1Directory, {}, {}, &error),
             qPrintable(error.toString()));

    p1::storage::AsyncStorageService service(&adapter);
    QSignalSpy finished(&service, &p1::storage::AsyncStorageService::taskFinished);
    QSignalSpy progress(&service, &p1::storage::AsyncStorageService::taskProgress);
    QSignalSpy planned(&service, &p1::storage::AsyncStorageService::taskPlanned);
    QThread* const guiThread = QThread::currentThread();

    const qint64 taskId = service.updateFromSource(sourceV2.get(), QStringLiteral("async-pkg"));
    QVERIFY(taskId > 0);
    QTRY_VERIFY_WITH_TIMEOUT(finished.count() >= 1, 15000);
    const QList<QVariant> arguments = finished.takeFirst();
    QCOMPARE(arguments.at(0).toLongLong(), taskId);
    QVERIFY2(arguments.at(1).toBool(),
             qPrintable(arguments.at(2).value<StorageError>().toString()));
    QVERIFY(planned.count() >= 1);
    QVERIFY(progress.count() > 0);
    // 真正的文件读取发生在工作线程，而不是 GUI 线程。
    QVERIFY(sourceV2->readThread() != nullptr);
    QVERIFY(sourceV2->readThread() != guiThread);
    QVERIFY(!service.isRunning(taskId));

    QByteArray read;
    QVERIFY(adapter.offline().readResource(QStringLiteral("async-pkg"),
                                           QStringLiteral("data/blob.bin"), &read, &error));
    QCOMPARE(read, QByteArrayLiteral("async-v2"));
}

void StorageTests::asyncCancelReportsCancelled() {
    QMap<QString, QByteArray> v1;
    v1.insert(QStringLiteral("data/blob.bin"), QByteArrayLiteral("small"));
    QMap<QString, QByteArray> v2;
    v2.insert(QStringLiteral("data/blob.bin"), QByteArray(64 * 1024, 'z'));

    QString v1Directory;
    auto sourceV1 = memorySource(QStringLiteral("cancel-v1"), QStringLiteral("cancel-pkg"),
                                 QStringLiteral("1.0.0"), v1, &v1Directory);
    auto sourceV2 = memorySource(QStringLiteral("cancel-v2"), QStringLiteral("cancel-pkg"),
                                 QStringLiteral("2.0.0"), v2, nullptr);
    QVERIFY(sourceV1 != nullptr);
    QVERIFY(sourceV2 != nullptr);

    LinuxStorageAdapter adapter(isolatedPaths());
    QVERIFY2(openAdapter(adapter, nullptr), "adapter open failed");
    StorageError error;
    QVERIFY2(adapter.offline().installPackage(v1Directory, {}, {}, &error),
             qPrintable(error.toString()));

    std::atomic<bool> reading{false};
    QSemaphore gate;
    sourceV2->onRead = [&reading, &gate]() {
        reading.store(true);
        gate.tryAcquire(1, 20000);
    };

    p1::storage::AsyncStorageService service(&adapter);
    QSignalSpy finished(&service, &p1::storage::AsyncStorageService::taskFinished);
    const qint64 taskId = service.updateFromSource(sourceV2.get(), QStringLiteral("cancel-pkg"));
    QVERIFY(taskId > 0);
    QTRY_VERIFY_WITH_TIMEOUT(reading.load(), 20000);
    QVERIFY(service.cancel(taskId));
    gate.release();
    QTRY_VERIFY_WITH_TIMEOUT(finished.count() >= 1, 20000);
    const QList<QVariant> arguments = finished.takeFirst();
    QCOMPARE(arguments.at(0).toLongLong(), taskId);
    QVERIFY(!arguments.at(1).toBool());
    QCOMPARE(int(arguments.at(2).value<StorageError>().code),
             int(StorageErrorCode::Cancelled));
    // 取消后旧版本保持可用。
    QByteArray read;
    QVERIFY(adapter.offline().readResource(QStringLiteral("cancel-pkg"),
                                           QStringLiteral("data/blob.bin"), &read, &error));
    QCOMPARE(read, QByteArrayLiteral("small"));
}

QTEST_GUILESS_MAIN(StorageTests)
#include "StorageTests.moc"
