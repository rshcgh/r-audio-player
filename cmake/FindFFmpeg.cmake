include(FindPackageHandleStandardArgs)

set(_ffmpeg_components ${FFmpeg_FIND_COMPONENTS})
if(NOT _ffmpeg_components)
    set(_ffmpeg_components avformat avcodec avutil swresample)
endif()

foreach(_component IN LISTS _ffmpeg_components)
    string(TOUPPER ${_component} _upper)
    find_path(FFMPEG_${_upper}_INCLUDE_DIR lib${_component}/${_component}.h)
    find_library(FFMPEG_${_upper}_LIBRARY NAMES ${_component} lib${_component})
    list(APPEND _ffmpeg_required FFMPEG_${_upper}_INCLUDE_DIR FFMPEG_${_upper}_LIBRARY)
endforeach()

find_package_handle_standard_args(FFmpeg REQUIRED_VARS ${_ffmpeg_required})

if(FFmpeg_FOUND)
    foreach(_component IN LISTS _ffmpeg_components)
        string(TOUPPER ${_component} _upper)
        if(NOT TARGET FFmpeg::${_component})
            add_library(FFmpeg::${_component} UNKNOWN IMPORTED)
            set_target_properties(FFmpeg::${_component} PROPERTIES
                IMPORTED_LOCATION "${FFMPEG_${_upper}_LIBRARY}"
                INTERFACE_INCLUDE_DIRECTORIES "${FFMPEG_${_upper}_INCLUDE_DIR}"
            )
        endif()
    endforeach()
endif()
