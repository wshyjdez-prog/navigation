// StorageAdapter 命令行诊断/建包/基准工具。
// 用法示例：
//   p1-storage-cli info
//   p1-storage-cli packages list
//   p1-storage-cli packages create --source ./map.osmx
//       --output resources/offline/base-map --id base-map
//       --name 基础地图 --version 1.0.0 --format osmx
//   p1-storage-cli packages install resources/offline/base-map
//   p1-storage-cli bench --iterations 100
// 退出码：0 成功，1 运行失败，2 用法错误。

#include "LinuxStorageAdapter.h"
#include "OfflinePackage.h"
#include "PackageSource.h"
#include "SqliteDatabase.h"

#include "contracts/StorageAdapter.h"
#include "contracts/StorageTypes.h"

#include <QByteArray>
#include <QCoreApplication>
#include <QDateTime>
#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QFileInfo>
#include <QTemporaryDir>
#include <QTextStream>
#include <QStringConverter>
#include <QStringList>
#include <QSysInfo>
#include <QVector>

#include <algorithm>
#include <cstdio>
#include <functional>

using namespace p1;
using contracts::OfflinePackageInfo;
using contracts::StorageError;
using contracts::StorageErrorCode;

namespace {

QTextStream& Error() {
    static QTextStream stream(stderr);
    static bool configured = false;
    if (!configured) {
        stream.setEncoding(QStringConverter::Utf8);
        configured = true;
    }
    return stream;
}

QTextStream& Output() {
    static QTextStream stream(stdout);
    static bool configured = false;
    if (!configured) {
        stream.setEncoding(QStringConverter::Utf8);
        configured = true;
    }
    return stream;
}

void usage() {
    QTextStream& out = Output();
    out << "用法: p1-storage-cli [--data-dir DIR] [--offline-dir DIR]... <命令> [参数]\n"
        << "\n"
        << "命令:\n"
        << "  info                                   显示路径、schema、完整性与包数量\n"
        << "  db integrity                           执行 PRAGMA integrity_check\n"
        << "  packages list                          列出 bundled/已安装离线包\n"
        << "  packages info <id>                     显示一个包的清单\n"
        << "  packages read <id> <path> [--out FILE] 读取包内资源（默认写 stdout）\n"
        << "  packages install <dir> [--replace]     安装含 manifest.json 的包目录\n"
        << "  packages remove <id>                   删除用户安装包（bundled 只读）\n"
        << "  packages verify <id>                   逐文件校验长度与 SHA-256\n"
        << "  packages available <dir|file://URL>    列出本地离线仓库中的候选包\n"
        << "  packages check <dir|file://URL> <id>   版本比对与增量更新计划（不下载）\n"
        << "  packages update <dir|file://URL> <id> [--allow-downgrade]\n"
        << "                                         下载并增量更新（未变化文件本地复用）\n"
        << "  packages create --source PATH --output DIR --id ID --version V --format F\n"
        << "                  [--name NAME] [--version-code N] [--description S]\n"
        << "                  [--license S] [--attribution S]\n"
        << "                  [--bounds minLat,minLon,maxLat,maxLon] [--replace]\n"
        << "  prefs list [--scope S] | get <scope> <key> | set <scope> <key> <value> | remove <scope> <key>\n"
        << "  favorites list | add <name> <lat> <lon> [--address S] [--note S] | show <id> | remove <id>\n"
        << "  history list [--limit N] | add <kind> <label> [--lat X --lon Y] [--payload S]\n"
        << "          | remove <id> | trim <keep> | clear\n"
        << "  bench [--iterations N]                 本地 SQLite/文件读写基准（非验收数值）\n";
}

int reportError(const StorageError& error) {
    Error() << "错误 [" << QString::fromLatin1(contracts::toString(error.code)) << "] "
            << error.message;
    if (!error.path.isEmpty()) Error() << " (" << error.path << ")";
    Error() << "\n";
    return 1;
}

bool parseDouble(const QString& text, double* value) {
    bool ok = false;
    const double number = text.toDouble(&ok);
    if (!ok) return false;
    if (value) *value = number;
    return true;
}

bool parseInteger(const QString& text, int* value) {
    bool ok = false;
    const int number = text.toInt(&ok);
    if (!ok) return false;
    if (value) *value = number;
    return true;
}

QString flagValue(const QStringList& args, const QString& flag, bool* present = nullptr) {
    if (present) *present = false;
    for (int i = 0; i + 1 < args.size(); ++i) {
        if (args.at(i) == flag) {
            if (present) *present = true;
            return args.at(i + 1);
        }
    }
    return QString();
}

bool hasFlag(const QStringList& args, const QString& flag) {
    return args.contains(flag);
}

QStringList positional(const QStringList& args, const QStringList& knownFlags) {
    QStringList result;
    for (int i = 0; i < args.size(); ++i) {
        if (knownFlags.contains(args.at(i))) {
            ++i; // 跳过参数值
            continue;
        }
        if (args.at(i).startsWith(QLatin1String("--"))) continue;
        result.append(args.at(i));
    }
    return result;
}

void printPlan(QTextStream& out, const contracts::PackageUpdatePlan& plan) {
    out << "action:      " << contracts::toString(plan.action) << "\n"
        << "installed:   "
        << (plan.installed ? plan.installedVersion : QStringLiteral("(未安装)")) << "\n"
        << "available:   " << plan.availableVersion << " (" << plan.availableVersionCode << ")\n"
        << "changes:     " << plan.addedCount << " added, " << plan.modifiedCount << " modified, "
        << plan.removedCount << " removed, " << plan.unchangedCount << " unchanged\n"
        << "transfer:    " << plan.transferBytes() << " bytes (reuse " << plan.unchangedBytes
        << ")\n"
        << "summary:     " << plan.summary() << "\n";
    for (const contracts::PackageFileChange& change : plan.changes) {
        out << "  " << contracts::toString(change.kind) << '\t' << change.path << '\t'
            << change.bytes << "\n";
    }
}

// 兼容 `packages check <dir> <id>` 与 `packages check --repo <dir> <id>` 两种写法。
bool resolveRepoAndId(const QStringList& args, QString* location, QString* packageId) {
    const QString repoFlag = flagValue(args, QStringLiteral("--repo"));
    const QStringList rest = positional(args, {QStringLiteral("--repo")});
    if (!repoFlag.isEmpty()) {
        *location = repoFlag;
        *packageId = rest.isEmpty() ? QString() : rest.first();
        return !packageId->isEmpty();
    }
    if (rest.size() != 2) return false;
    *location = rest.at(0);
    *packageId = rest.at(1);
    return true;
}

int commandInfo(p1::storage::LinuxStorageAdapter& adapter) {
    QTextStream& out = Output();
    const contracts::StoragePaths& paths = adapter.paths();
    out << "dataRoot:          " << paths.dataRoot << "\n"
        << "databaseFile:      " << paths.databaseFile << "\n"
        << "userPackageRoot:   " << paths.userPackageRoot << "\n"
        << "cacheRoot:         " << paths.cacheRoot << "\n"
        << "sqliteVersion:     " << p1::storage::SqliteDatabase::libraryVersion() << "\n"
        << "schemaVersion:     " << adapter.database().userVersion(nullptr) << "\n";
    out << "bundledPackageRoots:\n";
    if (paths.bundledPackageRoots.isEmpty()) out << "  (none)\n";
    for (const QString& root : paths.bundledPackageRoots) {
        out << "  " << root << (QFileInfo(root).isDir() ? " [exists]" : " [missing]") << "\n";
    }
    QString report;
    StorageError error;
    if (!adapter.database().integrityCheck(&report, true, &error)) {
        out << "sqliteQuickCheck:  FAILED (" << report << ")\n";
    } else {
        out << "sqliteQuickCheck:  " << report << "\n";
    }
    QStringList problems;
    const auto packages = adapter.offline().listPackages(&problems, &error);
    if (!error.isOk()) return reportError(error);
    int installed = 0;
    int bundled = 0;
    for (const auto& package : packages) {
        if (package.source == contracts::PackageSource::Installed) ++installed;
        else ++bundled;
    }
    out << "packages:          " << packages.size() << " (installed=" << installed
        << ", bundled=" << bundled << ")\n";
    for (const QString& problem : problems) Error() << "警告: " << problem << "\n";
    return 0;
}

int commandPackages(p1::storage::LinuxStorageAdapter& adapter, QStringList args) {
    QTextStream& out = Output();
    if (args.isEmpty()) {
        Error() << "缺少 packages 子命令\n";
        return 2;
    }
    const QString sub = args.takeFirst();
    StorageError error;
    if (sub == QLatin1String("list")) {
        QStringList problems;
        const auto packages = adapter.offline().listPackages(&problems, &error);
        if (!error.isOk()) return reportError(error);
        out << "id\tversion\tsource\tfiles\tbytes\tname\n";
        for (const auto& package : packages) {
            out << package.id << '\t' << package.version << '\t'
                << contracts::toString(package.source) << '\t' << package.files.size() << '\t'
                << package.totalBytes << '\t' << package.name << "\n";
        }
        for (const QString& problem : problems) Error() << "警告: " << problem << "\n";
        return 0;
    }
    if (sub == QLatin1String("info")) {
        const QStringList rest = positional(args, {});
        if (rest.size() != 1) {
            Error() << "用法: packages info <id>\n";
            return 2;
        }
        OfflinePackageInfo info;
        if (!adapter.offline().packageInfo(rest.first(), &info, &error)) return reportError(error);
        out << "id:          " << info.id << "\n"
            << "name:        " << info.name << "\n"
            << "version:     " << info.version << " (" << info.versionCode << ")\n"
            << "format:      " << info.format << "\n"
            << "source:      " << contracts::toString(info.source) << "\n"
            << "rootPath:    " << info.rootPath << "\n"
            << "createdAt:   " << info.createdAt << "\n"
            << "files:       " << info.files.size() << " (" << info.totalBytes << " bytes)\n";
        if (info.hasBounds) {
            out << "bounds:      " << info.minLat << "," << info.minLon << " - " << info.maxLat
                << "," << info.maxLon << "\n";
        }
        for (const auto& file : info.files) {
            out << "  " << file.path << "\t" << file.bytes << "\t" << file.sha256 << "\t"
                << file.role << "\n";
        }
        return 0;
    }
    if (sub == QLatin1String("read")) {
        const QString outPath = flagValue(args, QStringLiteral("--out"));
        const QStringList rest = positional(args, {QStringLiteral("--out")});
        if (rest.size() != 2) {
            Error() << "用法: packages read <id> <path> [--out FILE]\n";
            return 2;
        }
        QByteArray bytes;
        if (!adapter.offline().readResource(rest.at(0), rest.at(1), &bytes, &error)) {
            return reportError(error);
        }
        if (outPath.isEmpty()) {
            const qint64 written = static_cast<qint64>(fwrite(bytes.constData(), 1, bytes.size(), stdout));
            return written == bytes.size() ? 0 : 1;
        }
        QFile file(outPath);
        if (!file.open(QIODevice::WriteOnly | QIODevice::Truncate) ||
            file.write(bytes) != bytes.size()) {
            Error() << "写入 " << outPath << " 失败: " << file.errorString() << "\n";
            return 1;
        }
        out << "已写入 " << outPath << "（" << bytes.size() << " 字节）\n";
        return 0;
    }
    if (sub == QLatin1String("install")) {
        const bool replace = hasFlag(args, QStringLiteral("--replace"));
        const QStringList rest = positional(args, {QStringLiteral("--replace")});
        if (rest.size() != 1) {
            Error() << "用法: packages install <dir> [--replace]\n";
            return 2;
        }
        contracts::PackageInstallOptions options;
        options.replaceExisting = replace;
        contracts::StorageCallbacks callbacks;
        int lastPercent = -10;
        callbacks.progress = [&](int percent, const QString& stage) {
            if (percent - lastPercent >= 10 || percent == 100) {
                lastPercent = percent;
                Error() << percent << "% " << stage << "\n";
            }
        };
        callbacks.log = [](const QString& message) { Error() << message << "\n"; };
        if (!adapter.offline().installPackage(rest.first(), options, callbacks, &error)) {
            return reportError(error);
        }
        out << "安装完成\n";
        return 0;
    }
    if (sub == QLatin1String("remove")) {
        const QStringList rest = positional(args, {});
        if (rest.size() != 1) {
            Error() << "用法: packages remove <id>\n";
            return 2;
        }
        if (!adapter.offline().removePackage(rest.first(), &error)) return reportError(error);
        out << "已删除\n";
        return 0;
    }
    if (sub == QLatin1String("verify")) {
        const QStringList rest = positional(args, {});
        if (rest.size() != 1) {
            Error() << "用法: packages verify <id>\n";
            return 2;
        }
        QStringList problems;
        const bool ok = adapter.offline().verifyPackage(rest.first(), &problems, {}, &error);
        if (!error.isOk()) return reportError(error);
        for (const QString& problem : problems) out << "问题: " << problem << "\n";
        out << (ok ? "校验通过" : "校验失败") << "\n";
        return ok ? 0 : 1;
    }
    if (sub == QLatin1String("available")) {
        const QString repoFlag = flagValue(args, QStringLiteral("--repo"));
        const QStringList rest = positional(args, {QStringLiteral("--repo")});
        const QString location =
            repoFlag.isEmpty() ? (rest.isEmpty() ? QString() : rest.first()) : repoFlag;
        if (location.isEmpty()) {
            Error() << "用法: packages available <dir|file://URL> [--repo DIR]\n";
            return 2;
        }
        StorageError sourceError;
        const auto source = p1::storage::LocalMirrorPackageSource::fromLocation(location, &sourceError);
        if (!source) return reportError(sourceError);
        out << "source: " << source->describe() << "\n";
        QStringList problems;
        const auto packages = source->listPackages(&problems, &error);
        if (!error.isOk()) return reportError(error);
        out << "id\tversion\tcode\tformat\tfiles\tbytes\n";
        for (const auto& package : packages) {
            out << package.id << '\t' << package.version << '\t' << package.versionCode << '\t'
                << package.format << '\t' << package.files.size() << '\t' << package.totalBytes
                << "\n";
        }
        for (const QString& problem : problems) Error() << "警告: " << problem << "\n";
        return 0;
    }
    if (sub == QLatin1String("check") || sub == QLatin1String("update")) {
        QString location;
        QString packageId;
        if (!resolveRepoAndId(args, &location, &packageId)) {
            Error() << "用法: packages " << sub << " <dir|file://URL> <id> [--allow-downgrade]\n";
            return 2;
        }
        StorageError sourceError;
        const auto source = p1::storage::LocalMirrorPackageSource::fromLocation(location, &sourceError);
        if (!source) return reportError(sourceError);
        contracts::PackageUpdateOptions options;
        options.allowDowngrade = hasFlag(args, QStringLiteral("--allow-downgrade"));
        out << "source: " << source->describe() << "\n";
        contracts::PackageUpdatePlan plan;
        if (sub == QLatin1String("check")) {
            if (!adapter.offline().planUpdate(*source, packageId, options, &plan, &error)) {
                return reportError(error);
            }
            printPlan(out, plan);
            return 0;
        }
        contracts::StorageCallbacks callbacks;
        int lastPercent = -10;
        callbacks.progress = [&](int percent, const QString& stage) {
            if (percent - lastPercent >= 10 || percent == 100) {
                lastPercent = percent;
                Error() << percent << "% " << stage << "\n";
            }
        };
        callbacks.log = [](const QString& message) { Error() << message << "\n"; };
        if (!adapter.offline().updateFromSource(*source, packageId, options, callbacks, &plan,
                                                &error)) {
            return reportError(error);
        }
        printPlan(out, plan);
        out << "更新完成\n";
        return 0;
    }
    if (sub == QLatin1String("create")) {
        contracts::PackageBuildSpec spec;
        spec.id = flagValue(args, QStringLiteral("--id"));
        spec.name = flagValue(args, QStringLiteral("--name"));
        spec.version = flagValue(args, QStringLiteral("--version"));
        spec.format = flagValue(args, QStringLiteral("--format"));
        spec.description = flagValue(args, QStringLiteral("--description"));
        spec.license = flagValue(args, QStringLiteral("--license"));
        spec.attribution = flagValue(args, QStringLiteral("--attribution"));
        const QString source = flagValue(args, QStringLiteral("--source"));
        const QString output = flagValue(args, QStringLiteral("--output"));
        const QString versionCode = flagValue(args, QStringLiteral("--version-code"));
        if (!versionCode.isEmpty()) {
            int code = 0;
            if (!parseInteger(versionCode, &code)) {
                Error() << "--version-code 不是整数\n";
                return 2;
            }
            spec.versionCode = code;
        }
        const QString bounds = flagValue(args, QStringLiteral("--bounds"));
        if (!bounds.isEmpty()) {
            const QStringList parts = bounds.split(QLatin1Char(','));
            if (parts.size() != 4 || !parseDouble(parts.at(0), &spec.minLat) ||
                !parseDouble(parts.at(1), &spec.minLon) ||
                !parseDouble(parts.at(2), &spec.maxLat) ||
                !parseDouble(parts.at(3), &spec.maxLon)) {
                Error() << "--bounds 需要 minLat,minLon,maxLat,maxLon\n";
                return 2;
            }
            spec.hasBounds = true;
        }
        if (source.isEmpty() || output.isEmpty() || spec.id.isEmpty() || spec.version.isEmpty() ||
            spec.format.isEmpty()) {
            Error() << "create 需要 --source/--output/--id/--version/--format\n";
            return 2;
        }
        contracts::StorageCallbacks callbacks;
        int lastPercent = -10;
        callbacks.progress = [&](int percent, const QString& stage) {
            if (percent - lastPercent >= 10 || percent == 100) {
                lastPercent = percent;
                Error() << percent << "% " << stage << "\n";
            }
        };
        callbacks.log = [](const QString& message) { Error() << message << "\n"; };
        const bool replace = hasFlag(args, QStringLiteral("--replace"));
        if (!p1::storage::OfflinePackage::build(source, output, spec, callbacks, replace, &error)) {
            return reportError(error);
        }
        out << "已创建 " << output << "\n";
        return 0;
    }
    Error() << "未知 packages 子命令: " << sub << "\n";
    return 2;
}

int commandPrefs(p1::storage::LinuxStorageAdapter& adapter, QStringList args) {
    QTextStream& out = Output();
    if (args.isEmpty()) {
        Error() << "缺少 prefs 子命令\n";
        return 2;
    }
    const QString sub = args.takeFirst();
    StorageError error;
    if (sub == QLatin1String("list")) {
        const QString scope = flagValue(args, QStringLiteral("--scope"));
        const auto entries = adapter.user().preferences(scope, &error);
        if (!error.isOk()) return reportError(error);
        for (const auto& entry : entries) {
            out << entry.scope << '\t' << entry.key << '\t' << entry.value << '\t'
                << entry.updatedAtMs << "\n";
        }
        return 0;
    }
    if (sub == QLatin1String("get")) {
        const QStringList rest = positional(args, {});
        if (rest.size() != 2) {
            Error() << "用法: prefs get <scope> <key>\n";
            return 2;
        }
        QString value;
        bool found = false;
        if (!adapter.user().preference(rest.at(0), rest.at(1), &value, &found, &error)) {
            return reportError(error);
        }
        if (!found) {
            Error() << "未设置\n";
            return 1;
        }
        out << value << "\n";
        return 0;
    }
    if (sub == QLatin1String("set")) {
        const QStringList rest = positional(args, {});
        if (rest.size() != 3) {
            Error() << "用法: prefs set <scope> <key> <value>\n";
            return 2;
        }
        if (!adapter.user().setPreference(rest.at(0), rest.at(1), rest.at(2), &error)) {
            return reportError(error);
        }
        return 0;
    }
    if (sub == QLatin1String("remove")) {
        const QStringList rest = positional(args, {});
        if (rest.size() != 2) {
            Error() << "用法: prefs remove <scope> <key>\n";
            return 2;
        }
        if (!adapter.user().removePreference(rest.at(0), rest.at(1), &error)) {
            return reportError(error);
        }
        return 0;
    }
    Error() << "未知 prefs 子命令: " << sub << "\n";
    return 2;
}

int commandFavorites(p1::storage::LinuxStorageAdapter& adapter, QStringList args) {
    QTextStream& out = Output();
    if (args.isEmpty()) {
        Error() << "缺少 favorites 子命令\n";
        return 2;
    }
    const QString sub = args.takeFirst();
    StorageError error;
    if (sub == QLatin1String("list")) {
        const auto favorites = adapter.user().favorites(&error);
        if (!error.isOk()) return reportError(error);
        for (const auto& place : favorites) {
            out << place.id << '\t' << place.lat << '\t' << place.lon << '\t' << place.name << '\t'
                << place.address << "\n";
        }
        return 0;
    }
    if (sub == QLatin1String("add")) {
        const QString address = flagValue(args, QStringLiteral("--address"));
        const QString note = flagValue(args, QStringLiteral("--note"));
        const QStringList rest = positional(args, {QStringLiteral("--address"), QStringLiteral("--note")});
        if (rest.size() != 3) {
            Error() << "用法: favorites add <name> <lat> <lon> [--address S] [--note S]\n";
            return 2;
        }
        contracts::FavoritePlace place;
        place.name = rest.at(0);
        if (!parseDouble(rest.at(1), &place.lat) || !parseDouble(rest.at(2), &place.lon)) {
            Error() << "lat/lon 不是数字\n";
            return 2;
        }
        place.address = address;
        place.note = note;
        const qint64 id = adapter.user().addFavorite(place, &error);
        if (id <= 0) return reportError(error);
        out << id << "\n";
        return 0;
    }
    if (sub == QLatin1String("show")) {
        const QStringList rest = positional(args, {});
        if (rest.size() != 1) {
            Error() << "用法: favorites show <id>\n";
            return 2;
        }
        bool ok = false;
        const qint64 id = rest.first().toLongLong(&ok);
        if (!ok) {
            Error() << "id 不是整数\n";
            return 2;
        }
        contracts::FavoritePlace place;
        if (!adapter.user().favorite(id, &place, &error)) return reportError(error);
        out << "id:      " << place.id << "\n"
            << "name:    " << place.name << "\n"
            << "address: " << place.address << "\n"
            << "lat/lon: " << place.lat << "," << place.lon << "\n"
            << "note:    " << place.note << "\n"
            << "created: " << place.createdAtMs << "\n"
            << "updated: " << place.updatedAtMs << "\n";
        return 0;
    }
    if (sub == QLatin1String("remove")) {
        const QStringList rest = positional(args, {});
        if (rest.size() != 1) {
            Error() << "用法: favorites remove <id>\n";
            return 2;
        }
        bool ok = false;
        const qint64 id = rest.first().toLongLong(&ok);
        if (!ok) {
            Error() << "id 不是整数\n";
            return 2;
        }
        if (!adapter.user().removeFavorite(id, &error)) return reportError(error);
        return 0;
    }
    Error() << "未知 favorites 子命令: " << sub << "\n";
    return 2;
}

int commandHistory(p1::storage::LinuxStorageAdapter& adapter, QStringList args) {
    QTextStream& out = Output();
    if (args.isEmpty()) {
        Error() << "缺少 history 子命令\n";
        return 2;
    }
    const QString sub = args.takeFirst();
    StorageError error;
    if (sub == QLatin1String("list")) {
        const QString limitText = flagValue(args, QStringLiteral("--limit"));
        int limit = 100;
        if (!limitText.isEmpty() && !parseInteger(limitText, &limit)) {
            Error() << "--limit 不是整数\n";
            return 2;
        }
        const auto entries = adapter.user().history(limit, &error);
        if (!error.isOk()) return reportError(error);
        for (const auto& entry : entries) {
            out << entry.id << '\t' << entry.occurredAtMs << '\t' << entry.kind << '\t'
                << entry.label << '\t' << (entry.hasPosition ? entry.lat : 0.0) << '\t'
                << (entry.hasPosition ? entry.lon : 0.0) << "\n";
        }
        return 0;
    }
    if (sub == QLatin1String("add")) {
        const QString latText = flagValue(args, QStringLiteral("--lat"));
        const QString lonText = flagValue(args, QStringLiteral("--lon"));
        const QString payload = flagValue(args, QStringLiteral("--payload"));
        const QStringList rest = positional(
            args, {QStringLiteral("--lat"), QStringLiteral("--lon"), QStringLiteral("--payload")});
        if (rest.size() != 2) {
            Error() << "用法: history add <kind> <label> [--lat X --lon Y] [--payload S]\n";
            return 2;
        }
        contracts::HistoryEntry entry;
        entry.kind = rest.at(0);
        entry.label = rest.at(1);
        entry.payload = payload;
        if (!latText.isEmpty() || !lonText.isEmpty()) {
            if (!parseDouble(latText, &entry.lat) || !parseDouble(lonText, &entry.lon)) {
                Error() << "--lat/--lon 不是数字\n";
                return 2;
            }
            entry.hasPosition = true;
        }
        const qint64 id = adapter.user().addHistory(entry, &error);
        if (id <= 0) return reportError(error);
        out << id << "\n";
        return 0;
    }
    if (sub == QLatin1String("remove")) {
        const QStringList rest = positional(args, {});
        if (rest.size() != 1) {
            Error() << "用法: history remove <id>\n";
            return 2;
        }
        bool ok = false;
        const qint64 id = rest.first().toLongLong(&ok);
        if (!ok) {
            Error() << "id 不是整数\n";
            return 2;
        }
        if (!adapter.user().removeHistory(id, &error)) return reportError(error);
        out << "已删除\n";
        return 0;
    }
    if (sub == QLatin1String("trim")) {
        const QStringList rest = positional(args, {});
        if (rest.size() != 1) {
            Error() << "用法: history trim <keep>\n";
            return 2;
        }
        int keep = 0;
        if (!parseInteger(rest.first(), &keep)) {
            Error() << "keep 不是整数\n";
            return 2;
        }
        const int removed = adapter.user().trimHistory(keep, &error);
        if (removed < 0) return reportError(error);
        out << "删除 " << removed << " 条\n";
        return 0;
    }
    if (sub == QLatin1String("clear")) {
        if (!adapter.user().clearHistory(&error)) return reportError(error);
        out << "已清空\n";
        return 0;
    }
    Error() << "未知 history 子命令: " << sub << "\n";
    return 2;
}

int commandDb(p1::storage::LinuxStorageAdapter& adapter, QStringList args) {
    QTextStream& out = Output();
    if (args.isEmpty() || args.first() != QLatin1String("integrity")) {
        Error() << "用法: db integrity\n";
        return 2;
    }
    QString report;
    StorageError error;
    if (!adapter.database().integrityCheck(&report, false, &error)) return reportError(error);
    out << report << "\n";
    return 0;
}

int commandBench(p1::storage::LinuxStorageAdapter& adapter, QStringList args) {
    Q_UNUSED(adapter);
    QTextStream& out = Output();
    const QString iterationsText = flagValue(args, QStringLiteral("--iterations"));
    int iterations = 100;
    if (!iterationsText.isEmpty() && !parseInteger(iterationsText, &iterations)) {
        Error() << "--iterations 不是整数\n";
        return 2;
    }
    iterations = std::clamp(iterations, 5, 10000);

    QTemporaryDir temporary;
    if (!temporary.isValid()) {
        Error() << "无法创建临时目录\n";
        return 1;
    }
    contracts::StoragePaths paths =
        contracts::StoragePaths::resolve(temporary.path() + QStringLiteral("/data"));
    // 基准只关心本临时数据目录，排除开发树/安装目录中的 bundled 包。
    paths.bundledPackageRoots.clear();
    p1::storage::LinuxStorageAdapter bench(paths);
    StorageError error;
    if (!bench.open(&error)) return reportError(error);

    const QString source = temporary.path() + QStringLiteral("/source");
    QDir().mkpath(source + QStringLiteral("/data"));
    {
        QFile blob(source + QStringLiteral("/data/blob.bin"));
        if (!blob.open(QIODevice::WriteOnly)) {
            Error() << "无法创建基准文件\n";
            return 1;
        }
        const QByteArray chunk(1024 * 1024, 'x');
        blob.write(chunk);
        QFile metadata(source + QStringLiteral("/data/metadata.json"));
        if (!metadata.open(QIODevice::WriteOnly) ||
            metadata.write("{\"sample\":true}\n") < 0) {
            Error() << "无法创建基准元数据文件\n";
            return 1;
        }
    }
    contracts::PackageBuildSpec spec;
    spec.id = QStringLiteral("bench-package");
    spec.name = QStringLiteral("Benchmark package");
    spec.version = QStringLiteral("1.0.0");
    spec.format = QStringLiteral("p1-json");
    const QString packageDirectory = temporary.path() + QStringLiteral("/repo/bench-package");
    QElapsedTimer installTimer;
    installTimer.start();
    if (!p1::storage::OfflinePackage::build(source, packageDirectory, spec, {}, false, &error)) {
        return reportError(error);
    }
    if (!bench.offline().installPackage(packageDirectory, {}, {}, &error)) return reportError(error);
    const qint64 installUs = installTimer.nsecsElapsed() / 1000;

    auto measure = [&](const QString& name, int count, const std::function<bool()>& operation) {
        QVector<qint64> samples;
        samples.reserve(count);
        for (int i = 0; i < count; ++i) {
            QElapsedTimer timer;
            timer.start();
            if (!operation()) {
                Error() << "基准 " << name << " 第 " << i << " 次失败\n";
                return false;
            }
            samples.append(timer.nsecsElapsed() / 1000);
        }
        std::sort(samples.begin(), samples.end());
        const qint64 median = samples.at(samples.size() / 2);
        const int p95Index = std::min<int>(samples.size() - 1,
                                           static_cast<int>((samples.size() * 95 + 99) / 100) - 1);
        out << name << ',' << count << ',' << median << ',' << samples.at(p95Index) << "\n";
        return true;
    };

    out << "# p1-storage-cli bench（开发机/目标机运行均可；未在统一 Ubuntu VM 复测时不作验收数值）\n"
        << "# qt=" << QT_VERSION_STR << " os=" << QSysInfo::productType() << "\n"
        << "# install_once_us=" << installUs << "\n"
        << "metric,count,median_us,p95_us\n";
    QStringList problems;
    if (!measure(QStringLiteral("listPackages"), iterations, [&]() {
            const auto packages = bench.offline().listPackages(&problems, &error);
            return error.isOk() && packages.size() == 1;
        })) {
        return reportError(error);
    }
    if (!measure(QStringLiteral("resourcePath"), iterations, [&]() {
            return !bench.offline()
                        .resourcePath(QStringLiteral("bench-package"), QStringLiteral("data/blob.bin"),
                                      &error)
                        .isEmpty();
        })) {
        return reportError(error);
    }
    QByteArray bytes;
    if (!measure(QStringLiteral("readResource1MiB"), std::max(5, iterations / 2), [&]() {
            return bench.offline().readResource(QStringLiteral("bench-package"),
                                                QStringLiteral("data/blob.bin"), &bytes, &error);
        })) {
        return reportError(error);
    }
    int counter = 0;
    if (!measure(QStringLiteral("setPreference"), iterations, [&]() {
            return bench.user().setPreference(QStringLiteral("bench"), QStringLiteral("k"),
                                              QString::number(++counter), &error);
        })) {
        return reportError(error);
    }
    if (!measure(QStringLiteral("getPreference"), iterations, [&]() {
            QString value;
            bool found = false;
            return bench.user().preference(QStringLiteral("bench"), QStringLiteral("k"), &value,
                                           &found, &error) &&
                   found;
        })) {
        return reportError(error);
    }
    out.flush();
    return 0;
}

} // namespace

int main(int argc, char** argv) {
    QCoreApplication application(argc, argv);
    QCoreApplication::setApplicationName(QStringLiteral("p1-storage-cli"));

    QStringList arguments = application.arguments();
    arguments.removeFirst();
    QString dataDirectory;
    QStringList bundledRoots;
    int index = 0;
    for (; index < arguments.size(); ++index) {
        if (arguments.at(index) == QLatin1String("--data-dir") && index + 1 < arguments.size()) {
            dataDirectory = arguments.at(++index);
        } else if (arguments.at(index) == QLatin1String("--offline-dir") &&
                   index + 1 < arguments.size()) {
            bundledRoots.append(arguments.at(++index));
        } else {
            break;
        }
    }
    QStringList rest = arguments.mid(index);
    if (rest.isEmpty()) {
        usage();
        return 2;
    }
    const QString command = rest.takeFirst();
    if (command == QLatin1String("--help") || command == QLatin1String("-h")) {
        usage();
        return 0;
    }

    const contracts::StoragePaths paths =
        contracts::StoragePaths::resolve(dataDirectory, bundledRoots);
    p1::storage::LinuxStorageAdapter adapter(paths);
    StorageError error;
    if (!adapter.open(&error)) return reportError(error);

    if (command == QLatin1String("info")) return commandInfo(adapter);
    if (command == QLatin1String("db")) return commandDb(adapter, rest);
    if (command == QLatin1String("packages")) return commandPackages(adapter, rest);
    if (command == QLatin1String("prefs")) return commandPrefs(adapter, rest);
    if (command == QLatin1String("favorites")) return commandFavorites(adapter, rest);
    if (command == QLatin1String("history")) return commandHistory(adapter, rest);
    if (command == QLatin1String("bench")) return commandBench(adapter, rest);

    Error() << "未知命令: " << command << "\n";
    usage();
    return 2;
}
