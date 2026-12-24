cmake_minimum_required(VERSION 3.15)
project(abc80sim)
set(CMAKE_EXPORT_COMPILE_COMMANDS 1)
    set(CMAKE_POSITION_INDEPENDENT_CODE ON)

if (NOT EMSCRIPTEN)
    find_package(SDL2 REQUIRED)
    find_package(SDL2_image REQUIRED)

    find_program(CCACHE_PROGRAM ccache)
    if(CCACHE_PROGRAM)
        set_property(GLOBAL PROPERTY RULE_LAUNCH_COMPILE "${CCACHE_PROGRAM}")
    endif()

    set(SDL_IMAGE_LIB "SDL2_image::SDL2_image")
else()
    set(SDL_IMAGE_LIB "")
    if (NOT CMAKE_BUILD_TYPE)
        set(CMAKE_BUILD_TYPE Release) # far too slow unoptimized
    endif()
endif()

set(CMAKE_CXX_STANDARD 23)
set(CMAKE_CXX_STANDARD_REQUIRED On)
set(CMAKE_CXX_EXTENSIONS Off)
set(CMAKE_C_STANDARD 23)
set(CMAKE_C_STANDARD_REQUIRED ON)
set(CMAKE_C_EXTENSIONS Off)

if (MSVC)
    # warning level 4
    add_compile_options(/W4)
else()
    # additional warnings
    add_compile_options(-W -Wall -Wextra -Wpedantic)
    add_compile_definitions(_GNU_SOURCE=1)
endif()

add_compile_definitions(
    _THREAD_SAFE
    HAVE_CONFIG_H)

list(APPEND FLAGS
    # -Werror=unknown-warning-option
    # -Werror=implicit
    # -Werror=missing-braces
    # -Werror=return-type
    # -Werror=trigraphs
    # -Werror=pointer-arith
    # -Werror=strict-prototypes
    # -Werror=missing-prototypes
    # -Werror=missing-declarations
    # -Werror=comment
    # -Werror=vla
    -fwrapv
    -fno-common
    -fvisibility=hidden)

set(SOURCES
    src/abcfile.c
    src/abcfont.c
    src/abcio.c
    src/abcmem.c
    src/cas.c
    src/casdecode.c
    src/castape.c
    src/clock.c
    src/console.c
    src/disk.c
    src/filelist.c
    src/fileop.c
    src/hostfile.c
    src/nstime.c
    src/print.c
    src/rtc.c
    src/screenshot.c
    src/sdlscrn.cpp
    src/simprint.c
    src/sn76477.c
    src/sound.c
    src/tapedeck.c
    src/trace.c
    src/wavfile.c
    src/z80.c
    src/z80dis.c
    src/z80irq.c
    src/roms/abc802rom.c
    src/roms/abc80_devs.c
    src/roms/abc80bas40n.c
    src/roms/abc80bas40o.c
    src/roms/abc80bas80n.c
    src/roms/abc80bas80o.c)

add_library(emu_lib STATIC ${SOURCES})
target_link_libraries(emu_lib PUBLIC ${SDL2_LIBRARIES} ${SDL2_IMAGE_LIBRARIES} ${SDL_IMAGE_LIB} m)
target_include_directories(emu_lib PRIVATE ${SDL2_INCLUDE_DIR} ${SDL2_IMAGE_INCLUDE_DIRS})
target_compile_options(emu_lib PRIVATE ${FLAGS})

add_executable(emu src/abc80.cpp)
target_link_libraries(emu PUBLIC emu_lib ${SDL2_LIBRARIES} ${SDL2_IMAGE_LIBRARIES} ${SDL_IMAGE_LIB})
target_include_directories(emu PRIVATE ${SDL2_INCLUDE_DIR} ${SDL2_IMAGE_INCLUDE_DIRS})
target_compile_options(emu PRIVATE ${FLAGS})

if (DEFINED EMSCRIPTEN)
	set(CMAKE_EXECUTABLE_SUFFIX ".html")
    set(EM_COMPILE_FLAGS "--use-port=sdl2 --use-port=sdl2_image:formats=png -pthread")
    set(EM_LINK_FLAGS "${EM_COMPILE_FLAGS} -sPTHREAD_POOL_SIZE=2 -sINVOKE_RUN=0 -sEXPORTED_RUNTIME_METHODS=callMain,ccall,FS")

    set_target_properties(emu PROPERTIES COMPILE_FLAGS "${EM_COMPILE_FLAGS}")
    set_target_properties(emu PROPERTIES LINK_FLAGS "${EM_LINK_FLAGS} --preload-file ${CMAKE_SOURCE_DIR}/abcdir/@abcdir/ --shell-file ${CMAKE_SOURCE_DIR}/emscripten_template.html")
    set_target_properties(emu PROPERTIES LINK_DEPENDS "${CMAKE_SOURCE_DIR}/emscripten_template.html")
    set_target_properties(emu_lib PROPERTIES COMPILE_FLAGS "${EM_COMPILE_FLAGS}")

    # Everything the web server needs, ready to publish as it is
    add_custom_command(TARGET emu POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E make_directory site
        COMMAND ${CMAKE_COMMAND} -E copy emu.html site/index.html
        COMMAND ${CMAKE_COMMAND} -E copy emu.js emu.wasm emu.data
                ${CMAKE_SOURCE_DIR}/isolation-worker.js site
        COMMAND ${CMAKE_COMMAND} -E chdir site
                ${CMAKE_COMMAND} -P ${CMAKE_SOURCE_DIR}/web-version.cmake)
else()

    add_custom_target(copy_examples
        COMMAND ${CMAKE_COMMAND} -E copy_directory_if_different
            "${CMAKE_CURRENT_SOURCE_DIR}/abcdir/"
            "$<TARGET_FILE_DIR:emu_lib>/abcdir"
        COMMENT "Copying examples"
    )
    add_dependencies(emu copy_examples)

    # Cassette audio (WAV) -> ABC80 files
    add_executable(wav2cas tools/wav2cas.c src/casdecode.c src/castape.c src/wavfile.c)
    target_include_directories(wav2cas PRIVATE src)
    target_compile_options(wav2cas PRIVATE ${FLAGS})
    target_link_libraries(wav2cas PRIVATE m)

    # Sound chip (port 6) sequences -> WAV, for comparing with real hardware
    add_executable(sn76477wav tools/sn76477wav.c src/sn76477.c)
    target_compile_options(sn76477wav PRIVATE ${FLAGS})
    target_link_libraries(sn76477wav PRIVATE m)
endif()

