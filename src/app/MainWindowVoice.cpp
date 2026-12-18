// 1 号（第 4 次作业）：语音的地点、起终点与地图操作指令。只在构建含语音时编译（见 CMakeLists.txt）。
//
// 参照位置（“最近的…”“我在哪”“收藏这里”）：导航中为车辆位置，否则为最近一次系统定位（地图页
// currentPosition），都没有时用起点；“最近的…”在没有任何参照位置时拒绝并提示先设起点或定位。
// 地点查找在工作线程（QtConcurrent）进行；新请求使旧请求作废，过期结果丢弃。
#include "app/MainWindow.h"

#include "app/NavigationWorkflow.h"
#include "app/user/UserDataService.h"
#include "app/voice/VoiceNavigationBridge.h"
#include "app/voice/VoicePlaces.h"
#include "ui/common/Theme.h"

#include <QDateTime>
#include <QFutureWatcher>
#include <QtConcurrent/QtConcurrent>

#include <utility>

namespace p1::app {

namespace {

bool callBool(QObject* o, const char* method) {
    bool ok = false;
    QMetaObject::invokeMethod(o, method, Q_RETURN_ARG(bool, ok));
    return ok;
}

std::optional<QPointF> callPoint(QObject* o, const char* method) {
    QVariant v;
    QMetaObject::invokeMethod(o, method, Q_RETURN_ARG(QVariant, v));
    if (!v.isValid()) return std::nullopt;
    return v.toPointF();
}

struct PlaceResult {
    std::optional<PlaceHit> hit;
    QString error;
};

// “这里/当前位置/我的位置”指向参照位置，而不是兴趣点。
bool meansHere(const QString& w) {
    for (const char* x : {"这里", "这儿", "当前位置", "我的位置", "我这里", "现在的位置", "我现在的位置"})
        if (w == QString::fromUtf8(x)) return true;
    return false;
}

}  // namespace

void MainWindow::voiceReply(const QString& text, bool urgent) {
    if (voiceBridge_) voiceBridge_->announce(text, urgent);
    QMetaObject::invokeMethod(map_, "showVoiceStatus", Q_ARG(QString, text));
    notify(text);
}

// 设置起点或终点并给出下一步：导航中改终点则从车辆位置重新规划并继续导航；navigate 时规划并开始导航；
// 否则两端都有时只规划路线，等待“开始导航”。
void MainWindow::applyVoiceEndpoint(bool start, QPointF geo, const QString& name, bool navigate, const QString& detail) {
    const bool navigating = callBool(map_, "navigationActive");
    setCurrentPage("map");
    if (start) {
        if (navigating) { voiceReply(QStringLiteral("导航中不能修改起点，请先说“停止导航”"), true); return; }
        workflow_->setEndpoint(true, geo);
        startName_ = std::make_pair(geo, name);
        const bool planned = workflow_->endPoint() && callBool(map_, "planNow");
        voiceReply(QStringLiteral("已将%1设为起点%2%3").arg(name, detail, planned ? QStringLiteral("，正在规划路线") : QString()));
        return;
    }
    // 没有起点但有当前位置（定位/车辆）时，以当前位置为起点。
    if (!workflow_->startPoint() && !navigating)
        if (const auto here = callPoint(map_, "currentPosition")) {
            workflow_->setEndpoint(true, *here);
            startName_ = std::make_pair(*here, QStringLiteral("我的位置"));
        }
    workflow_->setEndpoint(false, geo);
    endName_ = std::make_pair(geo, name);
    if (!callBool(map_, "hasMap")) {
        voiceReply(QStringLiteral("已将%1设为终点，请先加载地图").arg(name), true);
        return;
    }
    if (navigating) {
        lastRecorded_.reset();
        const bool ok = callBool(map_, "rerouteNow");
        voiceReply(ok ? QStringLiteral("目的地改为%1%2，正在重新规划路线").arg(name, detail)
                      : QStringLiteral("已将%1设为终点，但当前无法重新规划").arg(name), !ok);
        return;
    }
    if (!workflow_->startPoint()) {
        voiceReply(QStringLiteral("已将%1设为终点%2。请设置起点，或说“定位我的位置”").arg(name, detail));
        return;
    }
    if (navigate) {
        const bool ok = callBool(map_, "navigateNow");
        voiceReply(ok ? QStringLiteral("正在规划去%1的路线并开始导航%2").arg(name, detail)
                      : QStringLiteral("已将%1设为终点，但当前无法开始导航").arg(name), !ok);
        return;
    }
    const bool planned = callBool(map_, "planNow");
    voiceReply(QStringLiteral("已将%1设为目的地%2%3").arg(name, detail,
        planned ? QStringLiteral("，正在规划路线，说“开始导航”即可出发") : QString()));
}

// 地点 → 坐标：收藏（完全相同优先）→ 最近的同名兴趣点或该类地点。nearestOnly（“最近的…”）跳过收藏，
// 且必须有参照位置；其他情况没有参照位置时以地图视野中心为参照。
void MainWindow::resolveVoicePlace(bool start, const QString& spoken, bool navigate, bool nearestOnly) {
    const QString place = spoken.trimmed();
    if (place.isEmpty()) { voiceReply(QStringLiteral("没有听清地点名称"), true); return; }
    if (!nearestOnly && meansHere(place)) {
        if (const auto here = callPoint(map_, "currentPosition")) { applyVoiceEndpoint(start, *here, QStringLiteral("我的位置"), navigate, {}); return; }
        if (start) {
            VoiceCommand locate;
            locate.kind = VoiceCommandKind::SetStartToMyLocation;
            handleVoiceAppCommand(locate);
        } else {
            voiceReply(QStringLiteral("还没有你的位置，可以说“定位我的位置”"), true);
        }
        return;
    }
    if (!nearestOnly)
        if (const auto favorite = userData_->findFavorite(place)) {
            applyVoiceEndpoint(start, QPointF(favorite->lon, favorite->lat), favorite->name, navigate, QStringLiteral("（收藏）"));
            return;
        }
    if (!callBool(map_, "hasMap")) {
        voiceReply(QStringLiteral("请先加载地图，再查找%1").arg(place), true);
        return;
    }
    const auto& dataset = workflow_->activeDataset();
    if (!dataset || dataset->cachePath.isEmpty() || dataset->sourceFormat == QLatin1String("osmx")) {
        voiceReply(QStringLiteral("当前地图没有兴趣点数据（仅标准 OSM 导入提供），无法查找%1").arg(place), true);
        return;
    }
    // 参照位置：当前位置 → 起点 →（非“最近的”）视野中心。
    std::optional<QPointF> origin = callPoint(map_, "currentPosition");
    QString originLabel = QStringLiteral("当前位置");
    if (!origin && workflow_->startPoint()) { origin = workflow_->startPoint(); originLabel = QStringLiteral("起点"); }
    if (!origin && !nearestOnly) { origin = callPoint(map_, "viewCenter"); originLabel = QStringLiteral("地图中心"); }
    if (!origin) {
        voiceReply(QStringLiteral("要查找最近的%1，请先设置起点，或说“定位我的位置”").arg(place), true);
        return;
    }
    if (voicePlaceCancel_) voicePlaceCancel_->store(true);
    auto token = std::make_shared<std::atomic_bool>(false);
    voicePlaceCancel_ = token;
    QMetaObject::invokeMethod(map_, "showVoiceStatus", Q_ARG(QString, QStringLiteral("正在查找离%1最近的%2…").arg(originLabel, place)));
    auto* watcher = new QFutureWatcher<PlaceResult>(this);
    connect(watcher, &QFutureWatcher<PlaceResult>::finished, this,
            [this, watcher, token, start, navigate, nearestOnly, place, originLabel] {
        const PlaceResult r = watcher->result();
        watcher->deleteLater();
        if (token->load()) return;
        if (!r.error.isEmpty()) { voiceReply(QStringLiteral("查找%1失败：%2").arg(place, r.error), true); return; }
        if (!r.hit) {
            voiceReply(nearestOnly ? QStringLiteral("附近 100 公里内没有找到%1").arg(place)
                                   : QStringLiteral("没有找到%1，可以换个说法，或先收藏这个地点").arg(place), true);
            return;
        }
        const QString detail = QStringLiteral("，距%1%2").arg(originLabel, spokenDistance(r.hit->distanceM));
        const QString name = nearestOnly && r.hit->name == r.hit->kindLabel ? QStringLiteral("最近的") + r.hit->name : r.hit->name;
        applyVoiceEndpoint(start, r.hit->geo, name, navigate, detail);
    });
    watcher->setFuture(QtConcurrent::run([cache = dataset->cachePath, place, from = *origin, token]() -> PlaceResult {
        try {
            return {findNearestPlace(cache, place, from, 100.0, token), {}};
        } catch (const std::exception& e) {
            return {std::nullopt, token->load() ? QString() : QString::fromUtf8(e.what())};
        }
    }));
}

void MainWindow::handleVoiceAppCommand(const VoiceCommand& c) {
    if (!map_) return;
    switch (c.kind) {
    case VoiceCommandKind::NavigateTo: resolveVoicePlace(false, c.argument, true, false); break;
    case VoiceCommandKind::SetDestination: resolveVoicePlace(false, c.argument, false, false); break;
    case VoiceCommandKind::SetStart: resolveVoicePlace(true, c.argument, false, false); break;
    case VoiceCommandKind::FindNearby: resolveVoicePlace(false, c.argument, false, true); break;
    case VoiceCommandKind::NavigateToNearby: resolveVoicePlace(false, c.argument, true, true); break;
    case VoiceCommandKind::SetStartToMyLocation: {
        setCurrentPage("map");
        if (callBool(map_, "navigationActive")) { voiceReply(QStringLiteral("导航中，车辆位置就是当前出发点")); break; }
        voiceLocatePending_ = true;
        bool ok = false;
        QMetaObject::invokeMethod(map_, "locateMeNow", Q_RETURN_ARG(bool, ok), Q_ARG(bool, true));
        if (!ok) { voiceLocatePending_ = false; voiceReply(QStringLiteral("请先加载地图，再定位你的位置"), true); }
        else if (voiceLocatePending_) QMetaObject::invokeMethod(map_, "showVoiceStatus", Q_ARG(QString, QStringLiteral("正在定位你的位置…")));
        break;
    }
    case VoiceCommandKind::WhereAmI: {
        std::optional<QPointF> here = callPoint(map_, "currentPosition");
        QString who = QStringLiteral("你");
        if (!here && workflow_->startPoint()) { here = workflow_->startPoint(); who = QStringLiteral("起点"); }
        if (!here) { voiceReply(QStringLiteral("还没有你的位置，可以说“定位我的位置”"), true); break; }
        const auto& dataset = workflow_->activeDataset();
        if (!dataset || dataset->cachePath.isEmpty() || dataset->sourceFormat == QLatin1String("osmx")) {
            voiceReply(QStringLiteral("%1在北纬%2度、东经%3度").arg(who).arg(here->y(), 0, 'f', 4).arg(here->x(), 0, 'f', 4));
            break;
        }
        if (voicePlaceCancel_) voicePlaceCancel_->store(true);
        auto token = std::make_shared<std::atomic_bool>(false);
        voicePlaceCancel_ = token;
        auto* watcher = new QFutureWatcher<PlaceResult>(this);
        connect(watcher, &QFutureWatcher<PlaceResult>::finished, this, [this, watcher, token, who] {
            const PlaceResult r = watcher->result();
            watcher->deleteLater();
            if (token->load()) return;
            if (!r.error.isEmpty()) voiceReply(QStringLiteral("查询位置失败：") + r.error, true);
            else if (!r.hit) voiceReply(QStringLiteral("%1附近一公里内没有已命名的地点").arg(who));
            else voiceReply(QStringLiteral("%1在%2附近，相距%3").arg(who, r.hit->name, spokenDistance(r.hit->distanceM)));
        });
        watcher->setFuture(QtConcurrent::run([cache = dataset->cachePath, from = *here, token]() -> PlaceResult {
            try {
                return {nearestNamedPlace(cache, from, 1000, token), {}};
            } catch (const std::exception& e) {
                return {std::nullopt, token->load() ? QString() : QString::fromUtf8(e.what())};
            }
        }));
        break;
    }
    case VoiceCommandKind::SaveFavorite: {
        std::optional<QPointF> here = callPoint(map_, "currentPosition");
        if (!here) here = workflow_->startPoint();
        if (!here) { voiceReply(QStringLiteral("还没有可以收藏的位置，请先定位或设置起点"), true); break; }
        QString name = c.argument.trimmed();
        if (name.isEmpty()) name = QStringLiteral("我的位置 ") + QDateTime::currentDateTime().toString(QStringLiteral("MM-dd HH:mm"));
        if (userData_->addFavorite(name, *here) > 0) voiceReply(QStringLiteral("已收藏为%1").arg(name));
        else voiceReply(QStringLiteral("收藏失败：") + userData_->lastError(), true);
        break;
    }
    case VoiceCommandKind::ClearRoute:
        if (callBool(map_, "navigationActive")) { voiceReply(QStringLiteral("导航中不能清除路线，请先说“停止导航”"), true); break; }
        workflow_->clearEndpoints();
        startName_.reset();
        endName_.reset();
        voiceReply(QStringLiteral("已清除起终点与路线"));
        break;
    case VoiceCommandKind::RouteOverview:
        setCurrentPage("map");
        voiceReply(callBool(map_, "showRoute") ? QStringLiteral("已显示全程路线") : QStringLiteral("当前没有路线"), false);
        break;
    case VoiceCommandKind::DrivingMode:
    case VoiceCommandKind::GeneralMode: {
        const bool driving = c.kind == VoiceCommandKind::DrivingMode;
        QMetaObject::invokeMethod(map_, "applyRouteMode", Q_ARG(bool, driving));
        const bool replan = workflow_->startPoint() && workflow_->endPoint();
        voiceReply(QStringLiteral("已切换到%1%2").arg(driving ? QStringLiteral("行车模式") : QStringLiteral("一般模式"),
                                                    replan ? QStringLiteral("，正在按新模式重新规划") : QString()));
        break;
    }
    case VoiceCommandKind::DarkTheme:
    case VoiceCommandKind::LightTheme:
        theme_.setDark(c.kind == VoiceCommandKind::DarkTheme);
        voiceReply(c.kind == VoiceCommandKind::DarkTheme ? QStringLiteral("已切换到深色主题") : QStringLiteral("已切换到浅色主题"));
        break;
    default: break;
    }
}

}  // namespace p1::app
