# Writes the header of a string catalog (NAME.cd) as catcomp did, for
# the English strings only: each string's number, ID_NAME, and NAME, the
# string of the current language through os::LString. A program that has
# no catalog gets the English default that each GS() call gives.
#   cmake -DCATALOG=.../libsyllable.cd -DHEADER=.../libsyllable.h -P catalog-header.cmake
# A line is "NAME[=NUMBER] string"; the numbers go on by one from the
# last one given. Lines that start with '/' are comments.

file(READ ${CATALOG} text)
string(REPLACE ";" "," text "${text}")
string(REPLACE "\r" "" text "${text}")
string(REPLACE "\n" ";" lines "${text}")
get_filename_component(name ${HEADER} NAME_WE)

set(ids "")
set(strings "")
set(number 0)
foreach(line IN LISTS lines)
    string(STRIP "${line}" line)
    if(line STREQUAL "" OR line MATCHES "^/")
        continue()
    endif()
    if(NOT line MATCHES "^([^ \t=]+)[ \t]*(=[ \t]*([0-9]+))?")
        message(FATAL_ERROR "${CATALOG}: cannot read: ${line}")
    endif()
    set(ident ${CMAKE_MATCH_1})
    if(CMAKE_MATCH_3)
        set(number ${CMAKE_MATCH_3})
    endif()
    string(APPEND ids "#define ID_${ident} ${number}\n")
    string(APPEND strings "#define ${ident} os::LString( ${number} )\n")
    math(EXPR number "${number} + 1")
endforeach()

file(WRITE ${HEADER}.new "#ifndef __F_CAT_${name}_H__
#define __F_CAT_${name}_H__
#include <util/catalog.h>
#ifndef CATALOG_NO_IDS
${ids}#endif
#ifndef CATALOG_NO_LSTRINGS
${strings}#endif
#endif /* __F_CAT_${name}_H__ */
")
# only a changed header is written, so that what includes it is not built again
file(COPY_FILE ${HEADER}.new ${HEADER} ONLY_IF_DIFFERENT)
file(REMOVE ${HEADER}.new)
