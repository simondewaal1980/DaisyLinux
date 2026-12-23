cmake_minimum_required(VERSION 3.22)

project(DaisyLinux VERSION 0.2.0 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_AUTOMOC ON)
set(CMAKE_AUTORCC ON)
set(CMAKE_AUTOUIC ON)

option(DAISY_BUILD_TESTS "Build the DaisyLinux test suite" ON)
option(DAISY_BUILD_GUI "Build the Qt Widgets application and WebEngine browser" ON)

include(GNUInstallDirs)

# ---------------------------------------------------------------------------
# Required third-party dependencies
# ---------------------------------------------------------------------------
find_package(Qt6 6.5 REQUIRED COMPONENTS Core Gui Widgets Multimedia Sql Network)
if(DAISY_BUILD_GUI)
    find_package(Qt6 6.5 REQUIRED COMPONENTS WebEngineWidgets)
endif()
if(DAISY_BUILD_TESTS)
    find_package(Qt6 6.5 REQUIRED COMPONENTS Test)
endif()

find_package(PkgConfig REQUIRED)

# FFmpeg is required for decoding audio, resampling and the atempo filter.
pkg_check_modules(DAISY_FFMPEG REQUIRED IMPORTED_TARGET
    libavformat libavcodec libavutil libswresample libavfilter)
# libarchive is required for safe ZIP extraction.
pkg_check_modules(DAISY_ARCHIVE REQUIRED IMPORTED_TARGET libarchive)

set(DAISY_FFMPEG_VERSION_STRING "onbekend")
if(DAISY_FFMPEG_VERSION)
    set(DAISY_FFMPEG_VERSION_STRING "${DAISY_FFMPEG_VERSION}")
endif()
message(STATUS "DaisyLinux: Qt ${Qt6_VERSION}, FFmpeg ${DAISY_FFMPEG_VERSION_STRING}, libarchive ${DAISY_ARCHIVE_VERSION}")

set(DAISY_COMMON_WARNINGS
    -Wall -Wextra -Wpedantic
    -Wno-unused-parameter)

# ---------------------------------------------------------------------------
# daisy_core: DAISY parsing, import, text index, playback, catalog, browser core.
# Deliberately free of Widgets and WebEngine dependencies.
# ---------------------------------------------------------------------------
add_library(daisy_core STATIC
    src/core/models.h
    src/core/models.cpp
    src/core/clock.h
    src/core/clock.cpp
    src/core/natural_sort.h
    src/core/natural_sort.cpp
    src/daisy/encoding.h
    src/daisy/encoding.cpp
    src/daisy/uri.h
    src/daisy/uri.cpp
    src/daisy/html_lite.h
    src/daisy/html_lite.cpp
    src/daisy/ncc_parser.h
    src/daisy/ncc_parser.cpp
    src/daisy/smil_parser.h
    src/daisy/smil_parser.cpp
    src/daisy/timeline.h
    src/daisy/timeline.cpp
    src/daisy/text_index.h
    src/daisy/text_index.cpp
    src/daisy/archive.h
    src/daisy/archive.cpp
    src/daisy/package_resolver.h
    src/daisy/package_resolver.cpp
    src/daisy/book_loader.h
    src/daisy/book_loader.cpp
    src/daisy/importer.h
    src/daisy/importer.cpp
    src/audio/decoder.h
    src/audio/decoder.cpp
    src/audio/pcm_buffer.h
    src/audio/pcm_buffer.cpp
    src/audio/audio_output.h
    src/audio/audio_output.cpp
    src/audio/qaudio_output.h
    src/audio/qaudio_output.cpp
    src/playback/planner.h
    src/playback/planner.cpp
    src/playback/playback_session.h
    src/playback/playback_session.cpp
    src/library/catalog.h
    src/library/catalog.cpp
    src/library/cover_manager.h
    src/library/cover_manager.cpp
    src/library/import_service.h
    src/library/import_service.cpp
    src/library/settings.h
    src/library/settings.cpp
    src/browser/start_page.h
    src/browser/start_page.cpp
    src/browser/download_manager.h
    src/browser/download_manager.cpp
    src/browser/cover_search.h
    src/browser/cover_search.cpp
)

target_include_directories(daisy_core PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/src)
target_link_libraries(daisy_core PUBLIC
    Qt6::Core
    Qt6::Gui
    Qt6::Sql
    Qt6::Multimedia
    Qt6::Network
    PkgConfig::DAISY_FFMPEG
    PkgConfig::DAISY_ARCHIVE
)
target_compile_options(daisy_core PRIVATE ${DAISY_COMMON_WARNINGS})

# ---------------------------------------------------------------------------
# UI library and application
# ---------------------------------------------------------------------------
if(DAISY_BUILD_GUI)
    add_library(daisy_ui STATIC
        src/ui/app_theme.h
        src/ui/app_theme.cpp
        src/ui/main_window.h
        src/ui/main_window.cpp
        src/ui/library_view.h
        src/ui/library_view.cpp
        src/ui/reader_view.h
        src/ui/reader_view.cpp
        src/ui/navigation_tree.h
        src/ui/navigation_tree.cpp
        src/ui/transport_bar.h
        src/ui/transport_bar.cpp
        src/ui/browser_view.h
        src/ui/browser_view.cpp
        src/ui/cover_dialog.h
        src/ui/cover_dialog.cpp
        src/ui/shortcuts_dialog.h
        src/ui/shortcuts_dialog.cpp
        src/ui/import_choice_dialog.h
        src/ui/import_choice_dialog.cpp
        src/ui/resources.qrc
    )
    target_include_directories(daisy_ui PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/src)
    target_link_libraries(daisy_ui PUBLIC
        daisy_core
        Qt6::Widgets
        Qt6::Multimedia
        Qt6::WebEngineWidgets
    )
    target_compile_options(daisy_ui PRIVATE ${DAISY_COMMON_WARNINGS})
    target_compile_definitions(daisy_ui PUBLIC DAISY_VERSION="${PROJECT_VERSION}")

    add_executable(daisyplayer src/main.cpp)
    target_link_libraries(daisyplayer PRIVATE daisy_ui)
    target_compile_options(daisyplayer PRIVATE ${DAISY_COMMON_WARNINGS})
    install(TARGETS daisyplayer RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR})
    install(FILES packaging/daisyplayer.desktop DESTINATION ${CMAKE_INSTALL_DATADIR}/applications)
    install(FILES packaging/icons/daisyplayer.svg DESTINATION ${CMAKE_INSTALL_DATADIR}/icons/hicolor/scalable/apps)
endif()

# ---------------------------------------------------------------------------
# Tests
# ---------------------------------------------------------------------------
if(DAISY_BUILD_TESTS)
    enable_testing()
    add_subdirectory(tests)
endif()
