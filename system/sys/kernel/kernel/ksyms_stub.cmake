# Writes one empty function per KSYMBOL line of ksyms.c (see CMakeLists.txt).
file(STRINGS ${IN} lines REGEX "^[ \t]+KSYMBOL")
set(stubs "")
foreach(line IN LISTS lines)
    string(REGEX REPLACE "^[ \t]+KSYMBOL\\( *([^ )]*) *\\).*$" "void \\1() {}\n" stub "${line}")
    string(APPEND stubs "${stub}")
endforeach()
file(WRITE ${OUT} "${stubs}")
