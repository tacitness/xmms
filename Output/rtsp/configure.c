/*  XMMS - RTSP output plugin preferences
 *  Copyright (C) 2026  XMMS Resurrection Project
 */
#include <xmms/i18n.h>

#include "rtsp.h"

static GtkWidget *window;
static GtkWidget *host_entry;
static GtkWidget *path_entry;
static GtkWidget *port_spin;
static GtkWidget *buffer_spin;

static void close_window(void)
{
    if (!window)
        return;
#if XMMS_GTK4
    gtk_window_destroy(GTK_WINDOW(window));
#else
    gtk_widget_destroy(window);
#endif
    window = NULL;
}

static void configure_cancel(GtkButton *button, gpointer data)
{
    close_window();
}

#if XMMS_GTK4
static gboolean configure_close_request(GtkWindow *target, gpointer data)
{
    window = NULL;
    return FALSE;
}
#else
static gboolean configure_delete_event(GtkWidget *target, GdkEvent *event, gpointer data)
{
    window = NULL;
    return FALSE;
}
#endif

static void configure_save(GtkButton *button, gpointer data)
{
#if XMMS_GTK4
    const gchar *host = gtk_editable_get_text(GTK_EDITABLE(host_entry));
    const gchar *path = gtk_editable_get_text(GTK_EDITABLE(path_entry));
#else
    const gchar *host = gtk_entry_get_text(GTK_ENTRY(host_entry));
    const gchar *path = gtk_entry_get_text(GTK_ENTRY(path_entry));
#endif
    const gchar *p;
    gboolean valid_host = host && *host;

    if (valid_host) {
        for (p = host; *p; p++) {
            if (!(g_ascii_isalnum(*p) || *p == '.' || *p == '-' || *p == ':' || *p == '[' ||
                  *p == ']')) {
                valid_host = FALSE;
                break;
            }
        }
    }

    if (!valid_host || !path || !*path || path[0] == '/' || strstr(path, "..") ||
        strchr(path, '?') || strchr(path, '#')) {
        g_warning("RTSP output preferences need a hostname and a relative stream path");
        return;
    }

    g_free(rtsp_config.host);
    g_free(rtsp_config.path);
    rtsp_config.host = g_strdup(host);
    rtsp_config.path = g_strdup(path);
    rtsp_config.port = gtk_spin_button_get_value_as_int(GTK_SPIN_BUTTON(port_spin));
    rtsp_config.buffer_ms = gtk_spin_button_get_value_as_int(GTK_SPIN_BUTTON(buffer_spin));
    rtsp_save_config();
    close_window();
}

static void attach_to_box(GtkWidget *box, GtkWidget *child)
{
#if XMMS_GTK4
    gtk_box_append(GTK_BOX(box), child);
#else
    gtk_box_pack_start(GTK_BOX(box), child, FALSE, FALSE, 0);
#endif
}

static void attach_to_window(GtkWidget *target, GtkWidget *child)
{
#if XMMS_GTK4
    gtk_window_set_child(GTK_WINDOW(target), child);
#else
    gtk_container_add(GTK_CONTAINER(target), child);
#endif
}

static void grid_add(GtkWidget *grid, const gchar *caption, GtkWidget *widget, gint row)
{
    GtkWidget *label = gtk_label_new(caption);
    gtk_widget_set_halign(label, GTK_ALIGN_END);
    gtk_grid_attach(GTK_GRID(grid), label, 0, row, 1, 1);
    gtk_grid_attach(GTK_GRID(grid), widget, 1, row, 1, 1);
}

void rtsp_configure(void)
{
    GtkWidget *box;
    GtkWidget *grid;
    GtkWidget *buttons;
    GtkWidget *cancel;
    GtkWidget *save;
    GtkWidget *note;

    if (window) {
        gtk_window_present(GTK_WINDOW(window));
        return;
    }

#if XMMS_GTK4
    window = gtk_window_new();
#else
    window = gtk_window_new(GTK_WINDOW_TOPLEVEL);
    gtk_container_set_border_width(GTK_CONTAINER(window), 12);
#endif
    gtk_window_set_title(GTK_WINDOW(window), _("RTSP Audio Output — Configuration"));
    gtk_window_set_resizable(GTK_WINDOW(window), FALSE);
#if XMMS_GTK4
    g_signal_connect(window, "close-request", G_CALLBACK(configure_close_request), NULL);
#else
    g_signal_connect(window, "delete-event", G_CALLBACK(configure_delete_event), NULL);
#endif

    box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 10);
#if XMMS_GTK4
    gtk_widget_set_margin_top(box, 12);
    gtk_widget_set_margin_bottom(box, 12);
    gtk_widget_set_margin_start(box, 12);
    gtk_widget_set_margin_end(box, 12);
#endif
    attach_to_window(window, box);

    grid = gtk_grid_new();
    gtk_grid_set_row_spacing(GTK_GRID(grid), 8);
    gtk_grid_set_column_spacing(GTK_GRID(grid), 10);
    attach_to_box(box, grid);

    host_entry = gtk_entry_new();
    gtk_entry_set_placeholder_text(GTK_ENTRY(host_entry), "jmh");
#if XMMS_GTK4
    gtk_editable_set_text(GTK_EDITABLE(host_entry), rtsp_config.host ? rtsp_config.host : "");
#else
    gtk_entry_set_text(GTK_ENTRY(host_entry), rtsp_config.host ? rtsp_config.host : "");
#endif
    gtk_widget_set_hexpand(host_entry, TRUE);
    grid_add(grid, _("Hostname:"), host_entry, 0);

    port_spin = gtk_spin_button_new_with_range(1, 65535, 1);
    gtk_spin_button_set_value(GTK_SPIN_BUTTON(port_spin), rtsp_config.port);
    grid_add(grid, _("RTSP port:"), port_spin, 1);

    path_entry = gtk_entry_new();
    gtk_entry_set_placeholder_text(GTK_ENTRY(path_entry), "xmms-audio");
#if XMMS_GTK4
    gtk_editable_set_text(GTK_EDITABLE(path_entry), rtsp_config.path ? rtsp_config.path : "");
#else
    gtk_entry_set_text(GTK_ENTRY(path_entry), rtsp_config.path ? rtsp_config.path : "");
#endif
    grid_add(grid, _("Stream path:"), path_entry, 2);

    buffer_spin = gtk_spin_button_new_with_range(250, 8000, 250);
    gtk_spin_button_set_value(GTK_SPIN_BUTTON(buffer_spin), rtsp_config.buffer_ms);
    grid_add(grid, _("Buffer limit (ms):"), buffer_spin, 3);

    note = gtk_label_new(_("Publishes XMMS audio only. The configured host must accept RTSP "
                           "publishing; no camera routes are changed."));
    gtk_label_set_line_wrap(GTK_LABEL(note), TRUE);
    gtk_widget_set_halign(note, GTK_ALIGN_START);
    attach_to_box(box, note);

    buttons = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 6);
    gtk_widget_set_halign(buttons, GTK_ALIGN_END);
    attach_to_box(box, buttons);
    cancel = gtk_button_new_with_mnemonic(_("_Cancel"));
    save = gtk_button_new_with_mnemonic(_("_Save"));
    attach_to_box(buttons, cancel);
    attach_to_box(buttons, save);
    g_signal_connect(cancel, "clicked", G_CALLBACK(configure_cancel), NULL);
    g_signal_connect(save, "clicked", G_CALLBACK(configure_save), NULL);

    gtk_widget_show(window);
}
