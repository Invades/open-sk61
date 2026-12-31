set_project("open-sk61")
set_version("1.1.0")
set_languages("cxx20")

add_rules("mode.debug", "mode.release")

if is_plat("windows") then
    set_runtimes(is_mode("debug") and "MTd" or "MT")
end

target("sk61_core")
    set_kind("static")
    add_includedirs("tool/src", {public = true})
    add_files("tool/src/cdboot.cpp", "tool/src/stock.cpp", "tool/src/via.cpp")
    if is_plat("windows") then
        add_files("tool/src/hid_win32.cpp", "tool/src/isp_win32.cpp")
        add_syslinks("setupapi", "hid", "winusb", "kernel32", {public = true})
        add_defines("WIN32_LEAN_AND_MEAN", "NOMINMAX", "UNICODE", "_UNICODE", "_CRT_SECURE_NO_WARNINGS", {public = true})
    elseif is_plat("linux") then
        add_files("tool/src/hid_linux.cpp", "tool/src/isp_linux.cpp")
    elseif is_plat("macosx") then
        add_files("tool/src/hid_macos.cpp", "tool/src/isp_macos.cpp")
        add_frameworks("IOKit", "CoreFoundation", {public = true})
    else
        add_files("tool/src/hid_stub.cpp")
    end
    set_warnings("all", "extra")

target("sk61-tool")
    set_kind("binary")
    add_deps("sk61_core")
    add_files("tool/src/main.cpp")
    set_warnings("all", "extra")
