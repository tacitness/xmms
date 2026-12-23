# Output/CMakeLists.txt

include(CheckIncludeFile)

if(XMMS_ENABLE_ALSA)
    add_subdirectory(alsa)
endif()

if(XMMS_ENABLE_PULSE)
    add_subdirectory(pulse)
endif()

if(XMMS_ENABLE_OSS)
    add_subdirectory(OSS)
endif()

if(XMMS_ENABLE_ESD)
    add_subdirectory(esd)
endif()

add_subdirectory(disk_writer)

if(XMMS_ENABLE_RTSP)
    find_program(XMMS_FFMPEG_EXECUTABLE NAMES ffmpeg)
    if(XMMS_FFMPEG_EXECUTABLE)
        execute_process(
            COMMAND "${XMMS_FFMPEG_EXECUTABLE}" -hide_banner -h encoder=aac
            RESULT_VARIABLE XMMS_FFMPEG_ENCODER_STATUS
            OUTPUT_QUIET
            ERROR_QUIET
        )
        execute_process(
            COMMAND "${XMMS_FFMPEG_EXECUTABLE}" -hide_banner -h muxer=rtsp
            RESULT_VARIABLE XMMS_FFMPEG_MUXER_STATUS
            OUTPUT_QUIET
            ERROR_QUIET
        )
        if(XMMS_FFMPEG_ENCODER_STATUS EQUAL 0 AND XMMS_FFMPEG_MUXER_STATUS EQUAL 0)
            add_subdirectory(rtsp)
        else()
            message(WARNING "ffmpeg lacks AAC encoding or RTSP output — disabling RTSP output plugin")
        endif()
    else()
        message(WARNING "ffmpeg was not found — disabling RTSP output plugin")
    endif()
endif()
