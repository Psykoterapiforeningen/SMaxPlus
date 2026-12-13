# Lua 5.4.9 (vendored)

These files are the unmodified Lua 5.4.9 interpreter and standard-library sources
from the official release tarball:

- Upstream: <https://www.lua.org/ftp/lua-5.4.9.tar.gz>
- SHA-256: `2335b6c582a52654f94612bf10d2f4672805d05329aa6568b1d8cd9e5c6fb8e6`

Only the files needed to build the embedded interpreter are kept; `lua.c`,
`luac.c`, and `onelua.c` are intentionally excluded. The full MIT license notice
is in the repository root at [`THIRD_PARTY_LICENSES.md`](../../THIRD_PARTY_LICENSES.md).

`cmake/BundleLua.cmake` builds these sources into the static `smaxplus_lua`
target. `-DSMAX_LUA_SOURCE_DIR=<path>` can override the source directory for
development, and the build falls back to CMake `FetchContent` if this directory
is removed.
