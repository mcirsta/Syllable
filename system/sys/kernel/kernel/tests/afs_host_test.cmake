# The afs tools for the build host (fs/afs/host): mkfs.afs makes a volume in
# a file from a directory (TREE), afscp reads it back and adds to it. No
# QEMU: own_disk_test starts the system from such an image, and
# disk_install_test reads with afscp what the kernel's afs wrote.
file(REMOVE_RECURSE ${WORK})
file(MAKE_DIRECTORY ${WORK})

function(run what expect)
    execute_process(COMMAND ${ARGN}
        RESULT_VARIABLE result OUTPUT_VARIABLE output ERROR_VARIABLE error)
    if(expect STREQUAL "fails")
        if(result EQUAL 0)
            message(FATAL_ERROR "${what}: did not fail")
        endif()
    elseif(NOT result EQUAL 0)
        message(FATAL_ERROR "${what}:\n${output}${error}")
    endif()
    set(output "${output}${error}" PARENT_SCOPE)
endfunction()

run("mkfs.afs" works ${MKFS} -s 16M -L Test -d ${TREE} ${WORK}/test.img)
# ls and get mount read-only: the image need not be writable and stays as it is
file(COPY_FILE ${WORK}/test.img ${WORK}/before.img)
file(CHMOD ${WORK}/test.img PERMISSIONS OWNER_READ)
run("afscp ls of an image that cannot be written" works ${AFSCP} ${WORK}/test.img ls /bin)
run("afscp get" works ${AFSCP} ${WORK}/test.img get / ${WORK}/read)
if(output MATCHES "rror|PANIC|WARNING")
    message(FATAL_ERROR "afscp get of an image that cannot be written wrote:\n${output}")
endif()
run("afscp put on an image that cannot be written" fails ${AFSCP} ${WORK}/test.img put ${WORK}/before.img /x)
run("afscp ls and get changed the image" works cmp ${WORK}/before.img ${WORK}/test.img)
file(CHMOD ${WORK}/test.img PERMISSIONS OWNER_READ OWNER_WRITE)
run("What afscp read is not what mkfs.afs was given" works
    diff -r --no-dereference ${TREE} ${WORK}/read)

# a file of more than one block run, a mode and a time
execute_process(COMMAND sh -c "head -c 3000000 /dev/urandom > ${WORK}/big && chmod 640 ${WORK}/big && touch -d @1000000 ${WORK}/big")
run("afscp put" works ${AFSCP} ${WORK}/test.img put ${WORK}/big /etc/big)
run("afscp put of a file that is there" fails ${AFSCP} ${WORK}/test.img put ${WORK}/big /etc/big)
if(NOT output MATCHES "there already")
    message(FATAL_ERROR "afscp put of a file that is there wrote:\n${output}")
endif()
run("afscp ls" works ${AFSCP} ${WORK}/test.img ls /etc/big)
if(NOT output MATCHES "100640 +0 +0 +3000000 /etc/big")
    message(FATAL_ERROR "afscp ls wrote:\n${output}")
endif()
run("afscp get of one file" works ${AFSCP} ${WORK}/test.img get /etc/big ${WORK}/big.read)
run("The file that afscp read is not the one it wrote" works cmp ${WORK}/big ${WORK}/big.read)
run("stat" works stat -c "%a %Y" ${WORK}/big.read)
if(NOT output MATCHES "^640 1000000")
    message(FATAL_ERROR "The file that afscp read has mode and time ${output}")
endif()

# a volume that is too small for the file: an error, not a damaged volume
run("mkfs.afs" works ${MKFS} -s 4M ${WORK}/small.img)
run("afscp put on a full volume" fails ${AFSCP} ${WORK}/small.img put ${WORK}/big /big)
run("afscp ls after a full volume" works ${AFSCP} ${WORK}/small.img ls /)
run("afscp of something that is no volume" fails ${AFSCP} ${WORK}/big ls /)
