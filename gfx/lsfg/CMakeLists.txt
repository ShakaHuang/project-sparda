# LSFG shader extraction: pe-parse (trailofbits, MIT) + our extractor.
# DXBC translator (third_party/dxbc, DXVK standalone) for the regular
# Lossless.dll, whose shaders are only Direct3D bytecode.
set(PEPARSE_DIR ${ROOT}/third_party/lsfg-vk-bionic/thirdparty/pe-parse/pe-parser-library)
add_library(hp_peparse STATIC
  ${PEPARSE_DIR}/src/buffer.cpp
  ${PEPARSE_DIR}/src/parse.cpp
  ${CMAKE_CURRENT_SOURCE_DIR}/unicode_minimal.cpp)
target_include_directories(hp_peparse PUBLIC ${PEPARSE_DIR}/include)
target_compile_features(hp_peparse PUBLIC cxx_std_17)

add_subdirectory(${ROOT}/third_party/dxbc hp_dxbc EXCLUDE_FROM_ALL)

add_library(hp_lsfg_extract STATIC ${CMAKE_CURRENT_SOURCE_DIR}/shader_extract.cpp)
target_include_directories(hp_lsfg_extract PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
target_link_libraries(hp_lsfg_extract PRIVATE hp_dxbc)
target_link_libraries(hp_lsfg_extract PUBLIC hp_peparse log)
