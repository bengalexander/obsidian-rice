/*
 * B-04 gate: native GTK4 widgets (GtkSwitch toggle, GtkButton, GtkScale slider)
 * emit typed events, Blood stages/applies the settings, and the UI reflects the
 * verified model value read back from Blood.
 *
 * Uses GSETTINGS_BACKEND=memory and a temporary XDG_DATA_HOME; no live rice
 * setting is modified. The production host uses AdwSwitchRow/AdwSpinRow with
 * the same obs_edit + obs_apply API path (verified separately via AT-SPI).
 */
#define _GNU_SOURCE
#include <adwaita.h>
#include <gtk/gtk.h>
#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include "blood_api.h"
#include "obs_ffi.h"

static char out[1 << 20];
static int fails = 0;
static uint64_t handle = 0;
static GtkWidget *label_value = NULL;
static GtkWidget *sw_anim = NULL;
static GtkWidget *scale_bars = NULL;

static void check(int cond, const char *msg) {
    printf("%s: %s\n", cond ? "ok" : "FAIL", msg);
    if (!cond) fails++;
}

static int apply_value(const char *id, const char *value) {
    memset(out, 0, sizeof out);
    obs_edit(handle, (const uint8_t *)id, strlen(id), (const uint8_t *)value, strlen(value), (uint8_t *)out, sizeof out);
    if (strncmp(out, "ok\t", 3) != 0) return -1;
    memset(out, 0, sizeof out);
    obs_apply(handle, (uint8_t *)out, sizeof out);
    return strncmp(out, "result\tcommitted\t", 17) == 0 ? 0 : -1;
}

static const char *page_line(const char *page, const char *id) {
    static char copy[1 << 20];
    memset(out, 0, sizeof out);
    obs_page(handle, (const uint8_t *)page, strlen(page), (uint8_t *)out, sizeof out);
    g_strlcpy(copy, out, sizeof copy);
    char **lines = g_strsplit(copy, "\n", -1);
    const char *found = NULL;
    static char result[1024];
    result[0] = 0;
    for (int i = 0; lines[i]; i++) {
        if (strstr(lines[i], id)) {
            char **parts = g_strsplit(lines[i], "\t", -1);
            if (g_strv_length(parts) > 6 && g_strcmp0(parts[0], "setting") == 0 && g_strcmp0(parts[1], id) == 0) {
                g_strlcpy(result, parts[6], sizeof result);
                found = result;
            }
            g_strfreev(parts);
        }
    }
    g_strfreev(lines);
    return found ? result : "";
}

static void on_toggle(GObject *obj, GParamSpec *pspec, gpointer data) {
    (void)pspec; (void)data;
    int active = gtk_switch_get_active(GTK_SWITCH(obj));
    if (apply_value("appearance.animations", active ? "true" : "false") == 0) {
        gtk_label_set_text(GTK_LABEL(label_value), active ? "true" : "false");
    }
}

static void on_slider(GtkRange *range, gpointer data) {
    (void)data;
    int v = (int)(gtk_range_get_value(range) + 0.5);
    char buf[32];
    g_snprintf(buf, sizeof buf, "%d", v);
    if (apply_value("media.cava_bars", buf) == 0) {
        gtk_label_set_text(GTK_LABEL(label_value), buf);
    }
}

static void on_button(GtkButton *btn, gpointer data) {
    (void)btn;
    GtkWidget *lbl = data;
    if (apply_value("media.cava_bars", "48") == 0) {
        gtk_label_set_text(GTK_LABEL(lbl), "48");
    }
}

static void activate(GtkApplication *app, gpointer data) {
    (void)data;
    GtkWidget *win = gtk_application_window_new(app);
    gtk_window_set_title(GTK_WINDOW(win), "B-04 events gate");
    gtk_window_set_default_size(GTK_WINDOW(win), 360, 200);
    GtkWidget *box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 10);
    label_value = gtk_label_new("ready");
    sw_anim = gtk_switch_new();
    gtk_switch_set_active(GTK_SWITCH(sw_anim), TRUE);
    g_signal_connect(sw_anim, "notify::active", G_CALLBACK(on_toggle), NULL);
    scale_bars = gtk_scale_new_with_range(GTK_ORIENTATION_HORIZONTAL, 16, 64, 1);
    gtk_range_set_value(GTK_RANGE(scale_bars), 40);
    g_signal_connect(scale_bars, "value-changed", G_CALLBACK(on_slider), NULL);
    GtkWidget *btn = gtk_button_new_with_label("Set bars to 48");
    g_signal_connect(btn, "clicked", G_CALLBACK(on_button), label_value);
    gtk_box_append(GTK_BOX(box), label_value);
    gtk_box_append(GTK_BOX(box), sw_anim);
    gtk_box_append(GTK_BOX(box), scale_bars);
    gtk_box_append(GTK_BOX(box), btn);
    gtk_window_set_child(GTK_WINDOW(win), box);
    gtk_window_present(GTK_WINDOW(win));
    while (g_main_context_iteration(NULL, FALSE)) {}

    check(strcmp(page_line("Appearance", "appearance.animations"), "true") == 0, "initial animations true from Blood model");
    gtk_switch_set_active(GTK_SWITCH(sw_anim), FALSE);
    while (g_main_context_iteration(NULL, FALSE)) {}
    check(strcmp(page_line("Appearance", "appearance.animations"), "false") == 0, "toggle event applied animations=false in Blood model");
    check(strcmp(gtk_label_get_text(GTK_LABEL(label_value)), "false") == 0, "UI label reflects Blood result after toggle");

    g_signal_emit_by_name(btn, "clicked");
    while (g_main_context_iteration(NULL, FALSE)) {}
    check(strcmp(page_line("Media", "media.cava_bars"), "48") == 0, "button event applied cava_bars=48 in Blood model");
    check(strcmp(gtk_label_get_text(GTK_LABEL(label_value)), "48") == 0, "UI label reflects Blood result after button");

    gtk_range_set_value(GTK_RANGE(scale_bars), 52);
    while (g_main_context_iteration(NULL, FALSE)) {}
    check(strcmp(page_line("Media", "media.cava_bars"), "52") == 0, "slider event applied cava_bars=52 in Blood model");
    check(strcmp(gtk_label_get_text(GTK_LABEL(label_value)), "52") == 0, "UI label reflects Blood result after slider");

    /* reset values back through Blood to keep the isolated defaults consistent */
    apply_value("appearance.animations", "true");
    apply_value("media.cava_bars", "40");
    gtk_window_destroy(GTK_WINDOW(win));
    g_application_quit(G_APPLICATION(app));
}

int main(int argc, char **argv) {
    blood_thread_enter();
    handle = obs_new();
    if (handle == 0 || blood_last_trap_code() != 0) { printf("FAIL: obs_new\n"); return 1; }
    AdwApplication *app = adw_application_new("org.obsidian.Settings.B04Gate", G_APPLICATION_NON_UNIQUE);
    g_signal_connect(app, "activate", G_CALLBACK(activate), NULL);
    int rc = g_application_run(G_APPLICATION(app), argc, argv);
    g_object_unref(app);
    obs_free(handle);
    blood_thread_leave();
    printf("\nB-04 %s (%d failures, app rc=%d)\n", fails == 0 ? "PASS" : "FAIL", fails, rc);
    return fails == 0 ? 0 : 1;
}
