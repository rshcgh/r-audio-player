if(NOT TARGET_DIR)
    message(FATAL_ERROR "TARGET_DIR wasn't set")
endif()
if(NOT EXISTS "${TARGET_DIR}")
    return()
endif()
set(_keep_regex "^(r audio player\\.exe|r_cd_ripper\\.dll|Qt6.*\\.dll|tag\\.dll|z\\.dll|av.*-[0-9]+\\.dll|swresample-[0-9]+\\.dll|D3Dcompiler_47\\.dll|dxcompiler\\.dll|dxil\\.dll|opengl32sw\\.dll)$")
file(GLOB _dlls "${TARGET_DIR}/*.dll")
foreach(_dll IN LISTS _dlls)
    get_filename_component(_name "${_dll}" NAME)
    if(NOT _name MATCHES "${_keep_regex}")
        file(REMOVE "${_dll}")
    endif()
endforeach()
set(_unused_plugins
    "${TARGET_DIR}/iconengines/qsvgicon.dll"
    "${TARGET_DIR}/imageformats/qsvg.dll"
    "${TARGET_DIR}/generic/qtuiotouchplugin.dll"
)
foreach(_plugin IN LISTS _unused_plugins)
    if(EXISTS "${_plugin}")
        file(REMOVE "${_plugin}")
    endif()
endforeach()
