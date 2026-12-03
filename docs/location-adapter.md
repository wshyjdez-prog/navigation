# GeoClue2 定位适配设计说明（第 3 次作业 · 4 号）

最后更新：2026-12-03（Asia/Shanghai）。负责人：4 号。关联：PR #18 / PR #19（GeoClue2LocationSource 交付与缺陷修复）、PR #28 同日静态源真实取位验证、X06（G6 导航引擎：G6 未提供接口，定位以系统 GeoClue2 服务为准，模拟定位用 MockLocationSource 回放，契约替换点互换）。

## 1. 任务要求与实现范围

任务书第 3 次作业要求：实现存储/定位适配，**定位用 GeoClue2，声明 LOCATION 权限**；导航状态机经 `attachLocationSource()` 消费 `LocationSource` 契约，偏航检测依赖定位样本。

| 要求 | 实现 | 证据 |
| --- | --- | --- |
| GeoClue2 定位 | 手写 D-Bus 客户端（Qt6::DBus）：Manager.GetClient → 设置 DesktopId/RequestedAccuracyLevel → 订阅 `Location.PositionChanged` 信号（`bus.connect`）→ Start | `navigation-geoclue2` 测试（失败路径 + 2026-12-03 起静态源成功路径，见第 6 节） |
| 状态映射 | 启动请求中 Starting；Start 成功等首个 fix → NoFix；首个位置 → Active；服务不存在/GetClient 失败 → Unavailable；Start 被拒 → PermissionDenied | `navigation-geoclue2` 各分支断言 |
| 契约纪律 | 停止后零回调；会话 ID 递增；陈旧回调按代际号丢弃；精度等级 1–8 参数校验 | `navigation-geoclue2` 测试 |
| LOCATION 权限 | 桌面会话：授权代理（gnome-shell）弹窗确认；无代理场景：per-app 白名单 drop-in 样例 `packaging/linux/geoclue/conf.d/50-p1-navigation.conf`；Flatpak：app-id `cn.p1.Navigation` | 本文档第 4 节；flatpak 清单 |
| 模拟定位（可互换） | `MockLocationSource`：轨迹回放、暂停/0.1–32 倍速/seekTo/单步，确定性样本 | `navigation-location` 测试 |

**已知边界（如实）**：~~真实取位路径在无 GPS 的开发虚拟机不可达~~（2026-12-03 更新：经 geoclue 2.7 静态源在统一 VM 上走通真实 D-Bus 取位成功路径，含 Timestamp (tt) 报文反序列化分支，见第 6 节）；仍属未验证的是**真实移动定位**（真实 GPS 设备、动态位置变化下的偏航/回归链路），属第 4 次真机联调范围。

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
- `timestampParsing`：QVariantList 形态、缺失、三元/单元形态不符、非时间戳值、空指针防御（QDBusArgument 结构体形态由 `staticSourceRealFix` 以真实 D-Bus 报文覆盖）。
- `staticSourceRealFix`（2026-12-03 新增，环境门控）：环境配置了 `/etc/geolocation` 静态源时断言真实取位成功路径（Active + 首个样本坐标/海拔/精度与文件一致、Timestamp 为真实 (tt) 报文非墙钟、静态源无速度/方向时可选字段保持空、stop 后 Stopped）；未配置或服务不可达的环境 QSKIP 跳过，不算失败。

## 6. 真实取位验证记录（2026-12-03，统一 VM，geoclue 2.7.0-3ubuntu7）

**结论：GeoClue2LocationSource 的取位成功路径（GetClient → Start → LocationUpdated → Active + 样本）已在统一 VM 上真实走通**，无需 GPS 硬件——用 geoclue ≥ 2.7 的静态位置源（读取 `/etc/geolocation` 固定坐标文件；守护进程监视该文件：存在即提供位置、变更自动重载、删除即清空）。

**环境准备**（公开坐标，不用任何真实位置；取 geoclue 手册示例地点）：

```bash
# ① 静态位置文件（四行：纬度 / 经度 / 海拔 m / 精度半径 m；行内 # 注释）
sudo tee /etc/geolocation >/dev/null <<'EOF'
40.6893129 # latitude: torch of the Statue of Liberty (geoclue manual public example)
-74.0445531 # longitude
96 # altitude, metres
1.83 # accuracy radius, metres
EOF

# ② GNOME 位置服务总开关（桌面会话授权的前提；关着时 Start 报
#    AccessDenied "Geolocation disabled for UID 1000"，与未授权同症）
DBUS_SESSION_BUS_ADDRESS=unix:path=/run/user/$(id -u)/bus \
  gsettings set org.gnome.system.location enabled true

# ③ 激活服务（静态源随守护进程装载）
sudo systemctl restart geoclue
```

**独立链路复核**（python3 + GLib D-Bus，与 P1 代码无关；单连接走 GetClient → 属性 → Start → 订阅 LocationUpdated）实测输出：

```text
client path: /org/freedesktop/GeoClue2/Client/3
props set OK (DesktopId=p1-navigation, accuracy=8)
Start OK, waiting for first fix ...
LocationUpdated: / -> /org/freedesktop/GeoClue2/Client/3/Location/0
  Accuracy = 1.83
  Altitude = 96.0
  Description = Static location
  Latitude = 40.6893129
  Longitude = -74.0445531
  Speed = -1.0      # geoclue 未知约定
  Heading = -1.0    # geoclue 未知约定
  Timestamp = (1796275033, 0)   # 真实 (tt) 结构体报文
```

**鉴权路径实测结论**（同日隔离测试）：

| 场景 | 结果 |
| --- | --- |
| GNOME 位置服务开 + gnome-shell 代理在会话内 | Start 成功，**无需** per-app 白名单（代理直接授权；DesktopId 对应的 `.desktop` 文件是否安装不影响） |
| GNOME 位置服务关（默认） | Start 被拒：AccessDenied "Geolocation disabled for UID 1000"——此前"权限被拒"验证即此路径 |
| 无代理场景（headless/kiosk） | 预期走 per-app drop-in 白名单（第 4 节样例；本次统一 VM 有桌面代理未单测该分支，如实标注） |

本组测试断言经 `staticSourceRealFix` 执行（`navigation-geoclue2`，20.37 s 含真实 D-Bus 往返），断言内容见第 5 节。

**边界（如实）**：静态源是固定坐标，验证的是"服务/授权/报文解析/状态机入口"这条链路；**动态位置变化**（真实移动、连续 fix、精度退化）仍属第 4 次真机联调。`.desktop` 文件 `p1-navigation.desktop` 已同步安装至 VM `/usr/share/applications/`（与分发形态一致）。
