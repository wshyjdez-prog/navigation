#pragma once
// Linux asset cache. Files are published as immutable, leased generations.
#include "app/NavigationRuntime.h"
#include "app/NavigationWorkflow.h"
#include "algorithms/fmm/ScopedChild.h"

#include <QCryptographicHash>
#include <QDataStream>
#include <QDeadlineTimer>
#include <QDateTime>
#include <QDir>
#include <QDirIterator>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QRegularExpression>
#include <QSaveFile>
#include <QStorageInfo>
#include <QStandardPaths>
#include <QThread>

#include <algorithm>
#include <cerrno>
#include <fcntl.h>
#include <map>
#include <mutex>
#include <sys/file.h>
#include <sys/stat.h>
#include <tuple>
#include <unistd.h>

namespace p1::app::fmmcache {
using Seal = algorithms::FmmResourceSeal;
using Token = algorithms::Cancellation;
inline constexpr qint64 MiB = 1024 * 1024;
inline constexpr qint64 manifestAllowance = 16 * 1024;
inline constexpr qint64 allocationAllowance = 64 * 1024;
inline constexpr qint64 entryLimit = 768 * MiB;
inline constexpr int maxEntries = 32;
inline const QStringList filenames{"network.shp","network.shx","network.dbf","ubodt.csv"};

using Preparation = MatchingPreparation;

inline bool sameInode(const struct stat& a, const struct stat& b) {
    return a.st_dev == b.st_dev && a.st_ino == b.st_ino;
}

class Lock {
public:
    Lock(const QString& name, int mode, const Preparation& prep, bool wait, bool directory)
        : name_(QFile::encodeName(name)) {
        prep.check();
        const int flags = directory ? O_RDONLY | O_DIRECTORY : O_RDWR | O_CREAT;
        fd_ = ::open(name_.constData(), flags | O_CLOEXEC | O_NOFOLLOW, 0600);
        if (fd_ < 0) return;
        try {
            while (::flock(fd_, mode | LOCK_NB) < 0) {
                const auto error = errno;
                if (!wait || (error != EWOULDBLOCK && error != EINTR)) { reset(); return; }
                prep.check();
                QThread::msleep(prep.interval(20));
            }
            prep.check();
            if (!matches(name)) reset();
        } catch (...) {
            reset();
            throw;
        }
    }
    ~Lock() { reset(); }
    Lock(const Lock&) = delete;
    Lock& operator=(const Lock&) = delete;
    explicit operator bool() const { return fd_ >= 0; }
    int fd() const { return fd_; }
    bool matches(const QString& name) const {
        struct stat open{}, current{};
        return fd_ >= 0 && ::fstat(fd_, &open) == 0 &&
            ::lstat(QFile::encodeName(name).constData(), &current) == 0 && sameInode(open,current);
    }
private:
    QByteArray name_;
    int fd_ = -1;
    void reset() { if (fd_ >= 0) ::close(fd_); fd_ = -1; }
};

struct Stamp {
    qint64 device, inode, size, mtSec, mtNs, ctSec, ctNs;
    bool operator==(const Stamp& b) const {
        return std::tie(device,inode,size,mtSec,mtNs,ctSec,ctNs)
              == std::tie(b.device,b.inode,b.size,b.mtSec,b.mtNs,b.ctSec,b.ctNs);
    }
    bool operator!=(const Stamp& b) const { return !(*this == b); }
    qint64 mtimeMs() const { return mtSec * 1000 + mtNs / 1000000; }
};
inline std::optional<Stamp> stamp(const QString& path) {
    struct stat st{};
    if (::lstat(QFile::encodeName(path).constData(), &st) != 0 || !S_ISREG(st.st_mode))
        return std::nullopt;
    return Stamp{qint64(st.st_dev),qint64(st.st_ino),st.st_size,st.st_mtim.tv_sec,st.st_mtim.tv_nsec,
                 st.st_ctim.tv_sec,st.st_ctim.tv_nsec};
}
using Stamps = std::array<Stamp, 5>;
inline std::optional<Stamps> stamps(const QDir& entry) {
    Stamps result{};
    for (int i = 0; i < 5; ++i) {
        const auto value = stamp(entry.filePath(i < 4 ? filenames[i] : "manifest.json"));
        if (!value || value->size <= 0) return {};
        result[i] = *value;
    }
    return result;
}

inline std::optional<QByteArray> hashFile(const QString& name, const Preparation& prep) {
    const auto before = stamp(name);
    if (!before) return {};
    QFile in(name);
    if (!in.open(QIODevice::ReadOnly)) return {};
    QCryptographicHash hash(QCryptographicHash::Sha256);
    QByteArray block(256*1024, Qt::Uninitialized);
    while (!in.atEnd()) {
        prep.check();
        const qint64 size = in.read(block.data(),block.size());
        if (size <= 0) return {};
        hash.addData(QByteArrayView(block.constData(),size));
    }
    if (stamp(name) != before) return {};
    return hash.result();
}
inline qint64 envBytes(const char* name, qint64 fallback) {
    bool ok = false;
    const auto bytes = qgetenv(name).toLongLong(&ok);
    return ok && bytes > 0 ? bytes : fallback;
}
inline bool isKey(const QString& text) {
    static const QRegularExpression expression("^[a-f0-9]{64}$");
    return expression.match(text).hasMatch();
}
inline bool isGeneration(const QString& name) {
    static const QRegularExpression pattern(R"(^[a-f0-9]{64}\.[a-zA-Z0-9]{6}$)");
    return pattern.match(name).hasMatch();
}
inline QString compatibilityKey(const RoadNetwork& network, const algorithms::model::GraphData& graph,
    const QString& version, const QString& fmm, const QString& generator, int delta, const Preparation& prep) {

    const QString backend = QStringLiteral(P1_FMM_CACHE_BACKEND_ID);
    const auto matcher = hashFile(fmm, prep);
    const auto build = hashFile(generator, prep);
    if (!matcher || !build) return {};
    QByteArray chunk;
    QDataStream stream(&chunk,QIODevice::WriteOnly);
    stream.setVersion(QDataStream::Qt_6_0);
    stream.setByteOrder(QDataStream::LittleEndian);
    QCryptographicHash digest(QCryptographicHash::Sha256);
    auto flush = [&] { digest.addData(chunk); chunk.clear(); stream.device()->seek(0); };
    const auto& bounds = network.roads->bounds();
    const auto& meta = graph.metadata;
    const QString mode = version.endsWith("/car") ? "car" : version.endsWith("/general") ? "general" : "batch-full";
    stream << QByteArray("p1-fmm-v2/shp-xy-segments/dbf-id12/ubodt-csv-v1")
           << backend << *matcher << *build << version << mode << network.version
           << network.roads->info().sourceSha256 << network.roads->info().datasetId
           << QString::fromStdString(meta.dataset_id) << QString::fromStdString(meta.version)
           << QString::fromStdString(meta.frame.definition) << qint32(meta.frame.system)
           << qint32(meta.frame.unit) << qint32(delta)
           << bounds.valid << bounds.minLat << bounds.minLon << bounds.maxLat << bounds.maxLon
           << quint64(graph.nodes.size()) << quint64(graph.edges.size());
    std::size_t count = 0;
    for (const auto& node : graph.nodes) {
        if ((count++ & 1023) == 0) prep.check();
        stream << quint64(node.id.value) << node.position.x_m << node.position.y_m;
        if (chunk.size() >= 65536) flush();
    }
    for (const auto& edge : graph.edges) {
        if ((count++ & 1023) == 0) prep.check();
        // Order defines internal OGR/FMM row IDs. The DBF ID mapping follows edge.id.
        stream << quint64(edge.id.value) << quint64(edge.from.value) << quint64(edge.to.value)
               << edge.length_m << edge.cost_m << quint64(edge.geometry.size());
        for (const auto& point : edge.geometry) {
            if ((count++ & 1023) == 0) prep.check();
            stream << point.x_m << point.y_m;
            if (chunk.size() >= 65536) flush();
        }
    }
    flush();
    prep.check();
    return QString::fromLatin1(digest.result().toHex());
}

struct Memo { Stamps stamp; Seal seal; };
inline std::mutex memoLock;
inline std::map<QString,Memo> memo;

inline void remember(const QDir& entry, const Stamps& versions, const Seal& sealed) {
    std::lock_guard<std::mutex> lock(memoLock);
    if (memo.size() >= maxEntries && memo.find(entry.path()) == memo.end()) memo.erase(memo.begin());
    memo.insert_or_assign(entry.path(),Memo{versions,sealed});
}

inline qint64 treeBytes(const QDir& directory, const Preparation& prep) {
    qint64 bytes = 0;
    QDirIterator walk(directory.path(),QDir::AllEntries|QDir::NoDotAndDotDot|QDir::Hidden|QDir::System,
                      QDirIterator::Subdirectories);
    while (walk.hasNext()) {
        prep.check();
        const auto path = QFile::encodeName(walk.next());
        struct stat info{};
        if (::lstat(path.constData(), &info) != 0) {
            if (errno == ENOENT) continue; // A private lease can finish while we take the snapshot.
            throw MatchingNetworkError(algorithms::FmmStatus::ExecutionFailed, "无法计量匹配资源");
        }
        if (S_ISDIR(info.st_mode) && ::access(path.constData(), R_OK | X_OK) != 0)
            throw MatchingNetworkError(algorithms::FmmStatus::ExecutionFailed, "匹配资源目录不可计量");
        if (!S_ISDIR(info.st_mode)) bytes += info.st_size;
    }
    return bytes;
}

inline bool cleanup(const QDir& directory, const Lock& lease) {
    if (!lease.matches(directory.path())) return false;
    if (QDir(directory).removeRecursively()) return true;
    return false;
}

struct LeasedSeal {
    std::shared_ptr<Lock> lease;
    Seal seal;
    QString privatePath;
    ~LeasedSeal() {
        if (!privatePath.isEmpty()) cleanup(QDir(privatePath),*lease);
    }
};

inline std::shared_ptr<const Seal> hold(std::shared_ptr<Lock> lease, Seal seal,
                                       QString privatePath = {}) {
    auto handle = std::make_shared<LeasedSeal>();
    handle->lease = std::move(lease);
    handle->seal = std::move(seal);
    handle->privatePath = std::move(privatePath);
    const auto* sealView=&handle->seal;
    const auto fd=handle->lease->fd();
    return std::shared_ptr<const Seal>(sealView,algorithms::managed::SealOwner{algorithms::managed::Lease{fd,std::move(handle)}});
}

inline bool markerValid(const QDir& dir) {
    const auto a = stamp(dir.filePath(".lease"));
    const auto b = stamp(dir.filePath(".lease-anchor"));
    return a && b && a->device == b->device && a->inode == b->inode;
}

inline bool createMarker(const QDir& dir) {
    const auto name = QFile::encodeName(dir.filePath(".lease"));
    const auto anchor = QFile::encodeName(dir.filePath(".lease-anchor"));
    const int fd = ::open(name.constData(),O_RDWR|O_CLOEXEC|O_CREAT|O_EXCL|O_NOFOLLOW,0600);
    if (fd < 0) return false;
    ::close(fd);
    return ::link(name.constData(),anchor.constData()) == 0;
}

inline QString cachePath() {
    const auto root = QStandardPaths::writableLocation(QStandardPaths::GenericCacheLocation);
    return qEnvironmentVariable("P1_FMM_CACHE_DIR", QDir(root).filePath("p1-navigation/fmm-assets-v2"));
}

class Cache {
public:
    explicit Cache(QString path) : root_(std::move(path)), budget_(qMin(envBytes("P1_FMM_CACHE_BYTES",2*1024*MiB),2*1024*MiB)) {}
    using Build = std::function<std::shared_ptr<const Seal>(const QString&,qint64,algorithms::managed::Lease)>;

    std::shared_ptr<const Seal> acquire(const QString& key, qint64 shapeBytes, qint64 nodeCount,
                                        const Preparation& prep, const Build& build) {
        prep.check();
        const auto encoded = QFile::encodeName(root_.absolutePath());
        if (!root_.isAbsolute() || !QDir().mkpath(QFileInfo(root_.path()).absolutePath()) ||
            (::mkdir(encoded.constData(),0700) != 0 && errno != EEXIST)) fail("匹配资源目录不可用");
        struct stat rootStat{};
        if (::lstat(QFile::encodeName(root_.path()).constData(),&rootStat) != 0 ||
            !S_ISDIR(rootStat.st_mode) || rootStat.st_uid != ::geteuid() || (rootStat.st_mode & 077) != 0)
            fail("匹配资源目录权限或身份无效");
        bool publish = isKey(key);
        if (publish) if (const auto hit = lookup(key,prep)) return hit;

        auto writer = control(".writer",prep);
        if (publish) if (const auto hit = lookup(key,prep)) return hit;

        qint64 limit = 0;
        {
            auto gate = control(".catalog",prep);
            cleanAbandoned(prep);
            if (publish) {
                const auto old = current(key);
                if (old && !removeInactive(*old,prep)) {
                    // A corrupt or unidentifiable generation remains pinned. New work is
                    // private, with exactly the same writer, storage and deadline controls.
                    publish = false;
                }
            }

            auto entries = catalog(prep);
            auto used = treeBytes(root_,prep);
            int removed = 0;
            const auto rows = std::min<qint64>(nodeCount,100000);
            const auto desired = std::min({entryLimit,budget_,shapeBytes+manifestAllowance+rows*rows*88});
            for (const auto& item : entries) {
                if (budget_-used >= desired && (!publish || int(entries.size())-removed < maxEntries)) break;
                if (removeInactive(QDir(item.path),prep)) { used -= item.bytes; ++removed; }
            }
            if (publish && int(entries.size())-removed >= maxEntries) {
                publish = false; // Entry-count pressure alone may use the governed private path.
            }
            const QStorageInfo disk(root_.path());
            const qint64 remaining = disk.isValid() && disk.isReady() ? disk.bytesAvailable()-floor_ : 0;
            limit = std::min({entryLimit,budget_-used,remaining-allocationAllowance})-shapeBytes-manifestAllowance;
            if (limit <= 0) {
                fail("匹配资源磁盘容量不足");
            }
        }

        prep.check();
        QTemporaryDir scratch(root_.filePath(".tmp-XXXXXX"));
        if (!scratch.isValid()) fail("匹配资源暂存目录创建失败");
        const QDir staged(scratch.path());
        auto lease = std::make_shared<Lock>(staged.path(),LOCK_EX,prep,false,true);
        if (!*lease) fail("无法固定匹配资源暂存目录");
        scratch.setAutoRemove(false);
        struct Staging {
            QDir path;
            std::shared_ptr<Lock> lock;
            bool active = true;
            Staging(QDir path,std::shared_ptr<Lock> lock)
                : path(std::move(path)),lock(std::move(lock)) {}
            ~Staging() { if (active) cleanup(path,*lock); }
        };
        auto pending=std::make_shared<Staging>(staged,lease);

        const auto sealed = build(staged.path(),limit,algorithms::managed::Lease{lease->fd(),pending});
        prep.check();

        if (publish && (!createMarker(staged) || !manifest(staged,key,*sealed))) fail("匹配资源清单写入失败");
        auto gate = control(".catalog",prep);
        const auto temporaryName = QFileInfo(staged.path()).fileName();
        const auto generation = (publish ? key + "." : ".private-") + temporaryName.mid(5);
        const QDir entry(root_.filePath(generation));
        const auto stagedBytes = treeBytes(staged,prep);
        if (stagedBytes > shapeBytes+manifestAllowance+limit) fail("匹配资源超出准入额度");
        const QStorageInfo disk(root_.path());
        if (!disk.isValid() || !disk.isReady() || disk.bytesAvailable() < floor_) fail("匹配资源文件系统低于预留空间");
        prep.check();
        if (!lease->matches(staged.path()) || !root_.rename(temporaryName,generation))
            fail("匹配资源目录发布失败");
        pending->active = false;

        auto published = *sealed;
        for (int i=0;i<4;++i) published[i].path = entry.filePath(filenames[i]);
        if (!publish) {
            return hold(std::move(lease),std::move(published),entry.path());
        }
        // The cache catalog excludes readers during the downgrade. The directory
        // inode remains the lock identity through rename and marker changes.
        if (::flock(lease->fd(),LOCK_SH|LOCK_NB) != 0) fail("匹配资源租约转换失败");
        const auto metadata = stamps(entry);
        if (!metadata) fail("匹配资源发布后校验失败");
        remember(entry,*metadata,published);
        return hold(std::move(lease),std::move(published));
    }

private:
    struct Entry { QString path; qint64 bytes; qint64 lastUse; };
    QDir root_;
    qint64 budget_;
    static constexpr qint64 floor_ = 128 * MiB;

    [[noreturn]] static void fail(const char* text) {
        throw MatchingNetworkError(algorithms::FmmStatus::ExecutionFailed,text);
    }

    std::unique_ptr<Lock> control(const QString& name, const Preparation& prep) {
        auto result = std::make_unique<Lock>(root_.filePath(name),LOCK_EX,prep,true,false);
        if (!*result) fail("匹配资源控制锁不可用");
        return result;
    }

    void cleanAbandoned(const Preparation& prep) {
        static const QRegularExpression namePattern(R"(^\.(tmp|private)-[a-zA-Z0-9]{6}$)");
        for (const auto& name : root_.entryList({".tmp-*",".private-*"},
                 QDir::Dirs|QDir::Hidden|QDir::NoDotAndDotDot|QDir::NoSymLinks)) {
            prep.check();
            if (!namePattern.match(name).hasMatch()) continue;
            const QDir dir(root_.filePath(name));
            const auto lease = Lock(dir.path(),LOCK_EX,prep,false,true);
            if (lease) {
                cleanup(dir,lease);
            } else if (name.startsWith(".tmp-") && QFileInfo::exists(dir.path())) {
                // A surviving generator holds an inherited copy of the original lock.
                // Its final size is still unsettled, so defer all further allocations.
                fail("先前匹配资源生成尚未释放");
            }
        }
    }

    std::vector<Entry> catalog(const Preparation& prep) {
        std::vector<Entry> result;
        for (const auto& name : root_.entryList(QDir::Dirs|QDir::NoDotAndDotDot|QDir::NoSymLinks)) {
            prep.check();
            if (!isGeneration(name)) continue;
            const QDir dir(root_.filePath(name));
            const QFileInfo lease(dir.filePath(".lease"));
            result.push_back({dir.path(),treeBytes(dir,prep),lease.lastModified().toMSecsSinceEpoch()});
        }
        std::sort(result.begin(),result.end(),[](const Entry& a,const Entry& b) {
            return std::tie(a.lastUse,a.path)<std::tie(b.lastUse,b.path);
        });
        return result;
    }

    std::optional<QDir> current(const QString& key) const {
        const auto names = root_.entryList({key+".*"},QDir::Dirs|QDir::NoDotAndDotDot|QDir::NoSymLinks);
        for (const auto& name : names)
            if (isGeneration(name)) return QDir(root_.filePath(name));
        return {};
    }

    bool removeInactive(const QDir& entry,const Preparation& prep) {
        if (!markerValid(entry)) return false;
        const Lock exclusive(entry.path(),LOCK_EX,prep,false,true);
        if (!exclusive || !markerValid(entry) || !cleanup(entry,exclusive)) return false;
        std::lock_guard<std::mutex> lock(memoLock);
        memo.erase(entry.path());
        return true;
    }

    static bool manifest(const QDir& directory, const QString& key, const Seal& seal) {
        QJsonArray files;
        for (const auto& item : seal)
            files.push_back(QJsonObject{{"size",QString::number(item.size)},{"sha256",QString::fromLatin1(item.sha256.toHex())}});
        const auto bytes = QJsonDocument(QJsonObject{{"schema",2},{"key",key},{"files",files}}).toJson(QJsonDocument::Compact);
        QSaveFile file(directory.filePath("manifest.json"));
        return file.open(QIODevice::WriteOnly) && file.write(bytes)==bytes.size() && file.commit();
    }

    std::shared_ptr<const Seal> lookup(const QString& key,const Preparation& prep) {
        QDir entry;
        std::shared_ptr<Lock> lease;
        {
            auto gate = control(".catalog",prep);
            const auto found = current(key);
            if (!found) return {};
            entry = *found;
            if (!markerValid(entry)) return {};
            lease = std::make_shared<Lock>(entry.path(),LOCK_SH,prep,false,true);
            if (!*lease || !markerValid(entry)) return {};
        }

        const auto before = stamps(entry);
        if (!before) {  return {}; }
        {
            std::lock_guard<std::mutex> lock(memoLock);
            const auto it = memo.find(entry.path());
            if (it != memo.end() && it->second.stamp == *before) {
                prep.check();
                if (!markerValid(entry) || !lease->matches(entry.path())) return {};
                ::utimensat(AT_FDCWD,QFile::encodeName(entry.filePath(".lease")).constData(),nullptr,AT_SYMLINK_NOFOLLOW);
                return hold(std::move(lease),it->second.seal);
            }
        }
        QFile manifest(entry.filePath("manifest.json"));
        if (!manifest.open(QIODevice::ReadOnly) || manifest.size() > manifestAllowance) {  return {};
        }
        const auto document = QJsonDocument::fromJson(manifest.readAll()).object();
        const auto items = document.value("files").toArray();
        if (document.value("schema").toInt() != 2 || document.value("key").toString() != key || items.size()!=4) {  return {};
        }
        Seal sealed;
        for (int i=0;i<4;++i) {
            const auto item=items[i].toObject();
            const auto path=entry.filePath(filenames[i]);
            const auto bytes=item.value("size").toString().toLongLong();
            const auto sha=item.value("sha256").toString();
            if (bytes!=(*before)[i].size || !isKey(sha)) {  return {}; }
            const auto hash=hashFile(path,prep);
            if (!hash || *hash!=QByteArray::fromHex(sha.toLatin1())) {  return {};
            }
            sealed[i] = {path,bytes,(*before)[i].mtimeMs(),*hash};
        }
        if (stamps(entry) != before || !markerValid(entry) || !lease->matches(entry.path())) {  return {};
        }
        prep.check();
        ::utimensat(AT_FDCWD,QFile::encodeName(entry.filePath(".lease")).constData(),nullptr,AT_SYMLINK_NOFOLLOW);
        remember(entry,*before,sealed);
        return hold(std::move(lease),std::move(sealed));
    }
};
}

