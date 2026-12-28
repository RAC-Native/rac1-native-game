# Run after the build on Windows (cmake -P), when the program uses DLLs that are not Windows' own (FFmpeg's, from
# MSYS2): copies them beside the program, so that it starts on its own (a double click, without MSYS2's PATH), then
# checks that every DLL the program needs is beside it or Windows' own, and fails otherwise (a program without its
# DLLs closes at its start with 0xC0000135 and writes no log; #251).
# -DEXE=<the program> -DSEARCH_DIR=<where the DLLs are: the compiler's bin folder; empty: only the check>
# -DOBJDUMP=<objdump>
set(CMAKE_GET_RUNTIME_DEPENDENCIES_PLATFORM windows+pe)
set(CMAKE_GET_RUNTIME_DEPENDENCIES_TOOL objdump)
set(CMAKE_GET_RUNTIME_DEPENDENCIES_COMMAND "${OBJDUMP}")
get_filename_component(exe_dir "${EXE}" DIRECTORY)
get_filename_component(exe_name "${EXE}" NAME)
set(search "${exe_dir}")
if(SEARCH_DIR)
    list(APPEND search "${SEARCH_DIR}")
endif()

# The DLLs already beside the program (an earlier build's) made the compiler's own again first: the search below takes the
# program's folder first, and would keep one cut short, or an older FFmpeg's after an update of the tools.
if(SEARCH_DIR)
    file(GLOB beside RELATIVE "${exe_dir}" "${exe_dir}/*.dll")
    foreach(name IN LISTS beside)
        if(EXISTS "${SEARCH_DIR}/${name}")
            file(COPY_FILE "${SEARCH_DIR}/${name}" "${exe_dir}/${name}" ONLY_IF_DIFFERENT)
        endif()
    endforeach()
endif()

file(GET_RUNTIME_DEPENDENCIES
    EXECUTABLES "${EXE}"
    DIRECTORIES ${search}
    RESOLVED_DEPENDENCIES_VAR dlls
    UNRESOLVED_DEPENDENCIES_VAR unresolved
    CONFLICTING_DEPENDENCIES_PREFIX conflict  # (a DLL already beside the program and the compiler's: not an error)
    PRE_EXCLUDE_REGEXES "^api-ms-.*" "^ext-ms-.*"
    POST_EXCLUDE_REGEXES ".*[/\\\\][Ww][Ii][Nn][Dd][Oo][Ww][Ss][/\\\\].*")  # (Windows' own: System32 and the like)
if(SEARCH_DIR)
    foreach(dll IN LISTS dlls)
        get_filename_component(dir "${dll}" DIRECTORY)
        if(NOT dir STREQUAL exe_dir)  # (one already beside the program: nothing to copy)
            file(COPY "${dll}" DESTINATION "${exe_dir}")
        endif()
    endforeach()
    # (a DLL found both beside the program, from an earlier build, and in the compiler's folder: the compiler's is taken)
    foreach(name IN LISTS conflict_FILENAMES)
        if(EXISTS "${SEARCH_DIR}/${name}")
            file(COPY "${SEARCH_DIR}/${name}" DESTINATION "${exe_dir}")
        endif()
    endforeach()
endif()

# The check: each DLL found outside Windows must now be beside the program; one found nowhere must be Windows' own
# (System32 holds it: d3d12.dll, vulkan-1.dll from the graphics driver and the like).
set(missing "")
foreach(dll IN LISTS dlls conflict_FILENAMES)
    get_filename_component(name "${dll}" NAME)
    if(NOT EXISTS "${exe_dir}/${name}")
        list(APPEND missing "${name}")
    endif()
endforeach()
set(system_dir "$ENV{SystemRoot}/System32")
foreach(name IN LISTS unresolved)
    if(NOT EXISTS "${system_dir}/${name}")
        list(APPEND missing "${name}")
    endif()
endforeach()
list(REMOVE_DUPLICATES missing)
if(missing)
    list(JOIN missing ", " missing_text)
    message(FATAL_ERROR "${exe_name} needs DLLs that are not beside it: ${missing_text}. Without them it closes at its "
        "start (0xC0000135). If a file could not be copied, an antivirus may hold it: run the setup again.")
endif()
list(LENGTH dlls count)
message(STATUS "${exe_name}: the DLLs it needs are beside it (${count} not Windows' own)")
