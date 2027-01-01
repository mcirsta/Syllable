# The PCM client does not depend on FFmpeg or the GUI.
set(audio_dir ${CMAKE_CURRENT_LIST_DIR})
set(audio_out ${CMAKE_CURRENT_BINARY_DIR}/audio)
set(audio_lib ${audio_out}/libaudio.so.1)
set(audio_api ${CMAKE_CURRENT_SOURCE_DIR}/../include/media/audio.h)
set(audio_cc ${SYLLABLE_GCC_PREFIX}/bin/i386-linux-musl-g++ ${SYLLABLE_OPT} -std=gnu++17
    -Wall -fvisibility-inlines-hidden -idirafter ${CMAKE_CURRENT_SOURCE_DIR}/../include -isystem ${SYLLABLE_KERNEL_HEADERS})
set(audio_sources ${audio_dir}/device.cpp ${audio_dir}/client.cpp)
add_custom_command(OUTPUT ${audio_lib}
    COMMAND ${CMAKE_COMMAND} -E make_directory ${audio_out}
    COMMAND ${audio_cc} -shared -fPIC -Wl,-soname,libaudio.so.1,-z,text,--no-undefined
        -o ${audio_lib} ${audio_sources}
    COMMAND ${SYLLABLE_STRIP} ${audio_lib}
    DEPENDS ${audio_sources} ${audio_dir}/protocol.h ${audio_api} ${SYLLABLE_GCC} ${SYLLABLE_KERNEL_HEADERS}/syllable/hda.h VERBATIM)
add_custom_target(audio DEPENDS ${audio_lib})

set(audiod ${audio_out}/audiod)
set(mixer_sources ${audio_dir}/mixer.cpp ${audio_dir}/audiod.cpp)
add_custom_command(OUTPUT ${audiod}
    COMMAND ${audio_cc} -pie -fPIE -Wl,-z,text -o ${audiod} ${mixer_sources} ${audio_lib}
    COMMAND ${SYLLABLE_STRIP} ${audiod}
    DEPENDS ${mixer_sources} ${audio_lib} ${audio_dir}/protocol.h VERBATIM)
add_custom_target(audio_service DEPENDS ${audiod})

# Manual only. The test sink and fixtures never go in the system image.
set(mixcheck ${audio_out}/mixcheck)
add_custom_command(OUTPUT ${mixcheck}
    COMMAND ${audio_cc} -pie -fPIE -Wl,-z,text -o ${mixcheck} ${audio_dir}/mixcheck.cpp
        ${audio_dir}/mixer.cpp ${audio_lib}
    COMMAND ${SYLLABLE_STRIP} ${mixcheck}
    DEPENDS ${audio_dir}/mixcheck.cpp ${audio_dir}/mixer.cpp ${audio_lib} ${audio_dir}/protocol.h VERBATIM)
add_custom_target(mixer_checks DEPENDS ${mixcheck})

# Instrument only the private diagnostic endpoint, even for timed sinks.
add_custom_target(mixer_trace
    COMMAND ${audio_cc} -DMIX_TRACE -pie -fPIE -Wl,-z,text -o ${audio_out}/mixtrace
        ${audio_dir}/mixcheck.cpp ${audio_dir}/mixer.cpp ${audio_lib}
    COMMAND ${SYLLABLE_STRIP} ${audio_out}/mixtrace
    DEPENDS audio VERBATIM)
