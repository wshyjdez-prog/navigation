# GeoClue2 定位适配设计说明（第 3 次作业 · 4 号）

最后更新：2026-12-02（Asia/Shanghai）。负责人：4 号。关联：PR #18 / PR #19（GeoClue2LocationSource 交付与缺陷修复）、X06（G6 导航引擎：G6 未提供接口，定位以系统 GeoClue2 服务为准，模拟定位用 MockLocationSource 回放，契约替换点互换）。

## 1. 任务要求与实现范围

任务书第 3 次作业要求：实现存储/定位适配，**定位用 GeoClue2，声明 LOCATION 权限**；导航状态机经 `attachLocationSource()` 消费 `LocationSource` 契约，偏航检测依赖定位样本。

| 要求 | 实现 | 证据 |
| --- | --- | --- |
| GeoClue2 定位 | 手写 D-Bus 客户端（Qt6::DBus）：Manager.GetClient → 设置 DesktopId/RequestedAccuracyLevel → 订阅 `Location.PositionChanged` 信号（`bus.connect`）→ Start | `navigation-geoclue2` 测试（失败路径） |
| 状态映射 | 启动请求中 Starting；Start 成功等首个 fix → NoFix；首个位置 → Active；服务不存在/GetClient 失败 → Unavailable；Start 被拒 → PermissionDenied | `navigation-geoclue2` 各失败分支断言 |
| 契约纪律 | 停止后零回调；会话 ID 递增；陈旧回调按代际号丢弃；精度等级 1–8 参数校验 | `navigation-geoclue2` 测试 |
| LOCATION 权限 | 桌面会话：授权代理（gnome-shell）弹窗确认；无代理场景：per-app 白名单 drop-in 样例 `packaging/linux/geoclue/conf.d/50-p1-navigation.conf`；Flatpak：app-id `cn.p1.Navigation` | 本文档第 4 节；flatpak 清单 |
| 模拟定位（可互换） | `MockLocationSource`：轨迹回放、暂停/0.1–32 倍速/seekTo/单步，确定性样本 | `navigation-location` 测试 |

**已知边界（如实）**：真实取位路径（GeoClue2 Active + 真实样本）在无 GPS 的开发虚拟机不可达，仅验证失败路径；Timestamp 的 QDBusArgument 反序列化分支依赖真实 D-Bus 报文（手工构造的 QDBusArgument 是只写对象，不能单测），均属第 4 次真机联调范围。

## 2. 结构

```text
NavigationStateMachine（4 号）
        │ attachLocationSource()（contracts::LocationSource）
        ▼
GeoClue2LocationSource ──D-Bus──▶ org.freedesktop.GeoClue2（系统服务）
        │                            Manager → Client → Location
        │ 位置/状态回调（状态机主线程队列化）
        ▼
PositionSample → 状态机/OffRouteDetector（偏航判定）
```

| 路径 | 作用 |
| --- | --- |
| `include/contracts/LocationSource.h` | 契约：线程归属与排队连接规则（信号在源所属线程发出；后台线程实现须 QueuedConnection 投递回主线程）、停止后零回调、会话代际 |
| `src/pal/linux/location/GeoClue2LocationSource.{h,cpp}` | D-Bus 客户端实现 |
| `src/navigation/MockLocationSource.{h,cpp}` | 模拟回放（与真实源可互换，导航层零改动） |
| `packaging/linux/geoclue/conf.d/50-p1-navigation.conf` | geoclue per-app 预授权样例（无代理场景） |
| `packaging/linux/p1-navigation.desktop` | 原生分发的 DesktopId 载体 |

## 3. D-Bus 要点（含已修复缺陷）

- **Timestamp (tt)**：`GetAll` 对结构体属性返回 `QDBusArgument`（`.toList()` 恒为空表），须 `beginStructure()` 拆包（秒+微秒 → ms）；`parseGeoClue2Timestamp()` 兼容 QVariantList 兼容形态；缺失/形态不符退化为墙钟（PR #19）。
- **Altitude**：geoclue 约定未知为 `-DBL_MAX`，不可用 `!= 0.0` 判有效；命中时写入 `coordinate.altitudeM`，geoclue 无独立垂直精度字段，`verticalAccuracyM` 保持空（PR #19）。
- **Accuracy/Speed**：`Accuracy` 为全局水平精度（>0 时写入 `horizontalAccuracyM`）；`Speed` ≥0 时写入 `speedMps`。

## 4. LOCATION 权限与 DesktopId

- **DesktopId 按环境解析**（`defaultGeoClue2DesktopId()`，PR #19）：存在 `/.flatpak-info`（Flatpak 沙箱）→ `cn.p1.Navigation`（与 flatpak 清单 app-id 一致）；原生安装 → `p1-navigation`（与 `packaging/linux/p1-navigation.desktop` 一致）。可用 `setDesktopId()` 覆盖。
- **桌面会话（默认路径）**：gnome-shell 等授权代理向用户弹窗确认，无需额外配置。
- **无代理场景（kiosk/CI/真机联调）**：安装预授权 drop-in：

  ```bash
  sudo install -m 0644 packaging/linux/geoclue/conf.d/50-p1-navigation.conf /etc/geoclue/conf.d/
  sudo systemctl restart geoclue
  ```

  格式依据 Ubuntu 24.04 geoclue-2.0 **2.7.0** 的 per-app 段（`/etc/geoclue/geoclue.conf` "Application configuration options" 一节）。注意 geoclue.conf 注释的官方立场：若非分发/授权机制所迫，不应把应用加入该表；本样例仅用于无代理环境的联调，属如实标注的部署配置而非默认行为。
- ** Flatpak 分发**：如需 Flatpak 下免代理授权，在 drop-in 追加 `[cn.p1.Navigation]` 段；沙箱内 geoclue 经 portal 访问。

## 5. 测试

`src/pal/linux/location/tests/GeoClue2Tests.cpp`（ctest: `navigation-geoclue2`）：

- 失败路径全覆盖：服务不存在 → Unavailable + ServiceUnavailable；权限拒绝 → PermissionDenied；停止后零回调；重复 start 会话 ID 递增；精度等级 0/9 拒绝；默认 DesktopId 解析。
- `timestampParsing`：QVariantList 形态、缺失、三元/单元形态不符、非时间戳值、空指针防御（QDBusArgument 结构体形态由真机联调覆盖，见第 1 节已知边界）。
