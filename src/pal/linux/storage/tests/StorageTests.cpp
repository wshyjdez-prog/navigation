#include <QtTest>

#include "LinuxStorageAdapter.h"
#include "OfflinePackage.h"
#include "OfflinePackageStore.h"
#include "SqliteDatabase.h"
#include "StorageIo.h"
#include "UserDataStore.h"

#include "contracts/StorageAdapter.h"
#include "contracts/StorageTypes.h"

#include <QCryptographicHash>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QTemporaryDir>

#include <atomic>
#include <memory>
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

private:
    StoragePaths isolatedPaths() const;
    QString buildPackage(const QString& outputName, const QString& id, const QString& version,
                         const QByteArray& content, const QString& fileName) const;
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
    QCOMPARE(adapter.user().trimHistory(1, &error), 2);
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

QTEST_GUILESS_MAIN(StorageTests)
#include "StorageTests.moc"
