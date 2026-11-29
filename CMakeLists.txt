cmake_minimum_required(VERSION 3.16)

project(NetToolProC VERSION 3.7 LANGUAGES C)

set(CMAKE_C_STANDARD 11)
set(CMAKE_C_STANDARD_REQUIRED ON)

# === 核心修复：解决乱码的关键 ===
# 1. 定义 Unicode 宏，启用 Windows 宽字符 API
add_compile_definitions(UNICODE _UNICODE _WIN32_WINNT=0x0601)

# 2. 强制 MSVC 使用 UTF-8 读取源码并生成执行字符集
if(MSVC)
    add_compile_options(/utf-8 /we4013)
endif()

# 包含源文件 - [修复] 添加了缺失的 ipv4/ipv6/domain 模块文件
set(PROJECT_SOURCES
    src/app_settings.c
    src/app_settings_win.c
    src/local_info.c
    src/history.c
    src/history_ui.c
    src/monitor_stats.c
    src/network_monitor.c
    src/target_parser.c
    src/network_diagnostics.c
    src/main.c
    src/network_tools.c
    src/network_ipv4.c
    src/network_ipv6.c
    src/network_domain.c
)

# 包含头文件 - [建议] 添加 network_modules.h 以便 IDE 识别
set(PROJECT_HEADERS
    src/target_parser.h
    src/network_tools.h
    src/network_modules.h
)

# 资源文件
if(EXISTS "${CMAKE_SOURCE_DIR}/resources/NetToolPro.rc")
    list(APPEND PROJECT_SOURCES resources/NetToolPro.rc)
endif()

add_executable(NetToolPro ${PROJECT_SOURCES} ${PROJECT_HEADERS})
target_include_directories(NetToolPro PRIVATE resources)

# 链接 Windows 系统库
if(WIN32)
    target_link_libraries(NetToolPro PRIVATE
        ws2_32
        iphlpapi
        comctl32
        gdi32
        user32
        kernel32
        advapi32
        comdlg32
        shell32
        dnsapi
        crypt32
        wininet
    )
    set_target_properties(NetToolPro PROPERTIES WIN32_EXECUTABLE ON)
endif()

include(CTest)
if(BUILD_TESTING)
    add_executable(target_parser_tests tests/target_parser_tests.c src/target_parser.c)
    target_include_directories(target_parser_tests PRIVATE src)
    add_test(NAME target_parser COMMAND target_parser_tests)
    add_executable(inspection_tests tests/inspection_tests.c src/history.c src/monitor_stats.c)
    target_include_directories(inspection_tests PRIVATE src)
    add_test(NAME inspection COMMAND inspection_tests)
    add_executable(settings_tests tests/settings_tests.c src/app_settings.c src/target_parser.c)
    target_include_directories(settings_tests PRIVATE src)
    add_test(NAME settings COMMAND settings_tests)
    if(WIN32)
        add_executable(local_info_windows_tests tests/local_info_windows_tests.c src/local_info.c src/app_settings.c src/app_settings_win.c src/target_parser.c)
        target_include_directories(local_info_windows_tests PRIVATE src)
        target_link_libraries(local_info_windows_tests PRIVATE ws2_32 iphlpapi advapi32)
        add_test(NAME local_info_windows COMMAND local_info_windows_tests)
        set_tests_properties(local_info_windows PROPERTIES TIMEOUT 30)
    endif()
endif()
