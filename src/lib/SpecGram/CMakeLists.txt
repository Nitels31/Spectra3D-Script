# SpecGram - async Telegram Bot API library (C++17, yyjson, libcurl).
#
# Standalone:   cmake -S src/lib/SpecGram -B build/specgram
# In this repo: built by default (or cmake -DSPS_WITH_TELEGRAM=ON ..):
#   libspecgram.a  - the static library (core + SPS binding + yyjson)
#   specgram_sps_bot.exe - the small host that runs .sps bots with libspecgram.a

cmake_minimum_required(VERSION 3.16)

set(SPECG_RAM_STANDALONE OFF)
if(CMAKE_SOURCE_DIR STREQUAL CMAKE_CURRENT_SOURCE_DIR)
    set(SPECG_RAM_STANDALONE ON)
    project(SpecGram LANGUAGES C CXX)
endif()

option(SPECG_RAM_EXAMPLES "Build SpecGram C++ examples" ${SPECG_RAM_STANDALONE})
option(SPECG_RAM_TESTS "Build SpecGram tests" ${SPECG_RAM_STANDALONE})

if(NOT CMAKE_CXX_STANDARD)
    set(CMAKE_CXX_STANDARD 17)
    set(CMAKE_CXX_STANDARD_REQUIRED ON)
endif()

find_package(CURL REQUIRED)
find_package(Threads REQUIRED)

# --- yyjson: vendored in this repository, FetchContent as a fallback -------
set(SPECG_RAM_YYJSON_DIR "${CMAKE_CURRENT_SOURCE_DIR}/../../../third_party/yyjson/src")
set(SPECG_RAM_HAVE_YYJSON OFF)
if(EXISTS "${SPECG_RAM_YYJSON_DIR}/yyjson.c")
    set(SPECG_RAM_HAVE_YYJSON ON)
endif()

# --- SPS binding: only when built together with the SPS core library -------
set(SPECG_RAM_SPS_INCLUDE "${CMAKE_CURRENT_SOURCE_DIR}/../../../include")
set(SPECG_RAM_HAS_SPS OFF)
if(NOT SPECG_RAM_STANDALONE AND TARGET sps AND EXISTS "${SPECG_RAM_SPS_INCLUDE}/sps/sps.h")
    set(SPECG_RAM_HAS_SPS ON)
endif()

# --- libspecgram.a: the whole library in one archive -----------------------
add_library(specgram STATIC
    json.cpp
    types.cpp
    transport.cpp
    bot.cpp
)
target_include_directories(specgram PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}")
if(SPECG_RAM_HAS_SPS)
    target_sources(specgram PRIVATE specgram_sps.cpp)
    target_include_directories(specgram PUBLIC "${SPECG_RAM_SPS_INCLUDE}")
endif()

if(SPECG_RAM_HAVE_YYJSON)
    target_sources(specgram PRIVATE "${SPECG_RAM_YYJSON_DIR}/yyjson.c")
    target_include_directories(specgram PUBLIC "${SPECG_RAM_YYJSON_DIR}")
else()
    include(FetchContent)
    FetchContent_Declare(yyjson
        GIT_REPOSITORY https://github.com/ibireme/yyjson.git
        GIT_TAG master)
    FetchContent_MakeAvailable(yyjson)
    target_link_libraries(specgram PUBLIC yyjson)
endif()

target_link_libraries(specgram PUBLIC CURL::libcurl Threads::Threads)
if(WIN32)
    target_link_libraries(specgram PUBLIC ws2_32)
endif()
if(SPECG_RAM_HAS_SPS)
    target_link_libraries(specgram PUBLIC sps)
endif()
set_target_properties(specgram PROPERTIES
    OUTPUT_NAME specgram
    ARCHIVE_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/lib"
)

# --- host runner for .sps bots: links libspecgram.a -------------------------
if(SPECG_RAM_HAS_SPS)
    add_executable(specgram_sps_bot examples/sps_bot_main.cpp)
    target_link_libraries(specgram_sps_bot PRIVATE specgram sps)
    set_target_properties(specgram_sps_bot PROPERTIES
        RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/bin"
        OUTPUT_NAME specgram_sps_bot
        SUFFIX .exe
    )
endif()

# --- Windows runtime DLLs: copy curl + compiler runtime beside the exes --
# Otherwise Windows picks other copies from PATH and the exe fails with
# 0xC0000139 (STATUS_ENTRYPOINT_NOT_FOUND).
if(WIN32)
    find_program(SPECG_RAM_CURL_DLL NAMES libcurl-4.dll libcurl-3.dll)
    if(SPECG_RAM_CURL_DLL)
        get_filename_component(SPECG_RAM_DLL_DIR "${SPECG_RAM_CURL_DLL}" DIRECTORY)
        set(SPECG_RAM_DLLS
            libgcc_s_seh-1.dll
            libstdc++-6.dll
            libwinpthread-1.dll
            libcurl-4.dll
            libbrotlidec.dll
            libbrotlicommon.dll
            libidn2-0.dll
            libiconv-2.dll
            libintl-8.dll
            libunistring-5.dll
            libnghttp2-14.dll
            libnghttp3-9.dll
            libngtcp2-16.dll
            libngtcp2_crypto_ossl-0.dll
            libpsl-5.dll
            libssh2-1.dll
            libzstd.dll
            libcrypto-3-x64.dll
            libssl-3-x64.dll
            zlib1.dll
        )
        set(SPECG_RAM_DLL_COMMANDS)
        foreach(_dll IN LISTS SPECG_RAM_DLLS)
            if(EXISTS "${SPECG_RAM_DLL_DIR}/${_dll}")
                list(APPEND SPECG_RAM_DLL_COMMANDS COMMAND ${CMAKE_COMMAND} -E copy_if_different
                    "${SPECG_RAM_DLL_DIR}/${_dll}" "${CMAKE_BINARY_DIR}/bin/${_dll}")
            endif()
        endforeach()
        # CA bundle for TLS: libcurl's MSYS2 default path does not work on Windows
        get_filename_component(SPECG_RAM_PREFIX "${SPECG_RAM_DLL_DIR}" DIRECTORY)
        set(SPECG_RAM_CA_BUNDLE "${SPECG_RAM_PREFIX}/etc/ssl/certs/ca-bundle.crt")
        if(EXISTS "${SPECG_RAM_CA_BUNDLE}")
            list(APPEND SPECG_RAM_DLL_COMMANDS COMMAND ${CMAKE_COMMAND} -E copy_if_different
                "${SPECG_RAM_CA_BUNDLE}" "${CMAKE_BINARY_DIR}/bin/ca-bundle.crt")
        endif()
        add_custom_target(specgram_runtime_dlls ALL
            ${SPECG_RAM_DLL_COMMANDS}
            DEPENDS specgram_sps_bot
            COMMENT "Copying SpecGram runtime DLLs to bin/")
        if(TARGET spsc)
            add_dependencies(specgram_runtime_dlls spsc)
        endif()
    endif()
endif()

if(SPECG_RAM_EXAMPLES)
    add_executable(specgram_echo_bot examples/echo_bot.cpp)
    target_link_libraries(specgram_echo_bot PRIVATE specgram)

    add_executable(specgram_keyboard_bot examples/keyboard_bot.cpp)
    target_link_libraries(specgram_keyboard_bot PRIVATE specgram)
endif()

if(SPECG_RAM_TESTS)
    enable_testing()
    add_executable(specgram_tests tests/test_specgram.cpp)
    target_link_libraries(specgram_tests PRIVATE specgram)
    if(SPECG_RAM_HAS_SPS)
        target_compile_definitions(specgram_tests PRIVATE SPECG_RAM_HAS_SPS=1)
    endif()
    add_test(NAME specgram_tests COMMAND specgram_tests)
endif()
