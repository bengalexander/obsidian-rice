/*
 * gtk_host.c — native GTK4/Libadwaita presentation host for Obsidian Settings.
 *
 * This file is deliberately toolkit glue: it creates native widgets, forwards
 * typed user events to the Blood core through the generated C ABI in
 * blood_api.h, renders the line protocol returned by Blood, and marshals
 * background diagnostics back to the GTK main thread. All settings semantics,
 * validation, discovery decisions, pending-state rules, transactions,
 * snapshots, import/export validation and conflict analysis live in Blood.
 */
#define _GNU_SOURCE
#include <adwaita.h>
#include <gtk/gtk.h>
#include <gdk/gdk.h>
#include <pango/pango.h>
#include <string.h>
#include <stdlib.h>
#include <stdio.h>
#include <math.h>

#include "obs_ffi.h"
#include "blood_api.h"

#define BLOOD_OUT_CAP (1024u * 1024u)

/* ------------------------------------------------------------------ model */

typedef struct _App App;

typedef struct {
    App *app;
    char *id;
    GtkWidget *row;
    gboolean loading;
} RowCtx;

typedef struct {
    App *app;
    char *page;
} SidebarCtx;

typedef struct {
    App *app;
    char *id;
} SearchHitCtx;

typedef struct {
    App *app;
    char *id;
} SnapCtx;

typedef struct {
    GtkCheckButton *check;
    char *id;
} ReviewCheck;

typedef struct {
    App *app;
    AdwAlertDialog *dialog;
    char *token;
    char *kind;
    gboolean pending;
    gboolean selectable;
    GPtrArray *checks;
} ReviewCtx;

struct _App {
    AdwApplication *app;
    AdwApplicationWindow *window;
    AdwOverlaySplitView *split;
    GtkStack *stack;
    GtkListBox *sidebar;
    GtkSearchEntry *search;
    GtkPopover *search_popover;
    GtkListBox *search_list;
    GtkButton *sidebar_toggle;
    GtkLabel *status_label;
    GtkWidget *btn_reset;
    GtkWidget *btn_discard;
    GtkWidget *btn_apply;
    AdwToastOverlay *toast_overlay;
    GtkCssProvider *preview_css;
    GtkFileDialog *file_dialog;
    GHashTable *watches;
    GHashTable *row_index;

    uint64_t blood;
    char *current_page;
    char *highlight_id;
    gboolean syncing_sidebar;
    gboolean applying;
    gboolean close_after_apply;
    gboolean allowing_close;
    gboolean diag_running;
    guint external_timer;
    guint search_timer;
    guint perf_timer;
    GtkWidget *perf_box;

    /* shortcut capture dialog */
    GtkWindow *capture_win;
    GtkLabel *capture_binding_label;
    GtkButton *capture_apply_btn;
    char *capture_id;
    char *capture_accel;
    gboolean capture_closing;
    gboolean capture_seen_active;

    /* search rows */
    GPtrArray *search_ctxs;
};

static char b_out[BLOOD_OUT_CAP];

/* ------------------------------------------------------------- Blood calls */

static gboolean blood_trap_ok(const char *where) {
    int32_t code = blood_last_trap_code();
    if (code != 0) {
        g_printerr("Obsidian Settings: Blood trap in %s (code %d): %s\n", where, code, blood_last_trap_msg());
        g_snprintf(b_out, sizeof b_out, "error\tInternal settings engine error in %s (trap %d)", where, code);
        return FALSE;
    }
    return TRUE;
}

static const char *B_simple(uint64_t h, int32_t (*fn)(uint64_t, uint8_t *, size_t), const char *where) {
    b_out[0] = '\0';
    int n = fn(h, (uint8_t *)b_out, sizeof b_out);
    if (n < 0) g_snprintf(b_out, sizeof b_out, "error\tCall failed (%s)", where);
    blood_trap_ok(where);
    return b_out;
}

static const char *B_arg(uint64_t h, int32_t (*fn)(uint64_t, const uint8_t *, size_t, uint8_t *, size_t), const char *arg, const char *where) {
    b_out[0] = '\0';
    const uint8_t *a = (const uint8_t *)(arg ? arg : "");
    size_t al = arg ? strlen(arg) : 0;
    int n = fn(h, a, al, (uint8_t *)b_out, sizeof b_out);
    if (n < 0) g_snprintf(b_out, sizeof b_out, "error\tCall failed (%s)", where);
    blood_trap_ok(where);
    return b_out;
}

static const char *B_edit(uint64_t h, const char *id, const char *value) {
    b_out[0] = '\0';
    int n = obs_edit(h, (const uint8_t *)id, strlen(id), (const uint8_t *)value, strlen(value), (uint8_t *)b_out, sizeof b_out);
    if (n < 0) g_snprintf(b_out, sizeof b_out, "error\tCall failed (edit)");
    blood_trap_ok("edit");
    return b_out;
}

static const char *B_propose(uint64_t h, const char *id, const char *accel) {
    b_out[0] = '\0';
    int n = obs_shortcut_propose(h, (const uint8_t *)id, strlen(id), (const uint8_t *)accel, strlen(accel), (uint8_t *)b_out, sizeof b_out);
    if (n < 0) g_snprintf(b_out, sizeof b_out, "error\tCall failed (shortcut propose)");
    blood_trap_ok("shortcut propose");
    return b_out;
}

static const char *B_reassign(uint64_t h, const char *id, const char *accel, const char *other) {
    b_out[0] = '\0';
    int n = obs_shortcut_reassign(h, (const uint8_t *)id, strlen(id), (const uint8_t *)accel, strlen(accel),
                                  (const uint8_t *)other, strlen(other), (uint8_t *)b_out, sizeof b_out);
    if (n < 0) g_snprintf(b_out, sizeof b_out, "error\tCall failed (shortcut reassign)");
    blood_trap_ok("shortcut reassign");
    return b_out;
}

static const char *B_action(uint64_t h, const char *action, const char *arg) {
    b_out[0] = '\0';
    const uint8_t *a = (const uint8_t *)(arg ? arg : "");
    size_t al = arg ? strlen(arg) : 0;
    int n = obs_action(h, (const uint8_t *)action, strlen(action), a, al, (uint8_t *)b_out, sizeof b_out);
    if (n < 0) g_snprintf(b_out, sizeof b_out, "error\tCall failed (action)");
    blood_trap_ok("action");
    return b_out;
}

static const char *B_plan_apply(uint64_t h, const char *token, const char *selected) {
    b_out[0] = '\0';
    int n = obs_plan_apply(h, (const uint8_t *)token, strlen(token), (const uint8_t *)selected, strlen(selected),
                           (uint8_t *)b_out, sizeof b_out);
    if (n < 0) g_snprintf(b_out, sizeof b_out, "error\tCall failed (plan apply)");
    blood_trap_ok("plan apply");
    return b_out;
}

/* --------------------------------------------------------------- utilities */

static void set_accessible(GtkWidget *w, const char *label) {
    if (w == NULL || label == NULL) return;
    gtk_accessible_update_property(GTK_ACCESSIBLE(w), GTK_ACCESSIBLE_PROPERTY_LABEL, label, -1);
}

static void group_set_title(AdwPreferencesGroup *group, const char *text) {
    char *esc = g_markup_escape_text(text ? text : "", -1);
    adw_preferences_group_set_title(group, esc);
    g_free(esc);
}

static void group_set_description(AdwPreferencesGroup *group, const char *text) {
    char *esc = g_markup_escape_text(text ? text : "", -1);
    adw_preferences_group_set_description(group, esc);
    g_free(esc);
}

static char *field(char **f, guint n, guint idx) {
    if (idx >= n || f[idx] == NULL) return "";
    return f[idx];
}

static void clear_box(GtkWidget *box) {
    GtkWidget *child;
    while ((child = gtk_widget_get_first_child(box)) != NULL) {
        gtk_box_remove(GTK_BOX(box), child);
    }
}

static void toast(App *a, const char *text) {
    if (a->toast_overlay == NULL || text == NULL || *text == '\0') return;
    AdwToast *t = adw_toast_new(text);
    adw_toast_set_timeout(t, 3);
    adw_toast_overlay_add_toast(a->toast_overlay, t);
}

static gboolean response_ok(const char *resp, const char *name) {
    return resp != NULL && strcmp(resp, name) == 0;
}

/* --------------------------------------------------------------- dialogs */

static void simple_dialog_done(GObject *source, GAsyncResult *res, gpointer data) {
    (void)data;
    AdwAlertDialog *dlg = ADW_ALERT_DIALOG(source);
    adw_alert_dialog_choose_finish(dlg, res);
    g_object_unref(dlg);
}

static void show_error_dialog(App *a, const char *heading, const char *body) {
    if (a->window == NULL) return;
    AdwAlertDialog *dlg = ADW_ALERT_DIALOG(adw_alert_dialog_new(heading, body ? body : ""));
    adw_alert_dialog_add_response(dlg, "close", "Close");
    adw_alert_dialog_set_default_response(dlg, "close");
    adw_alert_dialog_set_close_response(dlg, "close");
    g_object_ref_sink(dlg);
    adw_alert_dialog_choose(dlg, GTK_WIDGET(a->window), NULL, simple_dialog_done, NULL);
}

static void text_dialog_done(GObject *source, GAsyncResult *res, gpointer data) {
    App *a = data;
    AdwAlertDialog *dlg = ADW_ALERT_DIALOG(source);
    const char *resp = adw_alert_dialog_choose_finish(dlg, res);
    if (response_ok(resp, "copy")) {
        const char *text = g_object_get_data(G_OBJECT(dlg), "obs-copy-text");
        if (text != NULL) {
            GdkClipboard *cb = gdk_display_get_clipboard(gdk_display_get_default());
            gdk_clipboard_set_text(cb, text);
            toast(a, "Copied to clipboard");
        }
    }
    g_object_unref(dlg);
}

static void show_text_dialog(App *a, const char *heading, const char *text, gboolean allow_copy, gboolean wrap) {
    if (a->window == NULL) return;
    AdwAlertDialog *dlg = ADW_ALERT_DIALOG(adw_alert_dialog_new(heading, NULL));
    adw_alert_dialog_set_prefer_wide_layout(dlg, TRUE);
    GtkWidget *tv = gtk_text_view_new();
    gtk_text_view_set_editable(GTK_TEXT_VIEW(tv), FALSE);
    gtk_text_view_set_cursor_visible(GTK_TEXT_VIEW(tv), FALSE);
    gtk_text_view_set_monospace(GTK_TEXT_VIEW(tv), TRUE);
    if (wrap) gtk_text_view_set_wrap_mode(GTK_TEXT_VIEW(tv), GTK_WRAP_WORD_CHAR);
    gtk_text_view_set_left_margin(GTK_TEXT_VIEW(tv), 12);
    gtk_text_view_set_right_margin(GTK_TEXT_VIEW(tv), 12);
    gtk_text_view_set_top_margin(GTK_TEXT_VIEW(tv), 12);
    gtk_text_view_set_bottom_margin(GTK_TEXT_VIEW(tv), 12);
    GtkTextBuffer *buf = gtk_text_view_get_buffer(GTK_TEXT_VIEW(tv));
    gtk_text_buffer_set_text(buf, text ? text : "", -1);
    GtkWidget *sw = gtk_scrolled_window_new();
    gtk_scrolled_window_set_policy(GTK_SCROLLED_WINDOW(sw), GTK_POLICY_AUTOMATIC, GTK_POLICY_AUTOMATIC);
    gtk_scrolled_window_set_child(GTK_SCROLLED_WINDOW(sw), tv);
    gtk_widget_set_size_request(sw, 640, 420);
    adw_alert_dialog_set_extra_child(dlg, sw);
    if (allow_copy) {
        adw_alert_dialog_add_responses(dlg, "copy", "Copy to clipboard", "close", "Close", NULL);
        g_object_set_data_full(G_OBJECT(dlg), "obs-copy-text", g_strdup(text ? text : ""), g_free);
    } else {
        adw_alert_dialog_add_response(dlg, "close", "Close");
    }
    adw_alert_dialog_set_default_response(dlg, "close");
    adw_alert_dialog_set_close_response(dlg, "close");
    g_object_ref_sink(dlg);
    adw_alert_dialog_choose(dlg, GTK_WIDGET(a->window), NULL, text_dialog_done, a);
}

/* --------------------------------------------------------- page line model */

typedef struct {
    char *kind;
    char **fields;
    guint nfields;
} PLine;

static GPtrArray *parse_page_lines(const char *text) {
    GPtrArray *lines = g_ptr_array_new();
    if (text == NULL) return lines;
    char **raw_lines = g_strsplit(text, "\n", -1);
    for (guint i = 0; raw_lines[i] != NULL; i++) {
        if (raw_lines[i][0] == '\0') continue;
        char **parts = g_strsplit(raw_lines[i], "\t", -1);
        guint n = g_strv_length(parts);
        PLine *pl = g_new0(PLine, 1);
        pl->kind = g_strdup(parts[0]);
        pl->fields = parts;
        pl->nfields = n;
        g_ptr_array_add(lines, pl);
        /* PLine and its fields are freed together by a wrapper below; we use a
         * simple custom free by storing fields in a flat helper. */
    }
    g_strfreev(raw_lines);
    return lines;
}

static void free_page_lines(GPtrArray *lines) {
    if (lines == NULL) return;
    for (guint i = 0; i < lines->len; i++) {
        PLine *pl = g_ptr_array_index(lines, i);
        if (pl == NULL) continue;
        g_free(pl->kind);
        g_strfreev(pl->fields);
        g_free(pl);
    }
    g_ptr_array_free(lines, TRUE);
}

/* ------------------------------------------------------------ row callbacks */

static void update_status(App *a);
static void refresh_current_page(App *a);
static void on_action_response(App *a, const char *out);
static void start_import_chooser(App *a);
static void show_review_dialog(App *a, const char *plan_out);
static void do_undo(App *a);
static void capture_close(App *a);
static void navigate_to(App *a, const char *page, const char *highlight);

static void row_ctx_free(gpointer p) {
    RowCtx *ctx = p;
    if (ctx != NULL) {
        g_free(ctx->id);
        g_free(ctx);
    }
}

static RowCtx *row_ctx_new(App *a, const char *id, GtkWidget *row) {
    RowCtx *ctx = g_new0(RowCtx, 1);
    ctx->app = a;
    ctx->id = g_strdup(id);
    ctx->row = row;
    return ctx;
}

static void handle_edit_result(App *a, const char *result, GtkWidget *row) {
    if (g_str_has_prefix(result, "ok\t")) {
        if (row != NULL) gtk_widget_add_css_class(row, "obs-pending-row");
        update_status(a);
    } else if (g_str_has_prefix(result, "error\t")) {
        const char *msg = result + 6;
        show_error_dialog(a, "Setting rejected", msg);
        refresh_current_page(a);
    }
}

static void on_switch_active(GObject *obj, GParamSpec *pspec, gpointer data) {
    (void)pspec;
    RowCtx *ctx = data;
    if (ctx->loading) return;
    gboolean active = adw_switch_row_get_active(ADW_SWITCH_ROW(obj));
    const char *res = B_edit(ctx->app->blood, ctx->id, active ? "true" : "false");
    handle_edit_result(ctx->app, res, ctx->row);
}

static void on_spinbutton_changed(GtkSpinButton *spin, gpointer data) {
    RowCtx *ctx = data;
    if (ctx->loading) return;
    int v = gtk_spin_button_get_value_as_int(spin);
    char buf[64];
    g_snprintf(buf, sizeof buf, "%d", v);
    const char *res = B_edit(ctx->app->blood, ctx->id, buf);
    handle_edit_result(ctx->app, res, ctx->row);
}

static void on_dropdown_selected(GObject *obj, GParamSpec *pspec, gpointer data) {
    (void)pspec;
    RowCtx *ctx = data;
    if (ctx->loading) return;
    guint sel = gtk_drop_down_get_selected(GTK_DROP_DOWN(obj));
    GtkStringList *model = GTK_STRING_LIST(gtk_drop_down_get_model(GTK_DROP_DOWN(obj)));
    if (model == NULL) return;
    const char *item = gtk_string_list_get_string(model, sel);
    if (item == NULL) return;
    const char *res = B_edit(ctx->app->blood, ctx->id, item);
    handle_edit_result(ctx->app, res, ctx->row);
}

static void on_font_changed(GObject *obj, GParamSpec *pspec, gpointer data) {
    (void)pspec;
    RowCtx *ctx = data;
    if (ctx->loading) return;
    const PangoFontDescription *fd = gtk_font_dialog_button_get_font_desc(GTK_FONT_DIALOG_BUTTON(obj));
    if (fd == NULL) return;
    char *text = pango_font_description_to_string(fd);
    const char *res = B_edit(ctx->app->blood, ctx->id, text);
    handle_edit_result(ctx->app, res, ctx->row);
    g_free(text);
}

static void on_color_changed(GObject *obj, GParamSpec *pspec, gpointer data) {
    (void)pspec;
    RowCtx *ctx = data;
    if (ctx->loading) return;
    const GdkRGBA *rgba = gtk_color_dialog_button_get_rgba(GTK_COLOR_DIALOG_BUTTON(obj));
    if (rgba == NULL) return;
    int r = (int)CLAMP(rgba->red * 255.0 + 0.5, 0, 255);
    int g = (int)CLAMP(rgba->green * 255.0 + 0.5, 0, 255);
    int b = (int)CLAMP(rgba->blue * 255.0 + 0.5, 0, 255);
    char hex[16];
    g_snprintf(hex, sizeof hex, "#%02x%02x%02x", r, g, b);
    const char *res = B_edit(ctx->app->blood, ctx->id, hex);
    handle_edit_result(ctx->app, res, ctx->row);
}

static void on_entry_apply(AdwEntryRow *row, gpointer data) {
    RowCtx *ctx = data;
    if (ctx->loading) return;
    const char *text = gtk_editable_get_text(GTK_EDITABLE(row));
    const char *res = B_edit(ctx->app->blood, ctx->id, text ? text : "");
    handle_edit_result(ctx->app, res, ctx->row);
}

/* ----------------------------------------------------- wallpaper / files */

static void choose_filtered_path(App *a, const char *title, gboolean images, const char *initial_name, gboolean save,
                                 GAsyncReadyCallback cb, gpointer data) {
    if (a->file_dialog == NULL) a->file_dialog = gtk_file_dialog_new();
    GtkFileDialog *dlg = a->file_dialog;
    gtk_file_dialog_set_title(dlg, title);
    gtk_file_dialog_set_modal(dlg, TRUE);
    if (initial_name != NULL) gtk_file_dialog_set_initial_name(dlg, initial_name);
    if (images) {
        GtkFileFilter *f = gtk_file_filter_new();
        gtk_file_filter_set_name(f, "Images (PNG, JPEG, WebP)");
        gtk_file_filter_add_mime_type(f, "image/png");
        gtk_file_filter_add_mime_type(f, "image/jpeg");
        gtk_file_filter_add_mime_type(f, "image/webp");
        GListStore *store = g_list_store_new(GTK_TYPE_FILE_FILTER);
        g_list_store_append(store, f);
        gtk_file_dialog_set_filters(dlg, G_LIST_MODEL(store));
        g_object_unref(store);
        g_object_unref(f);
    } else {
        gtk_file_dialog_set_filters(dlg, NULL);
    }
    if (save) gtk_file_dialog_save(dlg, GTK_WINDOW(a->window), NULL, cb, data);
    else gtk_file_dialog_open(dlg, GTK_WINDOW(a->window), NULL, cb, data);
}

static void on_wallpaper_chosen(GObject *source, GAsyncResult *res, gpointer data) {
    App *a = data;
    GError *err = NULL;
    GFile *file = gtk_file_dialog_open_finish(GTK_FILE_DIALOG(source), res, &err);
    if (file == NULL) {
        if (err) g_error_free(err);
        return;
    }
    char *path = g_file_get_path(file);
    g_object_unref(file);
    if (path == NULL) {
        show_error_dialog(a, "Wallpaper not imported", "The selected file is not a local file path.");
        return;
    }
    const char *out = B_action(a->blood, "appearance.wallpaper.import", path);
    if (g_str_has_prefix(out, "ok\t")) {
        const char *rest = out + 3;
        const char *tab = strchr(rest, '\t');
        const char *msg = tab ? tab + 1 : "Wallpaper staged; Apply to use it";
        toast(a, msg);
        refresh_current_page(a);
        update_status(a);
    } else if (g_str_has_prefix(out, "error\t")) {
        show_error_dialog(a, "Wallpaper not imported", out + 6);
    }
    g_free(path);
}

static void on_export_chosen(GObject *source, GAsyncResult *res, gpointer data) {
    App *a = data;
    GError *err = NULL;
    GFile *file = gtk_file_dialog_save_finish(GTK_FILE_DIALOG(source), res, &err);
    if (file == NULL) {
        if (err) g_error_free(err);
        return;
    }
    char *path = g_file_get_path(file);
    g_object_unref(file);
    if (path == NULL) return;
    b_out[0] = '\0';
    obs_export(a->blood, (const uint8_t *)path, strlen(path), (uint8_t *)b_out, sizeof b_out);
    if (!blood_trap_ok("export")) {}
    if (g_str_has_prefix(b_out, "ok\t")) toast(a, b_out + 3);
    else if (g_str_has_prefix(b_out, "error\t")) show_error_dialog(a, "Export failed", b_out + 6);
    g_free(path);
}

static void on_shortcuts_export_chosen(GObject *source, GAsyncResult *res, gpointer data) {
    App *a = data;
    GError *err = NULL;
    GFile *file = gtk_file_dialog_save_finish(GTK_FILE_DIALOG(source), res, &err);
    if (file == NULL) {
        if (err) g_error_free(err);
        return;
    }
    char *path = g_file_get_path(file);
    g_object_unref(file);
    if (path == NULL) return;
    const char *out = B_action(a->blood, "shortcuts.export", path);
    if (g_str_has_prefix(out, "ok\t")) toast(a, out + 3);
    else if (g_str_has_prefix(out, "error\t")) show_error_dialog(a, "Export failed", out + 6);
    g_free(path);
}

/* ------------------------------------------------------------ outcome UI */

static void handle_outcome(App *a, const char *out) {
    char *copy = g_strdup(out);
    char **lines = g_strsplit(copy, "\n", -1);
    char *status = g_strdup("error");
    char *tx = g_strdup("");
    char *message = g_strdup("");
    GString *details = g_string_new(NULL);
    for (guint i = 0; lines[i] != NULL; i++) {
        if (lines[i][0] == '\0') continue;
        char **p = g_strsplit(lines[i], "\t", -1);
        guint n = g_strv_length(p);
        if (g_strcmp0(p[0], "result") == 0 && n >= 5) {
            g_free(status); status = g_strdup(p[1]);
            g_free(tx); tx = g_strdup(p[2]);
            g_free(message); message = g_strdup(p[4]);
        } else if (g_strcmp0(p[0], "change") == 0 && n >= 6) {
            g_string_append_printf(details, "• %s: %s → %s  [%s]\n", p[2], p[3], p[4], p[5]);
        } else if (g_strcmp0(p[0], "undo_conflict") == 0 && n >= 2) {
            g_string_append_printf(details, "• %s\n", p[1]);
        }
        g_strfreev(p);
    }
    gboolean committed = g_strcmp0(status, "committed") == 0;
    const char *heading = "Commit failed";
    if (committed) heading = "Applied and verified";
    else if (g_strcmp0(status, "rolledback") == 0) heading = "Change rolled back";
    else if (g_strcmp0(status, "recovery_required") == 0) heading = "Recovery required";
    else if (g_strcmp0(status, "conflict") == 0) heading = "External changes detected";
    else if (g_strcmp0(status, "noop") == 0) heading = "No changes";
    else if (g_strcmp0(status, "error") == 0) heading = "Could not apply changes";
    GString *body = g_string_new(NULL);
    if (message != NULL && *message != '\0') g_string_append_printf(body, "%s\n", message);
    if (details->len > 0) {
        g_string_append(body, "\n");
        g_string_append_len(body, details->str, (gssize)details->len);
    }
    if (committed) {
        toast(a, "Applied and verified");
        if (a->close_after_apply) {
            a->close_after_apply = FALSE;
            if (a->window != NULL) gtk_window_destroy(GTK_WINDOW(a->window));
        } else if (details->len > 0) {
            show_text_dialog(a, heading, body->str, FALSE, TRUE);
        }
    } else if (g_strcmp0(status, "rolledback") == 0 || g_strcmp0(status, "recovery_required") == 0 || g_strcmp0(status, "error") == 0 || g_strcmp0(status, "conflict") == 0) {
        show_error_dialog(a, heading, body->str);
    } else if (g_strcmp0(status, "noop") == 0) {
        toast(a, message);
    }
    g_string_free(body, TRUE);
    g_string_free(details, TRUE);
    g_free(status); g_free(tx); g_free(message);
    g_strfreev(lines);
    g_free(copy);
    if (a->window != NULL) {
        refresh_current_page(a);
        update_status(a);
    }
}

/* --------------------------------------------------------- review dialog */

static void review_ctx_free(gpointer p) {
    ReviewCtx *rc = p;
    if (rc == NULL) return;
    if (rc->checks != NULL) {
        for (guint i = 0; i < rc->checks->len; i++) {
            ReviewCheck *chk = g_ptr_array_index(rc->checks, i);
            g_free(chk->id);
            g_free(chk);
        }
        g_ptr_array_free(rc->checks, TRUE);
    }
    g_free(rc->token);
    g_free(rc->kind);
    g_free(rc);
}

static void review_response(GObject *source, GAsyncResult *res, gpointer data) {
    ReviewCtx *rc = data;
    App *a = rc->app;
    AdwAlertDialog *dlg = ADW_ALERT_DIALOG(source);
    const char *resp = adw_alert_dialog_choose_finish(dlg, res);
    gboolean confirmed = response_ok(resp, "confirm");
    if (confirmed) {
        char *selected = g_strdup("");
        if (rc->selectable) {
            GString *sel = g_string_new(NULL);
            for (guint i = 0; i < rc->checks->len; i++) {
                ReviewCheck *chk = g_ptr_array_index(rc->checks, i);
                if (gtk_check_button_get_active(chk->check) && gtk_widget_get_sensitive(GTK_WIDGET(chk->check))) {
                    if (sel->len > 0) g_string_append_c(sel, '\n');
                    g_string_append(sel, chk->id);
                }
            }
            g_free(selected);
            selected = g_string_free(sel, FALSE);
        }
        if (rc->selectable && selected[0] == '\0') {
            show_error_dialog(a, "Nothing selected", "Select at least one change before confirming.");
            g_object_unref(dlg);
            review_ctx_free(rc);
            return;
        }
        a->applying = TRUE;
        const char *out;
        if (rc->pending) out = B_simple(a->blood, obs_apply, "apply");
        else out = B_plan_apply(a->blood, rc->token, selected);
        a->applying = FALSE;
        handle_outcome(a, out);
        g_free(selected);
    } else {
        if (!rc->pending) {
            B_simple(a->blood, obs_plan_cancel, "plan cancel");
        }
        a->close_after_apply = FALSE;
    }
    g_object_unref(dlg);
    review_ctx_free(rc);
}

static void show_review_dialog(App *a, const char *plan_out) {
    if (a->window == NULL) return;
    if (g_str_has_prefix(plan_out, "error\t")) {
        show_error_dialog(a, "Cannot prepare change review", plan_out + 6);
        return;
    }
    char *copy = g_strdup(plan_out);
    char **lines = g_strsplit(copy, "\n", -1);
    char *token = NULL, *kind = NULL, *title = NULL;
    gboolean selectable = FALSE;
    GString *warnings = g_string_new(NULL);
    GtkWidget *list = gtk_list_box_new();
    gtk_list_box_set_selection_mode(GTK_LIST_BOX(list), GTK_SELECTION_NONE);
    gtk_widget_add_css_class(list, "boxed-list");
    GPtrArray *checks = g_ptr_array_new();
    gboolean pending = FALSE;
    guint change_count = 0;
    for (guint i = 0; lines[i] != NULL; i++) {
        if (lines[i][0] == '\0') continue;
        char **p = g_strsplit(lines[i], "\t", -1);
        guint n = g_strv_length(p);
        if (g_strcmp0(p[0], "plan") == 0 && n >= 5) {
            token = g_strdup(p[1]);
            kind = g_strdup(p[2]);
            title = g_strdup(p[3]);
            selectable = p[4][0] == '1';
            pending = g_strcmp0(kind, "pending") == 0;
        } else if (g_strcmp0(p[0], "warning") == 0 && n >= 2) {
            if (warnings->len > 0) g_string_append_c(warnings, '\n');
            g_string_append(warnings, p[1]);
        } else if (g_strcmp0(p[0], "change") == 0 && n >= 8) {
            change_count++;
            gboolean enabled = p[6][0] == '1';
            GtkWidget *row = gtk_list_box_row_new();
            gtk_list_box_row_set_activatable(GTK_LIST_BOX_ROW(row), FALSE);
            GtkWidget *box = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 10);
            gtk_widget_set_margin_top(box, 8);
            gtk_widget_set_margin_bottom(box, 8);
            gtk_widget_set_margin_start(box, 10);
            gtk_widget_set_margin_end(box, 10);
            if (selectable) {
                GtkWidget *chk = gtk_check_button_new();
                gtk_check_button_set_active(GTK_CHECK_BUTTON(chk), enabled);
                gtk_widget_set_sensitive(chk, enabled);
                gtk_widget_set_valign(chk, GTK_ALIGN_START);
                set_accessible(chk, p[2]);
                gtk_box_append(GTK_BOX(box), chk);
                ReviewCheck *rc = g_new0(ReviewCheck, 1);
                rc->check = GTK_CHECK_BUTTON(chk);
                rc->id = g_strdup(p[1]);
                g_ptr_array_add(checks, rc);
            } else {
                GtkWidget *icon = gtk_image_new_from_icon_name(enabled ? "object-select-symbolic" : "dialog-warning-symbolic");
                gtk_widget_set_valign(icon, GTK_ALIGN_START);
                gtk_box_append(GTK_BOX(box), icon);
            }
            GtkWidget *vbox = gtk_box_new(GTK_ORIENTATION_VERTICAL, 3);
            gtk_widget_set_hexpand(vbox, TRUE);
            GtkWidget *tl = gtk_label_new(p[2]);
            gtk_label_set_xalign(GTK_LABEL(tl), 0.0f);
            gtk_label_set_wrap(GTK_LABEL(tl), TRUE);
            gtk_widget_add_css_class(tl, "heading");
            gtk_box_append(GTK_BOX(vbox), tl);
            char *diff = g_strdup_printf("%s → %s", p[3], p[4]);
            GtkWidget *dl = gtk_label_new(diff);
            g_free(diff);
            gtk_label_set_xalign(GTK_LABEL(dl), 0.0f);
            gtk_label_set_wrap(GTK_LABEL(dl), TRUE);
            gtk_label_set_selectable(GTK_LABEL(dl), FALSE);
            gtk_box_append(GTK_BOX(vbox), dl);
            char *meta_text = g_strdup_printf("%s%s%s", p[5], p[7][0] ? " · " : "", p[7]);
            GtkWidget *ml = gtk_label_new(meta_text);
            g_free(meta_text);
            gtk_label_set_xalign(GTK_LABEL(ml), 0.0f);
            gtk_label_set_wrap(GTK_LABEL(ml), TRUE);
            gtk_widget_add_css_class(ml, "dim-label");
            if (!enabled) gtk_widget_add_css_class(ml, "error");
            gtk_box_append(GTK_BOX(vbox), ml);
            gtk_box_append(GTK_BOX(box), vbox);
            gtk_list_box_row_set_child(GTK_LIST_BOX_ROW(row), box);
            gtk_list_box_append(GTK_LIST_BOX(list), row);
        }
        g_strfreev(p);
    }
    GString *warnbuf = g_string_new(NULL);
    if (warnings->len > 0) {
        g_string_append(warnbuf, warnings->str);
        g_string_append(warnbuf, "\n\n");
    }
    if (!selectable && change_count > 0) {
        g_string_append(warnbuf, "All pending changes are applied together as one verified transaction; disabled or conflicting items are never written silently.\n");
    }
    AdwAlertDialog *dlg = ADW_ALERT_DIALOG(adw_alert_dialog_new(title ? title : "Review changes", NULL));
    adw_alert_dialog_set_prefer_wide_layout(dlg, TRUE);
    GtkWidget *outer = gtk_box_new(GTK_ORIENTATION_VERTICAL, 10);
    if (warnbuf->len > 0) {
        GtkWidget *wl = gtk_label_new(warnbuf->str);
        gtk_label_set_wrap(GTK_LABEL(wl), TRUE);
        gtk_label_set_xalign(GTK_LABEL(wl), 0.0f);
        gtk_label_set_max_width_chars(GTK_LABEL(wl), 72);
        gtk_widget_add_css_class(wl, "dim-label");
        gtk_box_append(GTK_BOX(outer), wl);
    }
    if (change_count == 0) {
        GtkWidget *empty = gtk_label_new("No differences to apply.");
        gtk_label_set_xalign(GTK_LABEL(empty), 0.0f);
        gtk_box_append(GTK_BOX(outer), empty);
    } else {
        GtkWidget *sw = gtk_scrolled_window_new();
        gtk_scrolled_window_set_policy(GTK_SCROLLED_WINDOW(sw), GTK_POLICY_NEVER, GTK_POLICY_AUTOMATIC);
        gtk_scrolled_window_set_child(GTK_SCROLLED_WINDOW(sw), list);
        gtk_widget_set_size_request(sw, 560, 340);
        gtk_box_append(GTK_BOX(outer), sw);
    }
    adw_alert_dialog_set_extra_child(dlg, outer);
    const char *confirm_label = "Apply";
    if (g_strcmp0(kind, "restore") == 0) confirm_label = "Restore";
    else if (g_strcmp0(kind, "reset") == 0) confirm_label = "Reset";
    else if (g_strcmp0(kind, "import") == 0) confirm_label = "Import selected";
    else if (g_strcmp0(kind, "recover") == 0) confirm_label = "Recover";
    adw_alert_dialog_add_responses(dlg, "cancel", "Cancel", "confirm", confirm_label, NULL);
    adw_alert_dialog_set_response_appearance(dlg, "confirm", ADW_RESPONSE_SUGGESTED);
    adw_alert_dialog_set_default_response(dlg, "cancel");
    adw_alert_dialog_set_close_response(dlg, "cancel");
    g_object_ref_sink(dlg);

    ReviewCtx *rc = g_new0(ReviewCtx, 1);
    rc->app = a;
    rc->dialog = dlg;
    rc->token = token ? g_strdup(token) : g_strdup("");
    rc->kind = kind ? g_strdup(kind) : g_strdup("");
    rc->pending = pending;
    rc->selectable = selectable && change_count > 0;
    rc->checks = checks;
    adw_alert_dialog_choose(dlg, GTK_WIDGET(a->window), NULL, review_response, rc);
    g_string_free(warnbuf, TRUE);
    g_string_free(warnings, TRUE);
    g_free(copy);
    g_free(title);
    g_strfreev(lines);
    /* token/kind ownership moved into rc */
    g_free(token); g_free(kind);
}

/* --------------------------------------------------------- undo & history */

static void undo_force_response(GObject *source, GAsyncResult *res, gpointer data) {
    App *a = data;
    AdwAlertDialog *dlg = ADW_ALERT_DIALOG(source);
    const char *resp = adw_alert_dialog_choose_finish(dlg, res);
    if (response_ok(resp, "force")) {
        a->applying = TRUE;
        b_out[0] = '\0';
        obs_undo(a->blood, 1, (uint8_t *)b_out, sizeof b_out);
        blood_trap_ok("undo");
        a->applying = FALSE;
        handle_outcome(a, b_out);
    }
    g_object_unref(dlg);
}

static void do_undo(App *a) {
    a->applying = TRUE;
    b_out[0] = '\0';
    obs_undo(a->blood, 0, (uint8_t *)b_out, sizeof b_out);
    blood_trap_ok("undo");
    a->applying = FALSE;
    if (g_str_has_prefix(b_out, "result\tconflict\t")) {
        char *copy = g_strdup(b_out);
        GString *details = g_string_new(NULL);
        char **lines = g_strsplit(copy, "\n", -1);
        for (guint i = 0; lines[i] != NULL; i++) {
            if (g_str_has_prefix(lines[i], "undo_conflict\t")) {
                g_string_append_printf(details, "• %s\n", lines[i] + 14);
            } else if (g_str_has_prefix(lines[i], "result\t")) {
                char **p = g_strsplit(lines[i], "\t", -1);
                if (g_strv_length(p) >= 5) g_string_append_printf(details, "%s\n\n", p[4]);
                g_strfreev(p);
            }
        }
        g_strfreev(lines);
        g_free(copy);
        AdwAlertDialog *dlg = ADW_ALERT_DIALOG(adw_alert_dialog_new("External changes detected", NULL));
        adw_alert_dialog_set_body(dlg, details->str);
        adw_alert_dialog_add_responses(dlg, "cancel", "Cancel", "force", "Force undo anyway", NULL);
        adw_alert_dialog_set_response_appearance(dlg, "force", ADW_RESPONSE_DESTRUCTIVE);
        adw_alert_dialog_set_default_response(dlg, "cancel");
        adw_alert_dialog_set_close_response(dlg, "cancel");
        g_object_ref_sink(dlg);
        adw_alert_dialog_choose(dlg, GTK_WIDGET(a->window), NULL, undo_force_response, a);
        g_string_free(details, TRUE);
        return;
    }
    handle_outcome(a, b_out);
}

static void on_history_text(App *a) {
    const char *text = B_simple(a->blood, obs_history, "history");
    show_text_dialog(a, "Change history", text, FALSE, TRUE);
}

/* ----------------------------------------------------------- diagnostics */

typedef struct {
    App *app;
    char *buffer;
} DiagData;

static void diag_thread(GTask *task, gpointer source, gpointer data, GCancellable *cancellable) {
    (void)source;
    (void)data;
    char *buf = g_malloc(BLOOD_OUT_CAP);
    buf[0] = '\0';
    blood_thread_enter();
    int n = obs_diagnostics_bg((uint8_t *)buf, BLOOD_OUT_CAP);
    int trap = blood_last_trap_code();
    blood_thread_leave();
    if (n < 0) g_strlcpy(buf, "Diagnostics could not be collected.", BLOOD_OUT_CAP);
    if (trap != 0) g_strlcpy(buf, "Diagnostics failed with an internal engine error.", BLOOD_OUT_CAP);
    if (g_task_return_error_if_cancelled(task)) {
        g_free(buf);
        return;
    }
    g_task_return_pointer(task, buf, g_free);
}

static void diag_done(GObject *source, GAsyncResult *res, gpointer data) {
    (void)source;
    App *a = data;
    GError *err = NULL;
    char *text = g_task_propagate_pointer(G_TASK(res), &err);
    if (a != NULL) a->diag_running = FALSE;
    if (text != NULL) {
        if (a != NULL && a->window != NULL) show_text_dialog(a, "Diagnostics", text, TRUE, TRUE);
        g_free(text);
    } else if (err != NULL) {
        if (a != NULL && a->window != NULL && !g_error_matches(err, G_IO_ERROR, G_IO_ERROR_CANCELLED)) {
            show_error_dialog(a, "Diagnostics failed", err->message);
        }
        g_error_free(err);
    }
}

static void run_diagnostics_async(App *a) {
    if (a->diag_running) {
        toast(a, "Diagnostics are already running");
        return;
    }
    a->diag_running = TRUE;
    toast(a, "Running read-only diagnostics…");
    GTask *task = g_task_new(NULL, NULL, diag_done, a);
    g_task_set_task_data(task, NULL, NULL);
    g_task_run_in_thread(task, diag_thread);
    g_object_unref(task);
}

/* -------------------------------------------------------- shortcut capture */

static void on_capture_destroy(GtkWidget *w, gpointer data) {
    (void)w;
    App *a = data;
    a->capture_win = NULL;
    a->capture_binding_label = NULL;
    a->capture_apply_btn = NULL;
    g_free(a->capture_id);
    g_free(a->capture_accel);
    a->capture_id = NULL;
    a->capture_accel = NULL;
}

static void capture_close(App *a) {
    if (a->capture_win != NULL) {
        GtkWindow *w = a->capture_win;
        a->capture_win = NULL;
        gtk_window_destroy(w);
    }
}

static gboolean capture_key_pressed(GtkEventControllerKey *controller, guint keyval, guint keycode, GdkModifierType state, gpointer data) {
    (void)controller; (void)keycode;
    App *a = data;
    if (a->capture_win == NULL) return FALSE;
    if (keyval == GDK_KEY_Escape && (state & (GDK_CONTROL_MASK | GDK_ALT_MASK | GDK_SUPER_MASK | GDK_META_MASK)) == 0) {
        capture_close(a);
        return TRUE;
    }
    /* Ignore modifier-only keys and lock keys. */
    switch (keyval) {
        case GDK_KEY_Shift_L: case GDK_KEY_Shift_R:
        case GDK_KEY_Control_L: case GDK_KEY_Control_R:
        case GDK_KEY_Alt_L: case GDK_KEY_Alt_R:
        case GDK_KEY_Super_L: case GDK_KEY_Super_R:
        case GDK_KEY_Meta_L: case GDK_KEY_Meta_R:
        case GDK_KEY_Hyper_L: case GDK_KEY_Hyper_R:
        case GDK_KEY_Caps_Lock: case GDK_KEY_Num_Lock: case GDK_KEY_Scroll_Lock:
        case GDK_KEY_ISO_Level3_Shift: case GDK_KEY_ISO_Level5_Shift:
            return TRUE;
        default:
            break;
    }
    if (keyval == 0) return TRUE;
    GdkModifierType mods = state & gtk_accelerator_get_default_mod_mask();
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wdeprecated-declarations"
    gchar *name = gtk_accelerator_name(keyval, mods);
#pragma GCC diagnostic pop
    if (name == NULL) return TRUE;
    g_free(a->capture_accel);
    a->capture_accel = g_strdup(name);
    g_free(name);
    if (a->capture_binding_label != NULL) {
        gtk_label_set_text(a->capture_binding_label, a->capture_accel);
    }
    if (a->capture_apply_btn != NULL) gtk_widget_set_sensitive(GTK_WIDGET(a->capture_apply_btn), TRUE);
    return TRUE;
}

static void capture_cancel_clicked(GtkButton *btn, gpointer data) {
    (void)btn;
    App *a = data;
    capture_close(a);
}

typedef struct {
    App *a;
    char *id;
    char *accel;
    char *other_id;
} ConflictCtx;

static void conflict_ctx_free(gpointer p) {
    ConflictCtx *c = p;
    if (!c) return;
    g_free(c->id); g_free(c->accel); g_free(c->other_id); g_free(c);
}

static void shortcut_conflict_response(GObject *source, GAsyncResult *res, gpointer data) {
    ConflictCtx *c = data;
    App *a = c->a;
    AdwAlertDialog *dlg = ADW_ALERT_DIALOG(source);
    const char *resp = adw_alert_dialog_choose_finish(dlg, res);
    if (response_ok(resp, "reassign")) {
        const char *out = B_reassign(a->blood, c->id, c->accel, c->other_id);
        if (g_str_has_prefix(out, "ok\t")) {
            const char *msg = strchr(out + 3, '\t');
            toast(a, msg ? msg + 1 : "Shortcut reassignment staged");
            refresh_current_page(a);
            update_status(a);
        } else if (g_str_has_prefix(out, "conflict\t")) {
            show_error_dialog(a, "Still conflicting", out + 9);
        } else if (g_str_has_prefix(out, "error\t")) {
            show_error_dialog(a, "Reassignment failed", out + 6);
        }
    }
    g_object_unref(dlg);
    conflict_ctx_free(c);
}

static void show_shortcut_conflict(App *a, const char *id, const char *accel, const char *out) {
    char *copy = g_strdup(out);
    char **p = g_strsplit(copy, "\t", -1);
    guint n = g_strv_length(p);
    const char *other_id = n > 1 ? p[1] : "";
    const char *other_title = n > 2 ? p[2] : "another action";
    const char *other_owner = n > 3 ? p[3] : "";
    const char *other_accel = n > 4 ? p[4] : accel;
    gboolean writable = n > 5 && p[5][0] == '1';
    char *body = g_strdup_printf("%s is already used by %s (%s).\n\nReassigning releases the other shortcut and stages both changes as one recoverable transaction, reviewed before Apply. Protected or read-only shortcuts cannot be reassigned.", other_accel, other_title, other_owner);
    AdwAlertDialog *dlg = ADW_ALERT_DIALOG(adw_alert_dialog_new("Shortcut already in use", body));
    g_free(body);
    adw_alert_dialog_add_response(dlg, "cancel", "Cancel");
    if (writable) {
        adw_alert_dialog_add_response(dlg, "reassign", "Reassign both");
        adw_alert_dialog_set_response_appearance(dlg, "reassign", ADW_RESPONSE_DESTRUCTIVE);
    }
    adw_alert_dialog_set_default_response(dlg, "cancel");
    adw_alert_dialog_set_close_response(dlg, "cancel");
    g_object_ref_sink(dlg);
    ConflictCtx *c = g_new0(ConflictCtx, 1);
    c->a = a; c->id = g_strdup(id); c->accel = g_strdup(accel); c->other_id = g_strdup(other_id);
    adw_alert_dialog_choose(dlg, GTK_WIDGET(a->window), NULL, shortcut_conflict_response, c);
    g_strfreev(p);
    g_free(copy);
}

static void capture_apply_clicked(GtkButton *btn, gpointer data) {
    (void)btn;
    App *a = data;
    if (a->capture_id == NULL || a->capture_accel == NULL) return;
    char *id = g_strdup(a->capture_id);
    char *accel = g_strdup(a->capture_accel);
    capture_close(a);
    const char *out = B_propose(a->blood, id, accel);
    if (g_str_has_prefix(out, "ok\t")) {
        const char *msg = strchr(out + 3, '\t');
        toast(a, msg ? msg + 1 : "Shortcut staged");
        refresh_current_page(a);
        update_status(a);
    } else if (g_str_has_prefix(out, "conflict\t")) {
        show_shortcut_conflict(a, id, accel, out);
    } else if (g_str_has_prefix(out, "error\t")) {
        show_error_dialog(a, "Shortcut rejected", out + 6);
    }
    g_free(id); g_free(accel);
}

static void capture_clear_clicked(GtkButton *btn, gpointer data) {
    (void)btn;
    App *a = data;
    char *id = g_strdup(a->capture_id ? a->capture_id : "");
    capture_close(a);
    b_out[0] = '\0';
    obs_shortcut_clear(a->blood, (const uint8_t *)id, strlen(id), (uint8_t *)b_out, sizeof b_out);
    blood_trap_ok("shortcut clear");
    if (g_str_has_prefix(b_out, "ok\t")) {
        toast(a, b_out + 3);
        refresh_current_page(a);
        update_status(a);
    } else if (g_str_has_prefix(b_out, "error\t")) {
        show_error_dialog(a, "Shortcut not cleared", b_out + 6);
    }
    g_free(id);
}

static void on_capture_active_changed(GObject *obj, GParamSpec *pspec, gpointer data) {
    (void)pspec;
    App *app = data;
    GtkWindow *w = GTK_WINDOW(obj);
    if (app->capture_win != w) return;
    if (gtk_window_is_active(w)) app->capture_seen_active = TRUE;
    else if (app->capture_seen_active) capture_close(app);
}

static gboolean capture_close_request(GtkWindow *win, gpointer data) {
    (void)win; (void)data;
    return FALSE; /* allow destroy; cleanup happens in destroy */
}

static void open_capture_dialog(App *a, const char *id, const char *title, const char *current, gboolean protected_flag, const char *protected_reason) {
    if (a->capture_win != NULL) capture_close(a);
    if (protected_flag) {
        show_error_dialog(a, "Protected shortcut", protected_reason && *protected_reason ? protected_reason : "This shortcut is read-only.");
        return;
    }
    GtkWindow *win = GTK_WINDOW(gtk_window_new());
    a->capture_win = win;
    g_free(a->capture_id); a->capture_id = g_strdup(id);
    g_free(a->capture_accel); a->capture_accel = NULL;
    gtk_window_set_transient_for(win, GTK_WINDOW(a->window));
    gtk_window_set_modal(win, TRUE);
    gtk_window_set_title(win, "Record shortcut");
    gtk_window_set_default_size(win, 480, -1);
    gtk_window_set_resizable(win, FALSE);
    g_signal_connect(win, "destroy", G_CALLBACK(on_capture_destroy), a);
    g_signal_connect(win, "close-request", G_CALLBACK(capture_close_request), a);
    a->capture_seen_active = FALSE;
    g_signal_connect(win, "notify::is-active", G_CALLBACK(on_capture_active_changed), a);
    GtkWidget *root = gtk_box_new(GTK_ORIENTATION_VERTICAL, 12);
    gtk_widget_set_margin_top(root, 20);
    gtk_widget_set_margin_bottom(root, 16);
    gtk_widget_set_margin_start(root, 20);
    gtk_widget_set_margin_end(root, 20);
    char *heading = g_strdup_printf("Record shortcut for %s", title);
    GtkWidget *hl = gtk_label_new(heading);
    g_free(heading);
    gtk_label_set_xalign(GTK_LABEL(hl), 0.0f);
    gtk_label_set_wrap(GTK_LABEL(hl), TRUE);
    gtk_widget_add_css_class(hl, "title-3");
    gtk_box_append(GTK_BOX(root), hl);
    GtkWidget *bl = gtk_label_new(current && *current ? current : "Press a key combination…");
    a->capture_binding_label = GTK_LABEL(bl);
    gtk_label_set_xalign(GTK_LABEL(bl), 0.0f);
    gtk_widget_add_css_class(bl, "obs-kbd-large");
    gtk_box_append(GTK_BOX(root), bl);
    GtkWidget *hint = gtk_label_new("Press a key combination. Escape cancels. Assign only stages the binding until Apply. Modifier-only keys are ignored.");
    gtk_label_set_xalign(GTK_LABEL(hint), 0.0f);
    gtk_label_set_wrap(GTK_LABEL(hint), TRUE);
    gtk_widget_add_css_class(hint, "dim-label");
    gtk_box_append(GTK_BOX(root), hint);
    GtkWidget *buttons = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);
    gtk_widget_set_halign(buttons, GTK_ALIGN_END);
    gtk_widget_set_margin_top(buttons, 6);
    GtkWidget *clear_btn = gtk_button_new_with_label("Clear binding");
    gtk_widget_add_css_class(clear_btn, "destructive-action");
    g_signal_connect(clear_btn, "clicked", G_CALLBACK(capture_clear_clicked), a);
    GtkWidget *cancel_btn = gtk_button_new_with_label("Cancel");
    g_signal_connect(cancel_btn, "clicked", G_CALLBACK(capture_cancel_clicked), a);
    GtkWidget *apply_btn = gtk_button_new_with_label("Assign");
    gtk_widget_add_css_class(apply_btn, "suggested-action");
    gtk_widget_set_sensitive(apply_btn, FALSE);
    a->capture_apply_btn = GTK_BUTTON(apply_btn);
    g_signal_connect(apply_btn, "clicked", G_CALLBACK(capture_apply_clicked), a);
    gtk_box_append(GTK_BOX(buttons), clear_btn);
    gtk_box_append(GTK_BOX(buttons), cancel_btn);
    gtk_box_append(GTK_BOX(buttons), apply_btn);
    gtk_box_append(GTK_BOX(root), buttons);
    gtk_window_set_child(win, root);
    GtkEventController *kc = gtk_event_controller_key_new();
    gtk_event_controller_set_propagation_phase(kc, GTK_PHASE_CAPTURE);
    g_signal_connect(kc, "key-pressed", G_CALLBACK(capture_key_pressed), a);
    gtk_widget_add_controller(GTK_WIDGET(win), kc);
    gtk_window_present(win);
}

/* --------------------------------------------------------- shortcuts page */

typedef struct {
    char *id, *category, *title, *owner, *scope, *accels, *reason, *desc, *status, *note, *conflicts;
    gboolean is_protected;
} SCInfo;

static void scinfo_free(gpointer p) {
    SCInfo *s = p;
    if (!s) return;
    g_free(s->id); g_free(s->category); g_free(s->title); g_free(s->owner); g_free(s->scope);
    g_free(s->accels); g_free(s->reason); g_free(s->desc); g_free(s->status); g_free(s->note); g_free(s->conflicts);
    g_free(s);
}

static void on_sc_edit_clicked(GtkButton *btn, gpointer data) {
    (void)btn;
    SCInfo *sc = data;
    App *a = g_object_get_data(G_OBJECT(btn), "obs-app");
    open_capture_dialog(a, sc->id, sc->title, sc->accels, sc->is_protected, sc->reason);
}

static void on_sc_clear_clicked(GtkButton *btn, gpointer data) {
    (void)btn;
    SCInfo *sc = data;
    App *a = g_object_get_data(G_OBJECT(btn), "obs-app");
    if (sc->is_protected) {
        show_error_dialog(a, "Protected shortcut", sc->reason);
        return;
    }
    b_out[0] = '\0';
    obs_shortcut_clear(a->blood, (const uint8_t *)sc->id, strlen(sc->id), (uint8_t *)b_out, sizeof b_out);
    blood_trap_ok("shortcut clear");
    if (g_str_has_prefix(b_out, "ok\t")) {
        toast(a, b_out + 3);
        refresh_current_page(a);
        update_status(a);
    } else if (g_str_has_prefix(b_out, "error\t")) {
        show_error_dialog(a, "Shortcut not cleared", b_out + 6);
    }
}

static void on_sc_reset_clicked(GtkButton *btn, gpointer data) {
    (void)btn;
    SCInfo *sc = data;
    App *a = g_object_get_data(G_OBJECT(btn), "obs-app");
    b_out[0] = '\0';
    obs_shortcut_reset(a->blood, (const uint8_t *)sc->id, strlen(sc->id), (uint8_t *)b_out, sizeof b_out);
    blood_trap_ok("shortcut reset");
    if (g_str_has_prefix(b_out, "ok\t")) {
        toast(a, b_out + 3);
        refresh_current_page(a);
        update_status(a);
    } else if (g_str_has_prefix(b_out, "error\t")) {
        show_error_dialog(a, "Shortcut not reset", b_out + 6);
    }
}

static void build_shortcuts(App *a, GtkWidget *page_box, const char *highlight) {
    char *text = g_strdup(B_simple(a->blood, obs_shortcuts, "shortcuts"));
    char **lines = g_strsplit(text, "\n", -1);
    GPtrArray *items = g_ptr_array_new();
    GString *warnings = g_string_new(NULL);
    GPtrArray *conflict_texts = g_ptr_array_new_with_free_func(g_free);
    for (guint i = 0; lines[i] != NULL; i++) {
        if (lines[i][0] == '\0') continue;
        char **p = g_strsplit(lines[i], "\t", -1);
        guint n = g_strv_length(p);
        if (g_strcmp0(p[0], "shortcut") == 0 && n >= 13) {
            SCInfo *s = g_new0(SCInfo, 1);
            s->id = g_strdup(p[1]);
            s->category = g_strdup(p[2]);
            s->title = g_strdup(p[3]);
            s->owner = g_strdup(p[4]);
            s->scope = g_strdup(p[5]);
            s->accels = g_strdup(p[6]);
            s->is_protected = p[7][0] == '1';
            s->reason = g_strdup(p[8]);
            s->desc = g_strdup(p[9]);
            s->status = g_strdup(p[10]);
            s->note = g_strdup(p[11]);
            s->conflicts = g_strdup(p[12]);
            g_ptr_array_add(items, s);
        } else if (g_strcmp0(p[0], "warning") == 0 && n >= 2) {
            if (warnings->len > 0) g_string_append_c(warnings, '\n');
            g_string_append(warnings, p[1]);
        } else if (g_strcmp0(p[0], "conflict") == 0 && n >= 6) {
            g_ptr_array_add(conflict_texts, g_strdup_printf("%s: %s ↔ %s", p[1], p[3], p[5]));
        }
        g_strfreev(p);
    }
    if (conflict_texts->len > 0) {
        GString *b = g_string_new("Shortcut collisions detected: ");
        for (guint i = 0; i < conflict_texts->len; i++) {
            if (i > 0) g_string_append(b, "; ");
            g_string_append(b, g_ptr_array_index(conflict_texts, i));
        }
        AdwBanner *banner = ADW_BANNER(adw_banner_new(""));
        adw_banner_set_use_markup(banner, FALSE);
        adw_banner_set_title(banner, b->str);
        adw_banner_set_revealed(banner, TRUE);
        gtk_box_append(GTK_BOX(page_box), GTK_WIDGET(banner));
        g_string_free(b, TRUE);
    }
    if (warnings->len > 0) {
        GtkWidget *wl = gtk_label_new(warnings->str);
        gtk_label_set_xalign(GTK_LABEL(wl), 0.0f);
        gtk_label_set_wrap(GTK_LABEL(wl), TRUE);
        gtk_label_set_max_width_chars(GTK_LABEL(wl), 96);
        gtk_widget_add_css_class(wl, "dim-label");
        gtk_box_append(GTK_BOX(page_box), wl);
    }
    const char *cats[] = { "Workspaces", "Windows", "GNOME Shell", "Obsidian", "Media keys", "Custom shortcuts", NULL };
    for (int c = 0; cats[c] != NULL; c++) {
        gboolean any = FALSE;
        for (guint i = 0; i < items->len; i++) {
            SCInfo *s = g_ptr_array_index(items, i);
            if (g_strcmp0(s->category, cats[c]) == 0) { any = TRUE; break; }
        }
        if (!any) continue;
        AdwPreferencesGroup *group = ADW_PREFERENCES_GROUP(adw_preferences_group_new());
        group_set_title(group, cats[c]);
        group_set_description(group, "Owner, scope and source are shown for each discoverable binding.");
        for (guint i = 0; i < items->len; i++) {
            SCInfo *s = g_ptr_array_index(items, i);
            if (g_strcmp0(s->category, cats[c]) != 0) continue;
            AdwActionRow *row = ADW_ACTION_ROW(adw_action_row_new());
            adw_preferences_row_set_use_markup(ADW_PREFERENCES_ROW(row), FALSE);
            adw_preferences_row_set_title(ADW_PREFERENCES_ROW(row), s->title);
            GString *sub = g_string_new(NULL);
            g_string_append_printf(sub, "%s · scope: %s", s->owner, s->scope);
            if (s->is_protected) g_string_append_printf(sub, " · protected: %s", s->reason);
            else if (s->desc && *s->desc) g_string_append_printf(sub, " · %s", s->desc);
            if (s->conflicts && *s->conflicts) g_string_append_printf(sub, "\n⚠ Conflicts with: %s", s->conflicts);
            if (s->note && *s->note && g_strcmp0(s->status, "current") != 0) g_string_append_printf(sub, "\nStatus: %s — %s", s->status, s->note);
            adw_preferences_row_set_use_markup(ADW_PREFERENCES_ROW(row), FALSE);
            adw_action_row_set_subtitle(row, sub->str);
            g_string_free(sub, TRUE);
            GtkWidget *suffix = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 6);
            gtk_widget_set_valign(suffix, GTK_ALIGN_CENTER);
            GtkWidget *accel_lbl = gtk_label_new(s->accels && *s->accels ? s->accels : "(none)");
            gtk_widget_add_css_class(accel_lbl, "obs-kbd");
            gtk_label_set_selectable(GTK_LABEL(accel_lbl), FALSE);
            gtk_box_append(GTK_BOX(suffix), accel_lbl);
            if (s->conflicts && *s->conflicts) {
                GtkWidget *warn = gtk_image_new_from_icon_name("dialog-warning-symbolic");
                gtk_widget_add_css_class(warn, "obs-warn");
                gtk_widget_set_tooltip_text(warn, s->conflicts);
                gtk_box_append(GTK_BOX(suffix), warn);
            }
            if (g_strcmp0(s->status, "pending") == 0) {
                GtkWidget *badge = gtk_label_new("Pending");
                gtk_widget_add_css_class(badge, "obs-badge");
                gtk_box_append(GTK_BOX(suffix), badge);
            } else if (g_strcmp0(s->status, "verified") == 0) {
                GtkWidget *badge = gtk_label_new("Verified");
                gtk_widget_add_css_class(badge, "obs-badge-ok");
                gtk_box_append(GTK_BOX(suffix), badge);
            } else if (g_strcmp0(s->status, "conflict") == 0) {
                GtkWidget *badge = gtk_label_new("Conflict");
                gtk_widget_add_css_class(badge, "obs-badge-error");
                gtk_box_append(GTK_BOX(suffix), badge);
            }
            GtkWidget *edit = gtk_button_new_from_icon_name("document-edit-symbolic");
            gtk_widget_add_css_class(edit, "flat");
            gtk_widget_set_tooltip_text(edit, s->is_protected ? s->reason : "Edit shortcut");
            { char *al = g_strdup_printf("Edit shortcut: %s", s->title); set_accessible(edit, al); g_free(al); }
            gtk_widget_set_sensitive(edit, !s->is_protected);
            g_object_set_data(G_OBJECT(edit), "obs-app", a);
            g_signal_connect(edit, "clicked", G_CALLBACK(on_sc_edit_clicked), s);
            gtk_box_append(GTK_BOX(suffix), edit);
            GtkWidget *clear = gtk_button_new_from_icon_name("edit-clear-symbolic");
            gtk_widget_add_css_class(clear, "flat");
            gtk_widget_set_tooltip_text(clear, s->is_protected ? s->reason : "Clear binding");
            { char *al = g_strdup_printf("Clear shortcut binding: %s", s->title); set_accessible(clear, al); g_free(al); }
            gtk_widget_set_sensitive(clear, !s->is_protected && s->accels && *s->accels);
            g_object_set_data(G_OBJECT(clear), "obs-app", a);
            g_signal_connect(clear, "clicked", G_CALLBACK(on_sc_clear_clicked), s);
            gtk_box_append(GTK_BOX(suffix), clear);
            GtkWidget *reset = gtk_button_new_from_icon_name("view-refresh-symbolic");
            gtk_widget_add_css_class(reset, "flat");
            gtk_widget_set_tooltip_text(reset, s->is_protected ? s->reason : "Reset to captured baseline");
            { char *al = g_strdup_printf("Reset shortcut to baseline: %s", s->title); set_accessible(reset, al); g_free(al); }
            gtk_widget_set_sensitive(reset, !s->is_protected);
            g_object_set_data(G_OBJECT(reset), "obs-app", a);
            g_signal_connect(reset, "clicked", G_CALLBACK(on_sc_reset_clicked), s);
            gtk_box_append(GTK_BOX(suffix), reset);
            adw_action_row_add_suffix(row, suffix);
            if (highlight && g_strcmp0(highlight, s->id) == 0) {
                gtk_widget_add_css_class(GTK_WIDGET(row), "obs-highlight");
            }
            g_object_set_data_full(G_OBJECT(row), "obs-sc", s, scinfo_free);
            adw_preferences_group_add(group, GTK_WIDGET(row));
        }
        gtk_box_append(GTK_BOX(page_box), GTK_WIDGET(group));
    }
    g_ptr_array_free(items, FALSE);
    g_ptr_array_free(conflict_texts, TRUE);
    g_string_free(warnings, TRUE);
    g_strfreev(lines);
    g_free(text);
}

/* --------------------------------------------------------- snapshots page */

static void on_snap_create_response(GObject *source, GAsyncResult *res, gpointer data) {
    App *a = data;
    AdwAlertDialog *dlg = ADW_ALERT_DIALOG(source);
    const char *resp = adw_alert_dialog_choose_finish(dlg, res);
    if (response_ok(resp, "create")) {
        GtkWidget *entry = g_object_get_data(G_OBJECT(dlg), "obs-entry");
        const char *label = entry ? gtk_editable_get_text(GTK_EDITABLE(entry)) : "";
        b_out[0] = '\0';
        obs_snapshot_create(a->blood, (const uint8_t *)label, strlen(label), (uint8_t *)b_out, sizeof b_out);
        blood_trap_ok("snapshot create");
        if (g_str_has_prefix(b_out, "ok\t")) {
            char **p = g_strsplit(b_out, "\t", -1);
            toast(a, p[1] ? "Snapshot created" : "Snapshot created");
            g_strfreev(p);
            refresh_current_page(a);
        } else if (g_str_has_prefix(b_out, "error\t")) {
            show_error_dialog(a, "Snapshot not created", b_out + 6);
        }
    }
    g_object_unref(dlg);
}

static void on_snap_create_clicked(GtkButton *btn, gpointer data) {
    (void)btn;
    App *a = data;
    AdwAlertDialog *dlg = ADW_ALERT_DIALOG(adw_alert_dialog_new("Create snapshot", "Optionally name this snapshot. It captures managed settings and shortcuts locally with user-only permissions."));
    GtkWidget *entry = gtk_entry_new();
    gtk_entry_set_placeholder_text(GTK_ENTRY(entry), "Snapshot label (optional)");
    g_object_set_data(G_OBJECT(dlg), "obs-entry", entry);
    adw_alert_dialog_set_extra_child(dlg, entry);
    adw_alert_dialog_add_responses(dlg, "cancel", "Cancel", "create", "Create", NULL);
    adw_alert_dialog_set_response_appearance(dlg, "create", ADW_RESPONSE_SUGGESTED);
    adw_alert_dialog_set_default_response(dlg, "create");
    adw_alert_dialog_set_close_response(dlg, "cancel");
    g_object_ref_sink(dlg);
    adw_alert_dialog_choose(dlg, GTK_WIDGET(a->window), NULL, on_snap_create_response, a);
}

typedef struct {
    App *a;
    char *id;
    char *label;
} SnapActionCtx;

static void snap_action_free(gpointer p) {
    SnapActionCtx *c = p;
    if (!c) return;
    g_free(c->id); g_free(c->label); g_free(c);
}

static void snap_delete_response(GObject *source, GAsyncResult *res, gpointer data) {
    SnapActionCtx *c = data;
    App *a = c->a;
    AdwAlertDialog *dlg = ADW_ALERT_DIALOG(source);
    const char *resp = adw_alert_dialog_choose_finish(dlg, res);
    if (response_ok(resp, "delete")) {
        b_out[0] = '\0';
        obs_snapshot_delete(a->blood, (const uint8_t *)c->id, strlen(c->id), (uint8_t *)b_out, sizeof b_out);
        blood_trap_ok("snapshot delete");
        if (g_str_has_prefix(b_out, "ok\t")) { toast(a, b_out + 3); refresh_current_page(a); }
        else if (g_str_has_prefix(b_out, "error\t")) show_error_dialog(a, "Snapshot not deleted", b_out + 6);
    }
    g_object_unref(dlg);
    snap_action_free(c);
}

static void on_snap_delete_clicked(GtkButton *btn, gpointer data) {
    SnapCtx *sc = data;
    App *a = sc->app;
    b_out[0] = '\0';
    obs_snapshot_detail(a->blood, (const uint8_t *)sc->id, strlen(sc->id), (uint8_t *)b_out, sizeof b_out);
    blood_trap_ok("snapshot detail");
    char *label = g_strdup(sc->id);
    if (g_str_has_prefix(b_out, "detail\t")) {
        char *copy = g_strdup(b_out);
        char *nl = strchr(copy, '\n');
        if (nl) *nl = '\0';
        char **p = g_strsplit(copy, "\t", -1);
        if (g_strv_length(p) > 1) { g_free(label); label = g_strdup(p[1]); }
        g_strfreev(p);
        g_free(copy);
    }
    char *body = g_strdup_printf("Delete snapshot “%s”?\n\nThis removes the local snapshot file. It cannot be undone. The protected adoption baseline cannot be deleted.", label);
    AdwAlertDialog *dlg = ADW_ALERT_DIALOG(adw_alert_dialog_new("Delete snapshot?", body));
    g_free(body);
    adw_alert_dialog_add_responses(dlg, "cancel", "Cancel", "delete", "Delete snapshot", NULL);
    adw_alert_dialog_set_response_appearance(dlg, "delete", ADW_RESPONSE_DESTRUCTIVE);
    adw_alert_dialog_set_default_response(dlg, "cancel");
    adw_alert_dialog_set_close_response(dlg, "cancel");
    g_object_ref_sink(dlg);
    SnapActionCtx *c = g_new0(SnapActionCtx, 1);
    c->a = a; c->id = g_strdup(sc->id); c->label = label;
    adw_alert_dialog_choose(dlg, GTK_WIDGET(a->window), NULL, snap_delete_response, c);
}

static void on_snap_detail_clicked(GtkButton *btn, gpointer data) {
    (void)btn;
    SnapCtx *sc = data;
    App *a = sc->app;
    b_out[0] = '\0';
    obs_snapshot_detail(a->blood, (const uint8_t *)sc->id, strlen(sc->id), (uint8_t *)b_out, sizeof b_out);
    blood_trap_ok("snapshot detail");
    if (g_str_has_prefix(b_out, "error\t")) {
        show_error_dialog(a, "Snapshot details unavailable", b_out + 6);
        return;
    }
    GString *text = g_string_new(NULL);
    char *copy = g_strdup(b_out);
    char **lines = g_strsplit(copy, "\n", -1);
    for (guint i = 0; lines[i] != NULL; i++) {
        char **p = g_strsplit(lines[i], "\t", -1);
        guint n = g_strv_length(p);
        if (g_strcmp0(p[0], "detail") == 0 && n >= 5) {
            g_string_append_printf(text, "%s\n%s · kind: %s\n%s\n\n", p[1], p[2], p[3], p[4]);
        } else if (g_strcmp0(p[0], "meta") == 0 && n >= 2) {
            g_string_append_printf(text, "%s\n\n", p[1]);
        } else if (g_strcmp0(p[0], "item") == 0 && n >= 5) {
            g_string_append_printf(text, "• %s\n    %s  [%s]\n", p[2], p[3], p[4]);
        }
        g_strfreev(p);
    }
    g_strfreev(lines);
    g_free(copy);
    show_text_dialog(a, "Snapshot details", text->str, FALSE, TRUE);
    g_string_free(text, TRUE);
}

static void on_snap_restore_clicked(GtkButton *btn, gpointer data) {
    (void)btn;
    SnapCtx *sc = data;
    App *a = sc->app;
    const char *out = B_arg(a->blood, obs_plan_restore, sc->id, "plan restore");
    show_review_dialog(a, out);
}

static void snap_ctx_free(gpointer p) {
    SnapCtx *c = p;
    if (!c) return;
    g_free(c->id);
    g_free(c);
}

static void build_snapshots_group(App *a, GtkWidget *page_box) {
    AdwPreferencesGroup *group = ADW_PREFERENCES_GROUP(adw_preferences_group_new());
    group_set_title(group, "Snapshots");
    group_set_description(group, "Restores always show a diff review first. Initial adoption and manual snapshots are never auto-deleted.");
    GtkWidget *create = gtk_button_new_with_label("Create snapshot…");
    g_signal_connect(create, "clicked", G_CALLBACK(on_snap_create_clicked), a);
    adw_preferences_group_set_header_suffix(group, create);
    char *text = g_strdup(B_simple(a->blood, obs_snapshots, "snapshots"));
    char **lines = g_strsplit(text, "\n", -1);
    gboolean any = FALSE;
    for (guint i = 0; lines[i] != NULL; i++) {
        if (lines[i][0] == '\0') continue;
        char **p = g_strsplit(lines[i], "\t", -1);
        guint n = g_strv_length(p);
        if (g_strcmp0(p[0], "snapshot") == 0 && n >= 8) {
            any = TRUE;
            AdwActionRow *row = ADW_ACTION_ROW(adw_action_row_new());
            adw_preferences_row_set_use_markup(ADW_PREFERENCES_ROW(row), FALSE);
            char *title = g_strdup_printf("%s%s", p[2], p[5][0] == '1' ? " · Protected" : "");
            adw_preferences_row_set_title(ADW_PREFERENCES_ROW(row), title);
            g_free(title);
            char *sub = g_strdup_printf("%s · %s · %s value(s)\n%s", p[3], p[4], p[6], p[7]);
            adw_action_row_set_subtitle(row, sub);
            g_free(sub);
            GtkWidget *suffix = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 4);
            gtk_widget_set_valign(suffix, GTK_ALIGN_CENTER);
            SnapCtx *sc = g_new0(SnapCtx, 1);
            sc->app = a;
            sc->id = g_strdup(p[1]);
            /* The three buttons share the same context; free on the row. */
            char *al = g_strdup_printf("Snapshot details: %s", p[2]);
            GtkWidget *details = gtk_button_new_with_label("Details");
            set_accessible(details, al);
            g_free(al);
            gtk_widget_add_css_class(details, "flat");
            g_signal_connect(details, "clicked", G_CALLBACK(on_snap_detail_clicked), sc);
            al = g_strdup_printf("Restore snapshot: %s", p[2]);
            GtkWidget *restore = gtk_button_new_with_label("Restore…");
            set_accessible(restore, al);
            g_free(al);
            gtk_widget_add_css_class(restore, "flat");
            g_signal_connect(restore, "clicked", G_CALLBACK(on_snap_restore_clicked), sc);
            GtkWidget *del = gtk_button_new_from_icon_name("user-trash-symbolic");
            gtk_widget_add_css_class(del, "flat");
            al = g_strdup_printf("Delete snapshot: %s", p[2]);
            set_accessible(del, al);
            g_free(al);
            gboolean protected_snap = g_strcmp0(p[4], "adoption") == 0 || p[5][0] == '1';
            gtk_widget_set_sensitive(del, !protected_snap);
            if (protected_snap) gtk_widget_set_tooltip_text(del, "Protected adoption baseline cannot be deleted");
            g_signal_connect(del, "clicked", G_CALLBACK(on_snap_delete_clicked), sc);
            gtk_box_append(GTK_BOX(suffix), details);
            gtk_box_append(GTK_BOX(suffix), restore);
            gtk_box_append(GTK_BOX(suffix), del);
            adw_preferences_row_set_use_markup(ADW_PREFERENCES_ROW(row), FALSE);
            adw_action_row_add_suffix(row, suffix);
            g_object_set_data_full(G_OBJECT(row), "obs-snapctx", sc, snap_ctx_free);
            g_object_set_data(G_OBJECT(details), "obs-snapctx", sc);
            g_object_set_data(G_OBJECT(restore), "obs-snapctx", sc);
            g_object_set_data(G_OBJECT(del), "obs-snapctx", sc);
            adw_preferences_group_add(group, GTK_WIDGET(row));
        }
        g_strfreev(p);
    }
    if (!any) {
        AdwActionRow *row = ADW_ACTION_ROW(adw_action_row_new());
        adw_preferences_row_set_title(ADW_PREFERENCES_ROW(row), "No snapshots");
        adw_action_row_set_subtitle(row, "Create a snapshot to capture the current managed settings.");
        adw_preferences_group_add(group, GTK_WIDGET(row));
    }
    g_strfreev(lines);
    g_free(text);
    gtk_box_append(GTK_BOX(page_box), GTK_WIDGET(group));
}

/* ----------------------------------------------------------- actions */

static void refresh_current_page(App *a);
static void update_status(App *a);

static void on_backup_action(App *a, const char *id) {
    if (g_strcmp0(id, "backup.create_snapshot") == 0) {
        on_snap_create_clicked(NULL, a);
    } else if (g_strcmp0(id, "backup.export_settings") == 0) {
        choose_filtered_path(a, "Export Obsidian Settings manifest", FALSE, "obsidian-settings-export.json", TRUE, on_export_chosen, a);
    } else if (g_strcmp0(id, "backup.import_settings") == 0) {
        start_import_chooser(a);
    } else if (g_strcmp0(id, "backup.export_shortcuts") == 0) {
        choose_filtered_path(a, "Export shortcut reference", FALSE, "obsidian-shortcuts.txt", TRUE, on_shortcuts_export_chosen, a);
    } else if (g_strcmp0(id, "backup.reset_all") == 0) {
        const char *out = B_simple(a->blood, obs_plan_reset_all, "plan reset all");
        show_review_dialog(a, out);
    } else if (g_strcmp0(id, "backup.undo") == 0) {
        /* Undo runs directly with conflict confirmation; no destructive overwrite without review. */
        do_undo(a);
    } else if (g_strcmp0(id, "backup.history") == 0) {
        on_history_text(a);
    } else if (g_strcmp0(id, "backup.recover") == 0) {
        const char *out = B_simple(a->blood, obs_plan_recover, "plan recover");
        show_review_dialog(a, out);
    }
}

/* Import chooser callback forward */
static void on_import_chosen(GObject *source, GAsyncResult *res, gpointer data) {
    App *a = data;
    GError *err = NULL;
    GFile *file = gtk_file_dialog_open_finish(GTK_FILE_DIALOG(source), res, &err);
    if (file == NULL) {
        if (err) g_error_free(err);
        return;
    }
    char *path = g_file_get_path(file);
    g_object_unref(file);
    if (path == NULL) return;
    const char *out = B_arg(a->blood, obs_plan_import, path, "plan import");
    show_review_dialog(a, out);
    g_free(path);
}

static void start_import_chooser(App *a) {
    if (a->file_dialog == NULL) a->file_dialog = gtk_file_dialog_new();
    GtkFileDialog *dlg = a->file_dialog;
    gtk_file_dialog_set_title(dlg, "Import Obsidian Settings manifest");
    gtk_file_dialog_set_modal(dlg, TRUE);
    gtk_file_dialog_set_filters(dlg, NULL);
    gtk_file_dialog_open(dlg, GTK_WINDOW(a->window), NULL, on_import_chosen, a);
}

static void on_action_response(App *a, const char *out) {
    if (g_str_has_prefix(out, "ok\t")) {
        toast(a, out + 3);
        refresh_current_page(a);
        update_status(a);
    } else if (g_str_has_prefix(out, "clipboard\t")) {
        GdkClipboard *cb = gdk_display_get_clipboard(gdk_display_get_default());
        gdk_clipboard_set_text(cb, out + 10);
        toast(a, "Diagnostic summary copied to clipboard");
    } else if (g_str_has_prefix(out, "text\t")) {
        /* handled by caller for previews */
    } else if (g_str_has_prefix(out, "error\t")) {
        show_error_dialog(a, "Action failed", out + 6);
    }
}

static void on_action_clicked(GtkButton *btn, gpointer data) {
    RowCtx *ctx = data;
    App *a = ctx->app;
    const char *id = ctx->id;
    if (g_strcmp0(id, "overview.run_diagnostics") == 0) {
        run_diagnostics_async(a);
        return;
    }
    if (g_strcmp0(id, "overview.history") == 0) {
        on_history_text(a);
        return;
    }
    if (g_strcmp0(id, "terminal.open_test") == 0) {
        const char *out = B_action(a->blood, "terminal.open_test", "");
        on_action_response(a, out);
        return;
    }
    if (g_strcmp0(id, "overview.copy_diagnostics") == 0) {
        const char *out = B_action(a->blood, "overview.copy_diagnostics", "");
        on_action_response(a, out);
        return;
    }
    if (g_strcmp0(id, "performance.battery_preset") == 0) {
        const char *out = B_action(a->blood, "performance.battery_preset", "");
        on_action_response(a, out);
        return;
    }
    if (g_strcmp0(id, "backup.import_settings") == 0) {
        start_import_chooser(a);
        return;
    }
    if (g_str_has_prefix(id, "backup.")) {
        on_backup_action(a, id);
        return;
    }
    on_action_response(a, B_action(a->blood, id, ""));
}

/* --------------------------------------------------------- row rendering */

static void on_nav_button_clicked(GtkButton *b, gpointer data) {
    (void)data;
    App *a = g_object_get_data(G_OBJECT(b), "obs-app");
    const char *page = g_object_get_data(G_OBJECT(b), "obs-nav");
    if (a != NULL && page != NULL) navigate_to(a, page, NULL);
}

static void on_link_button_clicked(GtkButton *b, gpointer data) {
    (void)data;
    App *a = g_object_get_data(G_OBJECT(b), "obs-app");
    const char *extra = g_object_get_data(G_OBJECT(b), "obs-extra");
    if (a == NULL || extra == NULL) return;
    if (g_str_has_prefix(extra, "nav:")) {
        navigate_to(a, extra + 4, NULL);
    } else if (g_str_has_prefix(extra, "settings:")) {
        const char *out = B_action(a->blood, "settings.open", extra + 9);
        on_action_response(a, out);
    }
}

static GtkWidget *make_suffix_label(const char *text, const char *css_class) {
    GtkWidget *l = gtk_label_new(text ? text : "");
    gtk_label_set_wrap(GTK_LABEL(l), TRUE);
    gtk_label_set_max_width_chars(GTK_LABEL(l), 40);
    gtk_label_set_xalign(GTK_LABEL(l), 1.0f);
    gtk_widget_set_valign(l, GTK_ALIGN_CENTER);
    if (css_class) gtk_widget_add_css_class(l, css_class);
    return l;
}

static GtkWidget *render_setting_row(App *a, AdwPreferencesGroup *group, char **f, guint n, const char *page, const char *highlight) {
    const char *id = field(f, n, 1);
    const char *kind = field(f, n, 2);
    const char *title = field(f, n, 3);
    const char *desc = field(f, n, 4);
    const char *value = field(f, n, 5);
    const char *status = field(f, n, 8);
    const char *writable_s = field(f, n, 9);
    int minv = atoi(field(f, n, 10));
    int maxv = atoi(field(f, n, 11));
    int stepv = atoi(field(f, n, 12));
    const char *options = field(f, n, 13);
    const char *unit = field(f, n, 14);
    const char *scope = field(f, n, 15);
    const char *error = field(f, n, 16);
    const char *extra = field(f, n, 17);
    gboolean writable = writable_s[0] == '1';
    GString *sub = g_string_new(desc ? desc : "");
    if (error && *error) {
        g_string_append_printf(sub, "\n⚠ %s", error);
    } else if (scope && *scope && g_strcmp0(kind, "metric") != 0 && g_strcmp0(kind, "component") != 0) {
        g_string_append_printf(sub, "\nApplies: %s%s%s", scope, unit && *unit ? " · unit: " : "", unit && *unit ? unit : "");
    }
    GtkWidget *row = NULL;
    if (g_strcmp0(kind, "bool") == 0) {
        AdwSwitchRow *sr = ADW_SWITCH_ROW(adw_switch_row_new());
        row = GTK_WIDGET(sr);
        adw_preferences_row_set_use_markup(ADW_PREFERENCES_ROW(sr), FALSE);
        adw_preferences_row_set_title(ADW_PREFERENCES_ROW(sr), title);
        adw_action_row_set_subtitle(ADW_ACTION_ROW(sr), sub->str);
        RowCtx *ctx = row_ctx_new(a, id, row);
        ctx->loading = TRUE;
        adw_switch_row_set_active(sr, g_strcmp0(value, "true") == 0);
        ctx->loading = FALSE;
        gtk_widget_set_sensitive(row, writable);
        g_object_set_data_full(G_OBJECT(row), "obs-ctx", ctx, row_ctx_free);
        g_signal_connect(sr, "notify::active", G_CALLBACK(on_switch_active), ctx);
    } else if (g_strcmp0(kind, "int") == 0) {
        int val = atoi(value);
        if (maxv < minv) { maxv = minv + 100; }
        if (stepv <= 0) stepv = 1;
        AdwActionRow *ar = ADW_ACTION_ROW(adw_action_row_new());
        row = GTK_WIDGET(ar);
        adw_preferences_row_set_use_markup(ADW_PREFERENCES_ROW(ar), FALSE);
        adw_preferences_row_set_title(ADW_PREFERENCES_ROW(ar), title);
        adw_action_row_set_subtitle(ar, sub->str);
        GtkWidget *sb = gtk_spin_button_new_with_range((double)minv, (double)maxv, (double)stepv);
        gtk_spin_button_set_digits(GTK_SPIN_BUTTON(sb), 0);
        gtk_spin_button_set_numeric(GTK_SPIN_BUTTON(sb), TRUE);
        gtk_spin_button_set_value(GTK_SPIN_BUTTON(sb), (double)val);
        gtk_editable_set_width_chars(GTK_EDITABLE(sb), 6);
        gtk_editable_set_alignment(GTK_EDITABLE(sb), 1.0f);
        gtk_widget_set_valign(sb, GTK_ALIGN_CENTER);
        set_accessible(sb, title);
        RowCtx *ctx = row_ctx_new(a, id, row);
        g_object_set_data_full(G_OBJECT(row), "obs-ctx", ctx, row_ctx_free);
        g_signal_connect(sb, "value-changed", G_CALLBACK(on_spinbutton_changed), ctx);
        gtk_widget_set_sensitive(sb, writable);
        adw_action_row_add_suffix(ar, sb);
    } else if (g_strcmp0(kind, "enum") == 0) {
        AdwActionRow *ar = ADW_ACTION_ROW(adw_action_row_new());
        row = GTK_WIDGET(ar);
        adw_preferences_row_set_use_markup(ADW_PREFERENCES_ROW(ar), FALSE);
        adw_preferences_row_set_title(ADW_PREFERENCES_ROW(ar), title);
        adw_action_row_set_subtitle(ar, sub->str);
        char **opts = g_strsplit(options && *options ? options : value, ",", -1);
        guint on = 0;
        for (guint i = 0; opts[i] != NULL; i++) {
            if (g_strcmp0(opts[i], value) == 0) on = i;
        }
        const char *const *optv = (const char *const *)opts;
        GtkWidget *dd = gtk_drop_down_new_from_strings(optv);
        set_accessible(dd, title);
        gtk_drop_down_set_selected(GTK_DROP_DOWN(dd), on);
        gtk_widget_set_valign(dd, GTK_ALIGN_CENTER);
        RowCtx *ctx = row_ctx_new(a, id, row);
        ctx->loading = TRUE;
        g_object_set_data_full(G_OBJECT(row), "obs-ctx", ctx, row_ctx_free);
        g_signal_connect(dd, "notify::selected", G_CALLBACK(on_dropdown_selected), ctx);
        ctx->loading = FALSE;
        gtk_widget_set_sensitive(dd, writable);
        adw_action_row_add_suffix(ar, dd);
        g_strfreev(opts);
    } else if (g_strcmp0(kind, "font") == 0) {
        AdwActionRow *ar = ADW_ACTION_ROW(adw_action_row_new());
        row = GTK_WIDGET(ar);
        adw_preferences_row_set_use_markup(ADW_PREFERENCES_ROW(ar), FALSE);
        adw_preferences_row_set_title(ADW_PREFERENCES_ROW(ar), title);
        adw_action_row_set_subtitle(ar, sub->str);
        GtkFontDialog *fd = gtk_font_dialog_new();
        gtk_font_dialog_set_title(fd, "Choose font");
        gtk_font_dialog_set_modal(fd, TRUE);
        GtkWidget *fb = gtk_font_dialog_button_new(fd); /* takes ownership of fd */
        set_accessible(fb, title);
        PangoFontDescription *pfd = pango_font_description_from_string(value);
        gtk_font_dialog_button_set_font_desc(GTK_FONT_DIALOG_BUTTON(fb), pfd);
        pango_font_description_free(pfd);
        gtk_widget_set_valign(fb, GTK_ALIGN_CENTER);
        RowCtx *ctx = row_ctx_new(a, id, row);
        g_object_set_data_full(G_OBJECT(row), "obs-ctx", ctx, row_ctx_free);
        g_signal_connect(fb, "notify::font-desc", G_CALLBACK(on_font_changed), ctx);
        gtk_widget_set_sensitive(fb, writable);
        adw_action_row_add_suffix(ar, fb);
    } else if (g_strcmp0(kind, "color") == 0) {
        AdwActionRow *ar = ADW_ACTION_ROW(adw_action_row_new());
        row = GTK_WIDGET(ar);
        adw_preferences_row_set_use_markup(ADW_PREFERENCES_ROW(ar), FALSE);
        adw_preferences_row_set_title(ADW_PREFERENCES_ROW(ar), title);
        adw_action_row_set_subtitle(ar, sub->str);
        GdkRGBA rgba;
        if (!gdk_rgba_parse(&rgba, value && *value ? value : "#808080")) {
            rgba.red = 0.5; rgba.green = 0.5; rgba.blue = 0.5; rgba.alpha = 1.0;
        }
        GtkColorDialog *cd = gtk_color_dialog_new();
        gtk_color_dialog_set_title(cd, "Choose colour");
        gtk_color_dialog_set_modal(cd, TRUE);
        GtkWidget *cb = gtk_color_dialog_button_new(cd); /* takes ownership of cd */
        set_accessible(cb, title);
        gtk_color_dialog_button_set_rgba(GTK_COLOR_DIALOG_BUTTON(cb), &rgba);
        gtk_widget_set_valign(cb, GTK_ALIGN_CENTER);
        GtkWidget *hex = make_suffix_label(value, "obs-kbd");
        RowCtx *ctx = row_ctx_new(a, id, row);
        g_object_set_data_full(G_OBJECT(row), "obs-ctx", ctx, row_ctx_free);
        g_signal_connect(cb, "notify::rgba", G_CALLBACK(on_color_changed), ctx);
        gtk_widget_set_sensitive(cb, writable);
        adw_action_row_add_suffix(ar, hex);
        adw_action_row_add_suffix(ar, cb);
    } else if (g_strcmp0(kind, "string") == 0) {
        AdwEntryRow *er = ADW_ENTRY_ROW(adw_entry_row_new());
        row = GTK_WIDGET(er);
        adw_preferences_row_set_use_markup(ADW_PREFERENCES_ROW(er), FALSE);
        adw_preferences_row_set_title(ADW_PREFERENCES_ROW(er), title);
        adw_entry_row_set_show_apply_button(er, TRUE);
        gtk_editable_set_text(GTK_EDITABLE(er), value);
        RowCtx *ctx = row_ctx_new(a, id, row);
        g_object_set_data_full(G_OBJECT(row), "obs-ctx", ctx, row_ctx_free);
        g_signal_connect(er, "apply", G_CALLBACK(on_entry_apply), ctx);
        gtk_widget_set_sensitive(row, writable);
    } else if (g_strcmp0(kind, "readout") == 0) {
        AdwActionRow *ar = ADW_ACTION_ROW(adw_action_row_new());
        row = GTK_WIDGET(ar);
        adw_preferences_row_set_use_markup(ADW_PREFERENCES_ROW(ar), FALSE);
        adw_preferences_row_set_title(ADW_PREFERENCES_ROW(ar), title);
        adw_action_row_set_subtitle(ar, sub->str);
        GtkWidget *vl = make_suffix_label(value && *value ? value : "—", g_strcmp0(status, "unavailable") == 0 ? "obs-unavailable" : "dim-label");
        adw_action_row_add_suffix(ar, vl);
        gtk_list_box_row_set_activatable(GTK_LIST_BOX_ROW(ar), FALSE);
    } else if (g_strcmp0(kind, "metric") == 0) {
        AdwActionRow *ar = ADW_ACTION_ROW(adw_action_row_new());
        row = GTK_WIDGET(ar);
        adw_preferences_row_set_use_markup(ADW_PREFERENCES_ROW(ar), FALSE);
        adw_preferences_row_set_title(ADW_PREFERENCES_ROW(ar), title);
        adw_action_row_set_subtitle(ar, desc);
        GtkWidget *vl = make_suffix_label(value, "obs-metric-value");
        adw_action_row_add_suffix(ar, vl);
        gtk_list_box_row_set_activatable(GTK_LIST_BOX_ROW(ar), FALSE);
    } else if (g_strcmp0(kind, "component") == 0) {
        AdwActionRow *ar = ADW_ACTION_ROW(adw_action_row_new());
        row = GTK_WIDGET(ar);
        adw_preferences_row_set_use_markup(ADW_PREFERENCES_ROW(ar), FALSE);
        adw_preferences_row_set_title(ADW_PREFERENCES_ROW(ar), title);
        adw_action_row_set_subtitle(ar, desc);
        const char *icon = "emblem-ok-symbolic";
        const char *css = "obs-ok";
        if (g_strcmp0(status, "warn") == 0) { icon = "dialog-warning-symbolic"; css = "obs-warn"; }
        else if (g_strcmp0(status, "error") == 0) { icon = "dialog-error-symbolic"; css = "obs-error"; }
        else if (g_strcmp0(status, "unavailable") == 0) { icon = "action-unavailable-symbolic"; css = "obs-muted"; }
        GtkWidget *img = gtk_image_new_from_icon_name(icon);
        gtk_widget_add_css_class(img, css);
        adw_action_row_add_prefix(ar, img);
        GtkWidget *suffix = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);
        gtk_widget_set_valign(suffix, GTK_ALIGN_CENTER);
        GtkWidget *vl = make_suffix_label(value, NULL);
        gtk_label_set_max_width_chars(GTK_LABEL(vl), 36);
        gtk_box_append(GTK_BOX(suffix), vl);
        if (extra && g_str_has_prefix(extra, "nav:")) {
            GtkWidget *open = gtk_button_new_with_label("Open");
            set_accessible(open, title);
            gtk_widget_add_css_class(open, "flat");
            g_object_set_data(G_OBJECT(open), "obs-app", a);
            g_object_set_data_full(G_OBJECT(open), "obs-nav", g_strdup(extra + 4), g_free);
            g_signal_connect(open, "clicked", G_CALLBACK(on_nav_button_clicked), NULL);
            gtk_box_append(GTK_BOX(suffix), open);
        }
        adw_action_row_add_suffix(ar, suffix);
        gtk_list_box_row_set_activatable(GTK_LIST_BOX_ROW(ar), FALSE);
    } else if (g_strcmp0(kind, "action") == 0) {
        AdwActionRow *ar = ADW_ACTION_ROW(adw_action_row_new());
        row = GTK_WIDGET(ar);
        adw_preferences_row_set_use_markup(ADW_PREFERENCES_ROW(ar), FALSE);
        adw_preferences_row_set_title(ADW_PREFERENCES_ROW(ar), title);
        adw_action_row_set_subtitle(ar, desc);
        const char *label = "Run";
        if (g_strcmp0(id, "overview.run_diagnostics") == 0) label = "Run";
        else if (g_strcmp0(id, "overview.copy_diagnostics") == 0) label = "Copy";
        else if (g_strcmp0(id, "overview.open_config") == 0 || g_strcmp0(id, "overview.open_repo") == 0) label = "Open";
        else if (g_strcmp0(id, "overview.history") == 0 || g_strcmp0(id, "backup.history") == 0) label = "View";
        else if (g_strcmp0(id, "terminal.open_test") == 0) label = "Open";
        else if (g_strcmp0(id, "performance.battery_preset") == 0) label = "Stage";
        else if (g_strcmp0(id, "backup.create_snapshot") == 0) label = "Create…";
        else if (g_strcmp0(id, "backup.export_settings") == 0 || g_strcmp0(id, "backup.export_shortcuts") == 0) label = "Export…";
        else if (g_strcmp0(id, "backup.import_settings") == 0) label = "Import…";
        else if (g_strcmp0(id, "backup.reset_all") == 0 || g_strcmp0(id, "backup.recover") == 0) label = "Review…";
        else if (g_strcmp0(id, "backup.undo") == 0) label = "Undo…";
        GtkWidget *btn = gtk_button_new_with_label(label);
        set_accessible(btn, title);
        gtk_widget_set_valign(btn, GTK_ALIGN_CENTER);
        RowCtx *ctx = row_ctx_new(a, id, row);
        g_object_set_data_full(G_OBJECT(row), "obs-ctx", ctx, row_ctx_free);
        g_object_set_data(G_OBJECT(btn), "obs-app", a);
        g_signal_connect(btn, "clicked", G_CALLBACK(on_action_clicked), ctx);
        adw_action_row_add_suffix(ar, btn);
    } else if (g_strcmp0(kind, "link") == 0) {
        AdwActionRow *ar = ADW_ACTION_ROW(adw_action_row_new());
        row = GTK_WIDGET(ar);
        adw_preferences_row_set_use_markup(ADW_PREFERENCES_ROW(ar), FALSE);
        adw_preferences_row_set_title(ADW_PREFERENCES_ROW(ar), title);
        adw_action_row_set_subtitle(ar, desc);
        const char *label = "Open";
        if (extra && g_str_has_prefix(extra, "settings:")) label = "Open GNOME Settings";
        GtkWidget *btn = gtk_button_new_with_label(label);
        set_accessible(btn, title);
        gtk_widget_set_valign(btn, GTK_ALIGN_CENTER);
        g_object_set_data(G_OBJECT(btn), "obs-app", a);
        g_object_set_data_full(G_OBJECT(btn), "obs-extra", g_strdup(extra ? extra : ""), g_free);
        g_object_set_data_full(G_OBJECT(btn), "obs-page", g_strdup(page), g_free);
        g_signal_connect(btn, "clicked", G_CALLBACK(on_link_button_clicked), NULL);
        adw_action_row_add_suffix(ar, btn);
    } else {
        AdwActionRow *ar = ADW_ACTION_ROW(adw_action_row_new());
        row = GTK_WIDGET(ar);
        adw_preferences_row_set_use_markup(ADW_PREFERENCES_ROW(ar), FALSE);
        adw_preferences_row_set_title(ADW_PREFERENCES_ROW(ar), title);
        adw_action_row_set_subtitle(ar, desc);
    }
    g_string_free(sub, TRUE);
    if (row == NULL) return NULL;
    adw_preferences_row_set_use_markup(ADW_PREFERENCES_ROW(row), FALSE);
    if (g_strcmp0(status, "pending") == 0) gtk_widget_add_css_class(row, "obs-pending-row");
    else if (g_strcmp0(status, "conflict") == 0) gtk_widget_add_css_class(row, "obs-conflict-row");
    if (g_strcmp0(status, "unavailable") == 0) gtk_widget_add_css_class(row, "obs-unavailable-row");
    if (highlight && *highlight && g_strcmp0(highlight, id) == 0) {
        gtk_widget_add_css_class(row, "obs-highlight");
    }
    adw_preferences_group_add(group, row);
    return row;
}

/* --------------------------------------------------------- previews */

static void draw_media_preview(GtkDrawingArea *area, cairo_t *cr, int width, int height, gpointer data) {
    (void)area; (void)data;
    double w = width, h = height;
    cairo_set_source_rgb(cr, 0.082, 0.082, 0.082);
    cairo_rectangle(cr, 0, 0, w, h);
    cairo_fill(cr);
    const int bars = 40;
    double gap = 4.0;
    double bw = (w - 32.0 - gap * (bars - 1)) / bars;
    if (bw < 2.0) bw = 2.0;
    for (int i = 0; i < bars; i++) {
        double t = (double)i / (double)(bars - 1);
        double v = 0.18 + 0.55 * fabs(sin(t * 9.0 + 0.7)) * (0.55 + 0.45 * fabs(sin(t * 23.0 + 1.3)));
        double bh = (h - 24.0) * v;
        if (bh < 3.0) bh = 3.0;
        double x = 16.0 + i * (bw + gap);
        double y = h - 12.0 - bh;
        cairo_set_source_rgba(cr, 0.96, 0.96, 0.96, 0.85);
        cairo_rectangle(cr, x, y, bw, bh);
        cairo_fill(cr);
    }
}

static void build_media_preview(App *a, GtkWidget *page_box) {
    AdwPreferencesGroup *group = ADW_PREFERENCES_GROUP(adw_preferences_group_new());
    group_set_title(group, "Preview (schematic — not live audio)");
    group_set_description(group, "Illustrative static bars only. This preview is not connected to Spotify, CAVA or any audio source, and no audio is captured or saved.");
    GtkWidget *area = gtk_drawing_area_new();
    gtk_widget_set_size_request(area, -1, 96);
    gtk_widget_set_hexpand(area, TRUE);
    gtk_drawing_area_set_draw_func(GTK_DRAWING_AREA(area), draw_media_preview, NULL, NULL);
    AdwActionRow *row = ADW_ACTION_ROW(adw_action_row_new());
    adw_preferences_row_set_use_markup(ADW_PREFERENCES_ROW(row), FALSE);
    adw_preferences_row_set_title(ADW_PREFERENCES_ROW(row), "Schematic spectrum");
    adw_action_row_set_subtitle(row, "Preview-only illustration; actual CAVA output appears only while the media overlay is open.");
    /* Put the drawing area inside a plain holder row via a box suffix is too narrow;
     * use a preferences row with the drawing as a tall suffix. */
    gtk_widget_set_size_request(area, 320, 96);
    gtk_widget_set_valign(area, GTK_ALIGN_CENTER);
    adw_action_row_add_suffix(row, area);
    adw_preferences_group_add(group, GTK_WIDGET(row));
    (void)a;
    gtk_box_append(GTK_BOX(page_box), GTK_WIDGET(group));
}

static void update_terminal_preview_css(App *a, const char *font, const char *fg, const char *bg) {
    if (a->preview_css == NULL) return;
    char family[96] = "JetBrains Mono";
    int size = 11;
    if (font && *font) {
        char *copy = g_strdup(font);
        char *last_space = strrchr(copy, ' ');
        int parsed = 0;
        if (last_space != NULL) {
            parsed = atoi(last_space + 1);
            if (parsed >= 6 && parsed <= 48) {
                *last_space = '\0';
                size = parsed;
            }
        }
        if (*copy) {
            g_strlcpy(family, copy, sizeof family);
        }
        g_free(copy);
    }
    char clean_family[96];
    size_t j = 0;
    for (size_t i = 0; family[i] != '\0' && j + 1 < sizeof clean_family; i++) {
        char c = family[i];
        if (c == '"' || c == '\\' || c == ';' || c == '{' || c == '}' || c == '<' || c == '>' || c == '\n' || c == '\r') continue;
        clean_family[j++] = c;
    }
    clean_family[j] = '\0';
    if (clean_family[0] == '\0') g_strlcpy(clean_family, "JetBrains Mono", sizeof clean_family);
    const char *use_fg = (fg && g_str_has_prefix(fg, "#") && strlen(fg) == 7) ? fg : "#f5f5f5";
    const char *use_bg = (bg && g_str_has_prefix(bg, "#") && strlen(bg) == 7) ? bg : "#080808";
    char *css = g_strdup_printf(
        "#obs-terminal-preview { font-family: \"%s\"; font-size: %dpt; color: %s; background-color: %s; "
        "padding: 14px; border-radius: 10px; border: 1px solid #383838; }",
        clean_family, size, use_fg, use_bg);
    gtk_css_provider_load_from_data(a->preview_css, css, -1);
    g_free(css);
}

static char *find_setting_field(GPtrArray *lines, const char *id, guint idx) {
    for (guint i = 0; i < lines->len; i++) {
        PLine *pl = g_ptr_array_index(lines, i);
        if (g_strcmp0(pl->kind, "setting") != 0) continue;
        if (g_strcmp0(field(pl->fields, pl->nfields, 1), id) == 0) {
            return g_strdup(field(pl->fields, pl->nfields, idx));
        }
    }
    return NULL;
}

static void build_terminal_preview(App *a, GtkWidget *page_box, GPtrArray *lines) {
    AdwPreferencesGroup *group = ADW_PREFERENCES_GROUP(adw_preferences_group_new());
    group_set_title(group, "Preview");
    group_set_description(group, "Preview-only illustrations. The Debian Fastfetch banner is captured read-only from the installed Fastfetch with a bounded fixed invocation; the typography sample uses the active profile values.");
    char *font = find_setting_field(lines, "terminal.font", 5);
    char *fg = find_setting_field(lines, "terminal.foreground", 5);
    char *bg = find_setting_field(lines, "terminal.background", 5);
    update_terminal_preview_css(a, font ? font : "", fg ? fg : "", bg ? bg : "");
    GtkWidget *sample = gtk_label_new("user@debian ~ $ fastfetch\nuser@debian ~ $ █");
    gtk_widget_set_name(sample, "obs-terminal-preview");
    gtk_label_set_xalign(GTK_LABEL(sample), 0.0f);
    gtk_label_set_selectable(GTK_LABEL(sample), FALSE);
    gtk_widget_set_halign(sample, GTK_ALIGN_FILL);
    gtk_widget_set_margin_top(sample, 8);
    gtk_widget_set_margin_bottom(sample, 8);
    gtk_widget_set_margin_start(sample, 2);
    gtk_widget_set_margin_end(sample, 2);
    AdwActionRow *row = ADW_ACTION_ROW(adw_action_row_new());
    adw_preferences_row_set_use_markup(ADW_PREFERENCES_ROW(row), FALSE);
    adw_preferences_row_set_title(ADW_PREFERENCES_ROW(row), "Typography & colour preview (illustrative)");
    adw_action_row_set_subtitle(row, "Uses the staged/current GNOME Terminal fallback profile font and foreground/background values; primary Kitty uses its own kitty.conf palette.");
    gtk_widget_set_size_request(sample, 340, 84);
    gtk_widget_set_valign(sample, GTK_ALIGN_CENTER);
    adw_action_row_add_suffix(row, sample);
    adw_preferences_group_add(group, GTK_WIDGET(row));
    gtk_box_append(GTK_BOX(page_box), GTK_WIDGET(group));

    GtkWidget *card = gtk_box_new(GTK_ORIENTATION_VERTICAL, 8);
    gtk_widget_add_css_class(card, "obs-card");
    GtkWidget *head = gtk_label_new("Debian Fastfetch banner (read-only)");
    gtk_label_set_xalign(GTK_LABEL(head), 0.0f);
    gtk_widget_add_css_class(head, "title-4");
    gtk_box_append(GTK_BOX(card), head);

    const char *logo_out = B_action(a->blood, "terminal.debian_logo", "");
    if (g_str_has_prefix(logo_out, "text\t")) {
        GtkWidget *desc = gtk_label_new("Captured from: fastfetch --logo debian --structure os:kernel:de:wm:cpu:gpu:memory:uptime (Debian logo + compact system summary; no username or hostname fields).");
        gtk_label_set_xalign(GTK_LABEL(desc), 0.0f);
        gtk_label_set_wrap(GTK_LABEL(desc), TRUE);
        gtk_widget_add_css_class(desc, "dim-label");
        gtk_box_append(GTK_BOX(card), desc);
        GtkWidget *logo = gtk_label_new(logo_out + 5);
        gtk_label_set_xalign(GTK_LABEL(logo), 0.0f);
        gtk_label_set_yalign(GTK_LABEL(logo), 0.0f);
        gtk_widget_set_name(logo, "obs-terminal-logo");
        gtk_widget_add_css_class(logo, "obs-mono-preview");
        gtk_label_set_selectable(GTK_LABEL(logo), FALSE);
        GtkWidget *sw = gtk_scrolled_window_new();
        gtk_scrolled_window_set_policy(GTK_SCROLLED_WINDOW(sw), GTK_POLICY_AUTOMATIC, GTK_POLICY_AUTOMATIC);
        gtk_scrolled_window_set_child(GTK_SCROLLED_WINDOW(sw), logo);
        gtk_widget_set_size_request(sw, 600, 300);
        gtk_widget_set_hexpand(sw, TRUE);
        gtk_box_append(GTK_BOX(card), sw);
    } else {
        GtkWidget *err = gtk_label_new(g_str_has_prefix(logo_out, "error\t") ? logo_out + 6 : "Unavailable");
        gtk_label_set_xalign(GTK_LABEL(err), 0.0f);
        gtk_label_set_wrap(GTK_LABEL(err), TRUE);
        gtk_widget_add_css_class(err, "obs-unavailable");
        gtk_box_append(GTK_BOX(card), err);
    }
    gtk_box_append(GTK_BOX(page_box), card);
    g_free(font); g_free(fg); g_free(bg);
}

static void on_wallpaper_choose_clicked(GtkButton *btn, gpointer data) {
    (void)btn;
    App *a = data;
    choose_filtered_path(a, "Choose wallpaper image", TRUE, NULL, FALSE, on_wallpaper_chosen, a);
}

static void build_wallpaper_card(App *a, GtkWidget *page_box, GPtrArray *lines) {
    char *value = find_setting_field(lines, "appearance.wallpaper", 5);
    char *preview = find_setting_field(lines, "appearance.wallpaper", 17);
    char *status = find_setting_field(lines, "appearance.wallpaper", 8);
    char *error = find_setting_field(lines, "appearance.wallpaper", 16);
    GtkWidget *card = gtk_box_new(GTK_ORIENTATION_VERTICAL, 10);
    gtk_widget_add_css_class(card, "obs-card");
    GtkWidget *head = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 10);
    GtkWidget *title = gtk_label_new("Wallpaper");
    gtk_label_set_xalign(GTK_LABEL(title), 0.0f);
    gtk_widget_set_hexpand(title, TRUE);
    gtk_widget_add_css_class(title, "title-4");
    gtk_box_append(GTK_BOX(head), title);
    if (status && g_strcmp0(status, "pending") == 0) {
        GtkWidget *badge = gtk_label_new("Pending change");
        gtk_widget_add_css_class(badge, "obs-badge");
        gtk_box_append(GTK_BOX(head), badge);
    } else if (status && g_strcmp0(status, "conflict") == 0) {
        GtkWidget *badge = gtk_label_new("Conflict");
        gtk_widget_add_css_class(badge, "obs-badge-error");
        gtk_box_append(GTK_BOX(head), badge);
    }
    GtkWidget *choose = gtk_button_new_with_label("Choose wallpaper…");
    gtk_widget_add_css_class(choose, "suggested-action");
    gtk_widget_set_tooltip_text(choose, "Choose a local PNG, JPEG or WebP image; it is validated and copied into the managed wallpaper folder");
    g_signal_connect(choose, "clicked", G_CALLBACK(on_wallpaper_choose_clicked), a);
    gtk_box_append(GTK_BOX(head), choose);
    gtk_box_append(GTK_BOX(card), head);
    if (preview && *preview && g_file_test(preview, G_FILE_TEST_IS_REGULAR)) {
        GtkWidget *pic = gtk_picture_new_for_filename(preview);
        gtk_picture_set_content_fit(GTK_PICTURE(pic), GTK_CONTENT_FIT_COVER);
        gtk_picture_set_can_shrink(GTK_PICTURE(pic), TRUE);
        gtk_widget_set_size_request(pic, -1, 200);
        gtk_widget_add_css_class(pic, "obs-wallpaper-preview");
        gtk_widget_set_halign(pic, GTK_ALIGN_FILL);
        gtk_widget_set_hexpand(pic, TRUE);
        gtk_box_append(GTK_BOX(card), pic);
    } else {
        GtkWidget *missing = gtk_label_new("Preview unavailable — the current wallpaper file was not found at the recorded path.");
        gtk_label_set_wrap(GTK_LABEL(missing), TRUE);
        gtk_label_set_xalign(GTK_LABEL(missing), 0.0f);
        gtk_widget_add_css_class(missing, "dim-label");
        gtk_box_append(GTK_BOX(card), missing);
    }
    char *path_text = g_strdup_printf("Current selection: %s", value && *value ? value : "unavailable");
    GtkWidget *path = gtk_label_new(path_text);
    g_free(path_text);
    gtk_label_set_xalign(GTK_LABEL(path), 0.0f);
    gtk_label_set_wrap(GTK_LABEL(path), TRUE);
    gtk_label_set_selectable(GTK_LABEL(path), FALSE);
    gtk_widget_add_css_class(path, "dim-label");
    gtk_box_append(GTK_BOX(card), path);
    if (error && *error) {
        GtkWidget *el = gtk_label_new(error);
        gtk_label_set_wrap(GTK_LABEL(el), TRUE);
        gtk_label_set_xalign(GTK_LABEL(el), 0.0f);
        gtk_widget_add_css_class(el, "error");
        gtk_box_append(GTK_BOX(card), el);
    }
    GtkWidget *desc = gtk_label_new("Imported images are validated for readable PNG/JPEG/WebP format, 64–16384 px dimensions and ≤ 40 MiB, then copied atomically into ~/.local/share/backgrounds/obsidian-rice. The previous wallpaper stays until you Apply. Lock-screen and GDM wallpapers remain owned by their extensions.");
    gtk_label_set_wrap(GTK_LABEL(desc), TRUE);
    gtk_label_set_xalign(GTK_LABEL(desc), 0.0f);
    gtk_label_set_max_width_chars(GTK_LABEL(desc), 90);
    gtk_widget_add_css_class(desc, "dim-label");
    gtk_box_append(GTK_BOX(card), desc);
    gtk_box_append(GTK_BOX(page_box), card);
    g_free(value); g_free(preview); g_free(status); g_free(error);
}

/* --------------------------------------------------------- live metrics */

static gboolean perf_tick(gpointer data);

static void perf_refresh(App *a) {
    if (a == NULL || a->perf_box == NULL) return;
    const char *out = B_simple(a->blood, obs_perf, "perf");
    char *copy = g_strdup(out);
    char **lines = g_strsplit(copy, "\n", -1);
    clear_box(a->perf_box);
    for (guint i = 0; lines[i] != NULL; i++) {
        if (lines[i][0] == '\0') continue;
        char **p = g_strsplit(lines[i], "\t", -1);
        guint n = g_strv_length(p);
        if (g_strcmp0(p[0], "metric") == 0 && n >= 4) {
            GtkWidget *row = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 12);
            gtk_widget_add_css_class(row, "obs-metric-row");
            GtkWidget *left = gtk_box_new(GTK_ORIENTATION_VERTICAL, 2);
            gtk_widget_set_hexpand(left, TRUE);
            GtkWidget *tl = gtk_label_new(p[1]);
            gtk_label_set_xalign(GTK_LABEL(tl), 0.0f);
            gtk_widget_add_css_class(tl, "heading");
            gtk_box_append(GTK_BOX(left), tl);
            GtkWidget *dl = gtk_label_new(p[3]);
            gtk_label_set_xalign(GTK_LABEL(dl), 0.0f);
            gtk_label_set_wrap(GTK_LABEL(dl), TRUE);
            gtk_label_set_max_width_chars(GTK_LABEL(dl), 64);
            gtk_widget_add_css_class(dl, "dim-label");
            gtk_box_append(GTK_BOX(left), dl);
            gtk_box_append(GTK_BOX(row), left);
            GtkWidget *vl = gtk_label_new(p[2]);
            gtk_label_set_xalign(GTK_LABEL(vl), 1.0f);
            gtk_label_set_wrap(GTK_LABEL(vl), TRUE);
            gtk_label_set_max_width_chars(GTK_LABEL(vl), 36);
            gtk_widget_set_valign(vl, GTK_ALIGN_CENTER);
            gtk_widget_add_css_class(vl, "obs-metric-value");
            gtk_box_append(GTK_BOX(row), vl);
            gtk_box_append(GTK_BOX(a->perf_box), row);
        }
        g_strfreev(p);
    }
    g_strfreev(lines);
    g_free(copy);
}

static void stop_perf(App *a) {
    if (a->perf_timer != 0) {
        g_source_remove(a->perf_timer);
        a->perf_timer = 0;
    }
    if (a->blood != 0) {
        b_out[0] = '\0';
        obs_perf_reset(a->blood, (uint8_t *)b_out, sizeof b_out);
        blood_trap_ok("perf reset");
    }
    a->perf_box = NULL;
}

static gboolean perf_tick(gpointer data) {
    App *a = data;
    if (a->window == NULL || a->current_page == NULL || g_strcmp0(a->current_page, "Performance") != 0 || a->perf_box == NULL) {
        a->perf_timer = 0;
        return G_SOURCE_REMOVE;
    }
    perf_refresh(a);
    return G_SOURCE_CONTINUE;
}

static void start_perf(App *a) {
    if (a->perf_timer != 0) {
        g_source_remove(a->perf_timer);
        a->perf_timer = 0;
    }
    perf_refresh(a);
    a->perf_timer = g_timeout_add_seconds(2, perf_tick, a);
}

/* --------------------------------------------------------- page building */

static void build_page(App *a, const char *page, const char *highlight) {
    char *page_copy = g_strdup(page);
    b_out[0] = '\0';
    obs_page(a->blood, (const uint8_t *)page_copy, strlen(page_copy), (uint8_t *)b_out, sizeof b_out);
    blood_trap_ok("page");
    char *text = g_strdup(b_out);
    GPtrArray *lines = parse_page_lines(text);
    char *title_text = g_strdup(page_copy);
    char *desc_text = g_strdup("");
    for (guint i = 0; i < lines->len; i++) {
        PLine *pl = g_ptr_array_index(lines, i);
        if (g_strcmp0(pl->kind, "page") == 0) {
            g_free(title_text); title_text = g_strdup(field(pl->fields, pl->nfields, 1));
            g_free(desc_text); desc_text = g_strdup(field(pl->fields, pl->nfields, 2));
            break;
        }
    }
    GtkWidget *sw = gtk_scrolled_window_new();
    gtk_scrolled_window_set_policy(GTK_SCROLLED_WINDOW(sw), GTK_POLICY_NEVER, GTK_POLICY_AUTOMATIC);
    gtk_widget_set_hexpand(sw, TRUE);
    gtk_widget_set_vexpand(sw, TRUE);
    GtkWidget *clamp = adw_clamp_new();
    adw_clamp_set_maximum_size(ADW_CLAMP(clamp), 780);
    adw_clamp_set_tightening_threshold(ADW_CLAMP(clamp), 620);
    GtkWidget *page_box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 18);
    gtk_widget_set_margin_top(page_box, 26);
    gtk_widget_set_margin_bottom(page_box, 26);
    gtk_widget_set_margin_start(page_box, 28);
    gtk_widget_set_margin_end(page_box, 28);
    GtkWidget *header = gtk_box_new(GTK_ORIENTATION_VERTICAL, 4);
    GtkWidget *tl = gtk_label_new(title_text);
    gtk_label_set_xalign(GTK_LABEL(tl), 0.0f);
    gtk_label_set_wrap(GTK_LABEL(tl), TRUE);
    gtk_widget_add_css_class(tl, "obs-page-title");
    gtk_box_append(GTK_BOX(header), tl);
    if (desc_text && *desc_text) {
        GtkWidget *dl = gtk_label_new(desc_text);
        gtk_label_set_xalign(GTK_LABEL(dl), 0.0f);
        gtk_label_set_wrap(GTK_LABEL(dl), TRUE);
        gtk_label_set_max_width_chars(GTK_LABEL(dl), 90);
        gtk_widget_add_css_class(dl, "dim-label");
        gtk_box_append(GTK_BOX(header), dl);
    }
    gtk_box_append(GTK_BOX(page_box), header);
    g_free(title_text);
    g_free(desc_text);

    gboolean is_shortcuts = g_strcmp0(page_copy, "Shortcuts") == 0;
    if (is_shortcuts) {
        build_shortcuts(a, page_box, highlight);
    } else {
        if (g_strcmp0(page_copy, "Appearance") == 0) {
            build_wallpaper_card(a, page_box, lines);
        }
        if (g_strcmp0(page_copy, "Performance") == 0) {
            GtkWidget *card = gtk_box_new(GTK_ORIENTATION_VERTICAL, 8);
            gtk_widget_add_css_class(card, "obs-card");
            GtkWidget *ct = gtk_label_new("Live metrics (read-only)");
            gtk_label_set_xalign(GTK_LABEL(ct), 0.0f);
            gtk_widget_add_css_class(ct, "heading");
            gtk_box_append(GTK_BOX(card), ct);
            GtkWidget *cd = gtk_label_new("Sampled from standard /proc and sysfs sources only while this page is visible. Polling stops on navigation or window close; no history is recorded.");
            gtk_label_set_xalign(GTK_LABEL(cd), 0.0f);
            gtk_label_set_wrap(GTK_LABEL(cd), TRUE);
            gtk_label_set_max_width_chars(GTK_LABEL(cd), 84);
            gtk_widget_add_css_class(cd, "dim-label");
            gtk_box_append(GTK_BOX(card), cd);
            GtkWidget *perf_box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 10);
            gtk_widget_set_margin_top(perf_box, 4);
            gtk_box_append(GTK_BOX(card), perf_box);
            a->perf_box = perf_box;
            gtk_box_append(GTK_BOX(page_box), card);
        }
        AdwPreferencesGroup *current_group = NULL;
        for (guint i = 0; i < lines->len; i++) {
            PLine *pl = g_ptr_array_index(lines, i);
            if (g_strcmp0(pl->kind, "section") == 0) {
                current_group = ADW_PREFERENCES_GROUP(adw_preferences_group_new());
                group_set_title(current_group, field(pl->fields, pl->nfields, 1));
                const char *sub = field(pl->fields, pl->nfields, 2);
                if (*sub) group_set_description(current_group, sub);
                gtk_box_append(GTK_BOX(page_box), GTK_WIDGET(current_group));
            } else if (g_strcmp0(pl->kind, "setting") == 0) {
                if (g_strcmp0(page_copy, "Appearance") == 0 && g_strcmp0(field(pl->fields, pl->nfields, 1), "appearance.wallpaper") == 0) continue;
                if (current_group == NULL) {
                    current_group = ADW_PREFERENCES_GROUP(adw_preferences_group_new());
                    group_set_title(current_group, "Settings");
                    gtk_box_append(GTK_BOX(page_box), GTK_WIDGET(current_group));
                }
                render_setting_row(a, current_group, pl->fields, pl->nfields, page_copy, highlight);
            } else if (g_strcmp0(pl->kind, "snapshots") == 0) {
                build_snapshots_group(a, page_box);
            }
        }
        if (g_strcmp0(page_copy, "Media") == 0) build_media_preview(a, page_box);
        if (g_strcmp0(page_copy, "Terminal") == 0) build_terminal_preview(a, page_box, lines);
    }
    adw_clamp_set_child(ADW_CLAMP(clamp), page_box);
    gtk_scrolled_window_set_child(GTK_SCROLLED_WINDOW(sw), clamp);
    GtkWidget *old = gtk_stack_get_child_by_name(a->stack, page_copy);
    if (old != NULL) gtk_stack_remove(a->stack, old);
    gtk_stack_add_named(a->stack, sw, page_copy);
    gtk_stack_set_visible_child_name(a->stack, page_copy);
    if (g_strcmp0(page_copy, "Performance") == 0) start_perf(a);
    free_page_lines(lines);
    g_free(text);
    g_free(page_copy);
}

static void refresh_current_page(App *a) {
    if (a->current_page == NULL || a->window == NULL) return;
    stop_perf(a);
    char *page = g_strdup(a->current_page);
    build_page(a, page, NULL);
    g_free(page);
}

static void select_sidebar_row(App *a, const char *page);

static void navigate_to(App *a, const char *page, const char *highlight) {
    if (a == NULL || page == NULL || a->window == NULL) return;
    stop_perf(a);
    g_free(a->current_page);
    a->current_page = g_strdup(page);
    g_free(a->highlight_id);
    a->highlight_id = highlight ? g_strdup(highlight) : NULL;
    build_page(a, page, highlight);
    if (a->split != NULL && adw_overlay_split_view_get_collapsed(a->split)) {
        adw_overlay_split_view_set_show_sidebar(a->split, FALSE);
    }
    select_sidebar_row(a, page);
    update_status(a);
}

/* ------------------------------------------------------------- status UI */

static void update_status(App *a) {
    if (a == NULL || a->blood == 0) return;
    const char *out = B_simple(a->blood, obs_status, "status");
    int pending = 0, conflicts = 0;
    char *journal = g_strdup("");
    char *copy = g_strdup(out);
    char **p = g_strsplit(copy, "\t", -1);
    guint n = g_strv_length(p);
    if (n >= 7 && g_strcmp0(p[0], "status") == 0) {
        pending = atoi(p[1]);
        conflicts = atoi(p[2]);
        g_free(journal); journal = g_strdup(p[5]);
    }
    g_strfreev(p);
    g_free(copy);
    GString *text = g_string_new(NULL);
    if (pending == 0) g_string_append(text, "No pending changes");
    else g_string_append_printf(text, "%d pending change%s", pending, pending == 1 ? "" : "s");
    if (conflicts > 0) g_string_append_printf(text, " · %d conflict%s — reload or discard", conflicts, conflicts == 1 ? "" : "s");
    if (journal && *journal) g_string_append(text, " · recovery journal present");
    if (a->status_label != NULL) {
        gtk_label_set_text(a->status_label, text->str);
        if (conflicts > 0) gtk_widget_add_css_class(GTK_WIDGET(a->status_label), "error");
        else gtk_widget_remove_css_class(GTK_WIDGET(a->status_label), "error");
    }
    if (a->btn_apply != NULL) gtk_widget_set_sensitive(a->btn_apply, pending > 0 && conflicts == 0);
    if (a->btn_discard != NULL) gtk_widget_set_sensitive(a->btn_discard, pending > 0);
    if (a->btn_reset != NULL) gtk_widget_set_sensitive(a->btn_reset, a->current_page != NULL);
    g_string_free(text, TRUE);
    g_free(journal);
}

static void on_apply_clicked(GtkButton *btn, gpointer data) {
    (void)btn;
    App *a = data;
    const char *out = B_simple(a->blood, obs_pending_review, "pending review");
    show_review_dialog(a, out);
}

static void on_discard_clicked(GtkButton *btn, gpointer data) {
    (void)btn;
    App *a = data;
    const char *out = B_simple(a->blood, obs_discard, "discard");
    if (g_str_has_prefix(out, "ok\t")) toast(a, out + 3);
    refresh_current_page(a);
    update_status(a);
}

static void on_reset_section_clicked(GtkButton *btn, gpointer data) {
    (void)btn;
    App *a = data;
    if (a->current_page == NULL) return;
    const char *out = B_arg(a->blood, obs_plan_reset_page, a->current_page, "plan reset");
    if (g_str_has_prefix(out, "ok\t")) {
        show_review_dialog(a, out);
    } else if (g_str_has_prefix(out, "error\t")) {
        show_error_dialog(a, "Section reset", out + 6);
    } else {
        show_review_dialog(a, out);
    }
}

/* --------------------------------------------------------------- sidebar */

static void on_sidebar_toggled(GtkToggleButton *btn, gpointer data) {
    App *a = data;
    if (a->split == NULL) return;
    adw_overlay_split_view_set_show_sidebar(a->split, gtk_toggle_button_get_active(btn));
}

static void on_split_collapsed(GObject *obj, GParamSpec *pspec, gpointer data) {
    (void)pspec;
    App *a = data;
    AdwOverlaySplitView *split = ADW_OVERLAY_SPLIT_VIEW(obj);
    gboolean collapsed = adw_overlay_split_view_get_collapsed(split);
    if (a->sidebar_toggle != NULL) {
        gtk_widget_set_visible(GTK_WIDGET(a->sidebar_toggle), collapsed);
    }
    if (!collapsed) adw_overlay_split_view_set_show_sidebar(split, TRUE);
    else adw_overlay_split_view_set_show_sidebar(split, FALSE);
}

static void on_split_show_sidebar(GObject *obj, GParamSpec *pspec, gpointer data) {
    (void)pspec;
    App *a = data;
    if (a->sidebar_toggle == NULL) return;
    gboolean shown = adw_overlay_split_view_get_show_sidebar(ADW_OVERLAY_SPLIT_VIEW(obj));
    if (gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(a->sidebar_toggle)) != shown) {
        a->syncing_sidebar = TRUE;
        gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(a->sidebar_toggle), shown);
        a->syncing_sidebar = FALSE;
    }
}

static void on_sidebar_row_selected(GtkListBox *box, GtkListBoxRow *row, gpointer data) {
    (void)box;
    App *a = data;
    if (a->syncing_sidebar || row == NULL) return;
    const char *page = g_object_get_data(G_OBJECT(row), "obs-page");
    if (page != NULL) navigate_to(a, page, NULL);
}

/* ---------------------------------------------------------------- search */

static void on_search_result_activated(GtkListBox *box, GtkListBoxRow *row, gpointer data) {
    (void)box;
    App *a = data;
    if (row == NULL) return;
    const char *page = g_object_get_data(G_OBJECT(row), "obs-page");
    const char *id = g_object_get_data(G_OBJECT(row), "obs-id");
    if (a->search_popover != NULL) gtk_popover_popdown(a->search_popover);
    if (a->search != NULL) gtk_editable_set_text(GTK_EDITABLE(a->search), "");
    if (page != NULL) navigate_to(a, page, id);
}

static void run_search(App *a) {
    if (a->search == NULL || a->search_popover == NULL) return;
    const char *q = gtk_editable_get_text(GTK_EDITABLE(a->search));
    if (q == NULL || *q == '\0') {
        gtk_popover_popdown(a->search_popover);
        return;
    }
    const char *out = B_arg(a->blood, obs_search, q, "search");
    char *copy = g_strdup(out);
    char **lines = g_strsplit(copy, "\n", -1);
    GtkWidget *child;
    while ((child = gtk_widget_get_first_child(GTK_WIDGET(a->search_list))) != NULL) {
        gtk_list_box_remove(a->search_list, child);
    }
    guint hits = 0;
    for (guint i = 0; lines[i] != NULL; i++) {
        if (lines[i][0] == '\0') continue;
        char **p = g_strsplit(lines[i], "\t", -1);
        guint n = g_strv_length(p);
        if (g_strcmp0(p[0], "hit") == 0 && n >= 5) {
            hits++;
            GtkWidget *row = gtk_list_box_row_new();
            GtkWidget *vb = gtk_box_new(GTK_ORIENTATION_VERTICAL, 2);
            gtk_widget_set_margin_top(vb, 8);
            gtk_widget_set_margin_bottom(vb, 8);
            gtk_widget_set_margin_start(vb, 10);
            gtk_widget_set_margin_end(vb, 10);
            GtkWidget *tl = gtk_label_new(p[3]);
            gtk_label_set_xalign(GTK_LABEL(tl), 0.0f);
            gtk_label_set_wrap(GTK_LABEL(tl), TRUE);
            gtk_widget_add_css_class(tl, "heading");
            gtk_box_append(GTK_BOX(vb), tl);
            char *sub = g_strdup_printf("%s · %s", p[1], p[4]);
            GtkWidget *sl = gtk_label_new(sub);
            g_free(sub);
            gtk_label_set_xalign(GTK_LABEL(sl), 0.0f);
            gtk_label_set_wrap(GTK_LABEL(sl), TRUE);
            gtk_label_set_max_width_chars(GTK_LABEL(sl), 64);
            gtk_widget_add_css_class(sl, "dim-label");
            gtk_box_append(GTK_BOX(vb), sl);
            gtk_list_box_row_set_child(GTK_LIST_BOX_ROW(row), vb);
            g_object_set_data_full(G_OBJECT(row), "obs-page", g_strdup(p[1]), g_free);
            g_object_set_data_full(G_OBJECT(row), "obs-id", g_strdup(p[2]), g_free);
            gtk_list_box_append(a->search_list, row);
        }
        g_strfreev(p);
    }
    if (hits == 0) {
        GtkWidget *row = gtk_list_box_row_new();
        gtk_list_box_row_set_activatable(GTK_LIST_BOX_ROW(row), FALSE);
        GtkWidget *l = gtk_label_new("No matching settings");
        gtk_widget_set_margin_top(l, 12);
        gtk_widget_set_margin_bottom(l, 12);
        gtk_widget_set_margin_start(l, 12);
        gtk_widget_set_margin_end(l, 12);
        gtk_label_set_xalign(GTK_LABEL(l), 0.0f);
        gtk_widget_add_css_class(l, "dim-label");
        gtk_list_box_row_set_child(GTK_LIST_BOX_ROW(row), l);
        gtk_list_box_append(a->search_list, row);
    }
    g_strfreev(lines);
    g_free(copy);
    gtk_popover_popup(a->search_popover);
}

static gboolean search_debounce(gpointer data) {
    App *a = data;
    a->search_timer = 0;
    run_search(a);
    return G_SOURCE_REMOVE;
}

static void on_search_changed(GtkSearchEntry *entry, gpointer data) {
    (void)entry;
    App *a = data;
    if (a->search_timer != 0) g_source_remove(a->search_timer);
    a->search_timer = g_timeout_add(180, search_debounce, a);
}

static void on_search_activate(GtkSearchEntry *entry, gpointer data) {
    (void)entry;
    App *a = data;
    if (a->search_timer != 0) { g_source_remove(a->search_timer); a->search_timer = 0; }
    run_search(a);
}

/* -------------------------------------------------------------- watches */

static gboolean external_timer_cb(gpointer data) {
    App *a = data;
    a->external_timer = 0;
    if (a->window == NULL) return G_SOURCE_REMOVE;
    const char *out = B_simple(a->blood, obs_external, "external");
    int conflicts = 0;
    if (g_str_has_prefix(out, "status\t")) conflicts = atoi(out + 7);
    if (conflicts > 0) toast(a, "External change detected — resolve pending conflicts");
    if (a->current_page != NULL) refresh_current_page(a);
    update_status(a);
    return G_SOURCE_REMOVE;
}

static void on_settings_changed(GSettings *settings, const char *key, gpointer data) {
    (void)settings; (void)key;
    App *a = data;
    if (a->applying || a->window == NULL) return;
    if (a->external_timer != 0) return;
    a->external_timer = g_timeout_add(180, external_timer_cb, a);
}

static void setup_watches(App *a) {
    if (a->watches != NULL) {
        g_hash_table_destroy(a->watches);
        a->watches = NULL;
    }
    a->watches = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, g_object_unref);
    const char *out = B_simple(a->blood, obs_watch_list, "watch list");
    char *copy = g_strdup(out);
    char **lines = g_strsplit(copy, "\n", -1);
    for (guint i = 0; lines[i] != NULL; i++) {
        if (lines[i][0] == '\0') continue;
        char **p = g_strsplit(lines[i], "\t", -1);
        guint n = g_strv_length(p);
        if (g_strcmp0(p[0], "watch") == 0 && n >= 3) {
            GSettings *s = obs_settings_new(p[1], *p[2] ? p[2] : NULL);
            if (s != NULL) {
                char *key = g_strdup_printf("%s\t%s", p[1], p[2]);
                if (!g_hash_table_contains(a->watches, key)) {
                    g_signal_connect(s, "changed", G_CALLBACK(on_settings_changed), a);
                    g_hash_table_insert(a->watches, key, s);
                } else {
                    g_free(key);
                    g_object_unref(s);
                }
            }
        }
        g_strfreev(p);
    }
    g_strfreev(lines);
    g_free(copy);
}

/* --------------------------------------------------------------- close UI */

static void close_pending_response(GObject *source, GAsyncResult *res, gpointer data) {
    App *a = data;
    AdwAlertDialog *dlg = ADW_ALERT_DIALOG(source);
    const char *resp = adw_alert_dialog_choose_finish(dlg, res);
    if (response_ok(resp, "discard")) {
        B_simple(a->blood, obs_discard, "discard on close");
        a->close_after_apply = FALSE;
        if (a->window != NULL) gtk_window_destroy(GTK_WINDOW(a->window));
    } else if (response_ok(resp, "apply")) {
        a->close_after_apply = TRUE;
        const char *out = B_simple(a->blood, obs_pending_review, "pending review on close");
        if (g_str_has_prefix(out, "error\t")) {
            a->close_after_apply = FALSE;
            show_error_dialog(a, "Cannot apply pending changes", out + 6);
        } else {
            show_review_dialog(a, out);
        }
    } else {
        a->close_after_apply = FALSE;
    }
    g_object_unref(dlg);
}

static gboolean on_close_request(GtkWindow *win, gpointer data) {
    App *a = data;
    if (a->allowing_close) return FALSE;
    const char *out = B_simple(a->blood, obs_status, "status");
    int pending = 0;
    if (g_str_has_prefix(out, "status\t")) pending = atoi(out + 7);
    if (pending == 0) {
        a->allowing_close = TRUE;
        return FALSE;
    }
    char *body = g_strdup_printf("You have %d pending change%s. Apply them, discard them, or cancel to keep editing.", pending, pending == 1 ? "" : "s");
    AdwAlertDialog *dlg = ADW_ALERT_DIALOG(adw_alert_dialog_new("Unapplied changes", body));
    g_free(body);
    adw_alert_dialog_add_responses(dlg, "cancel", "Cancel", "discard", "Discard & close", "apply", "Apply…", NULL);
    adw_alert_dialog_set_response_appearance(dlg, "discard", ADW_RESPONSE_DESTRUCTIVE);
    adw_alert_dialog_set_response_appearance(dlg, "apply", ADW_RESPONSE_SUGGESTED);
    adw_alert_dialog_set_default_response(dlg, "cancel");
    adw_alert_dialog_set_close_response(dlg, "cancel");
    g_object_ref_sink(dlg);
    adw_alert_dialog_choose(dlg, GTK_WIDGET(win), NULL, close_pending_response, a);
    return TRUE;
}

static void cleanup_timers(App *a) {
    if (a->external_timer != 0) { g_source_remove(a->external_timer); a->external_timer = 0; }
    if (a->search_timer != 0) { g_source_remove(a->search_timer); a->search_timer = 0; }
    stop_perf(a);
    if (a->capture_win != NULL) capture_close(a);
    if (a->watches != NULL) { g_hash_table_destroy(a->watches); a->watches = NULL; }
}

static void on_window_destroy(GtkWidget *widget, gpointer data) {
    (void)widget;
    App *a = data;
    cleanup_timers(a);
    a->window = NULL;
    a->split = NULL;
    a->stack = NULL;
    a->sidebar = NULL;
    a->search = NULL;
    a->search_popover = NULL;
    a->search_list = NULL;
    a->sidebar_toggle = NULL;
    a->status_label = NULL;
    a->btn_reset = NULL;
    a->btn_discard = NULL;
    a->btn_apply = NULL;
    a->toast_overlay = NULL;
    a->perf_box = NULL;
}

/* ------------------------------------------------------------- app actions */

static void action_undo(GSimpleAction *action, GVariant *param, gpointer data) {
    (void)action; (void)param;
    App *a = data;
    if (a->window != NULL) do_undo(a);
}

static void action_history(GSimpleAction *action, GVariant *param, gpointer data) {
    (void)action; (void)param;
    App *a = data;
    if (a->window != NULL) on_history_text(a);
}

static void action_diagnostics(GSimpleAction *action, GVariant *param, gpointer data) {
    (void)action; (void)param;
    App *a = data;
    if (a->window != NULL) run_diagnostics_async(a);
}

static void action_about(GSimpleAction *action, GVariant *param, gpointer data) {
    (void)action; (void)param;
    App *a = data;
    if (a->window == NULL) return;
    const char *about =
        "Obsidian Settings 0.1.0\n\n"
        "Native GTK4/Libadwaita configuration application for the Obsidian Debian/GNOME Wayland rice.\n\n"
        "Substantive logic (settings registry, discovery, validation, transactions, snapshots, import/export review, conflict analysis and shortcut management) is implemented in Blood 0.0.23. The local C layer adapts GTK widgets and GLib/GIO system interfaces.\n\n"
        "No web runtime, Python runtime, HTTP server, telemetry or background daemon is included. Sensitive system configuration (boot, kernel, authentication, firewall, updates) is intentionally out of scope.";
    show_text_dialog(a, "About Obsidian Settings", about, FALSE, TRUE);
}

static const GActionEntry app_actions[] = {
    { .name = "undo", .activate = action_undo },
    { .name = "history", .activate = action_history },
    { .name = "diagnostics", .activate = action_diagnostics },
    { .name = "about", .activate = action_about },
};

/* --------------------------------------------------------------- app setup */

static const char *app_css =
    "@define-color window_bg_color #080808;\n"
    "@define-color window_fg_color #f5f5f5;\n"
    "@define-color view_bg_color #151515;\n"
    "@define-color view_fg_color #f5f5f5;\n"
    "@define-color headerbar_bg_color #0c0c0c;\n"
    "@define-color headerbar_fg_color #f5f5f5;\n"
    "@define-color headerbar_border_color #383838;\n"
    "@define-color sidebar_bg_color #101010;\n"
    "@define-color sidebar_fg_color #f5f5f5;\n"
    "@define-color sidebar_border_color #383838;\n"
    "@define-color card_bg_color #191919;\n"
    "@define-color card_fg_color #f5f5f5;\n"
    "@define-color popover_bg_color #191919;\n"
    "@define-color dialog_bg_color #191919;\n"
    "@define-color dialog_fg_color #f5f5f5;\n"
    "@define-color accent_bg_color #eeeeee;\n"
    "@define-color accent_fg_color #111111;\n"
    "@define-color accent_color #eeeeee;\n"
    "@define-color borders #383838;\n"
    ".obs-page-title { font-size: 22pt; font-weight: 800; color: #f5f5f5; }\n"
    ".obs-page-desc { color: #a0a0a0; }\n"
    ".obs-card { background-color: #191919; border: 1px solid #383838; border-radius: 12px; padding: 16px; }\n"
    ".obs-metric-row { padding: 8px 4px; border-bottom: 1px solid rgba(255,255,255,0.06); }\n"
    ".obs-metric-value { font-weight: 700; }\n"
    ".obs-kbd { font-family: monospace; font-size: 9pt; background-color: #242424; border: 1px solid #383838; border-radius: 6px; padding: 2px 6px; }\n"
    ".obs-kbd-large { font-family: monospace; font-size: 14pt; background-color: #242424; border: 1px solid #383838; border-radius: 8px; padding: 12px; }\n"
    ".obs-mono-preview { font-family: monospace; font-size: 9pt; background-color: #111111; border: 1px solid #383838; border-radius: 8px; padding: 10px; }\n"
    ".obs-wallpaper-preview { border-radius: 10px; border: 1px solid #383838; }\n"
    ".obs-ok { color: #9acfc9; }\n"
    ".obs-warn { color: #e0c98f; }\n"
    ".obs-error { color: #e08585; }\n"
    ".obs-muted { color: #a0a0a0; }\n"
    ".obs-unavailable { color: #a0a0a0; font-style: italic; }\n"
    ".obs-badge { font-size: 9pt; background-color: #242424; border: 1px solid #383838; border-radius: 6px; padding: 1px 6px; }\n"
    ".obs-badge-ok { font-size: 9pt; background-color: rgba(154,207,201,0.12); border: 1px solid #9acfc9; border-radius: 6px; padding: 1px 6px; }\n"
    ".obs-badge-error { font-size: 9pt; background-color: rgba(224,133,133,0.14); border: 1px solid #e08585; border-radius: 6px; padding: 1px 6px; }\n"
    ".obs-pending-row { background-color: rgba(238,238,238,0.06); }\n"
    ".obs-conflict-row { background-color: rgba(224,133,133,0.12); }\n"
    ".obs-highlight { box-shadow: inset 0 0 0 2px #eeeeee; }\n"
    ".obs-footer { background-color: #0c0c0c; border-top: 1px solid #383838; }\n"
    "list.obs-sidebar { background-color: #101010; }\n"
    "list.obs-sidebar row { border-radius: 8px; margin: 2px 6px; padding: 8px 10px; }\n"
    "list.obs-sidebar row:selected { background-color: #242424; color: #f5f5f5; }\n"
    "list.obs-sidebar row:hover { background-color: #1c1c1c; }\n";

static void on_startup(GApplication *gapp, gpointer data) {
    App *a = data;
    adw_style_manager_set_color_scheme(adw_style_manager_get_default(), ADW_COLOR_SCHEME_PREFER_DARK);
    GtkCssProvider *css = gtk_css_provider_new();
    gtk_css_provider_load_from_data(css, app_css, -1);
    GdkDisplay *display = gdk_display_get_default();
    if (display != NULL) {
        gtk_style_context_add_provider_for_display(display, GTK_STYLE_PROVIDER(css), GTK_STYLE_PROVIDER_PRIORITY_APPLICATION);
    }
    g_object_unref(css);
    a->preview_css = gtk_css_provider_new();
    if (display != NULL) {
        gtk_style_context_add_provider_for_display(display, GTK_STYLE_PROVIDER(a->preview_css), GTK_STYLE_PROVIDER_PRIORITY_APPLICATION + 1);
    }
    g_action_map_add_action_entries(G_ACTION_MAP(gapp), app_actions, G_N_ELEMENTS(app_actions), a);
}

static void build_sidebar(App *a, AdwOverlaySplitView *split) {
    GtkWidget *sw = gtk_scrolled_window_new();
    gtk_scrolled_window_set_policy(GTK_SCROLLED_WINDOW(sw), GTK_POLICY_NEVER, GTK_POLICY_AUTOMATIC);
    gtk_widget_set_size_request(sw, 232, -1);
    a->sidebar = GTK_LIST_BOX(gtk_list_box_new());
    gtk_widget_add_css_class(GTK_WIDGET(a->sidebar), "obs-sidebar");
    gtk_list_box_set_selection_mode(a->sidebar, GTK_SELECTION_SINGLE);
    gtk_widget_set_margin_top(GTK_WIDGET(a->sidebar), 10);
    gtk_widget_set_margin_bottom(GTK_WIDGET(a->sidebar), 10);
    char *frame = g_strdup(B_simple(a->blood, obs_frame, "frame"));
    char **lines = g_strsplit(frame, "\n", -1);
    for (guint i = 0; lines[i] != NULL; i++) {
        if (lines[i][0] == '\0') continue;
        char **p = g_strsplit(lines[i], "\t", -1);
        guint n = g_strv_length(p);
        if (g_strcmp0(p[0], "page") == 0 && n >= 5) {
            GtkWidget *row = gtk_list_box_row_new();
            gtk_list_box_row_set_activatable(GTK_LIST_BOX_ROW(row), TRUE);
            GtkWidget *hb = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 10);
            GtkWidget *icon = gtk_image_new_from_icon_name(p[3]);
            gtk_widget_set_valign(icon, GTK_ALIGN_CENTER);
            gtk_box_append(GTK_BOX(hb), icon);
            GtkWidget *label = gtk_label_new(p[2]);
            gtk_label_set_xalign(GTK_LABEL(label), 0.0f);
            gtk_widget_set_hexpand(label, TRUE);
            gtk_box_append(GTK_BOX(hb), label);
            gtk_list_box_row_set_child(GTK_LIST_BOX_ROW(row), hb);
            g_object_set_data_full(G_OBJECT(row), "obs-page", g_strdup(p[2]), g_free);
            gtk_widget_set_tooltip_text(row, p[4]);
            set_accessible(row, p[2]);
            gtk_list_box_append(a->sidebar, row);
        }
        g_strfreev(p);
    }
    g_strfreev(lines);
    g_free(frame);
    g_signal_connect(a->sidebar, "row-selected", G_CALLBACK(on_sidebar_row_selected), a);
    gtk_scrolled_window_set_child(GTK_SCROLLED_WINDOW(sw), GTK_WIDGET(a->sidebar));
    adw_overlay_split_view_set_sidebar(split, sw);
}

static void build_ui(App *a) {
    AdwApplicationWindow *win = ADW_APPLICATION_WINDOW(adw_application_window_new(GTK_APPLICATION(a->app)));
    a->window = win;
    gtk_window_set_title(GTK_WINDOW(win), "Obsidian Settings");
    gtk_window_set_default_size(GTK_WINDOW(win), 1040, 720);
    gtk_widget_set_size_request(GTK_WIDGET(win), 700, 480);
    g_signal_connect(win, "close-request", G_CALLBACK(on_close_request), a);
    g_signal_connect(win, "destroy", G_CALLBACK(on_window_destroy), a);

    AdwToolbarView *tv = ADW_TOOLBAR_VIEW(adw_toolbar_view_new());
    AdwHeaderBar *hb = ADW_HEADER_BAR(adw_header_bar_new());

    a->sidebar_toggle = GTK_BUTTON(gtk_toggle_button_new());
    gtk_button_set_icon_name(a->sidebar_toggle, "open-menu-symbolic");
    gtk_widget_set_tooltip_text(GTK_WIDGET(a->sidebar_toggle), "Toggle navigation sidebar");
    set_accessible(GTK_WIDGET(a->sidebar_toggle), "Toggle navigation sidebar");
    gtk_widget_set_visible(GTK_WIDGET(a->sidebar_toggle), FALSE);
    g_signal_connect(a->sidebar_toggle, "toggled", G_CALLBACK(on_sidebar_toggled), a);
    adw_header_bar_pack_start(hb, GTK_WIDGET(a->sidebar_toggle));

    GtkWidget *app_title = gtk_label_new("Obsidian Settings");
    gtk_widget_add_css_class(app_title, "title");
    gtk_widget_set_margin_start(app_title, 6);
    adw_header_bar_pack_start(hb, app_title);

    a->search = GTK_SEARCH_ENTRY(gtk_search_entry_new());
    gtk_search_entry_set_placeholder_text(a->search, "Search settings…");
    gtk_widget_set_size_request(GTK_WIDGET(a->search), 280, -1);
    gtk_widget_set_tooltip_text(GTK_WIDGET(a->search), "Search labels, descriptions, synonyms and shortcuts without changing values");
    set_accessible(GTK_WIDGET(a->search), "Search settings");
    g_signal_connect(a->search, "search-changed", G_CALLBACK(on_search_changed), a);
    g_signal_connect(a->search, "activate", G_CALLBACK(on_search_activate), a);
    GtkWidget *search_wrap = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 0);
    gtk_widget_set_margin_start(search_wrap, 18);
    gtk_box_append(GTK_BOX(search_wrap), GTK_WIDGET(a->search));
    adw_header_bar_pack_start(hb, search_wrap);

    GMenu *menu = g_menu_new();
    g_menu_append(menu, "Undo last change", "app.undo");
    g_menu_append(menu, "View change history", "app.history");
    g_menu_append(menu, "Run diagnostics", "app.diagnostics");
    g_menu_append(menu, "About Obsidian Settings", "app.about");
    GtkWidget *menu_btn = gtk_menu_button_new();
    gtk_menu_button_set_icon_name(GTK_MENU_BUTTON(menu_btn), "open-menu-symbolic");
    gtk_menu_button_set_menu_model(GTK_MENU_BUTTON(menu_btn), G_MENU_MODEL(menu));
    gtk_widget_set_tooltip_text(menu_btn, "Main menu");
    set_accessible(menu_btn, "Main menu");
    adw_header_bar_pack_end(hb, menu_btn);
    g_object_unref(menu);
    adw_toolbar_view_add_top_bar(tv, GTK_WIDGET(hb));

    /* Search results popover anchored to the search entry. */
    a->search_popover = GTK_POPOVER(gtk_popover_new());
    gtk_popover_set_has_arrow(a->search_popover, FALSE);
    gtk_popover_set_position(a->search_popover, GTK_POS_BOTTOM);
    gtk_popover_set_autohide(a->search_popover, TRUE);
    GtkWidget *ssw = gtk_scrolled_window_new();
    gtk_scrolled_window_set_policy(GTK_SCROLLED_WINDOW(ssw), GTK_POLICY_NEVER, GTK_POLICY_AUTOMATIC);
    gtk_widget_set_size_request(ssw, 460, 300);
    a->search_list = GTK_LIST_BOX(gtk_list_box_new());
    gtk_list_box_set_selection_mode(a->search_list, GTK_SELECTION_SINGLE);
    g_signal_connect(a->search_list, "row-activated", G_CALLBACK(on_search_result_activated), a);
    gtk_scrolled_window_set_child(GTK_SCROLLED_WINDOW(ssw), GTK_WIDGET(a->search_list));
    gtk_popover_set_child(a->search_popover, ssw);
    gtk_widget_set_parent(GTK_WIDGET(a->search_popover), search_wrap);

    /* Main split view */
    AdwOverlaySplitView *split = ADW_OVERLAY_SPLIT_VIEW(adw_overlay_split_view_new());
    a->split = split;
    adw_overlay_split_view_set_min_sidebar_width(split, 220);
    adw_overlay_split_view_set_max_sidebar_width(split, 260);
    adw_overlay_split_view_set_sidebar_width_fraction(split, 0.24);
    adw_overlay_split_view_set_enable_show_gesture(split, TRUE);
    adw_overlay_split_view_set_enable_hide_gesture(split, TRUE);
    build_sidebar(a, split);
    a->stack = GTK_STACK(gtk_stack_new());
    gtk_stack_set_transition_type(a->stack, GTK_STACK_TRANSITION_TYPE_CROSSFADE);
    gtk_stack_set_transition_duration(a->stack, 120);
    gtk_widget_set_hexpand(GTK_WIDGET(a->stack), TRUE);
    gtk_widget_set_vexpand(GTK_WIDGET(a->stack), TRUE);
    adw_overlay_split_view_set_content(split, GTK_WIDGET(a->stack));
    g_signal_connect(split, "notify::collapsed", G_CALLBACK(on_split_collapsed), a);
    g_signal_connect(split, "notify::show-sidebar", G_CALLBACK(on_split_show_sidebar), a);

    a->toast_overlay = ADW_TOAST_OVERLAY(adw_toast_overlay_new());
    adw_toast_overlay_set_child(a->toast_overlay, GTK_WIDGET(split));
    adw_toolbar_view_set_content(tv, GTK_WIDGET(a->toast_overlay));

    /* Footer bar */
    GtkWidget *footer = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);
    gtk_widget_add_css_class(footer, "obs-footer");
    gtk_widget_set_margin_top(footer, 8);
    gtk_widget_set_margin_bottom(footer, 8);
    gtk_widget_set_margin_start(footer, 12);
    gtk_widget_set_margin_end(footer, 12);
    a->status_label = GTK_LABEL(gtk_label_new("No pending changes"));
    gtk_label_set_xalign(a->status_label, 0.0f);
    gtk_widget_set_hexpand(GTK_WIDGET(a->status_label), TRUE);
    gtk_label_set_ellipsize(a->status_label, PANGO_ELLIPSIZE_END);
    gtk_box_append(GTK_BOX(footer), GTK_WIDGET(a->status_label));
    a->btn_reset = gtk_button_new_with_label("Reset section…");
    gtk_widget_set_tooltip_text(a->btn_reset, "Review restoring this section to the captured Obsidian baseline");
    g_signal_connect(a->btn_reset, "clicked", G_CALLBACK(on_reset_section_clicked), a);
    gtk_box_append(GTK_BOX(footer), a->btn_reset);
    a->btn_discard = gtk_button_new_with_label("Discard");
    gtk_widget_set_tooltip_text(a->btn_discard, "Discard all pending changes");
    g_signal_connect(a->btn_discard, "clicked", G_CALLBACK(on_discard_clicked), a);
    gtk_box_append(GTK_BOX(footer), a->btn_discard);
    a->btn_apply = gtk_button_new_with_label("Apply");
    gtk_widget_add_css_class(a->btn_apply, "suggested-action");
    gtk_widget_set_tooltip_text(a->btn_apply, "Review and apply pending changes as a verified transaction");
    g_signal_connect(a->btn_apply, "clicked", G_CALLBACK(on_apply_clicked), a);
    gtk_box_append(GTK_BOX(footer), a->btn_apply);
    adw_toolbar_view_add_bottom_bar(tv, footer);

    adw_application_window_set_content(win, GTK_WIDGET(tv));
}

static void select_sidebar_row(App *a, const char *page) {
    if (a->sidebar == NULL || page == NULL) return;
    a->syncing_sidebar = TRUE;
    GtkListBoxRow *child;
    int idx = 0;
    GtkListBoxRow *target = NULL;
    while ((child = gtk_list_box_get_row_at_index(a->sidebar, idx)) != NULL) {
        const char *p = g_object_get_data(G_OBJECT(child), "obs-page");
        if (g_strcmp0(p, page) == 0) { target = child; break; }
        idx++;
    }
    if (target != NULL) gtk_list_box_select_row(a->sidebar, target);
    else gtk_list_box_unselect_all(a->sidebar);
    a->syncing_sidebar = FALSE;
}

static void on_activate(GApplication *gapp, gpointer data) {
    (void)gapp;
    App *a = data;
    if (a->window != NULL) {
        gtk_window_present(GTK_WINDOW(a->window));
        return;
    }
    a->blood = obs_new();
    if (a->blood == 0 || blood_last_trap_code() != 0) {
        g_printerr("Obsidian Settings: failed to initialise settings engine (%s)\n", blood_last_trap_msg());
        return;
    }
    build_ui(a);
    setup_watches(a);
    gtk_window_present(GTK_WINDOW(a->window));
    navigate_to(a, "Overview", NULL);
    /* Reflect initial selection after page stack is ready. */
    select_sidebar_row(a, "Overview");
    /* Keep sidebar selection in sync on navigation. */
}

static void on_shutdown(GApplication *gapp, gpointer data) {
    (void)gapp;
    App *a = data;
    cleanup_timers(a);
}

int main(int argc, char **argv) {
    App *a = g_new0(App, 1);
    blood_thread_enter();
    a->app = adw_application_new("org.obsidian.Settings", G_APPLICATION_DEFAULT_FLAGS);
    g_signal_connect(a->app, "startup", G_CALLBACK(on_startup), a);
    g_signal_connect(a->app, "activate", G_CALLBACK(on_activate), a);
    g_signal_connect(a->app, "shutdown", G_CALLBACK(on_shutdown), a);
    int status = g_application_run(G_APPLICATION(a->app), argc, argv);
    cleanup_timers(a);
    if (a->blood != 0) obs_free(a->blood);
    if (a->file_dialog != NULL) g_object_unref(a->file_dialog);
    if (a->preview_css != NULL) g_object_unref(a->preview_css);
    g_free(a->current_page);
    g_free(a->highlight_id);
    g_object_unref(a->app);
    g_free(a);
    blood_thread_leave();
    return status;
}
