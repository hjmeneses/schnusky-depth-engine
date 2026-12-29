# ONNX Runtime (MIT), CPU only. The plugin builds against the vendored C API headers in deps/ and loads the
# library at run time, so here it is only downloaded (pinned by SHA-256) and installed next to the plugin:
#   Windows  schnusky-onnxruntime.dll
#   Linux    <libdir>/obs-modules/plugins/schnusky-depth-engine/libschnusky-onnxruntime.so
#   macOS    schnusky-depth-engine.plugin/Contents/Frameworks/libschnusky-onnxruntime.dylib (arm64 only)
# The private name keeps it apart from the onnxruntime other plugins bring. ONNXRUNTIME_LIBRARY overrides the
# download with a local copy.

include_guard(GLOBAL)

set(ORT_VERSION 1.24.4)
set(ORT_BASE_URL "https://github.com/microsoft/onnxruntime/releases/download/v${ORT_VERSION}")

if(OS_WINDOWS)
  set(_ort_pkg "onnxruntime-win-x64-${ORT_VERSION}")
  set(_ort_ext zip)
  set(_ort_hash d2319fddfb6ea4db99ccc4b60c85c517bcd855721f5daa6a06d40d7cb2ee2357)
  set(_ort_lib "lib/onnxruntime.dll")
  set(_ort_name schnusky-onnxruntime.dll)
elseif(OS_MACOS)
  set(_ort_pkg "onnxruntime-osx-arm64-${ORT_VERSION}")
  set(_ort_ext tgz)
  set(_ort_hash 93787795f47e1eee369182e43ed51b9e5da0878ab0346aecf4258979b8bba989)
  set(_ort_lib "lib/libonnxruntime.${ORT_VERSION}.dylib")
  set(_ort_name libschnusky-onnxruntime.dylib)
elseif(OS_LINUX)
  set(_ort_pkg "onnxruntime-linux-x64-${ORT_VERSION}")
  set(_ort_ext tgz)
  set(_ort_hash 3a211fbea252c1e66290658f1b735b772056149f28321e71c308942cdb54b747)
  set(_ort_lib "lib/libonnxruntime.so.${ORT_VERSION}")
  set(_ort_name libschnusky-onnxruntime.so)
endif()

set(ONNXRUNTIME_LIBRARY "" CACHE FILEPATH "Local ONNX Runtime library to bundle instead of downloading it")

set(_ort_notices "")
if(NOT ONNXRUNTIME_LIBRARY AND _ort_pkg)
  set(_ort_root "${CMAKE_SOURCE_DIR}/.deps/${_ort_pkg}")
  if(NOT EXISTS "${_ort_root}/${_ort_lib}")
    set(_ort_archive "${CMAKE_SOURCE_DIR}/.deps/${_ort_pkg}.${_ort_ext}")
    message(STATUS "Downloading ${_ort_pkg}.${_ort_ext}")
    file(
      DOWNLOAD "${ORT_BASE_URL}/${_ort_pkg}.${_ort_ext}" "${_ort_archive}"
      EXPECTED_HASH SHA256=${_ort_hash}
      STATUS _ort_status
    )
    list(GET _ort_status 0 _ort_code)
    if(NOT _ort_code EQUAL 0)
      message(FATAL_ERROR "Could not download ONNX Runtime: ${_ort_status}")
    endif()
    file(ARCHIVE_EXTRACT INPUT "${_ort_archive}" DESTINATION "${CMAKE_SOURCE_DIR}/.deps")
    file(REMOVE "${_ort_archive}")
  endif()
  set(ONNXRUNTIME_LIBRARY "${_ort_root}/${_ort_lib}")
  set(_ort_notices "${_ort_root}/ThirdPartyNotices.txt")
endif()

function(target_bundle_onnxruntime target)
  if(NOT ONNXRUNTIME_LIBRARY)
    message(WARNING "No ONNX Runtime for this platform: the depth model will not run")
    return()
  endif()
  set(_license "${CMAKE_SOURCE_DIR}/deps/onnxruntime/LICENSE")
  if(OS_WINDOWS)
    install(FILES "${ONNXRUNTIME_LIBRARY}" DESTINATION "${target}" RENAME ${_ort_name} COMPONENT Runtime)
    install(FILES "${_license}" DESTINATION "${target}/data" RENAME onnxruntime-LICENSE.txt COMPONENT Runtime)
    if(_ort_notices)
      install(
        FILES "${_ort_notices}"
        DESTINATION "${target}/data"
        RENAME onnxruntime-ThirdPartyNotices.txt
        COMPONENT Runtime
      )
    endif()
    add_custom_command(
      TARGET ${target}
      POST_BUILD
      COMMAND "${CMAKE_COMMAND}" -E make_directory "${CMAKE_CURRENT_BINARY_DIR}/rundir/$<CONFIG>"
      COMMAND
        "${CMAKE_COMMAND}" -E copy_if_different "${ONNXRUNTIME_LIBRARY}"
        "${CMAKE_CURRENT_BINARY_DIR}/rundir/$<CONFIG>/${_ort_name}"
      VERBATIM
    )
  elseif(OS_LINUX)
    install(
      FILES "${ONNXRUNTIME_LIBRARY}"
      DESTINATION "${CMAKE_INSTALL_LIBDIR}/obs-modules/plugins/${target}"
      RENAME ${_ort_name}
      PERMISSIONS OWNER_READ OWNER_WRITE GROUP_READ WORLD_READ
    )
    install(
      FILES "${_license}"
      DESTINATION "${CMAKE_INSTALL_DATAROOTDIR}/obs/obs-modules/plugins/${target}"
      RENAME onnxruntime-LICENSE.txt
    )
    if(_ort_notices)
      install(
        FILES "${_ort_notices}"
        DESTINATION "${CMAKE_INSTALL_DATAROOTDIR}/obs/obs-modules/plugins/${target}"
        RENAME onnxruntime-ThirdPartyNotices.txt
      )
    endif()
  elseif(OS_MACOS)
    # Copied into the bundle before Xcode signs it; the license goes with the other resources
    add_custom_command(
      TARGET ${target}
      POST_BUILD
      COMMAND "${CMAKE_COMMAND}" -E make_directory "$<TARGET_BUNDLE_CONTENT_DIR:${target}>/Frameworks"
      COMMAND
        "${CMAKE_COMMAND}" -E copy_if_different "${ONNXRUNTIME_LIBRARY}"
        "$<TARGET_BUNDLE_CONTENT_DIR:${target}>/Frameworks/${_ort_name}"
      VERBATIM
    )
    target_add_resource(${target} "${_license}")
    if(_ort_notices)
      target_add_resource(${target} "${_ort_notices}")
    endif()
  endif()
endfunction()
