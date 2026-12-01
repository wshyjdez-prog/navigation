# 4 号第 3 次作业：LocationAdapter（GeoClue2 真实定位源，SourceKind::Real）。
# Qt6::DBus 不可用时整体跳过（不影响基线构建与 ctest）；跳过原因打印到 configure 日志。
find_package(Qt6 6.4.2 EXACT QUIET COMPONENTS DBus)
if(NOT Qt6DBus_FOUND)
    message(STATUS "4号：Qt6::DBus 组件不可用，跳过 p1_pal_location（GeoClue2 定位适配）")
    return()
endif()

add_library(p1_pal_location STATIC
    GeoClue2LocationSource.cpp)
# 基类 contracts::LocationSource 的 moc 产物在 p1_navigation 中，须链接。
target_link_libraries(p1_pal_location PUBLIC p1_navigation Qt6::DBus)
target_include_directories(p1_pal_location PUBLIC
    "${CMAKE_SOURCE_DIR}/src"
    "${CMAKE_SOURCE_DIR}/include")
target_compile_options(p1_pal_location PRIVATE
    "$<$<CXX_COMPILER_ID:GNU,Clang>:-Wall;-Wextra;-Wpedantic>"
    "$<$<CXX_COMPILER_ID:MSVC>:/utf-8>")

if(BUILD_TESTING)
    find_package(Qt6 6.4.2 EXACT REQUIRED COMPONENTS Test)
    # GeoClue2 冒烟测试：验证"服务不可用 / 权限拒绝"两条失败路径可观测、
    # stop() 后零回调、会话 ID 递增。CI/虚拟机无 GeoClue2 服务或未授权时自动走失败路径。
    qt_add_executable(p1-location-geoclue2-tests tests/GeoClue2Tests.cpp)
    target_link_libraries(p1-location-geoclue2-tests PRIVATE p1_pal_location Qt6::Test)
    target_compile_options(p1-location-geoclue2-tests PRIVATE
        "$<$<CXX_COMPILER_ID:GNU,Clang>:-Wall;-Wextra;-Wpedantic>"
        "$<$<CXX_COMPILER_ID:MSVC>:/utf-8>")
    add_test(NAME navigation-geoclue2 COMMAND p1-location-geoclue2-tests)
    set_tests_properties(navigation-geoclue2 PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen")
endif()
