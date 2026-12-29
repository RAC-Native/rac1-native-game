# cmake -DDIRS=<dir;dir> -DOUT=<header> [-DCOMPAT=<file>] -P sim_id.cmake: RAC1_SIM_ID, a hash of the sources the simulation is made of. Two
# machines play together only with the same one (every frame is computed on each of them), and the online list shows which
# games this build can join. From the files' contents, not from git or the binary: the same on every system, dirty or not.
set(all "")
foreach(dir ${DIRS})
    file(GLOB_RECURSE files RELATIVE ${dir} ${dir}/*.cpp ${dir}/*.h ${dir}/*.inc)
    list(FILTER files EXCLUDE REGEX "^_devtools/")
    list(SORT files)
    foreach(f ${files})
        file(READ ${dir}/${f} text)
        string(REPLACE "\r\n" "\n" text "${text}")  # (a checkout with Windows line ends)
        string(SHA256 h "${text}")
        string(APPEND all "${f} ${h}\n")
    endforeach()
endforeach()
string(SHA256 id "${all}")
string(SUBSTRING ${id} 0 16 id)
# RAC1_SIM_BASE: the simulation id this build asks of the others at the handshake and shows on the online list. Its own,
# unless COMPAT (cmake/sim_compat.txt) has a line "<this id> <a release's id>": this build was proved to compute every frame
# as that release does (docs/multiplayer-versions.md), and plays with its players. Any change to the sources gives a new id,
# so the line no more applies: a build is never taken for compatible without its own proof.
set(base ${id})
if(COMPAT AND EXISTS ${COMPAT})
    file(STRINGS ${COMPAT} lines REGEX "^[0-9a-f]+ [0-9a-f]+")
    foreach(l ${lines})
        string(REGEX MATCH "^([0-9a-f]+) ([0-9a-f]+)" m "${l}")
        if(CMAKE_MATCH_1 STREQUAL id)
            set(base ${CMAKE_MATCH_2})
        endif()
    endforeach()
endif()
set(now "#pragma once\n// made by cmake/sim_id.cmake\n#define RAC1_SIM_ID \"${id}\"\n#define RAC1_SIM_BASE \"${base}\"\n")
set(was "")
if(EXISTS ${OUT})
    file(READ ${OUT} was)
endif()
if(NOT was STREQUAL now)
    file(WRITE ${OUT} "${now}")
endif()
