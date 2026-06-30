cmake_minimum_required(VERSION 3.24)

project(r_audio_player VERSION 2.1.0 LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_AUTOMOC ON)
set(CMAKE_AUTORCC ON)
set(CMAKE_INCLUDE_CURRENT_DIR ON)
set(APP_ID r_audio_player)
set(APP_NAME "r audio player")
file(GENERATE OUTPUT "${CMAKE_BINARY_DIR}/version.txt" CONTENT "${PROJECT_VERSION}\n")

list(APPEND CMAKE_MODULE_PATH "${CMAKE_CURRENT_SOURCE_DIR}/cmake")

find_package(Qt6 REQUIRED COMPONENTS Widgets Network Concurrent)
find_package(TagLib CONFIG QUIET)
if(NOT TagLib_FOUND)
    find_package(PkgConfig QUIET)
    if(PkgConfig_FOUND)
        pkg_check_modules(TAGLIB QUIET IMPORTED_TARGET taglib)
    endif()
endif()
if(NOT TagLib_FOUND AND NOT TARGET PkgConfig::TAGLIB)
    message(FATAL_ERROR "taglib wasn't found; for vcpkg builds, run scripts/build-windows.ps1 -installdeps or scripts/build-linux.sh --install-deps once. normal builds keep VCPKG_MANIFEST_INSTALL=OFF & do not reinstall packages when the local vcpkg_installed tree is complete")
endif()
find_package(ZLIB REQUIRED)
find_package(FFmpeg REQUIRED COMPONENTS avformat avcodec avutil swresample)

if(TARGET TagLib::tag)
    set(TAGLIB_TARGET TagLib::tag)
elseif(TARGET TagLib::TagLib)
    set(TAGLIB_TARGET TagLib::TagLib)
elseif(TARGET tag)
    set(TAGLIB_TARGET tag)
elseif(TARGET PkgConfig::TAGLIB)
    set(TAGLIB_TARGET PkgConfig::TAGLIB)
else()
    message(FATAL_ERROR "taglib target not found")
endif()

find_path(MINIAUDIO_INCLUDE_DIR miniaudio.h REQUIRED)

qt_add_executable(r_audio_player
    src/main.cpp
    src/lowend/LowEndLexer.c
    src/lowend/LowEndLexer.h
    src/lowend/LowEndValue.c
    src/lowend/LowEndValue.h
    src/app/AppSettings.cpp
    src/app/AppSettings.h
    src/app/ReleaseNotes.cpp
    src/app/ReleaseNotes.h
    src/app/Skin.cpp
    src/app/Skin.h
    src/audio/DspProcessor.cpp
    src/audio/DspProcessor.h
    src/audio/PlaybackEngine.cpp
    src/audio/PlaybackEngine.h
    src/media/ArtworkReader.cpp
    src/media/ArtworkReader.h
    src/media/AudioDecoder.cpp
    src/media/AudioDecoder.h
    src/media/LibraryScanner.cpp
    src/media/LibraryScanner.h
    src/media/MediaTypes.h
    src/ui/ClickSlider.h
    src/ui/DspPanel.cpp
    src/ui/DspPanel.h
    src/ui/MainWindow.cpp
    src/ui/MainWindow.h
    src/ui/SettingsDialog.cpp
    src/ui/SettingsDialog.h
    resources/resources.qrc
)

if(WIN32)
    configure_file(resources/app.rc.in ${CMAKE_BINARY_DIR}/app.rc @ONLY)
    target_sources(r_audio_player PRIVATE ${CMAKE_BINARY_DIR}/app.rc)
    set_target_properties(r_audio_player PROPERTIES WIN32_EXECUTABLE TRUE OUTPUT_NAME "${APP_NAME}")
    target_compile_definitions(r_audio_player PRIVATE UNICODE _UNICODE NOMINMAX)
else()
    set_target_properties(r_audio_player PROPERTIES OUTPUT_NAME "${APP_ID}")
endif()

target_include_directories(r_audio_player PRIVATE
    src
    ${MINIAUDIO_INCLUDE_DIR}
)

target_compile_definitions(r_audio_player PRIVATE
    QT_NO_KEYWORDS
    APP_ID="${APP_ID}"
    APP_NAME="${APP_NAME}"
    APP_VERSION="${PROJECT_VERSION}"
)

target_link_libraries(r_audio_player PRIVATE
    Qt6::Widgets
    Qt6::Network
    Qt6::Concurrent
    ${TAGLIB_TARGET}
    ZLIB::ZLIB
    FFmpeg::avformat
    FFmpeg::avcodec
    FFmpeg::avutil
    FFmpeg::swresample
)

if(UNIX AND NOT APPLE)
    target_link_libraries(r_audio_player PRIVATE dl pthread m)
endif()

configure_file(resources/r_audio_player.desktop.in ${CMAKE_BINARY_DIR}/${APP_ID}.desktop @ONLY)

add_custom_command(TARGET r_audio_player POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E copy_directory
    ${CMAKE_CURRENT_SOURCE_DIR}/skins
    $<TARGET_FILE_DIR:r_audio_player>/skins
    COMMAND ${CMAKE_COMMAND} -E copy_if_different
    ${CMAKE_BINARY_DIR}/version.txt
    $<TARGET_FILE_DIR:r_audio_player>/version.txt
)

install(TARGETS r_audio_player RUNTIME DESTINATION bin)
install(DIRECTORY skins DESTINATION share/${APP_ID})
install(FILES ${CMAKE_BINARY_DIR}/${APP_ID}.desktop DESTINATION share/applications)
install(FILES resources/icons/app.png DESTINATION share/icons/hicolor/256x256/apps RENAME ${APP_ID}.png)
install(FILES ${CMAKE_BINARY_DIR}/version.txt DESTINATION bin)

if(WIN32)
    option(R_AUDIO_PLAYER_DEPLOY_AFTER_BUILD "Deploy runtime files after build" ON)
    set(_qt_tool_hints)
    set(_runtime_search_dirs "$<TARGET_FILE_DIR:r_audio_player>")
    if(DEFINED Qt6_DIR)
        get_filename_component(_qt_prefix "${Qt6_DIR}/../../.." ABSOLUTE)
        list(APPEND _qt_tool_hints "${_qt_prefix}/bin" "${_qt_prefix}/tools/Qt6/bin")
        list(APPEND _runtime_search_dirs "${_qt_prefix}/bin")
    endif()
    if(DEFINED CMAKE_PREFIX_PATH)
        foreach(_prefix IN LISTS CMAKE_PREFIX_PATH)
            list(APPEND _qt_tool_hints "${_prefix}/bin" "${_prefix}/tools/Qt6/bin")
            list(APPEND _runtime_search_dirs "${_prefix}/bin")
        endforeach()
    endif()
    if(DEFINED VCPKG_INSTALLED_DIR AND DEFINED VCPKG_TARGET_TRIPLET)
        list(APPEND _qt_tool_hints "${VCPKG_INSTALLED_DIR}/${VCPKG_TARGET_TRIPLET}/tools/Qt6/bin" "${VCPKG_INSTALLED_DIR}/${VCPKG_TARGET_TRIPLET}/bin")
        list(APPEND _runtime_search_dirs "${VCPKG_INSTALLED_DIR}/${VCPKG_TARGET_TRIPLET}/bin")
    endif()
    find_program(WINDEPLOYQT_EXECUTABLE NAMES windeployqt.exe windeployqt HINTS ${_qt_tool_hints})
    set(_runtime_search_dirs_arg "${_runtime_search_dirs}")
    string(REPLACE ";" "@@@" _runtime_search_dirs_arg "${_runtime_search_dirs_arg}")
    if(R_AUDIO_PLAYER_DEPLOY_AFTER_BUILD)
        if(WINDEPLOYQT_EXECUTABLE)
            add_custom_command(TARGET r_audio_player POST_BUILD
                COMMAND "${WINDEPLOYQT_EXECUTABLE}" --release --compiler-runtime --no-translations --dir "$<TARGET_FILE_DIR:r_audio_player>" "$<TARGET_FILE:r_audio_player>"
                COMMAND ${CMAKE_COMMAND} "-DTARGET_FILE=$<TARGET_FILE:r_audio_player>" "-DTARGET_DIR=$<TARGET_FILE_DIR:r_audio_player>" "-DSEARCH_DIRS=${_runtime_search_dirs_arg}" -P "${CMAKE_CURRENT_SOURCE_DIR}/cmake/DeployWindowsRuntime.cmake"
                COMMAND ${CMAKE_COMMAND} "-DTARGET_DIR=$<TARGET_FILE_DIR:r_audio_player>" -P "${CMAKE_CURRENT_SOURCE_DIR}/cmake/TrimWindowsRuntime.cmake"
            )
        else()
            add_custom_command(TARGET r_audio_player POST_BUILD
                COMMAND ${CMAKE_COMMAND} "-DTARGET_FILE=$<TARGET_FILE:r_audio_player>" "-DTARGET_DIR=$<TARGET_FILE_DIR:r_audio_player>" "-DSEARCH_DIRS=${_runtime_search_dirs_arg}" -P "${CMAKE_CURRENT_SOURCE_DIR}/cmake/DeployWindowsRuntime.cmake"
                COMMAND ${CMAKE_COMMAND} "-DTARGET_DIR=$<TARGET_FILE_DIR:r_audio_player>" -P "${CMAKE_CURRENT_SOURCE_DIR}/cmake/TrimWindowsRuntime.cmake"
            )
        endif()
    endif()
endif()
