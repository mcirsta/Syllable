# One desktop boot per CPU model in ordinary Release builds. The existing
# native tests also run with KASAN and the lock order checker.
function(cpu_guest name model)
    if(SYLLABLE_CPU STREQUAL "sse2" AND NOT name STREQUAL "max")
        if(name STREQUAL "pentium3")
            return() # cpu_reject_test also covers this in diagnostic builds
        endif()
        set(test cpu_reject_${name}_test)
        add_test(NAME ${test} COMMAND ${CMAKE_COMMAND}
            -DDISK=${image_dir}/syllable.img -DCPU_MODEL=${model}
            -DLOG=${CMAKE_CURRENT_BINARY_DIR}/${test}.log
            -P ${tests}/cpu_reject_test.cmake)
    else()
        set(test cpu_${name}_test)
        add_test(NAME ${test} COMMAND ${CMAKE_COMMAND}
            -DBUILD=${CMAKE_CURRENT_BINARY_DIR} -DCLIENTS=${CMAKE_CURRENT_BINARY_DIR}
            -DPROFILE=${SYLLABLE_CPU} -DCPU_MODEL=${model}
            -DWORK=${CMAKE_CURRENT_BINARY_DIR}/${test}
            -P ${tests}/cpu_matrix.cmake)
    endif()
    set_tests_properties(${test} PROPERTIES LABELS cpu-release)
endfunction()

cpu_guest(x87 pentium2,mmx=off,fxsr=off)
cpu_guest(pentium2 pentium2)
cpu_guest(pentium3 pentium3)
cpu_guest(no_fxsr qemu32,fxsr=off)
cpu_guest(max max)

# The kernel and its profile parser are common to both images.
if(SYLLABLE_CPU STREQUAL "i686")
    foreach(case IN ITEMS missing malformed)
        set(test cpu_profile_${case}_test)
        add_test(NAME ${test} COMMAND ${CMAKE_COMMAND} -DBUILD=${CMAKE_CURRENT_BINARY_DIR}
            -DWORK=${CMAKE_CURRENT_BINARY_DIR}/${test} -DCASE=${case}
            -P ${tests}/profile_reject.cmake)
        set_tests_properties(${test} PROPERTIES LABELS cpu-release)
    endforeach()
endif()

add_test(NAME cpu_toolchain_test COMMAND sh ${tests}/toolchain_profile.sh
    ${CMAKE_SOURCE_DIR} ${SYLLABLE_TOOLCHAINS} ${SYLLABLE_CPU}
    ${CMAKE_CURRENT_BINARY_DIR}/cpu_toolchain_test)
set_tests_properties(cpu_toolchain_test PROPERTIES LABELS cpu-release)
