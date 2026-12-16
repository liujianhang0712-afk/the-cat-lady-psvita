# Vita port: prefer the archives we already downloaded and hash-verified into
# downloads/. Falls back to the upstream URL from the original FetchOgg.cmake
# when the local copy is absent, so the build still works on a clean checkout.
set(_ags_local_dl "${CMAKE_SOURCE_DIR}/../downloads")

FetchContent_GetProperties(ogg_content)
if(NOT ogg_content_POPULATED)
  if(EXISTS "${_ags_local_dl}/ogg.tar.xz")
    set(_ogg_url "${_ags_local_dl}/ogg.tar.xz")
    message(STATUS "ogg: using local archive ${_ogg_url}")
  else()
    set(_ogg_url "https://github.com/xiph/ogg/releases/download/v1.3.5/libogg-1.3.5.tar.xz")
  endif()
  FetchContent_Populate(ogg_content
          DOWNLOAD_EXTRACT_TIMESTAMP TRUE
          URL ${_ogg_url}
          URL_HASH MD5=3178c98341559657a15b185bf5d700a5
  )
  file(COPY Engine/libsrc/ogg/CMakeLists.txt DESTINATION ${ogg_content_SOURCE_DIR})
  add_subdirectory(${ogg_content_SOURCE_DIR} ${ogg_content_BINARY_DIR} EXCLUDE_FROM_ALL)
endif()
set(OGG_LIBRARIES Ogg::Ogg)
