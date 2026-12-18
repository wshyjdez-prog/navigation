// 1 号（第 4 次作业）：语音地点查找基准（NAVIT-20261218-1-voice-places-01）。
// 用法：p1-voice-places-bench <导入缓存.sqlite> <lon> <lat> [重复次数=20]
// 每个查询先冷跑 1 次（含名称索引首次建立），再热跑 N 次；输出每行一个 JSON。
#include "app/voice/VoicePlaces.h"
#include "data/import/PoiSearch.h"
#include <QCoreApplication>
#include <QElapsedTimer>
#include <QJsonDocument>
#include <QJsonObject>
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <vector>

int main(int argc, char** argv) {
    QCoreApplication app(argc, argv);
    if (argc < 4) { std::fprintf(stderr, "usage: %s cache.sqlite lon lat [runs]\n", argv[0]); return 2; }
    const QString cache = QString::fromLocal8Bit(argv[1]);
    const QPointF origin(std::atof(argv[2]), std::atof(argv[3]));
    const int runs = argc > 4 ? std::max(1, std::atoi(argv[4])) : 20;
    const char* queries[] = {"停车场", "加油站", "医院", "厕所", "地铁站", "超市", "充电站", "酒店", "中石化加油站", "黄鹤楼", "动物园", "机场"};
    for (const char* q : queries) {
        const QString text = QString::fromUtf8(q);
        QElapsedTimer t;
        t.start();
        auto hit = p1::app::findNearestPlace(cache, text, origin);
        const double coldMs = t.nsecsElapsed() / 1e6;
        std::vector<double> warm;
        for (int i = 0; i < runs; ++i) {
            t.restart();
            hit = p1::app::findNearestPlace(cache, text, origin);
            warm.push_back(t.nsecsElapsed() / 1e6);
        }
        std::sort(warm.begin(), warm.end());
        const double median = warm.size() % 2 ? warm[warm.size() / 2] : (warm[warm.size() / 2 - 1] + warm[warm.size() / 2]) / 2;
        const double p95 = warm[std::size_t(std::max(0.0, std::ceil(0.95 * warm.size()) - 1))];
        QJsonObject o{{"query", text}, {"found", bool(hit)}, {"coldMs", coldMs}, {"warmMedianMs", median}, {"warmP95Ms", p95}, {"runs", runs}};
        if (hit) { o.insert("name", hit->name); o.insert("kind", hit->kindLabel); o.insert("distanceM", std::round(hit->distanceM)); }
        std::puts(QJsonDocument(o).toJson(QJsonDocument::Compact).constData());
    }
    return 0;
}
