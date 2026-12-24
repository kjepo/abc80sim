# Give the web version's files a new address (emu.js?v=...) when they change.
# Browsers keep copies for a while, and would otherwise mix old and new files.
# Usage: cmake -P web-version.cmake, in the directory of the site
set(hashes "")
foreach(name emu.js emu.wasm emu.data)
    file(SHA256 ${name} hash)
    string(APPEND hashes ${hash})
endforeach()
string(SHA256 version "${hashes}")
string(SUBSTRING ${version} 0 12 version)

file(READ index.html page)
string(REPLACE "src=emu.js>" "src=\"emu.js?v=${version}\">" new "${page}")
if (new STREQUAL page)
    message(FATAL_ERROR "index.html doesn't load emu.js as expected")
endif()
file(WRITE index.html "${new}")
