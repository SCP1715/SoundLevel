cmake_minimum_required(VERSION 3.20)
project(SoundLevel LANGUAGES C CXX RC)

set(SPEEXDSP_ROOT "${CMAKE_CURRENT_SOURCE_DIR}/third_party/speexdsp")
add_library(speexdsp STATIC
    "${SPEEXDSP_ROOT}/libspeexdsp/preprocess.c"
    "${SPEEXDSP_ROOT}/libspeexdsp/jitter.c"
    "${SPEEXDSP_ROOT}/libspeexdsp/mdf.c"
    "${SPEEXDSP_ROOT}/libspeexdsp/fftwrap.c"
    "${SPEEXDSP_ROOT}/libspeexdsp/filterbank.c"
    "${SPEEXDSP_ROOT}/libspeexdsp/resample.c"
    "${SPEEXDSP_ROOT}/libspeexdsp/buffer.c"
    "${SPEEXDSP_ROOT}/libspeexdsp/scal.c"
    "${SPEEXDSP_ROOT}/libspeexdsp/smallft.c"
)
target_include_directories(speexdsp
    PUBLIC "${SPEEXDSP_ROOT}/include"
    PRIVATE "${SPEEXDSP_ROOT}/libspeexdsp" "${SPEEXDSP_ROOT}/win32"
)
target_compile_definitions(speexdsp PRIVATE HAVE_CONFIG_H _M_X64)

set(SOUNDLEVEL_ICON_PATH "${CMAKE_CURRENT_SOURCE_DIR}/resources/soundlevel.ico")
set(SOUNDLEVEL_MANIFEST_PATH "${CMAKE_CURRENT_SOURCE_DIR}/resources/SoundLevel.manifest")
configure_file(
    "${CMAKE_CURRENT_SOURCE_DIR}/resources/SoundLevel.rc.in"
    "${CMAKE_CURRENT_BINARY_DIR}/SoundLevel.rc"
    @ONLY
)

if(MINGW)
    set(CMAKE_RC_FLAGS "${CMAKE_RC_FLAGS} --target=pe-x86-64")
endif()

add_executable(SoundLevel WIN32
    src/main_v2.cpp
    src/audio_bridge.cpp
    "${CMAKE_CURRENT_BINARY_DIR}/SoundLevel.rc"
)
target_compile_features(SoundLevel PRIVATE cxx_std_17)
target_compile_definitions(SoundLevel PRIVATE
    UNICODE
    _UNICODE
    WINVER=0x0601
    _WIN32_WINNT=0x0601
    NOMINMAX
)
target_link_libraries(SoundLevel PRIVATE speexdsp ole32 uuid comctl32 shell32 advapi32)

if(MINGW)
    target_link_options(SoundLevel PRIVATE
        -municode
        -static
        -static-libgcc
        -static-libstdc++
        -s
    )
endif()
