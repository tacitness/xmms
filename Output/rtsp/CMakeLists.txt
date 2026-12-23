# Output/rtsp/CMakeLists.txt

xmms_plugin(
    TARGET    RTSP
    TYPE      output
    SOURCES
        rtsp.c
        configure.c
    LINK_LIBS
        Threads::Threads
)

target_compile_definitions(RTSP PRIVATE XMMS_FFMPEG_EXECUTABLE="${XMMS_FFMPEG_EXECUTABLE}")
