// 4 号第 3 次作业：GeoClue2 定位适配器冒烟测试。
// 覆盖：start() 在无 GeoClue2 服务/未授权环境下产生可观测的失败
//（Unavailable + ServiceUnavailable 或 PermissionDenied + PermissionDenied）；
// stop() 后零回调（契约 ③）；重复 start() 会话 ID 递增（契约 ②）；
// Timestamp (tt) 解析与 DesktopId 默认值（纯函数，无 D-Bus 依赖）。
// 真实定位路径（Active + 位置样本）在无 GPS 的 CI/VM 中不可达，属第 4 次真机联调范围。
#include "pal/linux/location/GeoClue2LocationSource.h"

#include <QtTest>

#include <QEventLoop>
#include <QTimer>
#include <QVariant>

#include <optional>

using p1::pal::GeoClue2LocationSource;
using p1::pal::defaultGeoClue2DesktopId;
using p1::pal::parseGeoClue2Timestamp;

namespace {
template <typename Pred>
bool waitFor(const Pred& pred, int timeoutMs = 15000) {
    QEventLoop loop;
    QTimer deadline;
    deadline.setSingleShot(true);
    QObject::connect(&deadline, &QTimer::timeout, &loop, &QEventLoop::quit);
    QTimer poller;
    poller.setInterval(20);
    QObject::connect(&poller, &QTimer::timeout, &loop, [&loop, &pred]() {
        if (pred()) loop.quit();
    });
    poller.start();
    deadline.start(timeoutMs);
    if (pred()) return true; // 先查一次，避免已完成时死等
    loop.exec();
    return pred();
}
} // namespace

class GeoClue2Tests final : public QObject {
    Q_OBJECT

private slots:
    void initTestCase() {
        qRegisterMetaType<p1::contracts::LocationError>("p1::contracts::LocationError");
        qRegisterMetaType<p1::contracts::PositionSample>("p1::contracts::PositionSample");
        qRegisterMetaType<p1::contracts::LocationStatus>("p1::contracts::LocationStatus");
    }

    // 启动即走完 GetClient→Start 或在服务缺失处失败：终态必须是四态之一且可观测。
    void startProducesObservableOutcome() {
        GeoClue2LocationSource source;
        source.setDesktopId(QStringLiteral("p1-navigation"));
        int errors = 0;
        std::optional<p1::contracts::LocationErrorCode> lastCode;
        connect(&source, &p1::contracts::LocationSource::errorOccurred,
                [&errors, &lastCode](const p1::contracts::LocationError& e) {
                    ++errors;
                    lastCode = e.code;
                });
        source.start();
        QCOMPARE(source.sessionId(), 1ULL);

        const bool settled = waitFor([&source] {
            const auto s = source.status();
            return s == p1::contracts::LocationStatus::Unavailable ||
                   s == p1::contracts::LocationStatus::PermissionDenied ||
                   s == p1::contracts::LocationStatus::NoFix || // Start 成功等待首个 fix
                   s == p1::contracts::LocationStatus::Active;
        }, 15000);
        QVERIFY2(settled, "start() 后 15 秒内状态未收敛");

        if (source.status() == p1::contracts::LocationStatus::Unavailable) {
            QCOMPARE(errors, 1);
            QVERIFY(lastCode.has_value());
            QCOMPARE(*lastCode, p1::contracts::LocationErrorCode::ServiceUnavailable);
        } else if (source.status() == p1::contracts::LocationStatus::PermissionDenied) {
            QCOMPARE(errors, 1);
            QVERIFY(lastCode.has_value());
            QCOMPARE(*lastCode, p1::contracts::LocationErrorCode::PermissionDenied);
        }
        // NoFix/Active：环境里有 GeoClue2 且已授权，正常路径；不再断言错误。

        source.stop();
        QCOMPARE(source.status(), p1::contracts::LocationStatus::Stopped);
    }

    // stop() 后零回调（契约 ③）+ 重新 start() 会话递增（契约 ②）。
    void stopSilencesAndSessionIncrements() {
        GeoClue2LocationSource source;
        int callbacks = 0;
        connect(&source, &p1::contracts::LocationSource::positionUpdated,
                [&callbacks](const p1::contracts::PositionSample&) { ++callbacks; });
        connect(&source, &p1::contracts::LocationSource::errorOccurred,
                [&callbacks](const p1::contracts::LocationError&) { ++callbacks; });
        source.start();
        waitFor([&source] { return source.status() != p1::contracts::LocationStatus::Starting; }, 15000);
        source.stop();
        QCOMPARE(source.status(), p1::contracts::LocationStatus::Stopped);
        const int before = callbacks;
        QTest::qWait(300); // 残留 D-Bus 回调若未被会话校验拦截会在此现形
        QCOMPARE(callbacks, before);

        source.start();
        QCOMPARE(source.sessionId(), 2ULL);
        source.stop();
    }

    // 精度等级与桌面 ID 的参数校验。
    void parameterValidation() {
        GeoClue2LocationSource source;
        QVERIFY(source.setRequestedAccuracyLevel(1));
        QVERIFY(source.setRequestedAccuracyLevel(8));
        QVERIFY(!source.setRequestedAccuracyLevel(0));
        QVERIFY(!source.setRequestedAccuracyLevel(9));
        QCOMPARE(source.kind(), p1::contracts::SourceKind::Real);
        QCOMPARE(source.desktopId(), defaultGeoClue2DesktopId());
        // 本测试环境（原生虚拟机，非 Flatpak 沙箱）默认 desktop id 与
        // packaging/linux/p1-navigation.desktop 一致。
        QCOMPARE(defaultGeoClue2DesktopId(), QStringLiteral("p1-navigation"));
    }

    // Timestamp (tt) 解析：QVariantList 兼容形态与缺失/形态不符退化。
    // 注：GetAll 真实返回的 QDBusArgument（结构体形态）只在反序列化时只读，
    // 无法在单测中凭空构造可读对象（手工 beginStructure 造出的是 write-only，
    // 读取会告警且恒返回 0），该分支由真机联调 / 运行时日志覆盖；两分支共用
    // 同一换算公式（秒*1000 + 微秒/1000）。
    // 回归背景：此前实现直接 .toList()，对 QDBusArgument 恒返回空表，
    // 导致真实路径时间戳永远退化为墙钟。
    void timestampParsing() {
        // ① QVariantList 兼容形态：1700000001s + 0us → 1700000001000ms。
        QVariantList list{static_cast<qulonglong>(1700000001), static_cast<qulonglong>(0)};
        std::int64_t ms = -1;
        QVERIFY(parseGeoClue2Timestamp(list, &ms));
        QCOMPARE(ms, static_cast<std::int64_t>(1700000001000LL));

        // ② 缺失 / 形态不符：返回 false，调用方退化为墙钟。
        QVERIFY(!parseGeoClue2Timestamp(QVariant(), &ms));
        QVERIFY(!parseGeoClue2Timestamp(QVariantList{static_cast<qulonglong>(1)}, &ms));
        QVERIFY(!parseGeoClue2Timestamp(QVariantList{static_cast<qulonglong>(1),
                                                     static_cast<qulonglong>(2),
                                                     static_cast<qulonglong>(3)}, &ms));
        QVERIFY(!parseGeoClue2Timestamp(QStringLiteral("not-a-timestamp"), &ms));
        QVERIFY(!parseGeoClue2Timestamp(list, nullptr)); // 空指针防御
    }
};

QTEST_MAIN(GeoClue2Tests)
#include "GeoClue2Tests.moc"
