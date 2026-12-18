# P1 导航 用户手册（1.0.0）

适用：P1 Linux 导航应用 1.0.0（第 4 次作业完整版），Ubuntu Desktop 24.04 LTS amd64、Qt 6.4.2。本手册由 1 号汇总；各模块的技术细节见文末链接。

## 1. 安装与启动

### 1.1 从源码构建并安装

```bash
# 基础工具链见 docs/development-environment.md；以下为本工程 find_package/pkg-config 所需开发包（本机 dpkg 已核对）
sudo apt install qt6-base-dev qt6-base-dev-tools libqt6opengl6-dev libqt6sql6-sqlite libboost-dev \
    libsqlite3-dev libarchive-dev libexpat1-dev zlib1g-dev libbz2-dev libosmium2-dev libprotozero-dev \
    libpulse-dev cmake ninja-build pkg-config g++-13
bash tools/fetch-voice-deps.sh                  # Piper TTS + Vosk ASR 及中文模型（按 SHA256 校验）
sh tools/build-fmm-backend.sh "$HOME/fmm-backend"  # 地图匹配后端 fmm / ubodt_gen（一次性）
cmake -S . -B build-release -G Ninja -DCMAKE_BUILD_TYPE=Release -DBUILD_TESTING=OFF \
      -DP1_FMM_BACKEND_DIR="$HOME/fmm-backend/bin"
cmake --build build-release -j"$(nproc)"
cmake --install build-release --prefix "$HOME/p1-navigation"
"$HOME/p1-navigation/bin/p1-navigation"
```

安装目录结构：`bin/p1-navigation`（主程序）、`bin/p1-storage-cli`（存储诊断）、`lib/`（语音库 `libp1_voice.so` 与依赖）、`share/p1-navigation/offline/`（随应用分发的离线包）、`share/p1-navigation/voice/`（语音模型）、`share/applications/p1-navigation.desktop`、`share/doc/p1-navigation/`（本手册与 API 文档）。

没有语音资源时可加 `-DP1_BUILD_VOICE=OFF`，“语音助手”入口禁用，其余功能不受影响。

### 1.2 命令行选项

| 选项 | 作用 |
| --- | --- |
| `--no-restore` | 本次启动不恢复上次地图 |
| `--startup-report` | 输出启动分段耗时 JSON（窗口首帧、恢复地图首帧/完整、内存）后退出 |
| `--smoke` | 显示窗口后自检退出 |
| `--capture-dir DIR` | 自动截取主要页面到 DIR 后退出 |
| `--help` / `--version` | 帮助 / 版本 |

### 1.3 本地数据位置

| 数据 | 默认位置 | 覆盖方式 |
| --- | --- | --- |
| 收藏、历史、偏好（SQLite） | `~/.local/share/P1Linux/p1-navigation/storage.db` | 环境变量 `P1_STORAGE_DATA_DIR` |
| 用户安装的离线包 | `~/.local/share/P1Linux/p1-navigation/offline/` | 同上 |
| 导入的地图缓存 | `~/.local/share/P1Linux/p1-navigation/imports/` | — |
| 地图瓦片缓存 | `~/.cache/P1Linux/p1-navigation/map-pyramids/` | — |

设置页“导航偏好”卡片底部显示当前数据库路径。

## 2. 界面总览

左侧导航栏：数据导入、地图导航、语音助手、算法实验、收藏历史、离线数据；底部为组件预览、设置与帮助。窗口宽度小于 1280 时侧栏收成图标栏。地图页默认只显示地图（`Ctrl+M` 切换工作台）。右上角按钮切换浅色/深色主题，主题会被记住。

快捷键：`Ctrl+1` 数据导入、`Ctrl+M` 仅地图、`Ctrl+,` 设置、`Ctrl+Enter` 计算路线（地图页）、`F1` 帮助、`Tab` 移动焦点。

## 3. 导入地图

1. “数据导入”页点“选择文件”，支持 OSMX、`.osm.pbf`、OSM XML 及其 gzip/bzip2 压缩。
2. 点“开始导入”，解析在后台进行，可取消；完成后显示统计并自动打开地图。
3. 之后可在地图菜单“选择已导入地图”切换。**下次启动会自动恢复上次使用的地图与区域**（设置中可关闭）。

## 4. 地图与导航

- 拖动平移、滚轮或菜单缩放；拖动后自动后台加载当前区域的道路。
- **右键**任意位置：设为起点 / 设为终点 / 设为轨迹点 / 计算路线 / 清除 / **收藏此地点…**。
- 右上“搜索”按兴趣点名称查找（离起点最近的 20 个）；点击图钉可“到这去”或“收藏…”。
- 起终点都设置后点“导航”：后台规划 A* 路线并开始导航。菜单“路线模式”可选一般模式（所有道路）或行车模式（仅机动车道），选择会被记住。
- 底部导航栏：定位来源（模拟定位 / 真实定位 GeoClue2）、开始/暂停/停止、倍速、“播报：开/关”。模拟导航可把车辆拖离路线，验证偏航检测与自动重算。
- 右下“定位到我的位置”：优先系统定位（GeoClue2），不可用时用 IP 城市级定位并设为起点。
- 仪表盘显示速度、剩余距离、预计时间与转向提示；车辆位置来自 FMM 地图匹配结果。

导航需要地图匹配后端 `fmm`、`ubodt_gen`（见 1.1）；找不到时地图左下角会提示配置方法。

## 5. 语音引导与语音控制

“语音助手”页显示语音服务状态、麦克风授权与识别记录。**地图页右下角的麦克风按钮**（“定位”按钮上方）可直接语音控制：点一下开始说话，按钮变为实心表示正在聆听，说完再点一下（或停顿后自动结束）；听到的内容和识别出的指令显示在地图左下提示区。首次使用麦克风前需同意（地图按钮与语音助手页共用这次同意）。语音全部本地离线运行（Piper 中文 TTS + Vosk 普通话 ASR）。

导航时自动播报：转弯前与转弯处、限速提示、即将到达/到达、偏航与重新规划。可用的语音指令：

| 说法示例 | 作用 |
| --- | --- |
| 开始导航 / 出发 | 用当前起终点规划并开始导航 |
| 暂停 / 继续 | 暂停或继续模拟导航（真实定位不能暂停） |
| 停止导航 / 结束导航 | 结束本次导航 |
| 还有多远 / 还有多久 | 播报剩余距离与预计时间 |
| 重新规划 / 换条路 | 从当前位置重新规划到终点并继续导航 |
| 导航到公司 / 去家 | 按**收藏名称**查找（完全相同优先，其次包含），规划并导航 |
| 放大 / 缩小 | 缩放地图 |
| 关闭语音播报 / 打开语音播报 | 与地图页“播报”按钮、设置页“语音引导”同步，并被记住 |

## 6. 收藏与历史（用户系统）

“收藏历史”页左侧为收藏地点，右侧为最近路线，顶部搜索框同时筛选两者。

- 添加收藏：地图右键“收藏此地点…”、兴趣点“收藏…”，或本页“收藏当前终点/起点”；输入名称后保存。
- 收藏操作：导航到这里（有起点时直接规划并导航，否则提示先设起点）、设为起点、重命名、删除（需确认）。双击等同“导航到这里”。
- 历史：每次规划成功自动记录起终点、名称（来自收藏/兴趣点）、距离、路线模式和时间；同一对起终点重复规划只记一次。可“再次导航”、删除单条或清空（需确认）。保留条数在设置中选择（50/200/1000/不限制，默认 200）。

所有数据保存在本机 SQLite（经 2 号 StorageAdapter），重启后保留，不上传。

## 7. 离线数据

“离线数据”页左侧列出本机离线包：随应用分发（只读，不能删除）与用户安装的包，显示版本、大小、文件数与覆盖范围。

- **从目录安装…**：选择含 `manifest.json` 的离线包目录。
- **校验完整性**：逐文件核对长度与 SHA-256。
- **删除离线包**：仅用户安装的包，需确认。
- **下载与更新**：在右侧输入或浏览离线包仓库（本地目录、U 盘或 `file://` 地址），点“检查更新”比较版本；选中候选点“下载 / 更新所选”。只传输新增与修改的文件，中断后可续传，失败保留旧版本。`http(s)://` 来源当前不支持（G7 协议未提供，见 project.md X07）。
- 任务在后台执行，底部显示阶段、进度与“取消任务”。

## 8. 设置与帮助

外观与启动（主题、启动时恢复上次地图）、导航偏好（默认路线模式、语音引导、历史保留条数、数据位置）、快捷键与“关于当前版本”。本地数据库不可用时页面会明确提示“偏好仅在本次会话中保留”。

## 9. 常见问题

| 现象 | 处理 |
| --- | --- |
| 导航栏显示“无法地图匹配” | 构建 FMM 后端并配置 `P1_FMM_BACKEND_DIR`，或设置 `P1_FMM_EXECUTABLE`/`P1_UBODT_EXECUTABLE` |
| 真实定位提示“定位权限被拒绝” | 在 GNOME 设置 → 隐私 → 定位服务中开启；虚拟机通常无真实定位源 |
| 语音助手入口灰色 | 构建时关闭了语音（`P1_BUILD_VOICE=OFF`）或缺少语音资源 |
| 收藏/历史无法保存 | 状态栏显示“本地数据不可用”；检查数据目录权限或 `P1_STORAGE_DATA_DIR` |
| 启动后想回到导入页 | `Ctrl+1`；或用 `--no-restore` 启动 |

## 10. 相关文档

[README](../README.md) · [API 文档](api.md) · [1 号第 4 次作业说明](assignment-4-member1-final.md) · [语音适配](voice-adapter.md) · [存储适配](storage-adapter.md) · [定位适配](location-adapter.md) · [渲染第 4 次说明](assignment-4-renderer-final.md) · [G6 联调报告](G6-联调测试报告.md) · [UI 设计规范](../design.md)
