# Warnings, hardening and linker options for mdv_core and mdv.exe.

if(MSVC)
    # Stack cookies (/GS, MSVC's default) stay on: mdv parses documents
    # from anyone, and a stack overflow should stop the program rather than
    # run an attacker's code. The cost is a compare on return from functions
    # with arrays on the stack.
    target_compile_options(mdv_core PUBLIC /W4 /utf-8 /permissive- /Gy /Gw /Oi)
    target_compile_definitions(mdv_core PUBLIC _CRT_SECURE_NO_WARNINGS WIN32_LEAN_AND_MEAN NOMINMAX)

    # /DEPENDENTLOADFLAG:0x800 (LOAD_LIBRARY_SEARCH_SYSTEM32): the DLLs
    # mdv imports are looked for in System32 only, never next to mdv.exe
    # (a portable copy in Downloads could sit next to a planted DLL).
    target_link_options(mdv PRIVATE /OPT:REF /OPT:ICF /INCREMENTAL:NO /DEPENDENTLOADFLAG:0x800)

    # Windows loads every DLL in mdv.exe's import table (and their imports)
    # before main() runs. These are not needed to put the first page on
    # screen, or only later on: load them when first called instead. The
    # startup log lists the DLLs that are still loaded before main().
    # /IGNORE:4199: no warning for a DLL that this build does not import.
    target_link_options(mdv PRIVATE
        /DELAYLOAD:shell32.dll /DELAYLOAD:ole32.dll /DELAYLOAD:oleaut32.dll
        /DELAYLOAD:setupapi.dll /DELAYLOAD:cfgmgr32.dll /DELAYLOAD:version.dll
        /DELAYLOAD:winmm.dll /DELAYLOAD:winhttp.dll /IGNORE:4199)
    target_link_libraries(mdv PRIVATE delayimp)
else()
    target_compile_options(mdv_core PUBLIC -Wall -Wextra -Wno-unused-parameter)
endif()
