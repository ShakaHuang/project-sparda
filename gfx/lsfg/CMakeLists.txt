# LSFG shader extraction: pe-parse (trailofbits, MIT) + our extractor.
# No DXBC translator: only the DLL's precompiled SPIR-V sets are used.
set(PEPARSE_DIR ${ROOT}/third_party/lsfg-vk-bionic/thirdparty/pe-parse/pe-parser-library)
add_library(hp_peparse STATIC
  ${PEPARSE_DIR}/src/buffer.cpp
  ${PEPARSE_DIR}/src/parse.cpp
  ${CMAKE_CURRENT_SOURCE_DIR}/unicode_minimal.cpp)
target_include_directories(hp_peparse PUBLIC ${PEPARSE_DIR}/include)
target_compile_features(hp_peparse PUBLIC cxx_std_17)

add_library(hp_lsfg_extract STATIC ${CMAKE_CURRENT_SOURCE_DIR}/shader_extract.cpp)
target_include_directories(hp_lsfg_extract PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
target_link_libraries(hp_lsfg_extract PUBLIC hp_peparse log)
