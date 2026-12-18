cmake_minimum_required(VERSION 3.28.3)
project(P1Navigation VERSION 1.0.0 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_AUTOMOC ON)
find_package(Qt6 6.4.2 EXACT REQUIRED COMPONENTS Widgets Concurrent Network)
find_package(Boost 1.74 REQUIRED)
include(CTest)
if(BUILD_TESTING)
    find_package(Qt6 6.4.2 EXACT REQUIRED COMPONENTS Test)
endif()
add_subdirectory(src/data/import)
add_subdirectory(src/data/osmx)
add_subdirectory(src/pal/linux/renderer)
# 1 号：LinuxVoiceAdapter（libp1_voice.so，C ABI/FFI）。
option(P1_BUILD_VOICE "Build LinuxVoiceAdapter and the voice-assistant page" ON)
if(P1_BUILD_VOICE)
    add_subdirectory(src/pal/linux/voice)
endif()
# 2 号：StorageAdapter（SQLite + 本地文件系统，离线包随应用分发）。
add_subdirectory(src/pal/linux/storage)
# 4 号：GeoClue2 定位适配器（LocationAdapter，Qt6::DBus 不可用时自动跳过）。
add_subdirectory(src/pal/linux/location)

add_library(p1_ui_common STATIC
    src/ui/common/Theme.cpp
    src/ui/common/Components.cpp)
target_include_directories(p1_ui_common PUBLIC src include)
target_link_libraries(p1_ui_common PUBLIC Qt6::Widgets)
add_subdirectory(src/app)

set(P1_UI_VOICE_SOURCES)
if(P1_BUILD_VOICE)
    list(APPEND P1_UI_VOICE_SOURCES
        src/app/voice/VoiceService.cpp
        src/app/voice/VoiceService.h
        src/app/voice/VoiceNavigationBridge.cpp
        src/app/voice/VoiceNavigationBridge.h
        src/app/voice/VoicePage.cpp
        src/app/voice/VoicePage.h
        src/app/voice/DriveNavigationController.cpp
        src/app/voice/DriveNavigationController.h
        src/app/voice/VoicePlaces.cpp
        src/app/voice/VoicePlaces.h
        src/app/MainWindowVoice.cpp)
endif()
add_library(p1_ui STATIC
    src/ui/map/MapDemoWidget.cpp
    src/ui/map/MapDemoWidget.h
    src/ui/map/MapPage.cpp
    src/ui/map/MapView.cpp
    src/ui/map/NavigationSimulation.cpp
    src/ui/map/NavigationSimulation.h
    src/ui/map/SimulatedDrive.cpp
    src/ui/map/SimulatedDrive.h
    src/ui/map/AreaLabels.cpp
    src/ui/map/AreaLabels.h
    src/ui/map/TilePyramid.cpp
    src/ui/map/TilePyramid.h
    src/ui/map/MapPage.h
    src/ui/map/MapRegionLoader.cpp
    src/ui/map/MapRegionLoader.h
    src/app/NavigationWorkflow.cpp
    src/app/NavigationWorkflowLive.cpp
    src/app/RoutingProfile.cpp
    src/app/RoutingProfile.h
    src/app/NavigationWorkflow.h
    src/app/guidance/RouteGuidance.cpp
    src/app/guidance/RouteGuidance.h
    src/app/guidance/GuidanceAnnouncer.cpp
    src/app/guidance/GuidanceAnnouncer.h
    src/app/location/CurrentLocation.cpp
    src/app/location/CurrentLocation.h
    # 1 号（第 4 次作业）：用户系统（收藏/历史/偏好）与离线数据页，经 2 号 StorageAdapter。
    src/app/user/UserDataService.cpp
    src/app/user/UserDataService.h
    src/app/user/UserPage.cpp
    src/app/user/UserPage.h
    src/app/user/OfflinePage.cpp
    src/app/user/OfflinePage.h
    ${P1_UI_VOICE_SOURCES}
    src/app/MainWindow.cpp)
target_include_directories(p1_ui PUBLIC src)
set(P1_UI_VOICE_LIBRARIES)
if(P1_BUILD_VOICE)
    set(P1_UI_VOICE_LIBRARIES p1_voice)
    target_compile_definitions(p1_ui PUBLIC P1_VOICE_AVAILABLE=1)
endif()
target_link_libraries(p1_ui PUBLIC p1_ui_common p1_import_page Qt6::Widgets p1_renderer p1_storage ${P1_UI_VOICE_LIBRARIES} PRIVATE Qt6::Concurrent Qt6::Network)
# 1 号：地图页真实定位（4 号 GeoClue2 LocationAdapter）；Qt6::DBus 缺失时只保留模拟定位。
if(TARGET p1_pal_location)
    target_link_libraries(p1_ui PUBLIC p1_pal_location)
    target_compile_definitions(p1_ui PUBLIC P1_GEOCLUE2_AVAILABLE=1)
endif()
target_compile_options(p1_ui PRIVATE
    "$<$<CXX_COMPILER_ID:GNU,Clang>:-Wall;-Wextra;-Wpedantic>"
    "$<$<CXX_COMPILER_ID:MSVC>:/utf-8>")

qt_add_executable(p1-navigation src/app/main.cpp)
target_link_libraries(p1-navigation PRIVATE p1_ui)
set_target_properties(p1-navigation PROPERTIES INSTALL_RPATH "$ORIGIN/../lib")
install(TARGETS p1-navigation RUNTIME DESTINATION bin)
# 1 号：桌面入口（应用 ID p1-navigation，GeoClue2 按 desktop id 授权定位）。
install(FILES packaging/linux/p1-navigation.desktop DESTINATION share/applications)
# 1 号（第 4 次作业）：用户手册、API 文档与 README 随应用分发（帮助对话框指向此处）。
install(FILES README.md docs/user-manual.md docs/api.md DESTINATION share/doc/p1-navigation)

if(BUILD_TESTING)
    qt_add_executable(p1-ui-tests tests/UiTests.cpp)
    target_link_libraries(p1-ui-tests PRIVATE p1_ui Qt6::Test)
    add_test(NAME ui-contracts COMMAND p1-ui-tests)
    set_tests_properties(ui-contracts PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen")
    # 1 号（第 4 次作业）：收藏/历史/偏好、离线数据页、语音控制接入地图导航（临时 SQLite，真实 A*）。
    qt_add_executable(p1-user-system-tests tests/UserSystemTests.cpp)
    target_link_libraries(p1-user-system-tests PRIVATE p1_ui Qt6::Test)
    add_test(NAME user-system COMMAND p1-user-system-tests)
    set_tests_properties(user-system PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen" TIMEOUT 120)
    if(P1_BUILD_VOICE)
        # 1 号：语音服务与导航桥接（真实 LinuxVoiceAdapter，WAV 输入输出，无需声卡）。
        qt_add_executable(p1-voice-bridge-tests tests/VoiceBridgeTests.cpp)
        target_link_libraries(p1-voice-bridge-tests PRIVATE p1_ui Qt6::Test)
        add_test(NAME voice-bridge COMMAND p1-voice-bridge-tests)
        # 1 号：语音地点查找基准（手动运行，不进 CTest；需要真实导入缓存）。
        qt_add_executable(p1-voice-places-bench tools/bench/voice_places_bench.cpp)
        target_link_libraries(p1-voice-places-bench PRIVATE p1_ui)
        set_tests_properties(voice-bridge PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen" TIMEOUT 300)
    endif()
endif()

# 模块装配必须位于 include(CTest) 之后，统一注册各模块已有测试。
# 3 号模型、Boost A*、Qt 适配与 FMM 调用层统一装配；真实 FMM 仍需外部程序和数据。
# 4 号：真实规划器对接联调开关——开启后同时启用 3 号 A* 与 Qt 适配层（见 src/algorithms/CMakeLists.txt）。
# 缺少交付源码时在配置阶段明确报错。
option(P1_NAVIGATION_REAL_PLANNER "Build member-4 real planner integration (enables member-3 A* core and Qt adapter)" ON)
option(P1_ALGORITHMS_BUILD_FMM_ADAPTER "Build the asynchronous FMM CLI MapMatcher" ON)
if(P1_NAVIGATION_REAL_PLANNER)
    if(NOT EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/src/algorithms/qt/BoostRoutePlanner.h")
        message(FATAL_ERROR
            "P1_NAVIGATION_REAL_PLANNER=ON 需要 3 号算法源码（src/algorithms/qt/BoostRoutePlanner.h 等），\n"
            "请核对 3 号算法源码是否完整，或显式关闭 P1_NAVIGATION_REAL_PLANNER。")
    endif()
    set(P1_ALGORITHMS_BUILD_ASTAR ON CACHE BOOL "" FORCE)
    set(P1_ALGORITHMS_BUILD_QT_ADAPTER ON CACHE BOOL "" FORCE)
endif()
add_subdirectory(src/algorithms)
if(TARGET p1-fmm-worker)
    add_dependencies(p1-navigation p1-fmm-worker p1-fmm-guard)
endif()
target_compile_definitions(p1_ui PRIVATE "P1_FMM_CACHE_BACKEND_ID=\"${P1_FMM_CACHE_BACKEND_ID}\"")
# 4 号：位置源契约、固定轨迹读取与 Mock 回放。
add_subdirectory(src/navigation)
# 4 号（第 4 次作业）：G6 导航引擎 HTTP 客户端适配层。
# G6 导航引擎 HTTP 客户端适配层（4 号·第 4 次作业）。仅依赖 Qt6::Network，模拟服务测试
# 无需真实 G6 在线即可跑（QTcpServer + 随仓 examples），故默认 ON 纳入统一构建与 CTest。
option(P1_BUILD_G6_CLIENT "Build the G6 navigation HTTP client adapter (member 4, assignment 4)" ON)
if(P1_BUILD_G6_CLIENT)
    add_subdirectory(src/pal/g6)
endif()
if(NOT P1_NAVIGATION_REAL_PLANNER OR NOT P1_ALGORITHMS_BUILD_FMM_ADAPTER)
    message(FATAL_ERROR "The business workflow requires the selected A* and FMM adapters")
endif()
# 1 号：地图匹配后端（FMM fmm/ubodt_gen，tools/build-fmm-backend.sh 构建）的默认位置。
# 应用按 环境变量 → ../libexec → 本目录 → PATH 查找；未找到时地图页导航会提示并无法地图匹配。
set(P1_FMM_BACKEND_DIR "" CACHE PATH "Directory holding the FMM fmm and ubodt_gen programs used by the app")
if(NOT P1_FMM_BACKEND_DIR AND P1_FMM_EXECUTABLE AND NOT TARGET p1-fmm-worker)
    get_filename_component(p1_fmm_default_dir "${P1_FMM_EXECUTABLE}" DIRECTORY)
    set(P1_FMM_BACKEND_DIR "${p1_fmm_default_dir}" CACHE PATH "Directory holding the FMM fmm and ubodt_gen programs used by the app" FORCE)
endif()
if(P1_FMM_BACKEND_DIR)
    if(NOT EXISTS "${P1_FMM_BACKEND_DIR}/fmm" OR NOT EXISTS "${P1_FMM_BACKEND_DIR}/ubodt_gen")
        message(WARNING "P1_FMM_BACKEND_DIR=${P1_FMM_BACKEND_DIR} 下缺少 fmm 或 ubodt_gen")
    endif()
    target_compile_definitions(p1_ui PRIVATE "P1_FMM_BACKEND_DIR=\"${P1_FMM_BACKEND_DIR}\"")
    message(STATUS "FMM back end for the app: ${P1_FMM_BACKEND_DIR}")
else()
    message(STATUS "FMM back end not configured (P1_FMM_BACKEND_DIR): map-page navigation needs P1_FMM_EXECUTABLE/P1_UBODT_EXECUTABLE, ../libexec or PATH")
endif()
target_link_libraries(p1_ui PUBLIC
    p1_algorithms_astar
    p1_algorithms_roadmodel
    p1_algorithms_fmm
    Boost::headers
    PRIVATE p1_navigation p1_geo_projector)
if(BUILD_TESTING)
    qt_add_executable(p1-pyramid-tests tests/TilePyramidTests.cpp)
    target_link_libraries(p1-pyramid-tests PRIVATE p1_ui Qt6::Test)
    add_test(NAME tile-pyramid COMMAND p1-pyramid-tests)
    set_tests_properties(tile-pyramid PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen")
    qt_add_executable(p1-business-tests tests/BusinessTests.cpp)
    target_link_libraries(p1-business-tests PRIVATE p1_ui Qt6::Test)
    if(P1_FMM_BACKEND_DIR)
        target_compile_definitions(p1-business-tests PRIVATE P1_FMM_BACKEND_DIR_CONFIGURED=1)
    endif()
    add_test(NAME business-workflow COMMAND p1-business-tests regionalRoads routeAndCancel uiPipeline automaticMapRegions clarityMenu drivingModeExcludesNonCarRoads routeModeMenu poiSearchGoHere mapNavigateGpsAndDrag mapRealLocationSelector mapLocateMe matchingBackendLookup planningExpandsAreaWhenRouteLeavesIt longRouteUsesTieredNetwork panZoomKeepsVisibleMapBeforeWorkerReturns newestMapRegionWins trackPointsExportAndMatch malformedTrajectory)
    set_tests_properties(business-workflow PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen")

    qt_add_executable(p1-live-navigation-tests tests/LiveNavigationTests.cpp)
    target_link_libraries(p1-live-navigation-tests PRIVATE p1_ui p1_navigation Qt6::Test)
    if(TARGET p1-fmm-worker)
        add_dependencies(p1-live-navigation-tests p1-fmm-worker p1-fmm-guard)
    endif()
    add_test(NAME member3-live-geometry COMMAND p1-live-navigation-tests routeGeometry invalidStart
        adaptiveMatchError routeSnapPrior)
    # 1 号：定位到我的位置（GeoClue2 优先，IP 定位兜底；测试源 + 本地 JSON，不联网）。
    add_test(NAME map-current-location COMMAND p1-live-navigation-tests currentLocationResponses currentLocationFallback)
    if(UNIX AND P1_FMM_EXECUTABLE)
        get_filename_component(p1_fmm_bin "${P1_FMM_EXECUTABLE}" DIRECTORY)
        set(P1_UBODT_EXECUTABLE "${p1_fmm_bin}/ubodt_gen" CACHE FILEPATH "FMM UBODT generator for live navigation tests")
    endif()
    if(UNIX AND P1_FMM_EXECUTABLE AND EXISTS "${P1_UBODT_EXECUTABLE}")
        add_test(NAME member3-live-fmm COMMAND p1-live-navigation-tests replayWindowAndGap
            deviationAndReroute rerouteStartsOnCurrentEdge reroutePublishesCurrentMatchBeforeRequest unreachableCooldown recoverBackends stopWithWorkInFlight missingBackendRecovers)
        add_test(NAME member3-live-fix-regressions COMMAND p1-live-navigation-tests
            gapAndStaleRegression missingDbfRegression movingCandidate incomingEdgeRemainsOnRoute
            cancelledRerouteRetainsPhysicalSlot
            candidateWaitsForLatest incompatibleCandidate sixSecondIntegrity initialPreparationRejected
            legalEmptyTableAndManualMatching preparationBudgetRecovers integrityBudgetStops)
        # 1 号：地图页模拟导航全链路（真值 → 模拟 GPS → 真实 FMM → 拖离路线偏航 → 重算 → 到达）。
        add_test(NAME map-simulated-drive-fmm COMMAND p1-live-navigation-tests simulatedDriveMatchesReroutesAndArrives realLocationDrive slowMatchingStillShowsVehicle dragJustOffRouteResumes)
        set_tests_properties(map-simulated-drive-fmm PROPERTIES TIMEOUT 180 ENVIRONMENT
            "QT_QPA_PLATFORM=offscreen;P1_FMM_EXECUTABLE=${P1_FMM_EXECUTABLE};P1_UBODT_EXECUTABLE=${P1_UBODT_EXECUTABLE}")
        set_tests_properties(member3-live-fmm member3-live-fix-regressions PROPERTIES TIMEOUT 180 ENVIRONMENT
            "P1_FMM_EXECUTABLE=${P1_FMM_EXECUTABLE};P1_UBODT_EXECUTABLE=${P1_UBODT_EXECUTABLE}")
    else()
        message(STATUS "Real live FMM tests require Linux, P1_FMM_EXECUTABLE and P1_UBODT_EXECUTABLE")
    endif()
    # 1 号：导航语音引导（转弯识别方案 B、道路名/限速、播报调度），DEC-20261202-1-guidance-maneuver-01。
    qt_add_executable(p1-guidance-tests tests/GuidanceTests.cpp tests/GuidanceScenarios.h)
    target_link_libraries(p1-guidance-tests PRIVATE p1_ui Qt6::Test)
    add_test(NAME navigation-guidance COMMAND p1-guidance-tests)
    qt_add_executable(p1-navigation-sim-tests tests/NavigationSimulationTests.cpp)
    target_link_libraries(p1-navigation-sim-tests PRIVATE p1_ui p1_navigation Qt6::Test)
    add_test(NAME navigation-simulation COMMAND p1-navigation-sim-tests)
endif()
