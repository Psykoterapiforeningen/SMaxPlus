# Bundle the Lua 5.4 interpreter sources as a static library so Lua cells work
# out of the box on Linux and Windows without an external Lua installation.
#
# The pinned sources are vendored under third_party/lua-5.4.9 so configuration
# needs no network access. Offline builds can still point SMAX_LUA_SOURCE_DIR at
# another extracted Lua source tree (either the tarball root or its src/
# directory). If the vendored tree is removed, the build falls back to
# FetchContent from lua.org.

include(FetchContent)

set(SMAX_LUA_SOURCE_DIR "" CACHE PATH
    "Optional local path to Lua 5.4 source directory (root or src/) for offline builds")

if(SMAX_LUA_SOURCE_DIR)
    if(EXISTS "${SMAX_LUA_SOURCE_DIR}/lua.h")
        set(SMAX_LUA_SRC_DIR "${SMAX_LUA_SOURCE_DIR}")
    elseif(EXISTS "${SMAX_LUA_SOURCE_DIR}/src/lua.h")
        set(SMAX_LUA_SRC_DIR "${SMAX_LUA_SOURCE_DIR}/src")
    else()
        message(FATAL_ERROR
            "SMAX_LUA_SOURCE_DIR does not contain lua.h or src/lua.h: ${SMAX_LUA_SOURCE_DIR}")
    endif()
elseif(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/third_party/lua-5.4.9/src/lua.h")
    set(SMAX_LUA_SRC_DIR "${CMAKE_CURRENT_SOURCE_DIR}/third_party/lua-5.4.9/src")
else()
    FetchContent_Declare(lua54
        URL https://www.lua.org/ftp/lua-5.4.9.tar.gz
        URL_HASH SHA256=2335b6c582a52654f94612bf10d2f4672805d05329aa6568b1d8cd9e5c6fb8e6
        DOWNLOAD_EXTRACT_TIMESTAMP TRUE
    )
    FetchContent_MakeAvailable(lua54)
    set(SMAX_LUA_SRC_DIR "${lua54_SOURCE_DIR}/src")
endif()

set(SMAX_LUA_SOURCES
    # Core
    lapi.c
    lcode.c
    lctype.c
    ldebug.c
    ldo.c
    ldump.c
    lfunc.c
    lgc.c
    llex.c
    lmem.c
    lobject.c
    lopcodes.c
    lparser.c
    lstate.c
    lstring.c
    ltable.c
    ltm.c
    lundump.c
    lvm.c
    lzio.c
    # Standard libraries
    lauxlib.c
    lbaselib.c
    lcorolib.c
    ldblib.c
    liolib.c
    lmathlib.c
    loadlib.c
    loslib.c
    lstrlib.c
    ltablib.c
    lutf8lib.c
    linit.c
)
list(TRANSFORM SMAX_LUA_SOURCES PREPEND "${SMAX_LUA_SRC_DIR}/")

add_library(smaxplus_lua STATIC ${SMAX_LUA_SOURCES})

set_target_properties(smaxplus_lua PROPERTIES
    C_STANDARD 99
    C_STANDARD_REQUIRED ON
    POSITION_INDEPENDENT_CODE ON
)

target_include_directories(smaxplus_lua PUBLIC "${SMAX_LUA_SRC_DIR}")

if(UNIX)
    # LUA_USE_POSIX enables POSIX system interfaces without pulling in the
    # readline dependency that LUA_USE_LINUX would require.
    target_compile_definitions(smaxplus_lua PRIVATE LUA_USE_POSIX)
    target_link_libraries(smaxplus_lua PUBLIC m)
endif()

# Keep third-party C sources quiet in SMaxPlus build logs.
if(MSVC)
    target_compile_options(smaxplus_lua PRIVATE /w)
else()
    target_compile_options(smaxplus_lua PRIVATE -w)
endif()
