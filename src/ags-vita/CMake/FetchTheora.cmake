# Vita port: prefer the archives we already downloaded into downloads/.
set(_ags_local_dl "${CMAKE_SOURCE_DIR}/../downloads")

FetchContent_GetProperties(theora_content)
if(NOT theora_content_POPULATED)
  if(EXISTS "${_ags_local_dl}/theora.tar.gz")
    set(_theora_url "${_ags_local_dl}/theora.tar.gz")
    message(STATUS "theora: using local archive ${_theora_url}")
  else()
    set(_theora_url "https://github.com/xiph/theora/archive/7180717276af1ebc7da15c83162d6c5d6203aabf.tar.gz")
  endif()
  FetchContent_Populate(theora_content
          DOWNLOAD_EXTRACT_TIMESTAMP TRUE
          URL ${_theora_url}
          URL_HASH MD5=5f1c0b5efdec0f9621bc59ba89e6652b
  )
  file(COPY Engine/libsrc/theora/CMakeLists.txt DESTINATION ${theora_content_SOURCE_DIR})
  add_subdirectory(${theora_content_SOURCE_DIR} ${theora_content_BINARY_DIR} EXCLUDE_FROM_ALL)
endif()
set(THEORA_LIBRARIES Theora::TheoraDecoder)
