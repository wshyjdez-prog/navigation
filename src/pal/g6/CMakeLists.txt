# 4 号：G6 导航引擎 HTTP 客户端适配层（第 4 次作业）。
# 把 G6 组交付的 HTTP 导航服务接入 P1 工程，实现 contracts::NavigationController，
# 作为第 3 次作业自研的 NavigationStateMachine / OffRouteDetector / GuidanceGenerator 的同契约替代实现。
# 独立库 p1_g6_client，仅依赖 Qt6::Network；模拟服务测试无需真实 G6 在线，
# 故默认 ON 纳入统一构建与 CTest（根 CMake 的 P1_BUILD_G6_CLIENT 开关）。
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
# 无需真实 G6 服务。examples JSON 随仓入库于 docs/g6-upstream/examples/（含自建
# ready_with_alternatives.json 多候选样例）。
if(BUILD_TESTING)
    find_package(Qt6 6.4.2 EXACT REQUIRED COMPONENTS Test)
    qt_add_executable(p1-g6-mock-tests tests/G6MockServiceTests.cpp)
    target_link_libraries(p1-g6-mock-tests PRIVATE p1_g6_client Qt6::Test Qt6::Network)
    target_compile_definitions(p1-g6-mock-tests PRIVATE
        P1_G6_EXAMPLES_DIR="${PROJECT_SOURCE_DIR}/docs/g6-upstream/examples")
    target_compile_options(p1-g6-mock-tests PRIVATE
        "$<$<CXX_COMPILER_ID:GNU,Clang>:-Wall;-Wextra;-Wpedantic>"
        "$<$<CXX_COMPILER_ID:MSVC>:/utf-8>")
    add_test(NAME g6-mock COMMAND p1-g6-mock-tests)
    set_tests_properties(g6-mock PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen")
endif()
