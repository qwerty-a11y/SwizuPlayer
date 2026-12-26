cmake_minimum_required(VERSION 3.16)

project(SwizuPlayer VERSION 0.2.1 LANGUAGES CXX)

include(GNUInstallDirs)

# 链接是 Debug 构建里最慢的一步：ld.bfd 单线程合并几十兆 DWARF。
# gold 更快但认不了 Qt 传来的 --subsystem,windows（只接受 = 形式），用不了。
# 折中办法是少生成调试信息，用 EXPERIMENTAL_G1 开关控制，默认关闭。
option(SWIZU_LEAN_DEBUG_INFO "Debug 构建只生成行号级调试信息，链接明显更快" OFF)
option(SWIZU_ENABLE_MIDI "启用 MIDI 格式插件与音色库支持" ON)
if(SWIZU_LEAN_DEBUG_INFO)
    add_compile_options($<$<CONFIG:Debug>:-g1>)
endif()

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

find_package(Qt6 REQUIRED COMPONENTS Quick QuickControls2 Sql Concurrent Network)
# 仅使用 Qt 自带的 QZipWriter/QZipReader（NeverCompress 仅存储打包）所需私有头。
find_package(Qt6CorePrivate REQUIRED)

if(UNIX AND NOT APPLE)
    find_package(Qt6 REQUIRED COMPONENTS DBus Widgets)
    find_package(PkgConfig REQUIRED)
    find_package(LayerShellQt QUIET)
    find_package(KF6WindowSystem QUIET)
    pkg_check_modules(WAYLAND_CLIENT REQUIRED IMPORTED_TARGET wayland-client)
    pkg_check_modules(XCB REQUIRED IMPORTED_TARGET xcb)
    pkg_check_modules(PULSE REQUIRED IMPORTED_TARGET libpulse)
    pkg_check_modules(PULSE_SIMPLE REQUIRED IMPORTED_TARGET libpulse-simple)
    pkg_check_modules(ALSA REQUIRED IMPORTED_TARGET alsa)
endif()

qt_standard_project_setup(REQUIRES 6.10)

# ---------------------------------------------------------------- FFmpeg
if(WIN32)
    set(FFMPEG_ROOT "${CMAKE_CURRENT_SOURCE_DIR}/third_party/ffmpeg-n9.0-audio-win64-shared-9.0"
        CACHE PATH "FFmpeg shared build root (audio codecs, container demuxers and metadata)")

    if(NOT EXISTS "${FFMPEG_ROOT}/include/libavcodec/avcodec.h")
        message(FATAL_ERROR "未找到 FFmpeg 开发文件，请检查 FFMPEG_ROOT: ${FFMPEG_ROOT}")
    endif()
    set(SWIZU_FFMPEG_INCLUDE_DIRS "${FFMPEG_ROOT}/include")
    set(SWIZU_FFMPEG_LIBS avformat avcodec avutil swresample)
    set(SWIZU_FFMPEG_LINK_DIRS "${FFMPEG_ROOT}/lib")
else()
    # Linux 原生包使用发行版 FFmpeg；版本门槛由目标发行版保证。
    pkg_check_modules(FFMPEG REQUIRED IMPORTED_TARGET libavformat libavcodec libavutil libswresample)
    set(SWIZU_FFMPEG_INCLUDE_DIRS "")
    set(SWIZU_FFMPEG_LIBS PkgConfig::FFMPEG)
    set(SWIZU_FFMPEG_LINK_DIRS "")
endif()

# ---------------------------------------------------------------- Chromaprint
# 音乐特征指纹。源码自带 MIT 许可，发行版整体按 LGPL-2.1（含 FFmpeg 片段）。
# 本项目 GPL v3 与 LGPL-2.1 兼容；使用 FFmpeg 的 avtx FFT，不引入 FFTW。
set(BUILD_SHARED_LIBS ON CACHE BOOL "" FORCE)
set(BUILD_TOOLS OFF CACHE BOOL "" FORCE)
set(BUILD_TESTS OFF CACHE BOOL "" FORCE)
set(FFT_LIB avtx CACHE STRING "" FORCE)
add_subdirectory(vendor/chromaprint EXCLUDE_FROM_ALL)

# ---------------------------------------------------------------- FluidSynth
# MIDI 合成的唯一后端。LGPL-2.1，与本工程的 GPL v3 兼容。
if(SWIZU_ENABLE_MIDI)
if(WIN32)
    set(FLUIDSYNTH_ROOT "${CMAKE_CURRENT_SOURCE_DIR}/third_party/fluidsynth"
        CACHE PATH "FluidSynth root")

    if(NOT EXISTS "${FLUIDSYNTH_ROOT}/include/fluidsynth.h")
        message(FATAL_ERROR "未找到 FluidSynth 开发文件，请检查 FLUIDSYNTH_ROOT: ${FLUIDSYNTH_ROOT}")
    endif()
    set(SWIZU_FLUIDSYNTH_INCLUDES "${FLUIDSYNTH_ROOT}/include")
    set(SWIZU_FLUIDSYNTH_LIBS "${FLUIDSYNTH_ROOT}/bin/libfluidsynth-3.dll")
else()
    pkg_check_modules(FLUIDSYNTH REQUIRED IMPORTED_TARGET fluidsynth)
    set(SWIZU_FLUIDSYNTH_INCLUDES "")
    set(SWIZU_FLUIDSYNTH_LIBS PkgConfig::FLUIDSYNTH)
endif()
else()
    set(SWIZU_FLUIDSYNTH_INCLUDES "")
    set(SWIZU_FLUIDSYNTH_LIBS "")
endif()

# 播放核心：解码、后处理、输出、插件路由。主程序与测试探针共用同一份，
# 两边必须跑同一条链路，否则探针量出来的东西代表不了实际播放。
set(SWIZU_AUDIO_CORE
    src/audio/AudioTypes.h
    src/audio/AudioDecoder.h
    src/audio/AudioProcessor.cpp
    src/audio/AudioProcessor.h
    src/audio/AudioOutput.h
    src/audio/AudioOutputFactory.cpp
    src/audio/NullOutput.cpp
    src/audio/NullOutput.h
    src/audio/AudioPlayer.cpp
    src/audio/AudioPlayer.h
    src/plugin/FormatPluginRegistry.cpp
    src/plugin/FormatPluginRegistry.h
    src/plugin/PluginDecoder.cpp
    src/plugin/PluginDecoder.h
    src/plugin/DecoderFactory.cpp
    src/plugin/DecoderFactory.h
    src/plugin/PluginManifest.cpp
    src/plugin/PluginManifest.h
    src/core/EngineConfig.cpp
    src/core/EngineConfig.h
)

# 平台相关的音频输出实现
if(WIN32)
    list(APPEND SWIZU_AUDIO_CORE
        src/audio/WasapiOutput.cpp
        src/audio/WasapiOutput.h)
elseif(UNIX AND NOT APPLE)
    list(APPEND SWIZU_AUDIO_CORE
        src/audio/SystemAudioOutput.cpp
        src/audio/SystemAudioOutput.h)
endif()

qt_add_executable(appSwizuPlayer
    main.cpp
    src/AppController.cpp
    src/AppController.h
    src/AppControllerInternal.h
    src/services/UiSettings.h
    src/services/UiSettings.cpp
    src/services/LibraryService.h
    src/services/LibraryService.cpp
    src/services/LibraryHealthService.h
    src/services/LibraryHealthService.cpp
    src/services/PlaylistService.h
    src/services/PlaylistService.cpp
    src/services/PlaybackService.h
    src/services/PlaybackService.cpp
    src/services/LoudnessService.h
    src/services/LoudnessService.cpp
    src/services/LyricsService.h
    src/services/LyricsService.cpp
    src/services/DesktopLyricsService.h
    src/services/DesktopLyricsService.cpp
    src/services/PluginService.h
    src/services/PluginService.cpp
    src/services/BackupService.h
    src/services/BackupService.cpp
    src/services/OnlineMetadataService.h
    src/services/OnlineMetadataService.cpp
    src/services/MetadataDiff.h
    src/library/LibraryDatabase.cpp
    src/library/LibraryDatabase.h
    src/library/IndependentDatabase.cpp
    src/library/IndependentDatabase.h
    src/library/LoudnessStore.h
    src/playback/PlaybackOrigin.h
    src/library/CoverImageProvider.cpp
    src/library/CoverImageProvider.h
    src/library/CoverCache.h
    src/platform/FileRevealer.cpp
    src/platform/FileRevealer.h
    src/platform/WindowEffects.cpp
    src/platform/WindowEffects.h
    src/audio/LoudnessAnalyzer.cpp
    src/audio/LoudnessAnalyzer.h
    src/audio/FingerprintAnalyzer.cpp
    src/audio/FingerprintAnalyzer.h
    src/library/DuplicateStore.cpp
    src/library/DuplicateStore.h
    src/services/DuplicateService.cpp
    src/services/DuplicateService.h
    src/platform/FileOperations.cpp
    src/platform/FileOperations.h
    src/platform/AppTrash.cpp
    src/platform/AppTrash.h
    src/platform/AppPaths.cpp
    src/platform/AppPaths.h
    src/platform/PlatformCapabilities.cpp
    src/platform/PlatformCapabilities.h
    src/platform/LayerShellController.cpp
    src/platform/LayerShellController.h
    src/platform/NativeFileDialogs.cpp
    src/platform/NativeFileDialogs.h
    src/models/TrackModels.cpp
    src/models/TrackModels.h
    ${SWIZU_AUDIO_CORE}
)

if(UNIX AND NOT APPLE)
    target_sources(appSwizuPlayer PRIVATE
        src/platform/FreedesktopFileOperations.cpp
        src/platform/FreedesktopFileOperations.h)
endif()

target_include_directories(appSwizuPlayer PRIVATE
    "${CMAKE_CURRENT_SOURCE_DIR}/src"
    "${CMAKE_CURRENT_SOURCE_DIR}/plugins"
    ${SWIZU_FFMPEG_INCLUDE_DIRS}
    ${SWIZU_FLUIDSYNTH_INCLUDES}
    "${CMAKE_CURRENT_SOURCE_DIR}/vendor/chromaprint/src"
)

target_link_directories(appSwizuPlayer PRIVATE ${SWIZU_FFMPEG_LINK_DIRS})
if(WIN32)
    target_link_libraries(appSwizuPlayer PRIVATE
        Qt6::Quick Qt6::QuickControls2 Qt6::Sql Qt6::Concurrent Qt6::Network Qt6::CorePrivate
        avformat avcodec avutil swresample
        chromaprint
    )
    if(SWIZU_ENABLE_MIDI)
        # MinGW 可以直接按 DLL 的导出表链接，不需要中间的 import 库
        target_link_libraries(appSwizuPlayer PRIVATE
            "${FLUIDSYNTH_ROOT}/bin/libfluidsynth-3.dll")
    endif()
else()
    target_link_libraries(appSwizuPlayer PRIVATE
        Qt6::Quick Qt6::QuickControls2 Qt6::Sql Qt6::Concurrent Qt6::Network Qt6::CorePrivate
        Qt6::DBus Qt6::Widgets
        PkgConfig::FFMPEG
        PkgConfig::PULSE
        PkgConfig::PULSE_SIMPLE
        PkgConfig::ALSA
        chromaprint
        PkgConfig::WAYLAND_CLIENT
        PkgConfig::XCB
    )
    if(TARGET LayerShellQt::Interface)
        target_link_libraries(appSwizuPlayer PRIVATE LayerShellQt::Interface)
        target_compile_definitions(appSwizuPlayer PRIVATE SWIZU_HAVE_LAYERSHELLQT=1)
    endif()
    if(TARGET KF6::WindowSystem)
        target_link_libraries(appSwizuPlayer PRIVATE KF6::WindowSystem)
        target_compile_definitions(appSwizuPlayer PRIVATE SWIZU_HAVE_KWINDOWSYSTEM=1)
    endif()
    target_compile_definitions(appSwizuPlayer PRIVATE
        SWIZU_BUILTIN_DATA_DIR="${CMAKE_INSTALL_FULL_DATADIR}/swizu-player"
        SWIZU_BUILTIN_PLUGIN_DIR="${CMAKE_INSTALL_FULL_LIBDIR}/swizu-player/formatplugins")
endif()

# ---------------------------------------------------------------- 格式插件
# 每个插件是独立动态库，放在 formatplugins/<id>/ 下由宿主运行时加载。
# 它们不链接宿主任何代码，只认识 plugins/SwizuFormatPlugin.h 那张 C ABI 表。
#
# 这样做的直接后果：插件的堆、全局变量、静态对象、线程都是它自己的。
# 插件内部出了问题不会牵连宿主，插件用了什么库宿主也不必知道。

set(SWIZU_PLUGIN_OUTPUT_DIR "${CMAKE_BINARY_DIR}/formatplugins")

function(swizu_add_format_plugin target_name plugin_id)
    cmake_parse_arguments(ARG "" "" "SOURCES;LIBS;INCLUDES;LINK_DIRS" ${ARGN})

    add_library(${target_name} SHARED ${ARG_SOURCES})

    target_include_directories(${target_name} PRIVATE
        "${CMAKE_CURRENT_SOURCE_DIR}/plugins"
        ${ARG_INCLUDES})

    target_link_libraries(${target_name} PRIVATE Qt6::Core ${ARG_LIBS})

    if(ARG_LINK_DIRS)
        target_link_directories(${target_name} PRIVATE ${ARG_LINK_DIRS})
    endif()

    target_compile_definitions(${target_name} PRIVATE SWIZU_PLUGIN_BUILD)

    if(WIN32)
        target_link_libraries(${target_name} PRIVATE ole32 uuid)
    endif()

    # 产物落在 <构建目录>/formatplugins/<id>/，与清单和私有依赖同目录
    set_target_properties(${target_name} PROPERTIES
        PREFIX ""
        OUTPUT_NAME "swizu_format_${plugin_id}"
        LIBRARY_OUTPUT_DIRECTORY "${SWIZU_PLUGIN_OUTPUT_DIR}/${plugin_id}"
        RUNTIME_OUTPUT_DIRECTORY "${SWIZU_PLUGIN_OUTPUT_DIR}/${plugin_id}")

    # 清单随产物一起部署，宿主靠它建立路由表，不必加载任何库
    add_custom_command(TARGET ${target_name} POST_BUILD
        COMMAND "${CMAKE_COMMAND}" -E copy_if_different
                "${CMAKE_CURRENT_SOURCE_DIR}/plugins/${plugin_id}/plugin.json"
                "$<TARGET_FILE_DIR:${target_name}>/plugin.json"
        COMMENT "部署插件清单 ${plugin_id}"
        VERBATIM)
endfunction()

# ---- ffmpeg：通用容器与编码。排路由链最后，靠 probe 收尾 ----
swizu_add_format_plugin(swizuFormatFfmpeg ffmpeg
    SOURCES
        plugins/ffmpeg/FfmpegFormatPlugin.cpp
        plugins/ffmpeg/FfmpegDecoder.cpp
        plugins/ffmpeg/FfmpegDecoder.h
        plugins/ffmpeg/MediaProbe.cpp
        plugins/ffmpeg/MediaProbe.h
        plugins/AudioDecoder.h
        plugins/AudioTypes.h
        plugins/SwizuFormatPlugin.h
    LIBS ${SWIZU_FFMPEG_LIBS}
    INCLUDES ${SWIZU_FFMPEG_INCLUDE_DIRS}
    LINK_DIRS ${SWIZU_FFMPEG_LINK_DIRS})

# ---- midi：靠 SoundFont 合成，并借宿主的解码能力读自己的缓存产物 ----
if(SWIZU_ENABLE_MIDI)
swizu_add_format_plugin(swizuFormatMidi midi
    SOURCES
        plugins/midi/MidiFormatPlugin.cpp
        plugins/midi/MidiDecoder.cpp
        plugins/midi/MidiDecoder.h
        plugins/midi/MidiLoaderImpl.cpp
        plugins/midi/SoundFontLibrary.cpp
        plugins/midi/SoundFontLibrary.h
        plugins/midi/TrackRenderer.cpp
        plugins/midi/TrackRenderer.h
        plugins/AudioDecoder.h
        plugins/AudioTypes.h
        plugins/SwizuFormatPlugin.h
    LIBS ${SWIZU_FFMPEG_LIBS}
    INCLUDES
        ${SWIZU_FFMPEG_INCLUDE_DIRS}
        ${SWIZU_FLUIDSYNTH_INCLUDES}
        "${CMAKE_CURRENT_SOURCE_DIR}/third_party/tinysoundfont"
    LINK_DIRS ${SWIZU_FFMPEG_LINK_DIRS})

if(WIN32)
    # FluidSynth 按 DLL 导出表直接链接
    target_link_libraries(swizuFormatMidi PRIVATE
        "${FLUIDSYNTH_ROOT}/bin/libfluidsynth-3.dll")
else()
    target_link_libraries(swizuFormatMidi PRIVATE ${SWIZU_FLUIDSYNTH_LIBS})
    target_compile_definitions(swizuFormatMidi PRIVATE
        SWIZU_BUILTIN_DATA_DIR="${CMAKE_INSTALL_FULL_DATADIR}/swizu-player")
endif()

# 单头文件第三方库按 C 语义书写，实现单元不参与本工程的告警口径
set_source_files_properties(plugins/midi/MidiLoaderImpl.cpp
    PROPERTIES COMPILE_OPTIONS "-w")
endif()

if(WIN32)
    # shell32：在文件管理器里定位文件（SHOpenFolderAndSelectItems）
    target_link_libraries(appSwizuPlayer PRIVATE
        ole32 uuid avrt ksuser shell32 advapi32)
    target_link_libraries(appSwizuPlayer PRIVATE dwmapi)
    target_sources(appSwizuPlayer PRIVATE
        src/platform/WindowsFileRevealer.cpp
        src/platform/WindowsFileRevealer.h
        src/platform/WindowsFileOperations.cpp
        src/platform/WindowsFileOperations.h)
endif()

# ---------------------------------------------------------------- QML 模块
set_source_files_properties(qml/Constants.qml qml/common/OverlayManager.qml
                            PROPERTIES QT_QML_SINGLETON_TYPE TRUE)

qt_add_qml_module(appSwizuPlayer
    URI SwizuPlayer
    VERSION 1.0
    QML_FILES
        qml/Main.qml
        qml/Constants.qml
        qml/common/OverlayManager.qml

        # 跨功能复用的基础件
        qml/common/Txt.qml
        qml/common/IconGlyph.qml
        qml/common/AlbumArt.qml
        qml/common/Segmented.qml
        qml/common/InputShield.qml
        qml/common/ModalScrim.qml
        qml/common/LazyDialogLoader.qml
        qml/common/ConfirmDialog.qml
        qml/common/MetadataConflictDialog.qml
        qml/common/OnlineMetadataDialog.qml
        qml/common/BatchMetadataDialog.qml
        qml/common/AppScrollBar.qml
        qml/common/GlassPanel.qml
        qml/common/GlassMaskLayer.qml

        # 音乐库：曲目列表、分组、曲目编辑
        qml/library/LibraryPage.qml
        qml/library/LibraryGroupGrid.qml
        qml/library/TrackTable.qml
        qml/library/DraggableItem.qml
        qml/library/EditTrackDialog.qml
        qml/library/TrackPropertiesDialog.qml

        # 歌单：列表、详情、选单、命名
        qml/playlists/PlaylistsPage.qml
        qml/playlists/PlaylistDetailPage.qml
        qml/playlists/PlaylistPickerDialog.qml
        qml/playlists/PlaylistEditorDialog.qml
        qml/playlists/MissingFolderDialog.qml

        # 正在播放：播放页、播放队列
        qml/playing/NowPlayingPage.qml
        qml/playing/QueuePanel.qml
        qml/playing/MissingTrackDialog.qml
        qml/playing/DesktopLyricsWindow.qml

        # 设置：设置页、音量均衡、设置项控件
        qml/settings/SettingsPage.qml
        qml/settings/LoudnessPage.qml
        qml/settings/DuplicatePage.qml
        qml/settings/LoudnessDialog.qml
        qml/settings/SettingsCard.qml
        qml/settings/SettingRow.qml
        qml/settings/ToggleSwitch.qml
        qml/settings/ThemeColorField.qml
        qml/settings/SettingSlider.qml
        qml/settings/LibraryHealthDialog.qml
        qml/settings/DuplicateDialog.qml
        qml/settings/DuplicateVolumeDialog.qml

        # 窗口骨架：主框架、侧栏、播放条、右键菜单、提示
        qml/shell/MainPlayer.qml
        qml/shell/WindowTitleBar.qml
        qml/shell/SideBar.qml
        qml/shell/PlayerBar.qml
        qml/shell/SeekBar.qml
        qml/shell/ActionMenu.qml
        qml/shell/Toast.qml
    RESOURCES
        qml/common/IconData.js
        covers/cover_placeholder.png
)

set_target_properties(appSwizuPlayer PROPERTIES
    MACOSX_BUNDLE_BUNDLE_VERSION ${PROJECT_VERSION}
    MACOSX_BUNDLE_SHORT_VERSION_STRING ${PROJECT_VERSION_MAJOR}.${PROJECT_VERSION_MINOR}
    MACOSX_BUNDLE TRUE
    WIN32_EXECUTABLE TRUE
)

# ---------------------------------------------------------------- MIDI 音色库
# MIDI 文件不含波形，必须由 SoundFont 合成。音色库体积不小，发布时通常单独
# 成包；测试构建默认随产物部署一份，省得每次手动摆放。
set(SOUNDFONT_ROOT "${CMAKE_CURRENT_SOURCE_DIR}/third_party/soundfonts"
    CACHE PATH "Bundled SoundFont root")

option(SWIZU_BUNDLE_SOUNDFONT "把音色库部署到构建产物旁边" ON)

if(SWIZU_ENABLE_MIDI AND SWIZU_BUNDLE_SOUNDFONT)
    add_custom_command(TARGET appSwizuPlayer POST_BUILD
        COMMAND "${CMAKE_COMMAND}" -E make_directory
                "$<TARGET_FILE_DIR:appSwizuPlayer>/soundfonts"
        COMMAND "${CMAKE_COMMAND}" -E copy_if_different
                "${SOUNDFONT_ROOT}/MuseScore_General.sf3"
                "$<TARGET_FILE_DIR:appSwizuPlayer>/soundfonts/default.sf3"
        COMMENT "部署 MIDI 音色库"
        VERBATIM)
endif()

# ---------------------------------------------------------------- 部署
if(WIN32)
    get_target_property(_qmake_exe Qt6::qmake IMPORTED_LOCATION)
    get_filename_component(_qt_bin_dir "${_qmake_exe}" DIRECTORY)
    find_program(WINDEPLOYQT_EXECUTABLE windeployqt HINTS "${_qt_bin_dir}")

    add_custom_command(TARGET appSwizuPlayer POST_BUILD
        COMMAND "${CMAKE_COMMAND}" -E make_directory
                "$<TARGET_FILE_DIR:appSwizuPlayer>/formatplugins"
        COMMAND "${CMAKE_COMMAND}" -E copy_if_different
                "${FFMPEG_ROOT}/bin/avcodec-63.dll"
                "${FFMPEG_ROOT}/bin/avformat-63.dll"
                "${FFMPEG_ROOT}/bin/avutil-61.dll"
                "${FFMPEG_ROOT}/bin/swresample-7.dll"
                "$<TARGET_FILE:chromaprint>"
                "$<TARGET_FILE_DIR:appSwizuPlayer>"
        COMMENT "部署 FFmpeg 运行库"
        VERBATIM)
    if(SWIZU_ENABLE_MIDI)
        add_custom_command(TARGET appSwizuPlayer POST_BUILD
            COMMAND "${CMAKE_COMMAND}" -E copy_if_different
                    "${FLUIDSYNTH_ROOT}/bin/libfluidsynth-3.dll"
                    "${FLUIDSYNTH_ROOT}/bin/sndfile.dll"
                    "$<TARGET_FILE_DIR:appSwizuPlayer>"
            COMMENT "部署 MIDI 合成器运行库"
            VERBATIM)
    endif()

    if(WINDEPLOYQT_EXECUTABLE)
        add_custom_command(TARGET appSwizuPlayer POST_BUILD
            COMMAND "${WINDEPLOYQT_EXECUTABLE}"
                    --no-translations --no-system-d3d-compiler --no-opengl-sw
                    --qmldir "${CMAKE_CURRENT_SOURCE_DIR}"
                    "$<TARGET_FILE:appSwizuPlayer>"
            COMMENT "部署 Qt 运行库"
            VERBATIM)
    endif()
endif()

# ---------------------------------------------------------------- 测试与诊断工具
# 独立的小程序，与主程序的产物互不干扰。共用 SWIZU_AUDIO_CORE，
# 保证量的是同一条播放链路。
option(SWIZU_BUILD_TESTS "构建测试与诊断工具" ON)

if(SWIZU_BUILD_TESTS AND WIN32)
    qt_add_executable(audioPathProbe
        tests/AudioPathProbe.cpp
        ${SWIZU_AUDIO_CORE}
    )

    qt_add_executable(pcmContinuityProbe
        tests/PcmContinuityProbe.cpp
        ${SWIZU_AUDIO_CORE}
    )

    # 指纹诊断探针：固定阈值前用它验证同一录音转码与不同录音的分数。
    qt_add_executable(fingerprintProbe
        tests/FingerprintProbe.cpp
        src/audio/FingerprintAnalyzer.cpp
        src/audio/FingerprintAnalyzer.h
    )
    target_include_directories(fingerprintProbe PRIVATE
        "${CMAKE_CURRENT_SOURCE_DIR}/src"
        "${FFMPEG_ROOT}/include"
        "${CMAKE_CURRENT_SOURCE_DIR}/vendor/chromaprint/src")
    target_link_directories(fingerprintProbe PRIVATE "${FFMPEG_ROOT}/lib")
    target_link_libraries(fingerprintProbe PRIVATE Qt6::Core avformat avcodec avutil swresample chromaprint)

    qt_add_executable(fileOpsProbe
        tests/FileOpsProbe.cpp
        src/platform/FileOperations.cpp
        src/platform/WindowsFileOperations.cpp
        src/platform/AppTrash.cpp
    )
    target_include_directories(fileOpsProbe PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/src")
    target_link_libraries(fileOpsProbe PRIVATE Qt6::Core shell32 ole32 advapi32)

    target_include_directories(pcmContinuityProbe PRIVATE
        "${CMAKE_CURRENT_SOURCE_DIR}/src"
        "${CMAKE_CURRENT_SOURCE_DIR}/plugins"
        "${FFMPEG_ROOT}/include"
        "${SWIZU_FLUIDSYNTH_INCLUDES}")

    target_link_directories(pcmContinuityProbe PRIVATE "${FFMPEG_ROOT}/lib")
    target_link_libraries(pcmContinuityProbe PRIVATE
        Qt6::Core
        avformat avcodec avutil swresample
        ole32 uuid avrt ksuser)
    if(SWIZU_ENABLE_MIDI)
        target_link_libraries(pcmContinuityProbe PRIVATE
            "${FLUIDSYNTH_ROOT}/bin/libfluidsynth-3.dll")
    endif()

    target_include_directories(audioPathProbe PRIVATE
        "${CMAKE_CURRENT_SOURCE_DIR}/src"
        "${CMAKE_CURRENT_SOURCE_DIR}/plugins"
        "${FFMPEG_ROOT}/include"
        "${SWIZU_FLUIDSYNTH_INCLUDES}")

    target_link_directories(audioPathProbe PRIVATE "${FFMPEG_ROOT}/lib")
    target_link_libraries(audioPathProbe PRIVATE
        Qt6::Core
        avformat avcodec avutil swresample
        ole32 uuid avrt ksuser)
    if(SWIZU_ENABLE_MIDI)
        target_link_libraries(audioPathProbe PRIVATE
            "${FLUIDSYNTH_ROOT}/bin/libfluidsynth-3.dll")
    endif()
endif()

if(UNIX AND NOT APPLE)
    file(RELATIVE_PATH SWIZU_LIBDIR_FROM_BINDIR
        "/${CMAKE_INSTALL_BINDIR}" "/${CMAKE_INSTALL_LIBDIR}/swizu-player")
    set_target_properties(appSwizuPlayer PROPERTIES
        INSTALL_RPATH "$ORIGIN/${SWIZU_LIBDIR_FROM_BINDIR}")

    install(TARGETS appSwizuPlayer RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR})
    install(TARGETS chromaprint
        LIBRARY DESTINATION ${CMAKE_INSTALL_LIBDIR}/swizu-player)

    set(SWIZU_LINUX_DATA_DIR "${CMAKE_INSTALL_DATADIR}/swizu-player")
    set(SWIZU_LINUX_PLUGIN_DIR "${CMAKE_INSTALL_LIBDIR}/swizu-player/formatplugins")
    install(TARGETS swizuFormatFfmpeg
        LIBRARY DESTINATION ${SWIZU_LINUX_PLUGIN_DIR}/ffmpeg)
    install(FILES plugins/ffmpeg/plugin.json
        DESTINATION ${SWIZU_LINUX_PLUGIN_DIR}/ffmpeg)
    if(SWIZU_ENABLE_MIDI)
    install(TARGETS swizuFormatMidi
        LIBRARY DESTINATION ${SWIZU_LINUX_PLUGIN_DIR}/midi)
    install(FILES plugins/midi/plugin.json
        DESTINATION ${SWIZU_LINUX_PLUGIN_DIR}/midi)
    if(EXISTS "${SOUNDFONT_ROOT}/MuseScore_General.sf3")
        install(FILES "${SOUNDFONT_ROOT}/MuseScore_General.sf3"
            DESTINATION ${SWIZU_LINUX_DATA_DIR}/soundfonts
            RENAME default.sf3)
    endif()
    endif()
    if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/linux/swizu-player.desktop")
        install(FILES linux/swizu-player.desktop
            DESTINATION ${CMAKE_INSTALL_DATADIR}/applications)
    endif()
    if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/linux/swizu-player")
        install(PROGRAMS linux/swizu-player
            DESTINATION ${CMAKE_INSTALL_BINDIR})
    endif()
else()
    install(TARGETS appSwizuPlayer
        BUNDLE DESTINATION .
        LIBRARY DESTINATION ${CMAKE_INSTALL_LIBDIR}
        RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR}
    )
endif()
