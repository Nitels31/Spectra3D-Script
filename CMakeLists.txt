cmake_minimum_required(VERSION 3.15)
project(Spectra3D_Script LANGUAGES C CXX)

set(SPS_VERSION_MAJOR 2)
set(SPS_VERSION_MINOR 0)
set(SPS_VERSION_PATCH 0)

set(CMAKE_C_STANDARD 11)
set(CMAKE_CXX_STANDARD 17)

if(NOT CMAKE_BUILD_TYPE)
    set(CMAKE_BUILD_TYPE Release CACHE STRING "Build type" FORCE)
endif()


set(SPS_CORE_SRCS
    src/mem.c
    src/object.c
    src/dict.c
    src/methods.c
    src/spl.c
    src/spslib.c
    src/lexer.c
    src/parser.c
    src/compiler.c
    src/vm.c
    src/program.c
    src/builtins.c
    src/regex.c
    src/term.c
    src/lib/pyparser/pyparser.c
)

set(SPS_API_SRCS
    src/api/api_value.c
    src/api/api_context.c
    src/api/api_function.c
    src/api/api_class.c
    src/api/api_compiler.c
    src/api/api_version.c
)

set(SPS_ALL_SRCS ${SPS_CORE_SRCS} ${SPS_API_SRCS})

set(SPS_COMMON_FLAGS
    -Wall -Wextra
    -Wno-unused-parameter
    -Wno-clobbered
)
if(MSVC)
    add_compile_options(/W4 /WX- /D_CRT_SECURE_NO_WARNINGS)
else()
    add_compile_options(${SPS_COMMON_FLAGS})
    if(CMAKE_BUILD_TYPE STREQUAL "Release")
        add_compile_options(-O3 -march=native -fno-plt)
    elseif(CMAKE_BUILD_TYPE STREQUAL "Debug")
        add_compile_options(-O0 -g3 -DDEBUG)
    endif()
endif()

add_library(sps STATIC ${SPS_ALL_SRCS})
target_include_directories(sps PUBLIC
    $<BUILD_INTERFACE:${CMAKE_SOURCE_DIR}/include>
    $<BUILD_INTERFACE:${CMAKE_SOURCE_DIR}/src>
)
target_compile_options(sps PRIVATE ${SPS_COMMON_FLAGS})
if(WIN32 AND NOT MSVC)
    target_link_libraries(sps PRIVATE opengl32 gdi32 user32 kernel32 winmm)
endif()

set_target_properties(sps PROPERTIES
    OUTPUT_NAME sps
    PREFIX lib
    LIBRARY_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/lib
    ARCHIVE_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/lib
)

add_executable(spsc src/main.c)
target_link_libraries(spsc PRIVATE sps)
target_include_directories(spsc PRIVATE
    ${CMAKE_SOURCE_DIR}/include
    ${CMAKE_SOURCE_DIR}/src
)
set_target_properties(spsc PROPERTIES
    RUNTIME_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/bin
    OUTPUT_NAME spsc
    SUFFIX .exe
)

add_executable(spsvm src/vm_main.c)
target_link_libraries(spsvm PRIVATE sps)
target_include_directories(spsvm PRIVATE
    ${CMAKE_SOURCE_DIR}/include
    ${CMAKE_SOURCE_DIR}/src
)
set_target_properties(spsvm PROPERTIES
    RUNTIME_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/bin
    OUTPUT_NAME spsvm
    SUFFIX .exe
)

add_executable(spl_compat_test tests/spl_compat_test.cpp)
target_link_libraries(spl_compat_test PRIVATE sps)
target_include_directories(spl_compat_test PRIVATE
    ${CMAKE_SOURCE_DIR}/include
    ${CMAKE_SOURCE_DIR}/src
)
set_target_properties(spl_compat_test PROPERTIES
    RUNTIME_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/bin
    OUTPUT_NAME spl_compat_test
    SUFFIX .exe
)

add_executable(host_example examples/host/host_example.cpp)
target_link_libraries(host_example PRIVATE sps)
target_include_directories(host_example PRIVATE
    ${CMAKE_SOURCE_DIR}/include
    ${CMAKE_SOURCE_DIR}/src
)
set_target_properties(host_example PROPERTIES
    RUNTIME_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/bin
    OUTPUT_NAME host_example
    SUFFIX .exe
)

add_custom_target(all_binaries ALL
    DEPENDS sps spsc spsvm spl_compat_test host_example
)

# SpecGram: async Telegram Bot API library (src/lib/SpecGram) + SPS binding.
# Builds libspecgram.a and the specgram_sps_bot host. Needs libcurl.
# Can be disabled with -DSPS_WITH_TELEGRAM=OFF.
option(SPS_WITH_TELEGRAM "Build libspecgram.a and the .sps bot host" ON)
set(SPS_TELEGRAM_SDK_COMMANDS)
set(SPS_TELEGRAM_SDK_DEPENDS)
if(SPS_WITH_TELEGRAM)
    add_subdirectory(src/lib/SpecGram)
    # Let spsc.exe run .sps bots directly: import specgram works there too.
    if(TARGET specgram AND TARGET spsc)
        target_link_libraries(spsc PRIVATE specgram)
        target_compile_definitions(spsc PRIVATE SPS_WITH_TELEGRAM=1)
        set_target_properties(spsc PROPERTIES LINKER_LANGUAGE CXX)
    endif()
    if(TARGET specgram_sps_bot)
        list(APPEND SPS_TELEGRAM_SDK_COMMANDS
            COMMAND ${CMAKE_COMMAND} -E copy $<TARGET_FILE:specgram> ${CMAKE_BINARY_DIR}/out/sdk/lib/libspecgram.a)
        list(APPEND SPS_TELEGRAM_SDK_DEPENDS specgram specgram_sps_bot)
        if(TARGET specgram_runtime_dlls)
            list(APPEND SPS_TELEGRAM_SDK_COMMANDS
                COMMAND ${CMAKE_COMMAND} -E copy_directory ${CMAKE_BINARY_DIR}/bin ${CMAKE_BINARY_DIR}/out/sdk/bin)
            list(APPEND SPS_TELEGRAM_SDK_DEPENDS specgram_runtime_dlls)
        endif()
    endif()
endif()

set(SPS_SDK_DIR ${CMAKE_BINARY_DIR}/out/sdk)
add_custom_target(sdk ALL
    COMMAND ${CMAKE_COMMAND} -E make_directory ${SPS_SDK_DIR}/include/sps
    COMMAND ${CMAKE_COMMAND} -E make_directory ${SPS_SDK_DIR}/include/spl
    COMMAND ${CMAKE_COMMAND} -E make_directory ${SPS_SDK_DIR}/lib
    COMMAND ${CMAKE_COMMAND} -E make_directory ${SPS_SDK_DIR}/bin
    COMMAND ${CMAKE_COMMAND} -E make_directory ${SPS_SDK_DIR}/example
    COMMAND ${CMAKE_COMMAND} -E copy_directory ${CMAKE_SOURCE_DIR}/include/sps ${SPS_SDK_DIR}/include/sps
    COMMAND ${CMAKE_COMMAND} -E copy ${CMAKE_SOURCE_DIR}/include/spl/spl.hpp ${SPS_SDK_DIR}/include/spl/spl.hpp
    COMMAND ${CMAKE_COMMAND} -E copy $<TARGET_FILE:sps> ${SPS_SDK_DIR}/lib/libsps.a
    COMMAND ${CMAKE_COMMAND} -E copy $<TARGET_FILE:spsc> ${SPS_SDK_DIR}/bin/spsc.exe
    COMMAND ${CMAKE_COMMAND} -E copy $<TARGET_FILE:spsvm> ${SPS_SDK_DIR}/bin/spsvm.exe
    COMMAND ${CMAKE_COMMAND} -E copy ${CMAKE_SOURCE_DIR}/examples/host/host_example.cpp ${SPS_SDK_DIR}/example/host_example.cpp
    COMMAND ${CMAKE_COMMAND} -E copy ${CMAKE_SOURCE_DIR}/examples/host/game.sps ${SPS_SDK_DIR}/example/game.sps
    COMMAND ${CMAKE_COMMAND} -E copy ${CMAKE_SOURCE_DIR}/docs/engine-api.md ${SPS_SDK_DIR}/engine-api.md
    COMMAND ${CMAKE_COMMAND} -E copy ${CMAKE_SOURCE_DIR}/docs/sdk-readme.md ${SPS_SDK_DIR}/README.md
    COMMAND ${CMAKE_COMMAND} -E copy ${CMAKE_SOURCE_DIR}/assets ${SPS_SDK_DIR}/assets
    ${SPS_TELEGRAM_SDK_COMMANDS}
    DEPENDS sps spsc spsvm host_example ${SPS_TELEGRAM_SDK_DEPENDS}
    WORKING_DIRECTORY ${CMAKE_SOURCE_DIR}
    COMMENT "Staging SDK into out/sdk/"
)
