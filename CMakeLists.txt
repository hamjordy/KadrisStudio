cmake_minimum_required(VERSION 3.24)
project(KadrisStudio VERSION 0.1.0 LANGUAGES CXX)

include(CTest)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

find_package(Qt6 6.6 REQUIRED COMPONENTS Widgets Multimedia MultimediaWidgets Svg Core)
qt_standard_project_setup()

qt_add_executable(kadris-studio WIN32
    src/main.cpp
    src/mainwindow.cpp
    src/mainwindow.h
    src/timelinewidget.cpp
    src/timelinewidget.h
    src/thumbnail_cache.cpp
    src/thumbnail_cache.h
    src/frame_timebase.h
    src/source_range.h
    src/still_image.h
    src/subtitles.h
    src/title_renderer.h
    src/audio_crossfade.h
    src/audio_sync.h
    src/ffmpeg_tool_paths.h
    src/project_media_paths.h
    src/project_format.h
    src/project_media_collection.h
    src/programmonitorwidget.cpp
    src/programmonitorwidget.h
    src/ffmpeg_export.cpp
    src/ffmpeg_export.h
    src/export_progress.h
    src/export_queue.cpp
    src/export_queue.h
    src/export_queue_dialog.cpp
    src/export_queue_dialog.h
    src/export_queue_runner.cpp
    src/export_queue_runner.h
)
qt_add_resources(kadris-studio kadris_resources
    PREFIX "/"
    FILES assets/kadris-studio.svg resources/kadris.qss
)
target_link_libraries(kadris-studio PRIVATE
    Qt6::Widgets Qt6::Multimedia Qt6::MultimediaWidgets Qt6::Svg
)
target_include_directories(kadris-studio PRIVATE src)

if(BUILD_TESTING)
    add_executable(title-tests tests/title_tests.cpp src/ffmpeg_export.cpp src/ffmpeg_export.h)
    target_include_directories(title-tests PRIVATE src)
    target_link_libraries(title-tests PRIVATE Qt6::Widgets)
    target_compile_options(title-tests PRIVATE $<$<CXX_COMPILER_ID:MSVC>:/UNDEBUG> $<$<NOT:$<CXX_COMPILER_ID:MSVC>>:-UNDEBUG>)
    add_test(NAME title-tests COMMAND title-tests)
    set_tests_properties(title-tests PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen")

    add_executable(ffmpeg-export-tests tests/ffmpeg_export_tests.cpp src/ffmpeg_export.cpp src/ffmpeg_export.h)
    target_include_directories(ffmpeg-export-tests PRIVATE src)
    target_link_libraries(ffmpeg-export-tests PRIVATE Qt6::Widgets)
    # Keep assert-based regression checks active in Release; this test performs
    # setup calls inside assertions and must not silently skip them under NDEBUG.
    target_compile_options(ffmpeg-export-tests PRIVATE $<$<CXX_COMPILER_ID:MSVC>:/UNDEBUG> $<$<NOT:$<CXX_COMPILER_ID:MSVC>>:-UNDEBUG>)
    add_test(NAME ffmpeg-export-tests COMMAND ffmpeg-export-tests)

    add_executable(export-queue-runner-integration-tests
        tests/export_queue_runner_integration_tests.cpp
        src/export_queue_runner.cpp
        src/export_queue_runner.h
        src/ffmpeg_export.cpp
        src/ffmpeg_export.h
        src/ffmpeg_tool_paths.h
    )
    target_include_directories(export-queue-runner-integration-tests PRIVATE src)
    target_link_libraries(export-queue-runner-integration-tests PRIVATE Qt6::Core Qt6::Widgets)
    target_compile_options(export-queue-runner-integration-tests PRIVATE $<$<CXX_COMPILER_ID:MSVC>:/UNDEBUG> $<$<NOT:$<CXX_COMPILER_ID:MSVC>>:-UNDEBUG>)
    add_test(NAME export-queue-runner-integration-tests COMMAND export-queue-runner-integration-tests)

    add_executable(export-queue-tests tests/export_queue_tests.cpp src/export_queue.cpp src/export_queue.h)
    target_include_directories(export-queue-tests PRIVATE src)
    target_link_libraries(export-queue-tests PRIVATE Qt6::Core)
    target_compile_options(export-queue-tests PRIVATE $<$<CXX_COMPILER_ID:MSVC>:/UNDEBUG> $<$<NOT:$<CXX_COMPILER_ID:MSVC>>:-UNDEBUG>)
    add_test(NAME export-queue-tests COMMAND export-queue-tests)

    add_executable(ffmpeg-tool-paths-tests tests/ffmpeg_tool_paths_tests.cpp)
    target_include_directories(ffmpeg-tool-paths-tests PRIVATE src)
    target_link_libraries(ffmpeg-tool-paths-tests PRIVATE Qt6::Core)
    add_test(NAME ffmpeg-tool-paths-tests COMMAND ffmpeg-tool-paths-tests)
    target_compile_options(ffmpeg-tool-paths-tests PRIVATE $<$<CXX_COMPILER_ID:MSVC>:/UNDEBUG> $<$<NOT:$<CXX_COMPILER_ID:MSVC>>:-UNDEBUG>)

    add_executable(audio-sync-tests tests/audio_sync_tests.cpp)
    target_include_directories(audio-sync-tests PRIVATE src)
    target_compile_options(audio-sync-tests PRIVATE $<$<CXX_COMPILER_ID:MSVC>:/UNDEBUG> $<$<NOT:$<CXX_COMPILER_ID:MSVC>>:-UNDEBUG>)
    add_test(NAME audio-sync-tests COMMAND audio-sync-tests)

    add_executable(export-progress-tests tests/export_progress_tests.cpp)
    target_include_directories(export-progress-tests PRIVATE src)
    target_compile_options(export-progress-tests PRIVATE $<$<CXX_COMPILER_ID:MSVC>:/UNDEBUG> $<$<NOT:$<CXX_COMPILER_ID:MSVC>>:-UNDEBUG>)
    add_test(NAME export-progress-tests COMMAND export-progress-tests)

    add_executable(source-range-tests tests/source_range_tests.cpp)
    target_include_directories(source-range-tests PRIVATE src)
    target_link_libraries(source-range-tests PRIVATE Qt6::Core)
    add_test(NAME source-range-tests COMMAND source-range-tests)
    target_compile_options(source-range-tests PRIVATE $<$<CXX_COMPILER_ID:MSVC>:/UNDEBUG> $<$<NOT:$<CXX_COMPILER_ID:MSVC>>:-UNDEBUG>)

    add_executable(subtitles-tests tests/subtitles_tests.cpp)
    target_include_directories(subtitles-tests PRIVATE src)
    target_link_libraries(subtitles-tests PRIVATE Qt6::Widgets)
    add_test(NAME subtitles-tests COMMAND subtitles-tests)
    target_compile_options(subtitles-tests PRIVATE $<$<CXX_COMPILER_ID:MSVC>:/UNDEBUG> $<$<NOT:$<CXX_COMPILER_ID:MSVC>>:-UNDEBUG>)

    add_executable(frame-timebase-tests tests/frame_timebase_tests.cpp)
    target_include_directories(frame-timebase-tests PRIVATE src)
    add_test(NAME frame-timebase-tests COMMAND frame-timebase-tests)

    add_executable(playback-time-tests tests/playback_time_tests.cpp)
    target_include_directories(playback-time-tests PRIVATE src)
    target_compile_options(playback-time-tests PRIVATE $<$<CXX_COMPILER_ID:MSVC>:/UNDEBUG> $<$<NOT:$<CXX_COMPILER_ID:MSVC>>:-UNDEBUG>)
    add_test(NAME playback-time-tests COMMAND playback-time-tests)
    add_executable(video-frame-timing-tests tests/video_frame_timing_tests.cpp)
    target_include_directories(video-frame-timing-tests PRIVATE src)
    target_compile_options(video-frame-timing-tests PRIVATE $<$<CXX_COMPILER_ID:MSVC>:/UNDEBUG> $<$<NOT:$<CXX_COMPILER_ID:MSVC>>:-UNDEBUG>)
    add_test(NAME video-frame-timing-tests COMMAND video-frame-timing-tests)

    add_executable(project-format-tests tests/project_format_tests.cpp)
    target_include_directories(project-format-tests PRIVATE src)
    target_link_libraries(project-format-tests PRIVATE Qt6::Widgets)
    add_test(NAME project-format-tests COMMAND project-format-tests)

    add_executable(project-recovery-tests tests/project_recovery_tests.cpp)
    target_include_directories(project-recovery-tests PRIVATE src)
    target_link_libraries(project-recovery-tests PRIVATE Qt6::Core)
    add_test(NAME project-recovery-tests COMMAND project-recovery-tests)
    target_compile_options(project-recovery-tests PRIVATE $<$<CXX_COMPILER_ID:MSVC>:/UNDEBUG> $<$<NOT:$<CXX_COMPILER_ID:MSVC>>:-UNDEBUG>)
    target_compile_options(project-format-tests PRIVATE $<$<CXX_COMPILER_ID:MSVC>:/UNDEBUG> $<$<NOT:$<CXX_COMPILER_ID:MSVC>>:-UNDEBUG>)

    add_executable(project-media-paths-tests tests/project_media_paths_tests.cpp)
    target_include_directories(project-media-paths-tests PRIVATE src)
    target_link_libraries(project-media-paths-tests PRIVATE Qt6::Widgets)
    add_test(NAME project-media-paths-tests COMMAND project-media-paths-tests)

    add_executable(project-media-collection-tests tests/project_media_collection_tests.cpp)
    target_include_directories(project-media-collection-tests PRIVATE src)
    target_link_libraries(project-media-collection-tests PRIVATE Qt6::Widgets)
    add_test(NAME project-media-collection-tests COMMAND project-media-collection-tests)

    add_executable(program-monitor-tests
        tests/program_monitor_tests.cpp
        src/programmonitorwidget.cpp
        src/programmonitorwidget.h
    )
    target_include_directories(program-monitor-tests PRIVATE src)
    target_link_libraries(program-monitor-tests PRIVATE Qt6::Widgets)
    add_test(NAME program-monitor-tests COMMAND program-monitor-tests)
    set_tests_properties(program-monitor-tests PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen")
    target_compile_options(program-monitor-tests PRIVATE $<$<CXX_COMPILER_ID:MSVC>:/UNDEBUG> $<$<NOT:$<CXX_COMPILER_ID:MSVC>>:-UNDEBUG>)

    add_executable(timeline-serialization-tests
        tests/timeline_serialization_tests.cpp
        src/timelinewidget.cpp
        src/timelinewidget.h
        src/thumbnail_cache.cpp
        src/thumbnail_cache.h
    )
    target_include_directories(timeline-serialization-tests PRIVATE src)
    target_link_libraries(timeline-serialization-tests PRIVATE Qt6::Widgets Qt6::Multimedia)
    add_test(NAME timeline-serialization-tests COMMAND timeline-serialization-tests)
    set_tests_properties(timeline-serialization-tests PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen")
    # Keep assert-based regression checks active even in Release CI builds.
    target_compile_options(project-media-collection-tests PRIVATE $<$<CXX_COMPILER_ID:MSVC>:/UNDEBUG> $<$<NOT:$<CXX_COMPILER_ID:MSVC>>:-UNDEBUG>)
    target_compile_options(project-media-paths-tests PRIVATE $<$<CXX_COMPILER_ID:MSVC>:/UNDEBUG> $<$<NOT:$<CXX_COMPILER_ID:MSVC>>:-UNDEBUG>)
    target_compile_options(frame-timebase-tests PRIVATE $<$<CXX_COMPILER_ID:MSVC>:/UNDEBUG> $<$<NOT:$<CXX_COMPILER_ID:MSVC>>:-UNDEBUG>)
    target_compile_options(timeline-serialization-tests PRIVATE $<$<CXX_COMPILER_ID:MSVC>:/UNDEBUG> $<$<NOT:$<CXX_COMPILER_ID:MSVC>>:-UNDEBUG>)

    add_executable(language-settings-tests tests/language_settings_tests.cpp)
    target_include_directories(language-settings-tests PRIVATE src)
    target_link_libraries(language-settings-tests PRIVATE Qt6::Core)
    add_test(NAME language-settings-tests COMMAND language-settings-tests)
    target_compile_options(language-settings-tests PRIVATE $<$<CXX_COMPILER_ID:MSVC>:/UNDEBUG> $<$<NOT:$<CXX_COMPILER_ID:MSVC>>:-UNDEBUG>)
endif()

if(MSVC)
    target_compile_options(kadris-studio PRIVATE /W4 /permissive-)
else()
    target_compile_options(kadris-studio PRIVATE -Wall -Wextra -Wpedantic)
endif()

install(TARGETS kadris-studio RUNTIME DESTINATION . BUNDLE DESTINATION .)
install(DIRECTORY assets/ DESTINATION assets)
