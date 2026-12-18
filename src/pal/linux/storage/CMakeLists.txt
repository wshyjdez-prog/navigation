# 2 号：StorageAdapter（存储 PAL）。
# 底层：SQLite（用户偏好/收藏/历史）+ 本地文件系统（离线资源包）。
# 产物：p1_storage（STATIC）、p1-storage-cli、p1-storage-tests。
# 离线包随应用安装到 share/p1-navigation/offline，运行期按
# <exe>/../share/p1-navigation/offline 查找；用户安装包位于应用数据目录。
set(P1_STORAGE_REPO_ROOT "${CMAKE_CURRENT_LIST_DIR}/../../../..")

find_package(SQLite3 REQUIRED GLOBAL)
find_package(PkgConfig REQUIRED)

# 离线包暂存由 libarchive 写入（DEC-20261201-1-offline-package-01）。
pkg_check_modules(LIBARCHIVE REQUIRED IMPORTED_TARGET libarchive)

add_library(p1_storage STATIC
    StorageTypes.cpp
    StorageIo.cpp
    SqliteDatabase.cpp
    StoragePaths.cpp
    OfflinePackage.cpp
    OfflinePackageStore.cpp
    PackageUpdate.cpp
    PackageSource.cpp
    UserDataStore.cpp
    LinuxStorageAdapter.cpp
    PackageBackend.cpp
    PackageBackend.h
    AsyncStorageService.cpp
    LinuxStorageAdapter.h
    OfflinePackage.h
    OfflinePackageStore.h
    PackageUpdate.h
    PackageSource.h
    AsyncStorageService.h
    SqliteDatabase.h
    StorageIo.h
    UserDataStore.h)
target_include_directories(p1_storage PUBLIC
    "${P1_STORAGE_REPO_ROOT}/src"
    "${P1_STORAGE_REPO_ROOT}/include")
target_link_libraries(p1_storage PUBLIC Qt6::Core PRIVATE SQLite::SQLite3 PkgConfig::LIBARCHIVE)
target_compile_definitions(p1_storage PRIVATE
    P1_STORAGE_DEV_OFFLINE_DIR="${P1_STORAGE_REPO_ROOT}/resources/offline")
target_compile_options(p1_storage PRIVATE
    "$<$<CXX_COMPILER_ID:GNU,Clang>:-Wall;-Wextra;-Wpedantic>"
    "$<$<CXX_COMPILER_ID:MSVC>:/utf-8;/W4>")

add_executable(p1-storage-cli tools/StorageCli.cpp)
target_include_directories(p1-storage-cli PRIVATE "${CMAKE_CURRENT_LIST_DIR}")
target_link_libraries(p1-storage-cli PRIVATE p1_storage)
target_compile_options(p1-storage-cli PRIVATE
    "$<$<CXX_COMPILER_ID:GNU,Clang>:-Wall;-Wextra;-Wpedantic>"
    "$<$<CXX_COMPILER_ID:MSVC>:/utf-8;/W4>")
install(TARGETS p1-storage-cli RUNTIME DESTINATION bin)

# 公共契约头随安装分发，供其他模块按同一类型编译。
install(FILES
    "${P1_STORAGE_REPO_ROOT}/include/contracts/StorageAdapter.h"
    "${P1_STORAGE_REPO_ROOT}/include/contracts/StorageTypes.h"
    DESTINATION include/p1-navigation)

# 离线数据包随应用分发；安装后位于 <prefix>/share/p1-navigation/offline。
# 真实数据包（如 test.osmx）先用 p1-storage-cli packages create 生成到
# resources/offline/<id>/，再执行 cmake --install 即可随程序分发。
if(EXISTS "${P1_STORAGE_REPO_ROOT}/resources/offline")
    install(DIRECTORY "${P1_STORAGE_REPO_ROOT}/resources/offline/"
        DESTINATION share/p1-navigation/offline USE_SOURCE_PERMISSIONS)
endif()

if(BUILD_TESTING)
    find_package(Qt6 REQUIRED COMPONENTS Test)
    qt_add_executable(p1-storage-tests tests/StorageTests.cpp)
    target_include_directories(p1-storage-tests PRIVATE "${CMAKE_CURRENT_LIST_DIR}")
    target_link_libraries(p1-storage-tests PRIVATE p1_storage Qt6::Test)
    target_compile_definitions(p1-storage-tests PRIVATE
        P1_STORAGE_SAMPLE_DIR="${P1_STORAGE_REPO_ROOT}/resources/offline")
    target_compile_options(p1-storage-tests PRIVATE
        "$<$<CXX_COMPILER_ID:GNU,Clang>:-Wall;-Wextra;-Wpedantic>"
        "$<$<CXX_COMPILER_ID:MSVC>:/utf-8;/W4>")
    add_test(NAME storage-adapter COMMAND p1-storage-tests)
    set_tests_properties(storage-adapter PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen")
endif()
