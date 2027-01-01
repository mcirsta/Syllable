# Shared desktop runtime. Native comparisons and benchmarks are manual targets.
# Use the same profile compiler and libc as the desktop.
function(add_playback)
    set(out ${CMAKE_CURRENT_BINARY_DIR}/playback)
    set(tools ${CMAKE_CURRENT_SOURCE_DIR}/../../../tools)
    set(src ${CMAKE_CURRENT_FUNCTION_LIST_DIR}/playback.cpp)
    set(pool ${CMAKE_CURRENT_FUNCTION_LIST_DIR}/pool.cpp)
    set(video ${CMAKE_CURRENT_FUNCTION_LIST_DIR}/video.cpp)
    set(headers ${CMAKE_CURRENT_SOURCE_DIR}/../include)
    set(prefix ${SYLLABLE_GCC_PREFIX}/bin/i386-linux-musl-)
    set(cc ${prefix}g++ ${SYLLABLE_OPT} -std=gnu++17 -Wall -idirafter ${headers} -isystem ${SYLLABLE_KERNEL_HEADERS})
    set(ffmpeg ${SYLLABLE_LIBS_SOURCE}/ffmpeg-9.1)
    include(ProcessorCount)
    ProcessorCount(jobs)
    if(NOT jobs OR jobs GREATER 12)
        set(jobs 12)
    endif()

    add_custom_command(OUTPUT ${out}/video.o
        COMMAND ${CMAKE_COMMAND} -E make_directory ${out}
        COMMAND ${cc} -fvisibility-inlines-hidden -fPIC -c ${video} -o ${out}/video.o
        DEPENDS ${video} ${headers}/media/video.h ${SYLLABLE_GCC} ${SYLLABLE_KERNEL_HEADERS}/syllable/sysinfo.h VERBATIM)

    foreach(mode shared native)
        set(pic_patch)
        if(mode STREQUAL shared)
            set(pic_patch ${tools}/ffmpeg-i386-pic.patch ${tools}/ffmpeg-codecs-pic.patch)
        endif()
        set(build ${out}/${mode})
        set(sdk ${build}/sdk)
        set(libs ${sdk}/lib/libavformat.a ${sdk}/lib/libavcodec.a ${sdk}/lib/libswresample.a ${sdk}/lib/libavutil.a)
        add_custom_command(OUTPUT ${libs}
            COMMAND sh ${tools}/build-playback-codecs.sh ${ffmpeg} ${build} ${prefix}
                ${SYLLABLE_KERNEL_HEADERS} "${SYLLABLE_OPT_TEXT}" ${jobs} ${mode}
            DEPENDS ${ffmpeg}/RELEASE ${tools}/build-playback-codecs.sh ${tools}/ffmpeg-cpu.patch ${pic_patch}
                ${SYLLABLE_GCC} ${MUSL_PREFIX}/lib/libc.so ${SYLLABLE_KERNEL_HEADERS}/syllable/sysinfo.h
            VERBATIM)
        add_custom_command(OUTPUT ${build}/engine.o
            COMMAND ${cc} -fvisibility-inlines-hidden -isystem ${sdk}/include -fPIC -c ${src} -o ${build}/engine.o
            DEPENDS ${libs} ${src} ${headers}/media/playback.h ${headers}/media/video.h VERBATIM)
        set(audio ${CMAKE_CURRENT_FUNCTION_LIST_DIR}/audio.cpp)
        add_custom_command(OUTPUT ${build}/audio.o
            COMMAND ${cc} -fvisibility-inlines-hidden -isystem ${sdk}/include -fPIC -c ${audio} -o ${build}/audio.o
            DEPENDS ${libs} ${audio} ${headers}/media/audio.h ${headers}/media/playback.h
                VERBATIM)
        if(mode STREQUAL shared)
            set(trace_libs ${libs})
            set(trace_sdk ${sdk})
            set(product ${out}/libplayback.so.1)
            add_custom_command(OUTPUT ${product} BYPRODUCTS ${product}.full
                COMMAND ${cc} -shared -fPIC -isystem ${sdk}/include ${pool}
                    -Wl,--wrap=av_buffer_pool_init -Wl,-soname,libplayback.so.1,-z,text,--no-undefined
                    -Wl,--exclude-libs,ALL,--gc-sections -o ${product}.full ${build}/engine.o ${build}/audio.o ${out}/video.o ${libs} ${audio_lib}
                COMMAND sh ${tools}/check-playback-elf.sh ${prefix} ${product}.full
                COMMAND ${SYLLABLE_STRIP} -o ${product} ${product}.full
                DEPENDS ${pool} ${build}/engine.o ${build}/audio.o ${out}/video.o ${libs} ${audio_lib} ${tools}/check-playback-elf.sh VERBATIM)
            add_custom_target(playback DEPENDS ${product})
            set(client ${out}/playcheck)
            set(format_test ${out}/formats)
            set(link -pie -fPIE ${product} ${audio_lib})
        else()
            # FFmpeg's i386 NASM objects contain absolute references.
            # Resolve them at static link time and reject text relocations.
            set(product ${out}/libplayback-native.a)
            add_custom_command(OUTPUT ${product}
                COMMAND ${prefix}ar rcs ${product} ${build}/engine.o ${build}/audio.o ${out}/video.o
                DEPENDS ${build}/engine.o ${build}/audio.o ${out}/video.o VERBATIM)
            add_custom_target(playback_native DEPENDS ${product})
            set(client ${out}/playfast)
            set(format_test ${out}/formatfast)
            set(link -DPLAYBACK_NATIVE -isystem ${sdk}/include ${SYLLABLE_NO_PIE} -Wl,-z,text,--gc-sections ${product} ${libs} ${audio_lib})
        endif()
        add_custom_command(OUTPUT ${client}
            COMMAND ${cc} ${tests}/playback.cpp ${link} -o ${client}
            COMMAND ${SYLLABLE_STRIP} ${client}
            DEPENDS ${tests}/playback.cpp ${headers}/media/playback.h ${headers}/media/video.h ${product} ${libs} VERBATIM)
        add_custom_command(OUTPUT ${format_test}
            COMMAND ${cc} ${tests}/formats.cpp ${link} -o ${format_test}
            COMMAND ${SYLLABLE_STRIP} ${format_test}
            DEPENDS ${tests}/formats.cpp ${headers}/media/playback.h ${headers}/media/video.h ${product} ${libs} VERBATIM)
    endforeach()
    add_custom_target(format_checks DEPENDS ${out}/formats ${out}/formatfast)
    add_custom_target(playback_checks DEPENDS ${out}/playcheck ${out}/playfast)

    set(view ${out}/libvideoview.so.1)
    set(engine ${out}/libplayback.so.1 ${audio_lib})
    set(gui ${cc} -I${SYLLABLE_LIBS}/include)
    set(gui_libs -L${SYLLABLE_LIBS}/lib -lsyllable -Wl,--as-needed -lpng -ljpeg -lz)
    set(api ${headers}/media/audio.h ${headers}/media/video.h ${headers}/media/playback.h ${headers}/media/videoview.h ${headers}/media/videocontrols.h)
    set(view_src ${CMAKE_CURRENT_FUNCTION_LIST_DIR}/videoview.cpp ${CMAKE_CURRENT_FUNCTION_LIST_DIR}/videocontrols.cpp)
    add_custom_command(OUTPUT ${view}
        COMMAND ${gui} -shared -fPIC -fvisibility-inlines-hidden -Wl,-soname,libvideoview.so.1,-z,text,--no-undefined
            -o ${view} ${view_src} ${engine} ${gui_libs}
        COMMAND ${SYLLABLE_STRIP} ${view}
        DEPENDS ${view_src} ${api} ${engine} ${SYLLABLE_LIBS}/lib/libsyllable.so.8 VERBATIM)
    add_custom_target(videoview DEPENDS ${view})
    # No timing probes or sample buffers in the installed view library.
    add_custom_target(pacing_checks
        COMMAND ${gui} -pie -fPIE -DVIDEO_TIMINGS ${tests}/pacecheck.cpp
            ${CMAKE_CURRENT_FUNCTION_LIST_DIR}/videoview.cpp ${engine} ${gui_libs} -o ${out}/pacecheck
        COMMAND ${SYLLABLE_STRIP} ${out}/pacecheck
        COMMAND ${gui} -pie -fPIE -DVIDEO_TIMINGS -DPLAYBACK_TRACE -I${tests}
            -isystem ${trace_sdk}/include -Wl,--wrap=read,--wrap=av_buffer_pool_init,-z,text,--exclude-libs,ALL,--gc-sections
            ${tests}/pacecheck.cpp ${CMAKE_CURRENT_FUNCTION_LIST_DIR}/videoview.cpp
            ${src} ${pool} ${audio} ${out}/video.o ${trace_libs} ${audio_lib} ${gui_libs} -o ${out}/pacetrace
        COMMAND ${SYLLABLE_STRIP} ${out}/pacetrace
        DEPENDS videoview VERBATIM)
    foreach(name pixels videoref videotest)
        if(name STREQUAL pixels)
            set(source ${tests}/video_check.cpp)
            set(link ${engine})
        elseif(name STREQUAL videoref)
            set(source ${tests}/video_reference.cpp)
            set(link ${engine} ${gui_libs})
        else()
            set(source ${CMAKE_CURRENT_FUNCTION_LIST_DIR}/videotest.cpp)
            set(link ${view} ${engine} ${gui_libs})
        endif()
        add_custom_command(OUTPUT ${out}/${name}
            COMMAND ${gui} -pie -fPIE ${source} ${link} -o ${out}/${name}
            COMMAND ${SYLLABLE_STRIP} ${out}/${name}
            DEPENDS ${source} ${api} ${engine} ${view} VERBATIM)
    endforeach()
    add_custom_command(OUTPUT ${out}/pcm
        COMMAND ${SYLLABLE_GCC} ${SYLLABLE_OPT} -Wall -isystem ${SYLLABLE_KERNEL_HEADERS} -pie -fPIE
            ${tests}/hda_pcm.c -o ${out}/pcm
        COMMAND ${SYLLABLE_STRIP} ${out}/pcm
        DEPENDS ${tests}/hda_pcm.c ${SYLLABLE_KERNEL_HEADERS}/syllable/hda.h ${SYLLABLE_GCC} VERBATIM)
    add_custom_target(av_checks DEPENDS ${out}/pcm ${out}/videotest)
    add_custom_target(video_checks DEPENDS ${out}/pixels ${out}/videoref ${out}/videotest)
endfunction()
add_playback()
