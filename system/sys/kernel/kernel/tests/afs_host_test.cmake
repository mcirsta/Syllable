# The afs tools for the build host (fs/afs/host): mkfs.afs makes a volume in
# a file from a directory (TREE), afscp reads it back and adds to it, and
# fsck.afs checks it. No QEMU: own_disk_test starts the system from such an
# image, disk_install_test reads with afscp what the kernel's afs wrote, and
# power_cut_test checks a volume that was not unmounted.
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

# check NAME RESULT [TEXT]: what fsck.afs says of ${WORK}/NAME
function(check name expected)
    execute_process(COMMAND ${FSCK} ${ARGN} ${WORK}/${name}
        RESULT_VARIABLE result OUTPUT_VARIABLE output ERROR_VARIABLE output)
    if(NOT result EQUAL expected)
        message(FATAL_ERROR "fsck.afs ${ARGN} ${name} ended with ${result}, not ${expected}:\n${output}")
    endif()
    set(output "${output}" PARENT_SCOPE)
endfunction()

# damage NAME COMMAND: a copy of test.img as NAME, with something written to it
function(damage name command)
    file(COPY_FILE ${WORK}/test.img ${WORK}/${name})
    execute_process(COMMAND sh -c "${command}" WORKING_DIRECTORY ${WORK} RESULT_VARIABLE result ERROR_QUIET)
    if(NOT result EQUAL 0)
        message(FATAL_ERROR "Could not damage ${name}")
    endif()
endfunction()

# 16 MB: the damage below is written where this layout has its blocks, and
# the end of the volume must stay free. So the files are those of our image
# without /usr/lib, whose C++ libraries are most of its size and change with
# the compiler and the build type, and without the fonts in /usr/share/fonts.
set(small ${WORK}/small)
execute_process(COMMAND cp -a ${TREE} ${small})
file(REMOVE_RECURSE ${small}/usr/lib ${small}/usr/share/fonts)
execute_process(COMMAND du -sm ${small} OUTPUT_VARIABLE small_mb)
string(REGEX MATCH "^[0-9]+" small_mb "${small_mb}")
if(small_mb GREATER 12)
    message(FATAL_ERROR "The files for the 16 MB volume are ${small_mb} MB: with its 2 MB journal, more than 12 MB leaves its end used")
endif()
run("mkfs.afs" works ${MKFS} -s 16M -L Test -d ${small} ${WORK}/test.img)
check(test.img 0)

# A volume of 16384 blocks of 1024 bytes: the bitmap is blocks 34 and 35, the
# journal 36 to 2083, the root directory's inode block 2084, that of the
# index directory 2085.
#
# What the bitmap and the count of used blocks have wrong is repaired, and
# the volume is then what it was.
foreach(case "the bitmap has a used block free:35076:\\357:in use and the bitmap has it free"
             "the bitmap has a free block taken:36863:\\200:not in use and the bitmap has them taken"
             "the count of used blocks is wrong:1082:\\001:The superblock counts")
    string(REPLACE ":" ";" case "${case}")
    list(GET case 0 what)
    list(GET case 1 at)
    list(GET case 2 byte)
    list(GET case 3 text)
    damage(bad.img "printf '${byte}' | dd of=bad.img bs=1 seek=${at} conv=notrunc")
    check(bad.img 4)
    if(NOT output MATCHES "${text}")
        message(FATAL_ERROR "fsck.afs, ${what}:\n${output}")
    endif()
    check(bad.img 1 -r)
    check(bad.img 0)
    run("fsck.afs -r, ${what}: the volume is not what it was" works cmp ${WORK}/test.img ${WORK}/bad.img)
endforeach()

# Anything else is found and left alone: the root directory is no inode, and
# the index directory's inode is a copy of the root's.
foreach(case "there is no inode there:printf '\\000' | dd of=bad.img bs=1 seek=2134016 conv=notrunc"
             "in use already:dd if=test.img of=bad.img bs=1024 skip=2084 seek=2085 count=1 conv=notrunc")
    string(REPLACE ":" ";" case "${case}")
    list(GET case 0 text)
    list(GET case 1 command)
    damage(bad.img "${command}")
    file(COPY_FILE ${WORK}/bad.img ${WORK}/bad.before)
    check(bad.img 4)
    if(NOT output MATCHES "${text}")
        message(FATAL_ERROR "fsck.afs did not say \"${text}\":\n${output}")
    endif()
    check(bad.img 4 -r)
    run("fsck.afs -r changed a volume it cannot repair" works cmp ${WORK}/bad.before ${WORK}/bad.img)
endforeach()

# A file has its name in its inode too. No file of the tree is without it,
# and one that differs from the name in the directory is found.
check(test.img 0)
if(output MATCHES "name in the inode")
    message(FATAL_ERROR "mkfs.afs left files without their name in the inode:\n${output}")
endif()
# (the last place it is found: the journal has the inode as well)
damage(bad.img "printf X | dd of=bad.img bs=1 conv=notrunc seek=$(( $(LC_ALL=C grep -boaP '\\x04\\x00nmotd' test.img | awk -F'[^0-9]' '{n=$1} END{print n}') + 3 ))")
check(bad.img 4)
if(NOT output MATCHES "is named 'motd' in directory [0-9]+ and says it is named 'Xotd'")
    message(FATAL_ERROR "fsck.afs of a wrong name in an inode:\n${output}")
endif()
# A file without its name in the inode, as an older volume has them, gets
# it from fsck.afs -r. Made here by turning the name into an attribute.
damage(bad.img "printf '\\0\\0\\0\\0' | dd of=bad.img bs=1 conv=notrunc seek=$(( $(LC_ALL=C grep -boaP '\\x04\\x00nmotd' test.img | awk -F'[^0-9]' '{n=$1} END{print n}') - 6 ))")
check(bad.img 0)
if(NOT output MATCHES "\n1 of them do not have their name in the inode")
    message(FATAL_ERROR "fsck.afs of a file without its name in the inode:\n${output}")
endif()
check(bad.img 1 -r)
if(NOT output MATCHES "\n1 files were given their name in the inode")
    message(FATAL_ERROR "fsck.afs -r of a file without its name in the inode:\n${output}")
endif()
check(bad.img 0)
if(output MATCHES "name in the inode")
    message(FATAL_ERROR "fsck.afs after -r gave a file its name:\n${output}")
endif()

# a tree of some 2000 files, which fills the journal more than once
# The volume is sized from the tree, the files of our image, which grows.
execute_process(COMMAND du -sm ${TREE} OUTPUT_VARIABLE tree_mb)
string(REGEX MATCH "^[0-9]+" tree_mb "${tree_mb}")
math(EXPR many_mb "${tree_mb} * 30 * 3 / 2 + 64")
file(MAKE_DIRECTORY ${WORK}/many)
foreach(copy RANGE 1 30)
    execute_process(COMMAND cp -a ${TREE} ${WORK}/many/copy${copy})
endforeach()
run("mkfs.afs with many files" works ${MKFS} -s ${many_mb}M -d ${WORK}/many ${WORK}/many.img)
check(many.img 0)
run("afscp get of many files" works ${AFSCP} ${WORK}/many.img get / ${WORK}/many.read)
run("What afscp read of many files is not what mkfs.afs was given" works
    diff -r --no-dereference ${WORK}/many ${WORK}/many.read)

# a volume in a partition, and something that is no volume
execute_process(COMMAND sh -c "head -c 4096 /dev/zero | cat - test.img > part.img" WORKING_DIRECTORY ${WORK})
check(part.img 0 -o 4096)
check(part.img 8)

# ls and get mount read-only: the image need not be writable and stays as it
# is. The comparison is what shows it when the test runs as root, which the
# file's mode does not stop.
file(COPY_FILE ${WORK}/test.img ${WORK}/before.img)
file(CHMOD ${WORK}/test.img PERMISSIONS OWNER_READ)
run("afscp ls of an image that cannot be written" works ${AFSCP} ${WORK}/test.img ls /bin)
run("afscp get" works ${AFSCP} ${WORK}/test.img get / ${WORK}/read)
if(output MATCHES "rror|PANIC|WARNING")
    message(FATAL_ERROR "afscp get of an image that cannot be written wrote:\n${output}")
endif()
run("afscp ls and get changed the image" works cmp ${WORK}/before.img ${WORK}/test.img)
file(CHMOD ${WORK}/test.img PERMISSIONS OWNER_READ OWNER_WRITE)
run("What afscp read is not what mkfs.afs was given" works
    diff -r --no-dereference ${small} ${WORK}/read)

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

# The attributes of files and directories go in and come out with them, as
# the host's user.NAME, when the file system of the build tree keeps such:
# one that fits in the inode and one that does not.
file(MAKE_DIRECTORY ${WORK}/attrs/dir)
file(WRITE ${WORK}/attrs/dir/file "text\n")
execute_process(COMMAND python3 -I -c "import os,sys; os.setxattr(sys.argv[1]+'/dir/file','user.author',b'Marius'); os.setxattr(sys.argv[1]+'/dir/file','user.big',b'x'*3000); os.setxattr(sys.argv[1]+'/dir','user.of_dir',b'1')" ${WORK}/attrs
    RESULT_VARIABLE result ERROR_QUIET)
if(NOT result EQUAL 0)
    message("afs_host_test: no extended attributes in ${WORK}, the copying of attributes is not tested")
else()
    run("mkfs.afs of files with attributes" works ${MKFS} -s 16M -d ${WORK}/attrs ${WORK}/attrs.img)
    check(attrs.img 0)
    run("afscp get of files with attributes" works ${AFSCP} ${WORK}/attrs.img get / ${WORK}/attrs.read)
    run("The attributes that afscp read are not those mkfs.afs was given" works python3 -I -c "import os,sys; r=sys.argv[1]; assert sorted(os.listxattr(r+'/dir/file'))==['user.author','user.big'], os.listxattr(r+'/dir/file'); assert os.getxattr(r+'/dir/file','user.author')==b'Marius'; assert os.getxattr(r+'/dir/file','user.big')==b'x'*3000; assert os.getxattr(r+'/dir','user.of_dir')==b'1'" ${WORK}/attrs.read)
endif()
