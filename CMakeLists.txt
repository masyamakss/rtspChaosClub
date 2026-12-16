cmake_minimum_required(VERSION 3.16)
project(rtspChaosClub VERSION 0.2.0 LANGUAGES CXX)

option(CHAOS_DESKTOP "Open the dashboard in a native WebKit window" OFF)
find_package(Threads REQUIRED)
find_package(PkgConfig REQUIRED)
pkg_check_modules(JSONCPP REQUIRED IMPORTED_TARGET jsoncpp)
pkg_check_modules(GST REQUIRED IMPORTED_TARGET
    gstreamer-1.0>=1.20 gstreamer-app-1.0>=1.20 gstreamer-rtsp-server-1.0>=1.20)

add_library(chaos_core
    src/generators/syntheticvideogenerator.cpp
    src/stream_controller/streamcontroller.cpp
    src/stream_controller/statistics_collector.cpp)
target_include_directories(chaos_core PUBLIC
    src/generators src/infobus src/stream_controller)
target_compile_features(chaos_core PUBLIC cxx_std_17)
target_link_libraries(chaos_core PUBLIC Threads::Threads)

include(third_party/cmrc/CMakeRC.cmake)
cmrc_add_resource_library(web_resources NAMESPACE web_resources
    resources/web/error.html resources/web/index.html
    resources/web/app.js resources/web/styles.css)

add_executable(rtspChaosClub
    src/root/main.cpp src/root/application.cpp
    src/streaming/rtspserver.cpp src/streaming/frame_feeder.cpp
    src/web/webserver.cpp src/web/embeddedresources.cpp)
target_include_directories(rtspChaosClub PRIVATE src/web src/streaming third_party/cpp_httplib)
target_link_libraries(rtspChaosClub PRIVATE chaos_core PkgConfig::GST PkgConfig::JSONCPP web_resources)

if(CHAOS_DESKTOP)
    enable_language(C)
    add_subdirectory(third_party/webview-0.12.0 EXCLUDE_FROM_ALL)
    target_sources(rtspChaosClub PRIVATE src/web/webviewwindow.cpp)
    target_compile_definitions(rtspChaosClub PRIVATE CHAOS_DESKTOP)
    target_link_libraries(rtspChaosClub PRIVATE webview::core)
endif()

include(CTest)
if(BUILD_TESTING)
    find_package(Python3 REQUIRED COMPONENTS Interpreter)
    add_executable(core_tests tests/core.cpp)
    target_link_libraries(core_tests PRIVATE chaos_core)
    add_test(NAME core COMMAND core_tests)
    add_test(NAME playback COMMAND ${Python3_EXECUTABLE}
        ${CMAKE_CURRENT_SOURCE_DIR}/tests/playback.py $<TARGET_FILE:rtspChaosClub>)
    set_tests_properties(playback PROPERTIES TIMEOUT 75)
endif()
