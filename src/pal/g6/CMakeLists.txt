# 4 号：G6 导航引擎 HTTP 客户端适配层（第 4 次作业）。
# 把 G6 组交付的 HTTP 导航服务接入 P1 工程，实现 contracts::NavigationController，
# 替换第 3 次作业自研的 NavigationStateMachine / OffRouteDetector / GuidanceGenerator。
# 独立库 p1_g6_client，依赖 Qt6::Network；默认关闭（需 G6 服务在线），
# 通过 -DP1_BUILD_G6_CLIENT=ON 开启。
find_package(Qt6 6.4.2 EXACT REQUIRED COMPONENTS Core Network)

add_library(p1_g6_client STATIC
    G6NavigationClient.cpp
    G6NavigationClient.h)

target_include_directories(p1_g6_client PUBLIC
    "${CMAKE_SOURCE_DIR}/src"
    "${CMAKE_SOURCE_DIR}/include")

# 依赖 p1_navigation 提供的契约宏（Q_DECLARE_METATYPE + registerNavigationMetaTypes）
target_link_libraries(p1_g6_client PUBLIC p1_navigation Qt6::Network)

target_compile_options(p1_g6_client PRIVATE
    "$<$<CXX_COMPILER_ID:GNU,Clang>:-Wall;-Wextra;-Wpedantic>"
    "$<$<CXX_COMPILER_ID:MSVC>:/utf-8>")

# 联调演示：建会话 → 轮询快照 → 打印状态/位置/引导/偏航（契约消费视角）。
qt_add_executable(p1-g6-client-demo demo/G6ClientDemo.cpp)
target_link_libraries(p1-g6-client-demo PRIVATE p1_g6_client Qt6::Network)
target_compile_options(p1-g6-client-demo PRIVATE
    "$<$<CXX_COMPILER_ID:GNU,Clang>:-Wall;-Wextra;-Wpedantic>"
    "$<$<CXX_COMPILER_ID:MSVC>:/utf-8>")

# 模拟服务测试：用本地 QTcpServer + G6 官方 examples 快照回归客户端完整链路，
# 无需真实 G6 服务。examples JSON 已随仓库入库于 tests/fixtures/（证据入库）。
if(BUILD_TESTING)
    find_package(Qt6 6.4.2 EXACT REQUIRED COMPONENTS Test)
    qt_add_executable(p1-g6-mock-tests tests/G6MockServiceTests.cpp)
    target_link_libraries(p1-g6-mock-tests PRIVATE p1_g6_client Qt6::Test Qt6::Network)
    target_compile_definitions(p1-g6-mock-tests PRIVATE
        P1_G6_EXAMPLES_DIR="${CMAKE_CURRENT_SOURCE_DIR}/tests/fixtures")
    target_compile_options(p1-g6-mock-tests PRIVATE
        "$<$<CXX_COMPILER_ID:GNU,Clang>:-Wall;-Wextra;-Wpedantic>"
        "$<$<CXX_COMPILER_ID:MSVC>:/utf-8>")
    add_test(NAME g6-mock COMMAND p1-g6-mock-tests)
    set_tests_properties(g6-mock PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen")
endif()
