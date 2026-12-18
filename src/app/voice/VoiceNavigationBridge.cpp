#include "app/voice/VoiceNavigationBridge.h"

#include "app/voice/VoiceService.h"
#include "contracts/NavigationController.h"

#include <QRegularExpression>
#include <QStringList>

#include <cmath>

namespace p1::app {

using namespace p1::contracts;

namespace {

// Whisper 偶尔输出繁体；只转换指令中出现的关键字。
QString toSimplified(QString s) {
    static const std::pair<const char*, const char*> map[] = {
        {"導", "导"}, {"開", "开"}, {"啟", "启"}, {"繼", "继"}, {"續", "续"}, {"規", "规"}, {"劃", "划"},
        {"縮", "缩"}, {"語", "语"}, {"音", "音"}, {"關", "关"}, {"閉", "闭"}, {"還", "还"}, {"遠", "远"},
        {"線", "线"}, {"圖", "图"}, {"暫", "暂"}, {"單", "单"}, {"結", "结"}, {"東", "东"}, {"這", "这"},
        {"裡", "里"}, {"際", "际"}, {"幾", "几"}, {"點", "点"}, {"達", "达"}, {"報", "报"}, {"從", "从"},
        {"啓", "启"}, {"說", "说"}, {"車", "车"}, {"場", "场"}, {"離", "离"}, {"設", "设"}, {"終", "终"}, {"覽", "览"}, {"間", "间"}, {"淺", "浅"}, {"處", "处"}, {"園", "园"}, {"館", "馆"}, {"醫", "医"}, {"樂", "乐"}, {"層", "层"}, {"區", "区"}, {"後", "后"}, {"邊", "边"}, {"聽", "听"}, {"嗎", "吗"}, {"麼", "么"}, {"漢", "汉"}, {"學", "学"}};
    for (const auto& [t, simp] : map) s.replace(QString::fromUtf8(t), QString::fromUtf8(simp));
    return s;
}

QString normalizeHeard(const QString& text) {
    QString s = toSimplified(text);
    s.remove(QRegularExpression(QStringLiteral("[\\s，。！？、,.!?；;：:“”\"']")));
    for (const char* prefix : {"请帮我", "帮我", "请你", "请", "麻烦", "我要", "我想"}) {
        const QString p = QString::fromUtf8(prefix);
        if (s.startsWith(p)) { s = s.mid(p.size()); break; }
    }
    return s;
}

bool containsAny(const QString& s, std::initializer_list<const char*> words) {
    for (const char* w : words) if (s.contains(QString::fromUtf8(w))) return true;
    return false;
}

}  // namespace

VoiceCommand parseVoiceCommand(const QString& text) {
    VoiceCommand c;
    c.heard = text;
    const QString s = normalizeHeard(text);
    if (s.isEmpty()) return c;
    // 顺序从具体到一般：“关闭语音播报”不能被当成“停止导航”，“继续导航”不能被当成“开始导航”。
    static const QRegularExpression navigateTo(QStringLiteral("^(?:导航|带我|开车)?(?:到|去|前往)(.+)$"));
    // “定位/找/去 + 最近/附近 + 地点”；第 1 组为导航动词时同时开始导航。
    static const QRegularExpression nearby(QStringLiteral(
        "^(导航到|导航去|带我去|带我到|开车去|开到|前往|去|到)?(?:定位到?|找找|找到|找|查找|搜索|搜|查询|查|看看|显示)?(?:一下)?"
        "(?:离我|离这里|离当前位置)?(?:最近|最近的地方|附近|就近|周边)(?:的)?(?:一个|一家|一处)?(.+?)(?:在哪里|在哪儿|在哪|是哪个|是哪家)?$"));
    static const QRegularExpression nearbyHas(QStringLiteral("^(?:这)?附近(?:有没有|有什么|有哪些|有)(.+?)(?:吗|么)?$"));
    static const QRegularExpression whereIs(QStringLiteral("^(.+?)(?:在哪里|在哪儿|在哪)$"));
    static const QRegularExpression setStart(QStringLiteral(
        "^(?:把)?(?:起点|出发点|出发地)(?:设为|设置为|设置成|设成|改为|改成|定为|是|为|在)(.+)$|^设置?起点(?:为)?(.+)$|^从(.+?)出发$|^把(.+?)(?:设为|设置为|设成|作为|当作)起点$"));
    static const QRegularExpression setEnd(QStringLiteral(
        "^(?:把)?(?:终点|目的地)(?:设为|设置为|设置成|设成|改为|改成|定为|是|为|在)(.+)$|^设置?(?:终点|目的地)(?:为)?(.+)$|^把(.+?)(?:设为|设置为|设成|作为|当作)(?:终点|目的地)$"));
    static const QRegularExpression saveFavorite(QStringLiteral(
        "^(?:把)?(?:这里|这儿|这个地方|这个位置|当前位置|现在的位置|我的位置)?(?:收藏|保存)(?:为|成|叫做|叫|到)?(.*)$"));
    const auto firstGroup = [](const QRegularExpressionMatch& m) {
        for (int i = 1; i <= m.lastCapturedIndex(); ++i) if (!m.captured(i).isEmpty()) return m.captured(i);
        return QString();
    };
    const auto isMyLocation = [](const QString& w) {
        return containsAny(w, {"我的位置", "当前位置", "这里", "这儿", "我这", "我现在的位置", "现在的位置", "本地"}) && w.size() <= 7;
    };
    if (containsAny(s, {"关闭语音", "关掉语音", "关闭播报", "静音", "别说话"})) c.kind = VoiceCommandKind::VoiceGuidanceOff;
    else if (containsAny(s, {"打开语音", "开启语音", "打开播报", "开启播报"})) c.kind = VoiceCommandKind::VoiceGuidanceOn;
    else if (containsAny(s, {"重新规划", "重新计算", "重新导航", "换条路", "换一条路", "重算"})) c.kind = VoiceCommandKind::Reroute;
    else if (containsAny(s, {"我在哪", "我现在在哪", "这是哪", "现在在哪", "当前在哪", "我在什么地方"})) c.kind = VoiceCommandKind::WhereAmI;
    else if (containsAny(s, {"定位我的位置", "定位当前位置", "定位我", "定位起点", "定位一下我", "以我的位置为起点", "我的位置作为起点"}) || s == QStringLiteral("定位")
             || (s.contains(QStringLiteral("设为起点")) && isMyLocation(s.left(s.indexOf(QStringLiteral("设为起点")))))) {
        c.kind = VoiceCommandKind::SetStartToMyLocation;
    } else if (const auto m = setStart.match(s); m.hasMatch() && !firstGroup(m).isEmpty()) {
        c.argument = firstGroup(m);
        c.kind = isMyLocation(c.argument) ? VoiceCommandKind::SetStartToMyLocation : VoiceCommandKind::SetStart;
        if (c.kind == VoiceCommandKind::SetStartToMyLocation) c.argument.clear();
    } else if (const auto m = setEnd.match(s); m.hasMatch() && !firstGroup(m).isEmpty()) {
        c.kind = VoiceCommandKind::SetDestination;
        c.argument = firstGroup(m);
    } else if (const auto m = saveFavorite.match(s); m.hasMatch() && (s.contains(QStringLiteral("收藏")) || s.contains(QStringLiteral("保存")))) {
        c.kind = VoiceCommandKind::SaveFavorite;
        c.argument = isMyLocation(m.captured(1)) ? QString() : m.captured(1);
    } else if (containsAny(s, {"清除路线", "清空路线", "删除路线", "取消路线", "清除起终点", "清空起终点", "清除起点和终点", "重置路线"})) c.kind = VoiceCommandKind::ClearRoute;
    else if (containsAny(s, {"路线总览", "全程总览", "查看路线", "显示路线", "看全程", "全程概览", "路线全览", "全览", "查看全程"})) c.kind = VoiceCommandKind::RouteOverview;
    else if (containsAny(s, {"行车模式", "驾车模式", "开车模式", "汽车模式", "机动车模式"})) c.kind = VoiceCommandKind::DrivingMode;
    else if (containsAny(s, {"一般模式", "普通模式", "步行模式", "所有道路"})) c.kind = VoiceCommandKind::GeneralMode;
    else if (containsAny(s, {"深色模式", "夜间模式", "暗色模式", "深色主题", "黑色主题", "夜间主题"})) c.kind = VoiceCommandKind::DarkTheme;
    else if (containsAny(s, {"浅色模式", "白天模式", "日间模式", "浅色主题", "亮色模式", "白色主题"})) c.kind = VoiceCommandKind::LightTheme;
    else if (const auto m = nearbyHas.match(s); m.hasMatch() && !m.captured(1).isEmpty()) {
        c.kind = VoiceCommandKind::FindNearby;
        c.argument = m.captured(1);
    } else if (const auto m = nearby.match(s); m.hasMatch() && !m.captured(2).isEmpty()) {
        c.kind = m.captured(1).isEmpty() ? VoiceCommandKind::FindNearby : VoiceCommandKind::NavigateToNearby;
        c.argument = m.captured(2);
    } else if (containsAny(s, {"暂停"})) c.kind = VoiceCommandKind::PauseNavigation;
    else if (containsAny(s, {"继续导航", "恢复导航", "继续"})) c.kind = VoiceCommandKind::ResumeNavigation;
    else if (containsAny(s, {"停止导航", "结束导航", "退出导航", "取消导航", "停止", "结束"})) c.kind = VoiceCommandKind::StopNavigation;
    else if (containsAny(s, {"开始导航", "出发", "启动导航", "开始"})) c.kind = VoiceCommandKind::StartNavigation;
    else if (containsAny(s, {"还有多远", "多远", "还有多久", "多久", "剩余", "几点到", "什么时候到", "到达时间"})) c.kind = VoiceCommandKind::AskRemaining;
    else if (containsAny(s, {"放大"})) c.kind = VoiceCommandKind::ZoomIn;
    else if (containsAny(s, {"缩小"})) c.kind = VoiceCommandKind::ZoomOut;
    else if (const auto m = navigateTo.match(s); m.hasMatch() && !m.captured(1).isEmpty()) {
        c.kind = VoiceCommandKind::NavigateTo;
        c.argument = m.captured(1);
    } else if (const auto m = whereIs.match(s); m.hasMatch() && !m.captured(1).isEmpty()) {
        c.kind = VoiceCommandKind::FindNearby;  // “停车场在哪”
        c.argument = m.captured(1);
    }
    return c;
}

QString voiceCommandName(VoiceCommandKind k) {
    switch (k) {
    case VoiceCommandKind::None: return QStringLiteral("未识别的指令");
    case VoiceCommandKind::StartNavigation: return QStringLiteral("开始导航");
    case VoiceCommandKind::StopNavigation: return QStringLiteral("停止导航");
    case VoiceCommandKind::PauseNavigation: return QStringLiteral("暂停导航");
    case VoiceCommandKind::ResumeNavigation: return QStringLiteral("继续导航");
    case VoiceCommandKind::Reroute: return QStringLiteral("重新规划路线");
    case VoiceCommandKind::AskRemaining: return QStringLiteral("查询剩余距离");
    case VoiceCommandKind::ZoomIn: return QStringLiteral("放大地图");
    case VoiceCommandKind::ZoomOut: return QStringLiteral("缩小地图");
    case VoiceCommandKind::NavigateTo: return QStringLiteral("导航到目的地");
    case VoiceCommandKind::VoiceGuidanceOn: return QStringLiteral("打开语音播报");
    case VoiceCommandKind::VoiceGuidanceOff: return QStringLiteral("关闭语音播报");
    case VoiceCommandKind::FindNearby: return QStringLiteral("查找最近的地点");
    case VoiceCommandKind::NavigateToNearby: return QStringLiteral("导航到最近的地点");
    case VoiceCommandKind::SetStart: return QStringLiteral("设置起点");
    case VoiceCommandKind::SetDestination: return QStringLiteral("设置终点");
    case VoiceCommandKind::SetStartToMyLocation: return QStringLiteral("定位并设为起点");
    case VoiceCommandKind::WhereAmI: return QStringLiteral("查询当前位置");
    case VoiceCommandKind::SaveFavorite: return QStringLiteral("收藏当前位置");
    case VoiceCommandKind::ClearRoute: return QStringLiteral("清除路线");
    case VoiceCommandKind::RouteOverview: return QStringLiteral("路线总览");
    case VoiceCommandKind::DrivingMode: return QStringLiteral("切换行车模式");
    case VoiceCommandKind::GeneralMode: return QStringLiteral("切换一般模式");
    case VoiceCommandKind::DarkTheme: return QStringLiteral("切换深色主题");
    case VoiceCommandKind::LightTheme: return QStringLiteral("切换浅色主题");
    }
    return {};
}

QString distanceSpeech(double m) {
    if (!std::isfinite(m) || m < 0) return {};
    if (m < 20) return QStringLiteral("即将");
    if (m < 1000) {
        const int step = m < 200 ? 10 : 50;  // 播报取整，避免“前方 287 米”
        const int r = static_cast<int>(std::lround(m / step) * step);
        return QStringLiteral("前方%1米").arg(r);
    }
    const double km = std::round(m / 100.0) / 10.0;
    return QStringLiteral("前方%1公里").arg(QString::number(km, 'f', km == std::floor(km) ? 0 : 1));
}

QString guidanceSpeech(const GuidanceInstruction& g) {
    if (!g.text.trimmed().isEmpty()) {
        // 引导模块已给出完整文本时，只在开头补距离（文本本身已含距离则原样播报）。
        const QString t = g.text.trimmed();
        if (t.contains(QStringLiteral("米")) || t.contains(QStringLiteral("公里")) || g.kind == GuidanceKind::Depart ||
            g.kind == GuidanceKind::ArriveDestination)
            return t;
        const QString d = distanceSpeech(g.distanceToManeuverM);
        return d.isEmpty() ? t : d + t;
    }
    QString action;
    switch (g.kind) {
    case GuidanceKind::Depart: return QStringLiteral("开始导航，请沿当前道路行驶");
    case GuidanceKind::ArriveDestination: return QStringLiteral("您已到达目的地，本次导航结束");
    case GuidanceKind::ContinueStraight: action = QStringLiteral("继续直行"); break;
    case GuidanceKind::TurnLeft: action = QStringLiteral("左转"); break;
    case GuidanceKind::TurnRight: action = QStringLiteral("右转"); break;
    case GuidanceKind::SlightLeft: action = QStringLiteral("稍向左转"); break;
    case GuidanceKind::SlightRight: action = QStringLiteral("稍向右转"); break;
    case GuidanceKind::SharpLeft: action = QStringLiteral("向左急转"); break;
    case GuidanceKind::SharpRight: action = QStringLiteral("向右急转"); break;
    case GuidanceKind::UTurn: action = QStringLiteral("掉头"); break;
    case GuidanceKind::KeepLeft: action = QStringLiteral("靠左行驶"); break;
    case GuidanceKind::KeepRight: action = QStringLiteral("靠右行驶"); break;
    case GuidanceKind::RoundaboutEnter: action = QStringLiteral("进入环岛"); break;
    case GuidanceKind::RoundaboutExit: action = QStringLiteral("驶出环岛"); break;
    case GuidanceKind::Merge: action = QStringLiteral("汇入主路"); break;
    case GuidanceKind::Unknown: return {};
    }
    return distanceSpeech(g.distanceToManeuverM) + action;
}

VoiceNavigationBridge::VoiceNavigationBridge(VoiceService* voice, QObject* parent) : QObject(parent), voice_(voice) {
    qRegisterMetaType<p1::app::VoiceCommand>("p1::app::VoiceCommand");
    connect(voice_, &VoiceService::listenResult, this,
            [this](std::uint64_t, const QString& text, float) { handleRecognized(text); });
}

void VoiceNavigationBridge::attach(NavigationController* c) {
    detach();
    controller_ = c;
    if (!c) return;
    connect(c, &NavigationController::guidanceUpdated, this, &VoiceNavigationBridge::onGuidance);
    connect(c, &NavigationController::navigationEventOccurred, this, &VoiceNavigationBridge::onEvent);
}

void VoiceNavigationBridge::detach() {
    if (controller_) disconnect(controller_, nullptr, this, nullptr);
    controller_ = nullptr;
    lastGuidanceIndex_.reset();
}

void VoiceNavigationBridge::setGuidanceEnabled(bool enabled) {
    if (guidanceEnabled_ == enabled) return;
    guidanceEnabled_ = enabled;
    if (!enabled) voice_->cancel(0);
}

void VoiceNavigationBridge::say(const QString& text, bool urgent) {
    if (text.isEmpty() || !guidanceEnabled_) return;
    if (voice_->speak(text, urgent)) {
        ++spoken_;
        emit announcement(text);
    }
}

void VoiceNavigationBridge::onGuidance(const GuidanceInstruction& g) {
    if (controller_ && controller_->navigationId() != lastNavigationId_) {
        lastNavigationId_ = controller_->navigationId();
        lastGuidanceIndex_.reset();
    }
    if (lastGuidanceIndex_ && *lastGuidanceIndex_ == g.index) return;  // 同一条引导只播一次
    if (controller_ && controller_->paused()) return;                    // 暂停时不推进播报
    lastGuidanceIndex_ = g.index;
    say(guidanceSpeech(g), g.kind == GuidanceKind::ArriveDestination);
}

void VoiceNavigationBridge::onEvent(const NavigationEvent& e) {
    switch (e.kind) {
    case NavigationEventKind::OffRouteDetected: say(QStringLiteral("您已偏离路线，正在重新规划"), true); break;
    case NavigationEventKind::RouteUpdated:
        lastGuidanceIndex_.reset();  // 重算后新路线自身的序号重新开始
        say(QStringLiteral("已为您重新规划路线"), false);
        break;
    case NavigationEventKind::Arrived: say(QStringLiteral("您已到达目的地，本次导航结束"), true); break;
    case NavigationEventKind::NavigationAborted: say(QStringLiteral("导航已中止，") + e.reason, true); break;
    case NavigationEventKind::NavigationPaused: say(QStringLiteral("导航已暂停"), true); break;
    case NavigationEventKind::NavigationResumed: say(QStringLiteral("继续导航"), false); break;
    case NavigationEventKind::NavigationStopped:
        lastGuidanceIndex_.reset();
        voice_->cancel(0);
        break;
    default: break;
    }
}

void VoiceNavigationBridge::answerRemaining() {
    if (!controller_) { say(QStringLiteral("当前没有进行中的导航"), true); return; }
    const NavigationSnapshot s = controller_->snapshot();
    if (!s.remainingDistanceM) { say(QStringLiteral("当前没有进行中的导航"), true); return; }
    const double m = *s.remainingDistanceM;
    QString text = m >= 1000 ? QStringLiteral("距离目的地还有%1公里").arg(QString::number(m / 1000.0, 'f', 1))
                             : QStringLiteral("距离目的地还有%1米").arg(static_cast<int>(std::lround(m / 10) * 10));
    if (s.remainingDurationSec) text += QStringLiteral("，预计%1分钟").arg(std::max(1, int(std::lround(*s.remainingDurationSec / 60))));
    // 询问的回答不受“关闭语音播报”限制。
    if (voice_->speak(text, true)) { ++spoken_; emit announcement(text); }
}

VoiceCommand VoiceNavigationBridge::handleRecognized(const QString& text) {
    const VoiceCommand c = parseVoiceCommand(text);
    emit commandRecognized(c);
    switch (c.kind) {
    case VoiceCommandKind::PauseNavigation:
        if (!controller_ || !controller_->pause()) say(QStringLiteral("当前无法暂停导航"), true);
        break;
    case VoiceCommandKind::ResumeNavigation:
        if (!controller_ || !controller_->resume()) say(QStringLiteral("当前没有暂停的导航"), true);
        break;
    case VoiceCommandKind::StopNavigation:
        if (controller_ && controller_->status() != NavigationStatus::Idle) {
            controller_->stop();
            say(QStringLiteral("导航已结束"), true);
        } else {
            say(QStringLiteral("当前没有进行中的导航"), true);
        }
        break;
    case VoiceCommandKind::StartNavigation: emit startNavigationRequested(); break;
    case VoiceCommandKind::Reroute: emit rerouteRequested(); break;
    case VoiceCommandKind::NavigateTo: emit navigateToRequested(c.argument); break;
    case VoiceCommandKind::ZoomIn: emit zoomRequested(true); break;
    case VoiceCommandKind::ZoomOut: emit zoomRequested(false); break;
    case VoiceCommandKind::AskRemaining: answerRemaining(); break;
    case VoiceCommandKind::VoiceGuidanceOn:
        setGuidanceEnabled(true);
        say(QStringLiteral("语音播报已打开"), false);
        break;
    case VoiceCommandKind::VoiceGuidanceOff:
        if (voice_->speak(QStringLiteral("语音播报已关闭"), true)) ++spoken_;
        guidanceEnabled_ = false;
        break;
    case VoiceCommandKind::FindNearby:
    case VoiceCommandKind::NavigateToNearby:
    case VoiceCommandKind::SetStart:
    case VoiceCommandKind::SetDestination:
    case VoiceCommandKind::SetStartToMyLocation:
    case VoiceCommandKind::WhereAmI:
    case VoiceCommandKind::SaveFavorite:
    case VoiceCommandKind::ClearRoute:
    case VoiceCommandKind::RouteOverview:
    case VoiceCommandKind::DrivingMode:
    case VoiceCommandKind::GeneralMode:
    case VoiceCommandKind::DarkTheme:
    case VoiceCommandKind::LightTheme: emit applicationCommandRequested(c); break;
    case VoiceCommandKind::None: break;
    }
    return c;
}

}  // namespace p1::app
