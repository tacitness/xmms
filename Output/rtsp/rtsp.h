/*  XMMS - RTSP output plugin
 *  Copyright (C) 2026  XMMS Resurrection Project
 *
 *  This program is free software; you can redistribute it and/or modify
 *  it under the terms of the GNU General Public License as published by
 *  the Free Software Foundation; either version 2 of the License, or
 *  (at your option) any later version.
 */
#ifndef XMMS_RTSP_OUTPUT_H
#define XMMS_RTSP_OUTPUT_H

#include <gtk/gtk.h>

#include <xmms/plugin.h>

typedef struct {
    gchar *host;
    gchar *path;
    gint port;
    gint buffer_ms;
} RtspConfig;

extern RtspConfig rtsp_config;
extern OutputPlugin rtsp_op;
OutputPlugin *get_oplugin_info(void);

void rtsp_init(void);
void rtsp_configure(void);
void rtsp_save_config(void);
gint rtsp_open(AFormat format, gint rate, gint channels);
void rtsp_write(void *data, gint length);
void rtsp_close(void);
void rtsp_flush(gint time_ms);
void rtsp_pause(short paused);
gint rtsp_free(void);
gint rtsp_playing(void);
gint rtsp_output_time(void);
gint rtsp_written_time(void);

#endif
