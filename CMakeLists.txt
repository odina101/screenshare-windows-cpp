cmake_minimum_required(VERSION 3.20)
project(ScreenMirror VERSION 1.1.0 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_AUTOMOC ON)
set(CMAKE_AUTORCC ON)
set(CMAKE_AUTOUIC ON)

# Qt6
find_package(Qt6 REQUIRED COMPONENTS Widgets Network WebSockets Xml Concurrent)

# FFmpeg — set FFMPEG_DIR in cmake-gui or pass -DFFMPEG_DIR=C:/ffmpeg
set(FFMPEG_DIR "C:/ffmpeg" CACHE PATH "Path to FFmpeg root (contains include/ and lib/)")

find_path(FFMPEG_INCLUDE_DIR libavcodec/avcodec.h
    HINTS "${FFMPEG_DIR}/include"
    REQUIRED
)
find_library(FFMPEG_AVCODEC  NAMES avcodec  HINTS "${FFMPEG_DIR}/lib" REQUIRED)
find_library(FFMPEG_AVFORMAT NAMES avformat HINTS "${FFMPEG_DIR}/lib" REQUIRED)
find_library(FFMPEG_AVUTIL   NAMES avutil   HINTS "${FFMPEG_DIR}/lib" REQUIRED)
find_library(FFMPEG_SWSCALE  NAMES swscale  HINTS "${FFMPEG_DIR}/lib" REQUIRED)
find_library(FFMPEG_AVDEVICE NAMES avdevice HINTS "${FFMPEG_DIR}/lib" REQUIRED)

set(SOURCES
    src/main.cpp
    src/MainWindow.cpp
    src/capture/DXGICapture.cpp
    src/encoder/FFmpegEncoder.cpp
    src/server/StreamServer.cpp
    src/discovery/SSDPDiscovery.cpp
    src/cast/SonyBravia.cpp
    src/cast/DLNACast.cpp
    src/cast/GoogleCast.cpp
)

set(HEADERS
    src/MainWindow.h
    src/capture/DXGICapture.h
    src/encoder/FFmpegEncoder.h
    src/server/StreamServer.h
    src/discovery/SSDPDiscovery.h
    src/cast/SonyBravia.h
    src/cast/DLNACast.h
    src/cast/GoogleCast.h
)

add_executable(ScreenMirror WIN32 ${SOURCES} ${HEADERS})

target_include_directories(ScreenMirror PRIVATE
    ${FFMPEG_INCLUDE_DIR}
    src/
)

target_link_libraries(ScreenMirror PRIVATE
    Qt6::Widgets
    Qt6::Network
    Qt6::WebSockets
    Qt6::Xml
    Qt6::Concurrent
    ${FFMPEG_AVCODEC}
    ${FFMPEG_AVFORMAT}
    ${FFMPEG_AVUTIL}
    ${FFMPEG_SWSCALE}
    ${FFMPEG_AVDEVICE}
    d3d11
    dxgi
    dwmapi
    ws2_32
    gdi32
    user32
)

# Copy FFmpeg DLLs next to the executable on Windows
if(WIN32)
    file(GLOB FFMPEG_DLLS "${FFMPEG_DIR}/bin/*.dll")
    foreach(DLL ${FFMPEG_DLLS})
        add_custom_command(TARGET ScreenMirror POST_BUILD
            COMMAND ${CMAKE_COMMAND} -E copy_if_different "${DLL}" $<TARGET_FILE_DIR:ScreenMirror>
        )
    endforeach()
endif()

# ---------------------------------------------------------------
# Windows app manifest / version resource
# ---------------------------------------------------------------
if(WIN32)
    target_sources(ScreenMirror PRIVATE assets/app.rc)
endif()

# ---------------------------------------------------------------
# Install rules (used by CPack to collect files)
# ---------------------------------------------------------------
install(TARGETS ScreenMirror DESTINATION .)

# Qt runtime DLLs — use windeployqt if available
find_program(WINDEPLOYQT windeployqt HINTS "${Qt6_DIR}/../../../bin")
if(WINDEPLOYQT)
    install(CODE "
        execute_process(COMMAND
            \"${WINDEPLOYQT}\"
            --release
            --no-translations
            --no-opengl-sw
            \"\${CMAKE_INSTALL_PREFIX}/ScreenMirror.exe\"
        )
    ")
endif()

# FFmpeg DLLs
install(DIRECTORY "${FFMPEG_DIR}/bin/" DESTINATION . FILES_MATCHING PATTERN "*.dll")

# App icon (used by NSIS)
install(FILES assets/icon.ico DESTINATION .)

# ---------------------------------------------------------------
# CPack / NSIS installer
# ---------------------------------------------------------------
set(CPACK_PACKAGE_NAME           "ScreenCast")
set(CPACK_PACKAGE_VENDOR         "ScreenMirror")
set(CPACK_PACKAGE_DESCRIPTION    "Cast your screen to any TV on WiFi")
set(CPACK_PACKAGE_VERSION        "${PROJECT_VERSION}")
set(CPACK_PACKAGE_VERSION_MAJOR  "${PROJECT_VERSION_MAJOR}")
set(CPACK_PACKAGE_VERSION_MINOR  "${PROJECT_VERSION_MINOR}")
set(CPACK_PACKAGE_VERSION_PATCH  "${PROJECT_VERSION_PATCH}")
set(CPACK_PACKAGE_INSTALL_DIRECTORY "ScreenCast")
set(CPACK_RESOURCE_FILE_LICENSE  "${CMAKE_CURRENT_SOURCE_DIR}/LICENSE.txt")

# Use our custom NSIS script
set(CPACK_GENERATOR "NSIS")
set(CPACK_NSIS_EXTRA_INSTALL_COMMANDS   "")
set(CPACK_NSIS_EXTRA_UNINSTALL_COMMANDS "")

# Point CPack at our hand-crafted .nsi template
set(CPACK_NSIS_TEMPLATE_PATH "${CMAKE_CURRENT_SOURCE_DIR}/installer.nsi")

# Package output filename  →  ScreenCast-1.1.0-Setup.exe
set(CPACK_PACKAGE_FILE_NAME "ScreenCast-${PROJECT_VERSION}-Setup")

include(CPack)
