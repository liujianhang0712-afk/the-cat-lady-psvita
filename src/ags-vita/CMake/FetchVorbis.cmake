# Vita port: prefer the archives we already downloaded into downloads/.
set(_ags_local_dl "${CMAKE_SOURCE_DIR}/../downloads")

FetchContent_GetProperties(vorbis_content)
if(NOT vorbis_content_POPULATED)
  if(EXISTS "${_ags_local_dl}/vorbis.tar.xz")
    set(_vorbis_url "${_ags_local_dl}/vorbis.tar.xz")
    message(STATUS "vorbis: using local archive ${_vorbis_url}")
  else()
    set(_vorbis_url "https://github.com/xiph/vorbis/releases/download/v1.3.7/libvorbis-1.3.7.tar.xz")
  endif()
  FetchContent_Populate(vorbis_content
          DOWNLOAD_EXTRACT_TIMESTAMP TRUE
          URL ${_vorbis_url}
          URL_HASH MD5=50902641d358135f06a8392e61c9ac77
  )
  file(COPY Engine/libsrc/vorbis/CMakeLists.txt DESTINATION ${vorbis_content_SOURCE_DIR})
  add_subdirectory(${vorbis_content_SOURCE_DIR} ${vorbis_content_BINARY_DIR} EXCLUDE_FROM_ALL)
endif()
set(VORBIS_LIBRARIES Vorbis::Vorbis)
