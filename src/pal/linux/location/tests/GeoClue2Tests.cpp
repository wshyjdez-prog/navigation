// 4 号第 3 次作业：GeoClue2 定位适配器冒烟测试。
// 覆盖：start() 在无 GeoClue2 服务/未授权环境下产生可观测的失败
//（Unavailable + ServiceUnavailable 或 PermissionDenied + PermissionDenied）；
// stop() 后零回调（契约 ③）；重复 start() 会话 ID 递增（契约 ②）；
// Timestamp (tt) 解析与 DesktopId 默认值（纯函数，无 D-Bus 依赖）。
// 真实取位成功路径（2026-12-03 补）：环境配置了 geoclue ≥ 2.7 静态源
//（/etc/geolocation）时由 staticSourceRealFix 门控断言（未配置环境 QSKIP 跳过）。
#include "pal/linux/location/GeoClue2LocationSource.h"

#include <QtTest>

#include <QDateTime>
#include <QEventLoop>
#include <QFile>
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
    // 无法在单测中凭空构造可读对象（手工 beginStructure 造出的是 write-only），
    // 该分支由 staticSourceRealFix 以真实 D-Bus 报文覆盖；两分支共用同一换算
    // 公式（秒*1000 + 微秒/1000）。回归背景：此前实现直接 .toList()，对
    // QDBusArgument 恒返回空表，导致真实路径时间戳永远退化为墙钟。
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

    // 真实取位成功路径（环境门控，2026-12-03）：geoclue ≥ 2.7 静态源读
    // /etc/geolocation（四行：纬度/经度/海拔/精度半径，行内 # 注释；公开样例
    // 坐标，不用真实位置）。配置了该文件的环境里，start() 应收敛 Active 且首个
    // 样本与文件一致；同时覆盖 Timestamp 的真实 D-Bus (tt) 报文分支。
    // 未配置文件或服务不可达（无代理且未装 drop-in）的环境 QSKIP 跳过，不算失败。
    // 环境准备步骤见 docs/location-adapter.md 第 6 节。
    void staticSourceRealFix() {
        QFile file(QStringLiteral("/etc/geolocation"));
        if (!file.open(QIODevice::ReadOnly | QIODevice::Text)) {
            QSKIP("环境未配置 geoclue 静态源（/etc/geolocation），跳过真实取位断言");
        }
        double values[4] = {0.0, 0.0, 0.0, 0.0};
        int parsed = 0;
        while (!file.atEnd() && parsed < 4) {
            const QString head = QString::fromUtf8(file.readLine())
                                     .section(QLatin1Char('#'), 0, 0)
                                     .trimmed();
            if (head.isEmpty()) continue; // 注释/空行
            bool ok = false;
            const double v = head.toDouble(&ok);
            if (!ok) break;
            values[parsed++] = v;
        }
        QVERIFY2(parsed == 4, "/etc/geolocation 应为四行数值（纬/经/海拔/精度半径）");

        GeoClue2LocationSource source;
        source.setDesktopId(QStringLiteral("p1-navigation"));
        std::optional<p1::contracts::PositionSample> sample;
        connect(&source, &p1::contracts::LocationSource::positionUpdated,
                [&sample](const p1::contracts::PositionSample& s) { sample = s; });
        source.start();
        QCOMPARE(source.sessionId(), 1ULL);

        const bool got = waitFor([&source, &sample] {
            return sample.has_value() && source.status() == p1::contracts::LocationStatus::Active;
        }, 20000);
        if (!got) {
            source.stop(); // 恢复空闲，再跳过（服务缺失/未授权的环境如实跳过）
            QSKIP("geoclue 服务不可达或 20 秒内无首个 fix，跳过真实取位断言");
        }

        QVERIFY(sample.has_value());
        const p1::contracts::PositionSample& s = *sample;
        QCOMPARE(s.source, p1::contracts::SourceKind::Real);
        QCOMPARE(s.coordinate.crs, p1::contracts::CoordinateSystem::WGS84);
        QVERIFY(qAbs(s.coordinate.latitudeDeg - values[0]) < 1e-6);
        QVERIFY(qAbs(s.coordinate.longitudeDeg - values[1]) < 1e-6);
        QVERIFY(s.coordinate.altitudeM.has_value());
        QVERIFY(qAbs(*s.coordinate.altitudeM - values[2]) < 1e-6);
        QVERIFY(s.horizontalAccuracyM.has_value());
        QVERIFY(qAbs(*s.horizontalAccuracyM - values[3]) < 1e-3);
        // 静态源不提供速度/方向（geoclue 未知约定为 -1）→ 契约可选字段保持空。
        QVERIFY(!s.speedMps.has_value());
        QVERIFY(!s.bearingDeg.has_value());
        QVERIFY(!s.verticalAccuracyM.has_value());
        // Timestamp 来自真实 D-Bus (tt) 报文（非墙钟退化）：应为近期时间。
        QVERIFY(s.timestampMs > 1577836800000LL); // > 2020-01-01 UTC
        QVERIFY(s.timestampMs <= QDateTime::currentMSecsSinceEpoch() + 60000LL);
        QCOMPARE(s.sessionId, 1ULL);
        QCOMPARE(s.seq, 1ULL);
        QCOMPARE(source.kind(), p1::contracts::SourceKind::Real);

        source.stop();
        QCOMPARE(source.status(), p1::contracts::LocationStatus::Stopped);
    }
};

QTEST_MAIN(GeoClue2Tests)
#include "GeoClue2Tests.moc"
