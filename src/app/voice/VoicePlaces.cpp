#include "app/voice/VoicePlaces.h"

#include "contracts/ImportedDataset.h"
#include "data/import/PoiSearch.h"

#include <QRegularExpression>

#include <cmath>

namespace p1::app {

namespace {

struct CategoryEntry {
    QStringList words;  // 口语说法；匹配时取最长的命中词
    PlaceCategory category;
};

using Tag = QPair<QString, QString>;

const QVector<CategoryEntry>& categories() {
    // 类别值以湖北同源缓存实际出现的 category/kind 为准（2026-12-18 核对）；不在缓存中的标签不会命中，也不会报错。
    static const QVector<CategoryEntry> table = {
        {{"停车场", "停车位", "停车的地方", "停车"}, {"停车场", {Tag("amenity", "parking"), Tag("amenity", "parking_entrance")}}},
        {{"加油站", "加油"}, {"加油站", {Tag("amenity", "fuel")}}},
        {{"充电站", "充电桩", "充电"}, {"充电站", {Tag("amenity", "charging_station")}}},
        {{"医院", "急诊"}, {"医院", {Tag("amenity", "hospital"), Tag("healthcare", "hospital")}}},
        {{"诊所", "卫生院", "门诊"}, {"诊所", {Tag("amenity", "clinic"), Tag("amenity", "doctors"), Tag("healthcare", "clinic")}}},
        {{"药店", "药房"}, {"药店", {Tag("amenity", "pharmacy"), Tag("shop", "chemist")}}},
        {{"银行"}, {"银行", {Tag("amenity", "bank")}}},
        {{"取款机", "自动取款机", "ATM"}, {"取款机", {Tag("amenity", "atm")}}},
        {{"厕所", "洗手间", "卫生间", "公厕"}, {"厕所", {Tag("amenity", "toilets")}}},
        {{"餐厅", "饭店", "饭馆", "吃饭的地方", "吃饭"}, {"餐厅", {Tag("amenity", "restaurant"), Tag("amenity", "fast_food")}}},
        {{"快餐", "快餐店"}, {"快餐店", {Tag("amenity", "fast_food")}}},
        {{"咖啡店", "咖啡馆", "咖啡厅", "咖啡"}, {"咖啡店", {Tag("amenity", "cafe")}}},
        {{"超市"}, {"超市", {Tag("shop", "supermarket")}}},
        {{"便利店"}, {"便利店", {Tag("shop", "convenience")}}},
        {{"商场", "购物中心", "商城"}, {"商场", {Tag("shop", "mall")}}},
        {{"面包店", "蛋糕店"}, {"面包店", {Tag("shop", "bakery")}}},
        {{"酒店", "宾馆", "旅馆", "住宿", "旅店"}, {"酒店", {Tag("tourism", "hotel"), Tag("tourism", "guest_house"), Tag("tourism", "hostel"), Tag("tourism", "motel")}}},
        {{"学校", "中学", "小学"}, {"学校", {Tag("amenity", "school")}}},
        {{"大学", "学院", "高校"}, {"大学", {Tag("amenity", "university"), Tag("amenity", "college")}}},
        {{"幼儿园"}, {"幼儿园", {Tag("amenity", "kindergarten")}}},
        {{"公园"}, {"公园", {Tag("leisure", "park"), Tag("leisure", "garden")}}},
        {{"地铁站", "地铁口", "地铁"}, {"地铁站", {Tag("railway", "subway_entrance")}}},
        {{"火车站", "高铁站"}, {"火车站", {Tag("railway", "station")}}},
        {{"公交站", "公交车站", "公交"}, {"公交站", {Tag("public_transport", "platform"), Tag("public_transport", "stop_position")}}},
        {{"汽车站", "客运站", "长途汽车站", "公交总站"}, {"汽车站", {Tag("amenity", "bus_station")}}},
        {{"码头", "轮渡"}, {"码头", {Tag("amenity", "ferry_terminal")}}},
        {{"机场"}, {"机场", {Tag("aeroway", "aerodrome"), Tag("aeroway", "terminal")}}},
        {{"派出所", "警察局", "公安局"}, {"派出所", {Tag("amenity", "police")}}},
        {{"消防站", "消防队"}, {"消防站", {Tag("amenity", "fire_station")}}},
        {{"邮局", "邮政"}, {"邮局", {Tag("amenity", "post_office")}}},
        {{"图书馆"}, {"图书馆", {Tag("amenity", "library")}}},
        {{"博物馆"}, {"博物馆", {Tag("tourism", "museum")}}},
        {{"景点", "景区", "旅游景点"}, {"景点", {Tag("tourism", "attraction"), Tag("tourism", "viewpoint")}}},
        {{"电影院", "影院"}, {"电影院", {Tag("amenity", "cinema")}}},
        {{"剧院", "剧场"}, {"剧院", {Tag("amenity", "theatre")}}},
        {{"菜市场", "市场", "农贸市场"}, {"市场", {Tag("amenity", "marketplace")}}},
        {{"体育馆", "体育场", "体育中心"}, {"体育馆", {Tag("leisure", "sports_centre"), Tag("leisure", "stadium"), Tag("leisure", "sports_hall")}}},
        {{"洗车", "洗车店"}, {"洗车店", {Tag("amenity", "car_wash")}}},
        {{"修车", "汽修", "修车店", "汽车维修"}, {"汽修店", {Tag("shop", "car_repair")}}},
        {{"出租车", "打车点", "出租车站"}, {"出租车站", {Tag("amenity", "taxi")}}},
        {{"理发店", "理发"}, {"理发店", {Tag("shop", "hairdresser")}}},
        {{"宠物医院"}, {"宠物医院", {Tag("amenity", "veterinary")}}},
        {{"动物园"}, {"动物园", {Tag("tourism", "zoo")}}},
    };
    return table;
}

// 去掉口语里与地点无关的虚词：“一个停车场”“停车场吧”。
QString trimPlace(QString s) {
    s.remove(QRegularExpression(QStringLiteral("[\\s，。！？、,.!?]")));
    for (const char* p : {"一个", "一家", "一处", "个", "家", "的"}) {
        const QString w = QString::fromUtf8(p);
        if (s.startsWith(w) && s.size() > w.size()) { s = s.mid(w.size()); break; }
    }
    for (const char* p : {"吧", "呢", "啊", "呀"}) {
        const QString w = QString::fromUtf8(p);
        if (s.endsWith(w) && s.size() > w.size()) s.chop(w.size());
    }
    return s;
}

void check(const std::shared_ptr<std::atomic_bool>& cancel) {
    if (cancel && cancel->load()) throw std::runtime_error("cancelled");
}

// 类别结果的播报名：无名用类别名；名称很短且看不出类别时补上类别名——品牌类“中国石化”→“中国石化加油站”，
// 设施部位类（出口、楼、门、厅、台、区）“C出口”→“地铁站C出口”、“公务机楼”→“机场公务机楼”。
QString categoryHitName(const QString& name, const QString& label) {
    if (name.trimmed().isEmpty()) return label;
    if (name.size() > 4 || name.contains(label.left(2))) return name;
    static const QRegularExpression part(QStringLiteral("[口楼门厅台区]$"));
    return part.match(name).hasMatch() ? label + name : name + label;
}

// 由近及远按类别搜索：框内取到的候选按距离排序，只有落在当前半径内的才确定为最近（框角比半径远）。
std::optional<PlaceHit> nearestByCategory(const data::ImportedDataset& dataset, const PlaceCategory& c, QPointF origin,
                                          double maxKm, const std::shared_ptr<std::atomic_bool>& cancel) {
    const double lat = origin.y(), lon = origin.x();
    std::optional<PlaceHit> best;
    for (double km : {1.0, 3.0, 10.0, 30.0, 100.0}) {
        km = std::min(km, maxKm);
        check(cancel);
        data::OsmxBounds box;
        const double dLat = km / 111.32, dLon = km / (111.32 * std::max(0.05, std::cos(lat * M_PI / 180.0)));
        box.minLat = lat - dLat; box.maxLat = lat + dLat; box.minLon = lon - dLon; box.maxLon = lon + dLon; box.valid = true;
        QStringList keys;
        for (const auto& [category, kind] : c.tags) if (!keys.contains(category)) keys.append(category);
        for (const auto& key : keys) {
            // 上限 10000 由契约限定；只有 100 km 一档在大城市可能截断，截断时结果仍是框内已取到的最近者。
            for (const auto& poi : dataset.pois(box, key, 10000)) {
                if (!c.tags.contains(Tag(poi.category, poi.kind))) continue;
                const double d = data::poiDistanceMeters(lat, lon, poi.latitude, poi.longitude);
                if (!best || d < best->distanceM)
                    best = PlaceHit{QPointF(poi.longitude, poi.latitude), categoryHitName(poi.name, c.label), c.label, d};
            }
        }
        if (best && best->distanceM <= km * 1000.0) return best;
        if (km >= maxKm) break;
    }
    return best && best->distanceM <= maxKm * 1000.0 ? best : std::nullopt;
}

// 名称匹配：取离参照最近的 20 个“名称包含”结果，再按 名称完全相同 > 以说法开头 > 仅包含 排序，
// 公交/地铁站台名常带地标名（“司门口黄鹤楼”），说法里没有“站”时排在地标之后；同级取最近。
std::optional<PlaceHit> nearestByName(const QString& cachePath, const QString& text, QPointF origin, double maxKm,
                                      const std::shared_ptr<std::atomic_bool>& cancel) {
    const auto hits = data::searchNearestPois(cachePath, text, origin.y(), origin.x(), 20, nullptr, cancel);
    const bool wantsStop = text.contains(QStringLiteral("站"));
    const data::PoiHit* best = nullptr;
    int bestScore = 0;
    for (const auto& h : hits) {
        if (h.distanceM > maxKm * 1000.0) continue;
        int score = h.poi.name.compare(text, Qt::CaseInsensitive) == 0 ? 0 : h.poi.name.startsWith(text, Qt::CaseInsensitive) ? 1 : 2;
        if (!wantsStop && h.poi.category == QLatin1String("public_transport")) score += 3;
        if (!best || score < bestScore || (score == bestScore && h.distanceM < best->distanceM)) { best = &h; bestScore = score; }
    }
    if (!best) return std::nullopt;
    const QString kind = best->poi.kind.isEmpty() ? best->poi.category : best->poi.category + QLatin1Char('/') + best->poi.kind;
    return PlaceHit{QPointF(best->poi.longitude, best->poi.latitude), best->poi.name, kind, best->distanceM};
}


}  // namespace

std::optional<PlaceCategory> placeCategoryFor(const QString& spoken, bool* exact) {
    const QString s = trimPlace(spoken);
    const CategoryEntry* found = nullptr;
    int length = 0;
    for (const auto& entry : categories()) {
        for (const auto& word : entry.words) {
            if (s.compare(word, Qt::CaseInsensitive) == 0) {
                if (exact) *exact = true;
                return entry.category;
            }
            if (s.contains(word, Qt::CaseInsensitive) && word.size() > length) { found = &entry; length = int(word.size()); }
        }
    }
    if (exact) *exact = false;
    if (!found) return std::nullopt;
    return found->category;
}

QStringList placeCategoryExamples() {
    QStringList out;
    for (const auto& entry : categories()) out.append(entry.category.label);
    out.removeDuplicates();
    return out;
}

std::optional<PlaceHit> findNearestPlace(const QString& cachePath, const QString& spoken, QPointF origin, double maxKm,
                                         const std::shared_ptr<std::atomic_bool>& cancel) {
    const QString text = trimPlace(spoken);
    if (text.isEmpty()) return std::nullopt;
    bool exact = false;
    const auto category = placeCategoryFor(text, &exact);
    std::optional<PlaceHit> byName;
    if (!(category && exact)) {
        try {
            byName = nearestByName(cachePath, text, origin, maxKm, cancel);
        } catch (const std::invalid_argument&) {
            // 名称为空或坐标非法：交给类别查询
        }
    }
    // 只说类别（“机场”“加油站”）：按类别标签找，名称只在该类别一个都没有时兜底（避免“机场河”站台）。
    // 说法含类别词但更具体（“中石化加油站”）：名称能找到就用名称，找不到再退回类别。
    if (category && (exact || !byName)) {
        const data::ImportedDataset dataset(cachePath);
        if (auto byCategory = nearestByCategory(dataset, *category, origin, maxKm, cancel)) return byCategory;
    }
    check(cancel);
    if (!byName && category && exact) byName = nearestByName(cachePath, text, origin, maxKm, cancel);
    return byName;
}

std::optional<PlaceHit> nearestNamedPlace(const QString& cachePath, QPointF origin, double radiusM,
                                          const std::shared_ptr<std::atomic_bool>& cancel) {
    const double lat = origin.y(), lon = origin.x(), km = radiusM / 1000.0;
    data::OsmxBounds box;
    const double dLat = km / 111.32, dLon = km / (111.32 * std::max(0.05, std::cos(lat * M_PI / 180.0)));
    box.minLat = lat - dLat; box.maxLat = lat + dLat; box.minLon = lon - dLon; box.maxLon = lon + dLon; box.valid = true;
    check(cancel);
    const data::ImportedDataset dataset(cachePath);
    std::optional<PlaceHit> best;
    for (const auto& poi : dataset.pois(box, {}, 10000)) {
        if (poi.name.trimmed().isEmpty()) continue;
        const double d = data::poiDistanceMeters(lat, lon, poi.latitude, poi.longitude);
        if (d <= radiusM && (!best || d < best->distanceM))
            best = PlaceHit{QPointF(poi.longitude, poi.latitude), poi.name, poi.category + QLatin1Char('/') + poi.kind, d};
    }
    return best;
}

QString spokenDistance(double m) {
    if (!std::isfinite(m) || m < 0) return {};
    if (m < 1000) {
        const int step = m < 100 ? 10 : 50;
        return QStringLiteral("约%1米").arg(std::max(step, int(std::lround(m / step) * step)));
    }
    const double km = std::round(m / 100.0) / 10.0;
    return QStringLiteral("约%1公里").arg(QString::number(km, 'f', km == std::floor(km) ? 0 : 1));
}

}  // namespace p1::app
