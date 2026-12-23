/*  XMMS - FFmpeg-backed RTSP output plugin
 *  Copyright (C) 2026  XMMS Resurrection Project
 *
 *  This program is free software; you can redistribute it and/or modify
 *  it under the terms of the GNU General Public License as published by
 *  the Free Software Foundation; either version 2 of the License, or
 *  (at your option) any later version.
 */
#define _POSIX_C_SOURCE 200809L

#include "rtsp.h"

#include <errno.h>
#include <fcntl.h>
#include <signal.h>
#include <string.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

#include <libxmms/configfile.h>
#include <poll.h>
#include <pthread.h>
#include <xmms/i18n.h>

#ifndef XMMS_FFMPEG_EXECUTABLE
#    define XMMS_FFMPEG_EXECUTABLE "ffmpeg"
#endif

#define RTSP_QUEUE_DEFAULT_MS 1500
#define RTSP_QUEUE_MAX_MS 8000
#define RTSP_WRITE_TIMEOUT_MS 3000
#define RTSP_DEFAULT_HOST "127.0.0.1"
#define RTSP_DEFAULT_PATH "xmms-audio"

typedef struct {
    guint8 *data;
    gsize length;
} AudioChunk;

typedef struct {
    GMutex mutex;
    GCond cond;
    GQueue queue;
    GThread *thread;
    GPid child;
    gint child_stdin;
    gint rate;
    gint channels;
    gint bytes_per_second;
    gint queue_limit;
    gint queued_bytes;
    gint output_offset_ms;
    guint64 accepted_bytes;
    guint64 sent_bytes;
    gboolean paused;
    gboolean closing;
    gboolean failed;
} RtspState;

RtspConfig rtsp_config = {NULL, NULL, 8554, RTSP_QUEUE_DEFAULT_MS};
static RtspState state;

static void free_chunk(AudioChunk *chunk)
{
    if (chunk) {
        g_free(chunk->data);
        g_free(chunk);
    }
}

static void clear_queue_locked(void)
{
    while (!g_queue_is_empty(&state.queue))
        free_chunk(g_queue_pop_head(&state.queue));
    state.queued_bytes = 0;
}

static const gchar *format_name(AFormat format)
{
    switch (format) {
    case FMT_U8:
        return "u8";
    case FMT_S8:
        return "s8";
    case FMT_U16_LE:
        return "u16le";
    case FMT_U16_BE:
        return "u16be";
    case FMT_U16_NE:
#if G_BYTE_ORDER == G_LITTLE_ENDIAN
        return "u16le";
#else
        return "u16be";
#endif
    case FMT_S16_LE:
        return "s16le";
    case FMT_S16_BE:
        return "s16be";
    case FMT_S16_NE:
#if G_BYTE_ORDER == G_LITTLE_ENDIAN
        return "s16le";
#else
        return "s16be";
#endif
    default:
        return NULL;
    }
}

static gboolean write_all(gint fd, const guint8 *data, gsize length)
{
    gsize offset = 0;
    gint64 deadline = g_get_monotonic_time() + (RTSP_WRITE_TIMEOUT_MS * 1000);

    while (offset < length) {
        struct pollfd pfd = {fd, POLLOUT, 0};
        gint64 remaining = deadline - g_get_monotonic_time();
        gint timeout = (gint)MAX(0, remaining / 1000);
        gint ready;

        if (timeout == 0)
            return FALSE;
        ready = poll(&pfd, 1, MIN(timeout, 250));
        if (ready < 0 && errno == EINTR)
            continue;
        if (ready < 0 || (ready > 0 && (pfd.revents & (POLLERR | POLLHUP | POLLNVAL))))
            return FALSE;
        if (ready == 0)
            continue;

        ssize_t written = write(fd, data + offset, length - offset);
        if (written < 0 && (errno == EINTR || errno == EAGAIN || errno == EWOULDBLOCK))
            continue;
        if (written <= 0)
            return FALSE;
        offset += (gsize)written;
    }

    return TRUE;
}

static gpointer stream_worker(gpointer unused)
{
    sigset_t blocked;
    sigemptyset(&blocked);
    sigaddset(&blocked, SIGPIPE);
    pthread_sigmask(SIG_BLOCK, &blocked, NULL);

    for (;;) {
        AudioChunk *chunk;
        gboolean should_close;

        g_mutex_lock(&state.mutex);
        while (!state.closing && (state.paused || g_queue_is_empty(&state.queue)))
            g_cond_wait(&state.cond, &state.mutex);
        if (state.paused && state.closing)
            state.paused = FALSE;
        chunk = g_queue_pop_head(&state.queue);
        if (chunk)
            state.queued_bytes -= (gint)chunk->length;
        should_close = state.closing && chunk == NULL;
        g_mutex_unlock(&state.mutex);

        if (should_close)
            break;
        if (!chunk)
            continue;

        if (!write_all(state.child_stdin, chunk->data, chunk->length)) {
            g_mutex_lock(&state.mutex);
            state.failed = TRUE;
            state.closing = TRUE;
            clear_queue_locked();
            g_cond_broadcast(&state.cond);
            g_mutex_unlock(&state.mutex);
            g_warning("RTSP stream writer stopped after FFmpeg closed or stalled");
            free_chunk(chunk);
            break;
        }

        g_mutex_lock(&state.mutex);
        state.sent_bytes += chunk->length;
        g_mutex_unlock(&state.mutex);
        free_chunk(chunk);
    }

    if (state.child_stdin >= 0) {
        close(state.child_stdin);
        state.child_stdin = -1;
    }
    return NULL;
}

void rtsp_init(void)
{
    ConfigFile *cfg = xmms_cfg_open_default_file();
    if (cfg) {
        xmms_cfg_read_string(cfg, "RTSP", "host", &rtsp_config.host);
        xmms_cfg_read_string(cfg, "RTSP", "path", &rtsp_config.path);
        xmms_cfg_read_int(cfg, "RTSP", "port", &rtsp_config.port);
        xmms_cfg_read_int(cfg, "RTSP", "buffer_ms", &rtsp_config.buffer_ms);
        xmms_cfg_free(cfg);
    }
    if (!rtsp_config.host)
        rtsp_config.host = g_strdup(RTSP_DEFAULT_HOST);
    if (!rtsp_config.path)
        rtsp_config.path = g_strdup(RTSP_DEFAULT_PATH);
    rtsp_config.port = CLAMP(rtsp_config.port, 1, 65535);
    rtsp_config.buffer_ms = CLAMP(rtsp_config.buffer_ms, 250, RTSP_QUEUE_MAX_MS);
    g_mutex_init(&state.mutex);
    g_cond_init(&state.cond);
    g_queue_init(&state.queue);
    state.child_stdin = -1;
}

void rtsp_save_config(void)
{
    ConfigFile *cfg = xmms_cfg_open_default_file();
    if (!cfg)
        return;
    xmms_cfg_write_string(cfg, "RTSP", "host", rtsp_config.host);
    xmms_cfg_write_string(cfg, "RTSP", "path", rtsp_config.path);
    xmms_cfg_write_int(cfg, "RTSP", "port", rtsp_config.port);
    xmms_cfg_write_int(cfg, "RTSP", "buffer_ms", rtsp_config.buffer_ms);
    xmms_cfg_write_default_file(cfg);
    xmms_cfg_free(cfg);
}

static gboolean valid_target(void)
{
    const gchar *host = rtsp_config.host;
    const gchar *path = rtsp_config.path;
    const gchar *p;

    if (!host || !*host || !path || !*path || rtsp_config.port < 1 || rtsp_config.port > 65535)
        return FALSE;
    if (strstr(host, "://") || strchr(host, '/') || strchr(host, '@'))
        return FALSE;
    for (p = host; *p; p++) {
        if (!(g_ascii_isalnum(*p) || *p == '.' || *p == '-' || *p == ':' || *p == '[' || *p == ']'))
            return FALSE;
    }
    if (path[0] == '/' || strstr(path, "..") || strchr(path, '?') || strchr(path, '#'))
        return FALSE;
    for (p = path; *p; p++) {
        if (!(g_ascii_isalnum(*p) || *p == '-' || *p == '_' || *p == '/' || *p == '.'))
            return FALSE;
    }
    return TRUE;
}

gint rtsp_open(AFormat format, gint rate, gint channels)
{
    const gchar *sample_format = format_name(format);
    gchar *url;
    gchar *rate_text;
    gchar *channels_text;
    gchar *argv[24];
    gint argc = 0;
    GError *error = NULL;
    gint child_stdin = -1;
    GPid child = 0;
    struct sigaction ignore_pipe;
    struct sigaction old_pipe;

    if (!sample_format || rate < 8000 || rate > 192000 || channels < 1 || channels > 2 ||
        !valid_target()) {
        g_warning("RTSP output requires a valid host, port, stream path, and PCM format");
        return 0;
    }

    url = g_strdup_printf("rtsp://%s:%d/%s", rtsp_config.host, rtsp_config.port, rtsp_config.path);
    rate_text = g_strdup_printf("%d", rate);
    channels_text = g_strdup_printf("%d", channels);
    argv[argc++] = (gchar *)XMMS_FFMPEG_EXECUTABLE;
    argv[argc++] = "-nostdin";
    argv[argc++] = "-hide_banner";
    argv[argc++] = "-loglevel";
    argv[argc++] = "error";
    argv[argc++] = "-f";
    argv[argc++] = (gchar *)sample_format;
    argv[argc++] = "-ar";
    argv[argc++] = rate_text;
    argv[argc++] = "-ac";
    argv[argc++] = channels_text;
    argv[argc++] = "-i";
    argv[argc++] = "pipe:0";
    argv[argc++] = "-vn";
    argv[argc++] = "-c:a";
    argv[argc++] = "aac";
    argv[argc++] = "-b:a";
    argv[argc++] = "128k";
    argv[argc++] = "-f";
    argv[argc++] = "rtsp";
    argv[argc++] = "-rtsp_transport";
    argv[argc++] = "tcp";
    argv[argc++] = url;
    argv[argc] = NULL;

    memset(&ignore_pipe, 0, sizeof(ignore_pipe));
    ignore_pipe.sa_handler = SIG_IGN;
    sigemptyset(&ignore_pipe.sa_mask);
    sigaction(SIGPIPE, &ignore_pipe, &old_pipe);
    gboolean spawned =
        g_spawn_async_with_pipes(NULL, argv, NULL,
                                 G_SPAWN_SEARCH_PATH | G_SPAWN_DO_NOT_REAP_CHILD |
                                     G_SPAWN_STDOUT_TO_DEV_NULL | G_SPAWN_STDERR_TO_DEV_NULL,
                                 NULL, NULL, &child, &child_stdin, NULL, NULL, &error);
    sigaction(SIGPIPE, &old_pipe, NULL);
    g_free(url);
    g_free(rate_text);
    g_free(channels_text);
    if (!spawned) {
        g_warning("Could not start FFmpeg RTSP publisher: %s", error->message);
        g_clear_error(&error);
        return 0;
    }

    g_mutex_lock(&state.mutex);
    state.child = child;
    state.child_stdin = child_stdin;
    state.rate = rate;
    state.channels = channels;
    state.bytes_per_second = rate * channels * (format == FMT_U8 || format == FMT_S8 ? 1 : 2);
    state.queue_limit = (state.bytes_per_second * rtsp_config.buffer_ms) / 1000;
    state.output_offset_ms = 0;
    state.accepted_bytes = 0;
    state.sent_bytes = 0;
    state.queued_bytes = 0;
    state.paused = FALSE;
    state.closing = FALSE;
    state.failed = FALSE;
    state.thread = g_thread_new("xmms-rtsp-out", stream_worker, NULL);
    g_mutex_unlock(&state.mutex);
    return 1;
}

void rtsp_write(void *data, gint length)
{
    AudioChunk *chunk;
    if (!data || length <= 0)
        return;
    chunk = g_new0(AudioChunk, 1);
    chunk->data = g_malloc((gsize)length);
    memcpy(chunk->data, data, (gsize)length);
    chunk->length = (gsize)length;
    g_mutex_lock(&state.mutex);
    if (state.closing || state.failed || state.queued_bytes + length > state.queue_limit) {
        gboolean overflow =
            !state.closing && !state.failed && state.queued_bytes + length > state.queue_limit;
        if (overflow) {
            state.failed = TRUE;
            state.closing = TRUE;
            clear_queue_locked();
            g_cond_broadcast(&state.cond);
        }
        g_mutex_unlock(&state.mutex);
        free_chunk(chunk);
        if (overflow)
            g_warning(
                "RTSP output buffer filled; stopping the publisher instead of blocking playback");
        return;
    }
    state.queued_bytes += length;
    state.accepted_bytes += (guint64)length;
    g_queue_push_tail(&state.queue, chunk);
    g_cond_signal(&state.cond);
    g_mutex_unlock(&state.mutex);
}

void rtsp_close(void)
{
    GPid child;
    GThread *thread;
    gint status;

    g_mutex_lock(&state.mutex);
    state.closing = TRUE;
    state.paused = FALSE;
    g_cond_broadcast(&state.cond);
    thread = state.thread;
    state.thread = NULL;
    child = state.child;
    g_mutex_unlock(&state.mutex);

    if (thread)
        g_thread_join(thread);
    if (child) {
        gint64 deadline = g_get_monotonic_time() + 2000000;
        while (waitpid(child, &status, WNOHANG) == 0 && g_get_monotonic_time() < deadline)
            g_usleep(50000);
        if (waitpid(child, &status, WNOHANG) == 0) {
            kill(child, SIGTERM);
            if (waitpid(child, &status, 0) < 0 && errno == EINTR)
                waitpid(child, &status, 0);
        }
        g_spawn_close_pid(child);
    }

    g_mutex_lock(&state.mutex);
    clear_queue_locked();
    state.child = 0;
    state.closing = FALSE;
    g_mutex_unlock(&state.mutex);
}

void rtsp_flush(gint time_ms)
{
    g_mutex_lock(&state.mutex);
    clear_queue_locked();
    state.output_offset_ms = MAX(0, time_ms);
    state.accepted_bytes = 0;
    state.sent_bytes = 0;
    g_mutex_unlock(&state.mutex);
}

void rtsp_pause(short paused)
{
    g_mutex_lock(&state.mutex);
    state.paused = paused != 0;
    g_cond_broadcast(&state.cond);
    g_mutex_unlock(&state.mutex);
}

gint rtsp_free(void)
{
    gint remaining;
    g_mutex_lock(&state.mutex);
    remaining = MAX(0, state.queue_limit - state.queued_bytes);
    g_mutex_unlock(&state.mutex);
    return remaining;
}

gint rtsp_playing(void)
{
    gint playing;
    g_mutex_lock(&state.mutex);
    playing = state.queued_bytes > 0 || (!state.closing && state.child != 0);
    g_mutex_unlock(&state.mutex);
    return playing;
}

gint rtsp_output_time(void)
{
    gint result;
    g_mutex_lock(&state.mutex);
    result =
        state.output_offset_ms +
        (state.bytes_per_second > 0 ? (gint)(state.sent_bytes * 1000 / state.bytes_per_second) : 0);
    g_mutex_unlock(&state.mutex);
    return result;
}

gint rtsp_written_time(void)
{
    gint result;
    g_mutex_lock(&state.mutex);
    result =
        state.output_offset_ms + (state.bytes_per_second > 0
                                      ? (gint)(state.accepted_bytes * 1000 / state.bytes_per_second)
                                      : 0);
    g_mutex_unlock(&state.mutex);
    return result;
}

OutputPlugin rtsp_op = {NULL,
                        NULL,
                        NULL,
                        rtsp_init,
                        NULL,
                        rtsp_configure,
                        NULL,
                        NULL,
                        rtsp_open,
                        rtsp_write,
                        rtsp_close,
                        rtsp_flush,
                        rtsp_pause,
                        rtsp_free,
                        rtsp_playing,
                        rtsp_output_time,
                        rtsp_written_time};

OutputPlugin *get_oplugin_info(void)
{
    rtsp_op.description = g_strdup(_("RTSP Audio Stream Output (FFmpeg)"));
    return &rtsp_op;
}
