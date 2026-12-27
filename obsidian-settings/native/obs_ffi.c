/*
 * obs_ffi.c — narrow system interoperability layer for Obsidian Settings.
 *
 * Blood owns the settings registry, discovery, validation, transactions,
 * snapshots, shortcut analysis and all user-visible decisions. This file only
 * adapts GLib/GIO/GTK C conventions for the symbols declared in host.blood:
 * filesystem helpers, GSettings/GVariant conversion, read-only D-Bus queries,
 * bounded read-only command capture, and native file chooser side operations.
 *
 * No application policy, setting identifiers, validation rules, transaction
 * logic or snapshot format live here.
 */
#define _GNU_SOURCE
#include "obs_ffi.h"

#include <gtk/gtk.h>
#include <adwaita.h>
#include <gdk-pixbuf/gdk-pixbuf.h>

#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <sys/utsname.h>
#include <time.h>
#include <unistd.h>
#include <dirent.h>

/* ------------------------------------------------------------------ utils */

static char *slice_to_cstr(const uint8_t *p, size_t n) {
    char *s = g_malloc(n + 1);
    if (n > 0 && p != NULL) memcpy(s, p, n);
    s[n] = '\0';
    return s;
}

static int copy_out(const char *text, uint8_t *out, size_t out_len) {
    if (out == NULL || out_len == 0) return 0;
    size_t n = strlen(text);
    if (n > out_len - 1) n = out_len - 1;
    memcpy(out, text, n);
    out[n] = '\0';
    return (int)n;
}

static int copy_out_len(const char *text, size_t len, uint8_t *out, size_t out_len) {
    if (out == NULL || out_len == 0) return 0;
    if (len > out_len - 1) len = out_len - 1;
    if (len > 0 && text != NULL) memcpy(out, text, len);
    out[len] = '\0';
    return (int)len;
}


#ifdef OBS_TEST_FAULT
/* Test-only compile-time fault injection; never built into production binaries.
 * Used by tests/rollback_test.c to exercise compensating rollback/journal paths. */
static gboolean fault_key(const char *envname, const char *key) {
    const char *v = getenv(envname);
    return v != NULL && key != NULL && strcmp(v, key) == 0;
}
#endif

/* ------------------------------------------------------ schema discovery */

typedef struct {
    GSettingsSchemaSource *src;
    char *path;
} SchemaDir;

static GSList *schema_dirs = NULL;

static void ensure_schema_dirs(void) {
    /* Schema directories are registered by Blood after discovery; no implicit
     * user or system schema path is hard-coded here. */
}

static gboolean gs_path_valid(const char *path) {
    if (path == NULL || *path == '\0') return TRUE;
    size_t n = strlen(path);
    if (n < 2 || path[0] != '/' || path[n - 1] != '/') return FALSE;
    for (size_t i = 0; i < n; i++) {
        unsigned char c = (unsigned char)path[i];
        if (g_ascii_isalnum(c) || c == '_' || c == '-' || c == ':' || c == '/') {
            if (c == '/' && i > 0 && path[i - 1] == '/') return FALSE;
            continue;
        }
        return FALSE;
    }
    return TRUE;
}

GSettings *obs_settings_new(const char *schema_id, const char *path) {
    ensure_schema_dirs();
    if (schema_id == NULL || *schema_id == '\0') return NULL;
    if (!gs_path_valid(path)) return NULL;
    for (GSList *l = schema_dirs; l != NULL; l = l->next) {
        SchemaDir *d = l->data;
        GSettingsSchema *sc = g_settings_schema_source_lookup(d->src, schema_id, TRUE);
        if (sc != NULL) {
            GSettings *s = g_settings_new_full(sc, NULL, (path && *path) ? path : NULL);
            g_settings_schema_unref(sc);
            return s;
        }
    }
    GSettingsSchemaSource *def = g_settings_schema_source_get_default();
    if (def != NULL) {
        GSettingsSchema *sc = g_settings_schema_source_lookup(def, schema_id, TRUE);
        if (sc != NULL) {
            GSettings *s = g_settings_new_full(sc, NULL, (path && *path) ? path : NULL);
            g_settings_schema_unref(sc);
            return s;
        }
    }
    return NULL;
}

static GSettingsSchema *lookup_schema(const char *id);

static GSettings *open_checked(const char *schema_id, const char *key, const char *path) {
    if (!gs_path_valid(path)) return NULL;
    GSettingsSchema *sc = lookup_schema(schema_id);
    if (sc == NULL) return NULL;
    gboolean has = g_settings_schema_has_key(sc, key);
    g_settings_schema_unref(sc);
    if (!has) return NULL;
    return obs_settings_new(schema_id, (path && *path) ? path : NULL);
}

static GSettingsSchema *lookup_schema(const char *id) {
    for (GSList *l = schema_dirs; l != NULL; l = l->next) {
        SchemaDir *d = l->data;
        GSettingsSchema *sc = g_settings_schema_source_lookup(d->src, id, TRUE);
        if (sc != NULL) return sc;
    }
    GSettingsSchemaSource *def = g_settings_schema_source_get_default();
    if (def != NULL) return g_settings_schema_source_lookup(def, id, TRUE);
    return NULL;
}

int32_t obs_c_schema_add_dir(const uint8_t *path_p, size_t path_len) {
    char *path = slice_to_cstr(path_p, path_len);
    int32_t rc = -1;
    if (*path != '\0') {
        gboolean already = FALSE;
        for (GSList *l = schema_dirs; l != NULL; l = l->next) {
            SchemaDir *d = l->data;
            if (g_strcmp0(d->path, path) == 0) { already = TRUE; break; }
        }
        if (already) {
            rc = 0;
        } else {
            GError *err = NULL;
            GSettingsSchemaSource *src = g_settings_schema_source_new_from_directory(
                path, g_settings_schema_source_get_default(), FALSE, &err);
            if (src != NULL) {
                SchemaDir *d = g_new0(SchemaDir, 1);
                d->src = src;
                d->path = g_strdup(path);
                schema_dirs = g_slist_append(schema_dirs, d);
                rc = 0;
            } else {
                if (err) g_error_free(err);
            }
        }
    }
    g_free(path);
    return rc;
}

/* ---------------------------------------------------------- GSettings I/O */

static gboolean variant_to_int64(GVariant *v, int64_t *out) {
    if (v == NULL) return FALSE;
    const GVariantType *t = g_variant_get_type(v);
    if (g_variant_type_equal(t, G_VARIANT_TYPE_INT16)) { *out = g_variant_get_int16(v); return TRUE; }
    if (g_variant_type_equal(t, G_VARIANT_TYPE_UINT16)) { *out = (int64_t)g_variant_get_uint16(v); return TRUE; }
    if (g_variant_type_equal(t, G_VARIANT_TYPE_INT32)) { *out = g_variant_get_int32(v); return TRUE; }
    if (g_variant_type_equal(t, G_VARIANT_TYPE_UINT32)) { *out = (int64_t)g_variant_get_uint32(v); return TRUE; }
    if (g_variant_type_equal(t, G_VARIANT_TYPE_INT64)) { *out = g_variant_get_int64(v); return TRUE; }
    if (g_variant_type_equal(t, G_VARIANT_TYPE_UINT64)) { *out = (int64_t)g_variant_get_uint64(v); return TRUE; }
    if (g_variant_type_equal(t, G_VARIANT_TYPE_BYTE)) { *out = (int64_t)g_variant_get_byte(v); return TRUE; }
    return FALSE;
}

static int format_variant(GVariant *v, uint8_t *out, size_t out_len) {
    if (v == NULL) return -1;
    const GVariantType *t = g_variant_get_type(v);
    char buf[256];
    if (g_variant_type_equal(t, G_VARIANT_TYPE_BOOLEAN)) {
        return copy_out(g_variant_get_boolean(v) ? "true" : "false", out, out_len);
    }
    if (g_variant_type_equal(t, G_VARIANT_TYPE_STRING)) {
        gsize len = 0;
        const char *s = g_variant_get_string(v, &len);
        return copy_out_len(s, len, out, out_len);
    }
    if (g_variant_type_equal(t, G_VARIANT_TYPE_INT32)) {
        g_snprintf(buf, sizeof buf, "%d", g_variant_get_int32(v));
        return copy_out(buf, out, out_len);
    }
    if (g_variant_type_equal(t, G_VARIANT_TYPE_UINT32)) {
        g_snprintf(buf, sizeof buf, "%u", g_variant_get_uint32(v));
        return copy_out(buf, out, out_len);
    }
    if (g_variant_type_equal(t, G_VARIANT_TYPE_INT64)) {
        g_snprintf(buf, sizeof buf, "%" G_GINT64_FORMAT, g_variant_get_int64(v));
        return copy_out(buf, out, out_len);
    }
    if (g_variant_type_equal(t, G_VARIANT_TYPE_UINT64)) {
        g_snprintf(buf, sizeof buf, "%" G_GUINT64_FORMAT, g_variant_get_uint64(v));
        return copy_out(buf, out, out_len);
    }
    if (g_variant_type_equal(t, G_VARIANT_TYPE_DOUBLE)) {
        g_snprintf(buf, sizeof buf, "%.10g", g_variant_get_double(v));
        return copy_out(buf, out, out_len);
    }
    if (g_variant_type_equal(t, G_VARIANT_TYPE_STRING_ARRAY)) {
        gsize n = 0;
        const gchar * const *strv = g_variant_get_strv(v, &n);
        GString *s = g_string_new(NULL);
        for (gsize i = 0; i < n; i++) {
            if (i > 0) g_string_append_c(s, '\n');
            g_string_append(s, strv[i] ? strv[i] : "");
        }
        int rc = copy_out_len(s->str, s->len, out, out_len);
        g_string_free(s, TRUE);
        g_free((gpointer)strv);
        return rc;
    }
    return -1;
}

int32_t obs_c_gs_get(const uint8_t *schema_p, size_t schema_len,
                     const uint8_t *key_p, size_t key_len,
                     const uint8_t *path_p, size_t path_len,
                     uint8_t *out, size_t out_len) {
    char *schema = slice_to_cstr(schema_p, schema_len);
    char *key = slice_to_cstr(key_p, key_len);
    char *path = slice_to_cstr(path_p, path_len);
    int32_t rc = -1;
    GSettings *s = open_checked(schema, key, path);
    if (s != NULL) {
        GVariant *v = g_settings_get_value(s, key);
        if (v != NULL) {
            rc = format_variant(v, out, out_len);
            g_variant_unref(v);
        }
        g_object_unref(s);
    }
    g_free(schema); g_free(key); g_free(path);
    return rc;
}

int32_t obs_c_gs_get_strv(const uint8_t *schema_p, size_t schema_len,
                          const uint8_t *key_p, size_t key_len,
                          const uint8_t *path_p, size_t path_len,
                          uint8_t *out, size_t out_len) {
    char *schema = slice_to_cstr(schema_p, schema_len);
    char *key = slice_to_cstr(key_p, key_len);
    char *path = slice_to_cstr(path_p, path_len);
    int32_t rc = -1;
    GSettings *s = open_checked(schema, key, path);
    if (s != NULL) {
        GVariant *v = g_settings_get_value(s, key);
        if (v != NULL) {
            if (g_variant_is_of_type(v, G_VARIANT_TYPE_STRING_ARRAY)) {
                rc = format_variant(v, out, out_len);
            }
            g_variant_unref(v);
        }
        g_object_unref(s);
    }
    g_free(schema); g_free(key); g_free(path);
    return rc;
}

static GVariant *parse_value_for_type(const GVariantType *t, const char *value) {
    if (g_variant_type_equal(t, G_VARIANT_TYPE_BOOLEAN)) {
        gboolean b;
        if (g_ascii_strcasecmp(value, "true") == 0 || strcmp(value, "1") == 0 || g_ascii_strcasecmp(value, "on") == 0) b = TRUE;
        else if (g_ascii_strcasecmp(value, "false") == 0 || strcmp(value, "0") == 0 || g_ascii_strcasecmp(value, "off") == 0) b = FALSE;
        else return NULL;
        return g_variant_ref_sink(g_variant_new_boolean(b));
    }
    if (g_variant_type_equal(t, G_VARIANT_TYPE_STRING)) {
        return g_variant_ref_sink(g_variant_new_string(value));
    }
    if (g_variant_type_equal(t, G_VARIANT_TYPE_STRING_ARRAY)) {
        gchar **parts = g_strsplit(value, "\n", -1);
        gsize count = 0;
        for (gsize i = 0; parts[i] != NULL; i++) {
            if (parts[i][0] != '\0') count++;
        }
        const gchar **strv = g_new0(const gchar *, count + 1);
        gsize at = 0;
        for (gsize i = 0; parts[i] != NULL; i++) {
            if (parts[i][0] != '\0') strv[at++] = parts[i];
        }
        GVariant *v = g_variant_ref_sink(g_variant_new_strv(strv, (gssize)count));
        g_free(strv);
        g_strfreev(parts);
        return v;
    }
    if (g_variant_type_equal(t, G_VARIANT_TYPE_INT32) || g_variant_type_equal(t, G_VARIANT_TYPE_INT64) ||
        g_variant_type_equal(t, G_VARIANT_TYPE_INT16)) {
        char *end = NULL;
        errno = 0;
        long long n = g_ascii_strtoll(value, &end, 10);
        if (errno != 0 || end == value || *end != '\0') return NULL;
        if (g_variant_type_equal(t, G_VARIANT_TYPE_INT32)) return g_variant_ref_sink(g_variant_new_int32((gint32)n));
        if (g_variant_type_equal(t, G_VARIANT_TYPE_INT16)) return g_variant_ref_sink(g_variant_new_int16((gint16)n));
        return g_variant_ref_sink(g_variant_new_int64((gint64)n));
    }
    if (g_variant_type_equal(t, G_VARIANT_TYPE_UINT32) || g_variant_type_equal(t, G_VARIANT_TYPE_UINT64) ||
        g_variant_type_equal(t, G_VARIANT_TYPE_UINT16) || g_variant_type_equal(t, G_VARIANT_TYPE_BYTE)) {
        if (value[0] == '-') return NULL;
        char *end = NULL;
        errno = 0;
        unsigned long long n = g_ascii_strtoull(value, &end, 10);
        if (errno != 0 || end == value || *end != '\0') return NULL;
        if (g_variant_type_equal(t, G_VARIANT_TYPE_UINT32)) return g_variant_ref_sink(g_variant_new_uint32((guint32)n));
        if (g_variant_type_equal(t, G_VARIANT_TYPE_UINT16)) return g_variant_ref_sink(g_variant_new_uint16((guint16)n));
        if (g_variant_type_equal(t, G_VARIANT_TYPE_BYTE)) return g_variant_ref_sink(g_variant_new_byte((guint8)n));
        return g_variant_ref_sink(g_variant_new_uint64((guint64)n));
    }
    if (g_variant_type_equal(t, G_VARIANT_TYPE_DOUBLE)) {
        char *end = NULL;
        errno = 0;
        double d = g_ascii_strtod(value, &end);
        if (errno != 0 || end == value || *end != '\0') return NULL;
        return g_variant_ref_sink(g_variant_new_double(d));
    }
    return NULL;
}

int32_t obs_c_gs_set(const uint8_t *schema_p, size_t schema_len,
                     const uint8_t *key_p, size_t key_len,
                     const uint8_t *path_p, size_t path_len,
                     const uint8_t *value_p, size_t value_len) {
    char *schema = slice_to_cstr(schema_p, schema_len);
    char *key = slice_to_cstr(key_p, key_len);
    char *path = slice_to_cstr(path_p, path_len);
    char *value = slice_to_cstr(value_p, value_len);
    int32_t rc = -1;
#ifdef OBS_TEST_FAULT
    if (fault_key("OBS_FAULT_SET_KEY", key)) {
        g_free(schema); g_free(key); g_free(path); g_free(value);
        return -1;
    }
#endif
    GSettingsSchema *sc = gs_path_valid(path) ? lookup_schema(schema) : NULL;
    if (sc != NULL) {
        if (g_settings_schema_has_key(sc, key)) {
            GSettingsSchemaKey *sk = g_settings_schema_get_key(sc, key);
            const GVariantType *vt = g_settings_schema_key_get_value_type(sk);
            GVariant *v = parse_value_for_type(vt, value);
            if (v != NULL) {
                GSettings *s = obs_settings_new(schema, (path && *path) ? path : NULL);
                if (s != NULL) {
                    if (g_settings_is_writable(s, key)) {
                        if (g_settings_set_value(s, key, v)) {
                            g_settings_sync();
                            rc = 0;
                        }
                    }
                    g_object_unref(s);
                }
                g_variant_unref(v);
            }
            g_settings_schema_key_unref(sk);
        }
        g_settings_schema_unref(sc);
    }
    g_free(schema); g_free(key); g_free(path); g_free(value);
    return rc;
}

int32_t obs_c_gs_set_strv(const uint8_t *schema_p, size_t schema_len,
                          const uint8_t *key_p, size_t key_len,
                          const uint8_t *path_p, size_t path_len,
                          const uint8_t *value_p, size_t value_len) {
    return obs_c_gs_set(schema_p, schema_len, key_p, key_len, path_p, path_len, value_p, value_len);
}

int32_t obs_c_gs_reset(const uint8_t *schema_p, size_t schema_len,
                       const uint8_t *key_p, size_t key_len,
                       const uint8_t *path_p, size_t path_len) {
    char *schema = slice_to_cstr(schema_p, schema_len);
    char *key = slice_to_cstr(key_p, key_len);
    char *path = slice_to_cstr(path_p, path_len);
    int32_t rc = -1;
#ifdef OBS_TEST_FAULT
    if (fault_key("OBS_FAULT_RESET_KEY", key)) {
        g_free(schema); g_free(key); g_free(path);
        return -1;
    }
#endif
    GSettings *s = open_checked(schema, key, path);
    if (s != NULL) {
        if (g_settings_is_writable(s, key)) {
            g_settings_reset(s, key);
            g_settings_sync();
            rc = 0;
        }
        g_object_unref(s);
    }
    g_free(schema); g_free(key); g_free(path);
    return rc;
}

int32_t obs_c_gs_default(const uint8_t *schema_p, size_t schema_len,
                         const uint8_t *key_p, size_t key_len,
                         const uint8_t *path_p, size_t path_len,
                         uint8_t *out, size_t out_len) {
    (void)path_p; (void)path_len;
    char *schema = slice_to_cstr(schema_p, schema_len);
    char *key = slice_to_cstr(key_p, key_len);
    int32_t rc = -1;
    GSettingsSchema *sc = lookup_schema(schema);
    if (sc != NULL) {
        if (g_settings_schema_has_key(sc, key)) {
            GSettingsSchemaKey *sk = g_settings_schema_get_key(sc, key);
            GVariant *def = g_settings_schema_key_get_default_value(sk);
            if (def != NULL) {
                rc = format_variant(def, out, out_len);
                g_variant_unref(def);
            }
            g_settings_schema_key_unref(sk);
        }
        g_settings_schema_unref(sc);
    }
    g_free(schema); g_free(key);
    return rc;
}

int32_t obs_c_gs_writable(const uint8_t *schema_p, size_t schema_len,
                          const uint8_t *key_p, size_t key_len,
                          const uint8_t *path_p, size_t path_len) {
    char *schema = slice_to_cstr(schema_p, schema_len);
    char *key = slice_to_cstr(key_p, key_len);
    char *path = slice_to_cstr(path_p, path_len);
    int32_t rc = -1;
    GSettings *s = open_checked(schema, key, path);
    if (s != NULL) {
        rc = g_settings_is_writable(s, key) ? 1 : 0;
        g_object_unref(s);
    }
    g_free(schema); g_free(key); g_free(path);
    return rc;
}

int32_t obs_c_gs_user_set(const uint8_t *schema_p, size_t schema_len,
                          const uint8_t *key_p, size_t key_len,
                          const uint8_t *path_p, size_t path_len) {
    char *schema = slice_to_cstr(schema_p, schema_len);
    char *key = slice_to_cstr(key_p, key_len);
    char *path = slice_to_cstr(path_p, path_len);
    int32_t rc = 0;
    GSettings *s = open_checked(schema, key, path);
    if (s != NULL) {
        GVariant *v = g_settings_get_user_value(s, key);
        if (v != NULL) {
            rc = 1;
            g_variant_unref(v);
        }
        g_object_unref(s);
    }
    g_free(schema); g_free(key); g_free(path);
    return rc;
}

int32_t obs_c_gs_schema_present(const uint8_t *schema_p, size_t schema_len) {
    char *schema = slice_to_cstr(schema_p, schema_len);
    GSettingsSchema *sc = lookup_schema(schema);
    int32_t rc = 0;
    if (sc != NULL) {
        rc = 1;
        g_settings_schema_unref(sc);
    }
    g_free(schema);
    return rc;
}

int32_t obs_c_gs_list_keys(const uint8_t *schema_p, size_t schema_len,
                           uint8_t *out, size_t out_len) {
    char *schema = slice_to_cstr(schema_p, schema_len);
    int32_t rc = -1;
    GSettingsSchema *sc = lookup_schema(schema);
    if (sc != NULL) {
        gchar **keys = g_settings_schema_list_keys(sc);
        GString *s = g_string_new(NULL);
        for (gsize i = 0; keys[i] != NULL; i++) {
            if (i > 0) g_string_append_c(s, '\n');
            g_string_append(s, keys[i]);
        }
        rc = copy_out_len(s->str, s->len, out, out_len);
        g_string_free(s, TRUE);
        g_strfreev(keys);
        g_settings_schema_unref(sc);
    }
    g_free(schema);
    return rc;
}

int32_t obs_c_gs_key_meta(const uint8_t *schema_p, size_t schema_len,
                          const uint8_t *key_p, size_t key_len,
                          uint8_t *out, size_t out_len) {
    char *schema = slice_to_cstr(schema_p, schema_len);
    char *key = slice_to_cstr(key_p, key_len);
    int32_t rc = -1;
    GSettingsSchema *sc = lookup_schema(schema);
    if (sc != NULL) {
        if (g_settings_schema_has_key(sc, key)) {
            GSettingsSchemaKey *sk = g_settings_schema_get_key(sc, key);
            const GVariantType *vt = g_settings_schema_key_get_value_type(sk);
            gchar *type_str = g_variant_type_dup_string(vt);
            GVariant *def = g_settings_schema_key_get_default_value(sk);
            GString *s = g_string_new(NULL);
            g_string_append_printf(s, "type=%s\n", type_str);
            uint8_t *tmp = g_malloc0(1024);
            if (def != NULL) {
                int n = format_variant(def, tmp, 1024);
                if (n >= 0) g_string_append_printf(s, "default=%s\n", (char *)tmp);
                g_variant_unref(def);
            }
            GVariant *range = g_settings_schema_key_get_range(sk);
            if (range != NULL) {
                if (g_variant_is_of_type(range, G_VARIANT_TYPE("(sv)"))) {
                    const char *kind = NULL;
                    GVariant *val = NULL;
                    g_variant_get(range, "(&sv)", &kind, &val);
                    if (val != NULL && g_strcmp0(kind, "range") == 0 && g_variant_n_children(val) == 2) {
                        GVariant *lo = g_variant_get_child_value(val, 0);
                        GVariant *hi = g_variant_get_child_value(val, 1);
                        int64_t a = 0, b = 0;
                        if (variant_to_int64(lo, &a) && variant_to_int64(hi, &b)) {
                            g_string_append_printf(s, "range=%" G_GINT64_FORMAT ",%" G_GINT64_FORMAT "\n", a, b);
                        }
                        g_variant_unref(lo);
                        g_variant_unref(hi);
                    } else if (val != NULL && (g_strcmp0(kind, "enum") == 0 || g_strcmp0(kind, "flags") == 0) && g_variant_is_of_type(val, G_VARIANT_TYPE_STRING_ARRAY)) {
                        gsize n = 0;
                        const gchar * const *vals = g_variant_get_strv(val, &n);
                        GString *choices = g_string_new(NULL);
                        for (gsize i = 0; i < n; i++) {
                            if (i > 0) g_string_append_c(choices, ',');
                            g_string_append(choices, vals[i]);
                        }
                        g_string_append_printf(s, "choices=%s\n", choices->str);
                        g_string_free(choices, TRUE);
                        g_free((gpointer)vals);
                    }
                    if (val) g_variant_unref(val);
                } else if (g_variant_is_of_type(range, G_VARIANT_TYPE_STRING_ARRAY)) {
                    gsize n = 0;
                    const gchar * const *vals = g_variant_get_strv(range, &n);
                    GString *choices = g_string_new(NULL);
                    for (gsize i = 0; i < n; i++) {
                        if (i > 0) g_string_append_c(choices, ',');
                        g_string_append(choices, vals[i]);
                    }
                    g_string_append_printf(s, "choices=%s\n", choices->str);
                    g_string_free(choices, TRUE);
                    g_free((gpointer)vals);
                }
                g_variant_unref(range);
            }
            g_free(tmp);
            g_free(type_str);
            rc = copy_out_len(s->str, s->len, out, out_len);
            g_string_free(s, TRUE);
            g_settings_schema_key_unref(sk);
        }
        g_settings_schema_unref(sc);
    }
    g_free(schema); g_free(key);
    return rc;
}

/* -------------------------------------------------------------- filesystem */

int32_t obs_c_home_dir(uint8_t *out, size_t out_len) {
    return copy_out(g_get_home_dir(), out, out_len);
}

int32_t obs_c_getenv(const uint8_t *name_p, size_t name_len, uint8_t *out, size_t out_len) {
    char *name = slice_to_cstr(name_p, name_len);
    const char *v = getenv(name);
    int32_t rc = -1;
    if (v != NULL) rc = copy_out(v, out, out_len);
    g_free(name);
    return rc;
}

int64_t obs_c_now_ms(void) {
    return (int64_t)(g_get_real_time() / 1000);
}

int32_t obs_c_now_text(uint8_t *out, size_t out_len) {
    GDateTime *dt = g_date_time_new_now_utc();
    gchar *s = g_date_time_format(dt, "%Y-%m-%dT%H:%M:%SZ");
    int32_t rc = copy_out(s, out, out_len);
    g_free(s);
    g_date_time_unref(dt);
    return rc;
}

int32_t obs_c_fs_read(const uint8_t *path_p, size_t path_len, uint8_t *out, size_t out_len) {
    char *path = slice_to_cstr(path_p, path_len);
    int fd = open(path, O_RDONLY | O_CLOEXEC);
    g_free(path);
    if (fd < 0) return -1;
    if (out == NULL || out_len == 0) { close(fd); return -1; }
    size_t cap = out_len - 1;
    size_t used = 0;
    for (;;) {
        if (used >= cap) {
            char extra;
            ssize_t r = read(fd, &extra, 1);
            if (r > 0) { close(fd); return -1; }
            break;
        }
        ssize_t r = read(fd, out + used, cap - used);
        if (r < 0) {
            if (errno == EINTR) continue;
            close(fd);
            return -1;
        }
        if (r == 0) break;
        used += (size_t)r;
    }
    close(fd);
    out[used] = '\0';
    return (int32_t)used;
}

static mode_t parse_mode(const uint8_t *mode_p, size_t mode_len) {
    char *m = slice_to_cstr(mode_p, mode_len);
    char *end = NULL;
    long v = strtol(m, &end, 8);
    gboolean valid = (end != NULL && *end == '\0' && v >= 0 && v <= 0777);
    g_free(m);
    if (!valid) return 0600;
    return (mode_t)v;
}

static int fsync_parent_dir(const char *path) {
    char *copy = g_strdup(path);
    char *slash = strrchr(copy, '/');
    int rc = 0;
    if (slash != NULL) {
        if (slash == copy) slash[1] = '\0';
        else *slash = '\0';
        int dfd = open(copy, O_RDONLY | O_DIRECTORY | O_CLOEXEC);
        if (dfd >= 0) {
            if (fsync(dfd) != 0) rc = -1;
            close(dfd);
        } else rc = -1;
    }
    g_free(copy);
    return rc;
}

static int write_all_fd(int fd, const uint8_t *data, size_t len) {
    size_t off = 0;
    while (off < len) {
        ssize_t w = write(fd, data + off, len - off);
        if (w < 0) {
            if (errno == EINTR) continue;
            return -1;
        }
        off += (size_t)w;
    }
    return 0;
}

int32_t obs_c_fs_write(const uint8_t *path_p, size_t path_len,
                       const uint8_t *data_p, size_t data_len,
                       const uint8_t *mode_p, size_t mode_len) {
    char *path = slice_to_cstr(path_p, path_len);
    mode_t mode = parse_mode(mode_p, mode_len);
    int32_t rc = -1;
    if (*path == '\0' || path[strlen(path) - 1] == '/') { g_free(path); return -1; }
    if (strstr(path, "/../") != NULL || g_str_has_suffix(path, "/..")) { g_free(path); return -1; }
    char *dir = g_path_get_dirname(path);
    char *base = g_path_get_basename(path);
    static volatile unsigned long seq = 0;
    char *tmp = g_strdup_printf("%s/.%s.tmp.%ld.%lu", dir, base, (long)getpid(), ++seq);
    int fd = open(tmp, O_WRONLY | O_CREAT | O_EXCL | O_CLOEXEC, mode);
    if (fd >= 0) {
        gboolean ok = TRUE;
        if (data_len > 0 && write_all_fd(fd, data_p, data_len) != 0) ok = FALSE;
        if (ok && fsync(fd) != 0) ok = FALSE;
        if (close(fd) != 0) ok = FALSE;
        if (ok && rename(tmp, path) == 0) {
            (void)fsync_parent_dir(path);
            rc = 0;
        } else {
            unlink(tmp);
        }
    }
    g_free(tmp); g_free(dir); g_free(base); g_free(path);
    return rc;
}

int32_t obs_c_fs_append(const uint8_t *path_p, size_t path_len,
                        const uint8_t *data_p, size_t data_len) {
    char *path = slice_to_cstr(path_p, path_len);
    int fd = open(path, O_WRONLY | O_CREAT | O_APPEND | O_CLOEXEC, 0600);
    int32_t rc = -1;
    if (fd >= 0) {
        gboolean ok = write_all_fd(fd, data_p, data_len) == 0;
        if (ok) (void)fsync(fd);
        if (close(fd) != 0) ok = FALSE;
        rc = ok ? 0 : -1;
    }
    g_free(path);
    return rc;
}

int32_t obs_c_fs_delete(const uint8_t *path_p, size_t path_len) {
    char *path = slice_to_cstr(path_p, path_len);
    int32_t rc = unlink(path) == 0 ? 0 : -1;
    g_free(path);
    return rc;
}

int32_t obs_c_fs_exists(const uint8_t *path_p, size_t path_len) {
    char *path = slice_to_cstr(path_p, path_len);
    int32_t rc = (access(path, F_OK) == 0) ? 1 : 0;
    g_free(path);
    return rc;
}

int32_t obs_c_fs_is_dir(const uint8_t *path_p, size_t path_len) {
    char *path = slice_to_cstr(path_p, path_len);
    struct stat st;
    int32_t rc = (stat(path, &st) == 0 && S_ISDIR(st.st_mode)) ? 1 : 0;
    g_free(path);
    return rc;
}

int64_t obs_c_fs_size(const uint8_t *path_p, size_t path_len) {
    char *path = slice_to_cstr(path_p, path_len);
    struct stat st;
    int64_t rc = -1;
    if (stat(path, &st) == 0) rc = (int64_t)st.st_size;
    g_free(path);
    return rc;
}

int32_t obs_c_fs_mkdirs(const uint8_t *path_p, size_t path_len,
                        const uint8_t *mode_p, size_t mode_len) {
    char *path = slice_to_cstr(path_p, path_len);
    mode_t mode = parse_mode(mode_p, mode_len);
    int32_t rc = 0;
    if (*path == '\0' || path[0] != '/') { g_free(path); return -1; }
    size_t len = strlen(path);
    char *buf = g_strdup(path);
    for (size_t i = 1; i <= len; i++) {
        if (buf[i] == '/' || buf[i] == '\0') {
            char saved = buf[i];
            buf[i] = '\0';
            if (buf[0] != '\0') {
                if (mkdir(buf, mode) == 0) {
                    (void)chmod(buf, mode);
                } else if (errno != EEXIST) {
                    rc = -1; break;
                } else {
                    struct stat st;
                    if (stat(buf, &st) != 0 || !S_ISDIR(st.st_mode)) { rc = -1; break; }
                }
            }
            buf[i] = saved;
        }
    }
    g_free(buf); g_free(path);
    return rc;
}

static int cmp_str(gconstpointer a, gconstpointer b) {
    return g_strcmp0(*(const char * const *)a, *(const char * const *)b);
}

int32_t obs_c_fs_list(const uint8_t *dir_p, size_t dir_len, uint8_t *out, size_t out_len) {
    char *path = slice_to_cstr(dir_p, dir_len);
    DIR *d = opendir(path);
    g_free(path);
    if (d == NULL) return -1;
    GPtrArray *names = g_ptr_array_new_with_free_func(g_free);
    struct dirent *ent;
    while ((ent = readdir(d)) != NULL) {
        if (strcmp(ent->d_name, ".") == 0 || strcmp(ent->d_name, "..") == 0) continue;
        g_ptr_array_add(names, g_strdup(ent->d_name));
    }
    closedir(d);
    g_ptr_array_sort(names, cmp_str);
    GString *s = g_string_new(NULL);
    for (guint i = 0; i < names->len; i++) {
        if (i > 0) g_string_append_c(s, '\n');
        g_string_append(s, (const char *)g_ptr_array_index(names, i));
    }
    int32_t rc = copy_out_len(s->str, s->len, out, out_len);
    g_string_free(s, TRUE);
    g_ptr_array_free(names, TRUE);
    return rc;
}

int32_t obs_c_sha256(const uint8_t *data_p, size_t data_len, uint8_t *out, size_t out_len) {
    gchar *hex = g_compute_checksum_for_data(G_CHECKSUM_SHA256, data_p, data_len);
    int32_t rc = copy_out(hex, out, out_len);
    g_free(hex);
    return rc;
}

/* --------------------------------------------------- bounded command capture */

typedef struct {
    gboolean started;
    gboolean timed_out;
    int exit_code;
    size_t out_len;
    gboolean truncated;
} CmdResult;

static int64_t mono_ms(void) {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (int64_t)ts.tv_sec * 1000 + ts.tv_nsec / 1000000;
}

/* Fixed argv only; no shell is ever involved. Reads stdout with a hard byte and
 * time bound; kills the child on timeout. */
static CmdResult run_capture(const char *const argv[], int timeout_ms, uint8_t *out, size_t out_cap) {
    CmdResult res = { FALSE, FALSE, -1, 0, FALSE };
    if (out != NULL && out_cap > 0) out[0] = '\0';
    int pipefd[2];
    if (pipe2(pipefd, O_CLOEXEC) != 0) return res;
    pid_t pid = fork();
    if (pid < 0) { close(pipefd[0]); close(pipefd[1]); return res; }
    if (pid == 0) {
        close(pipefd[0]);
        int devnull = open("/dev/null", O_WRONLY);
        if (devnull >= 0) { dup2(devnull, STDERR_FILENO); if (devnull > 2) close(devnull); }
        dup2(pipefd[1], STDOUT_FILENO);
        if (pipefd[1] > 2) close(pipefd[1]);
        execvp(argv[0], (char *const *)argv);
        _exit(127);
    }
    close(pipefd[1]);
    int flags = fcntl(pipefd[0], F_GETFL, 0);
    if (flags >= 0) fcntl(pipefd[0], F_SETFL, flags | O_NONBLOCK);
    res.started = TRUE;
    int64_t deadline = mono_ms() + timeout_ms;
    size_t cap = (out != NULL && out_cap > 0) ? out_cap - 1 : 0;
    gboolean eof = FALSE;
    char discard[512];
    while (!eof) {
        int64_t left = deadline - mono_ms();
        if (left <= 0) { res.timed_out = TRUE; break; }
        struct pollfd pfd = { pipefd[0], POLLIN | POLLHUP, 0 };
        int pr = poll(&pfd, 1, (int)(left > 50 ? 50 : left));
        if (pr < 0) {
            if (errno == EINTR) continue;
            break;
        }
        if (pr > 0) {
            for (;;) {
                if (out != NULL && res.out_len < cap) {
                    ssize_t r = read(pipefd[0], out + res.out_len, cap - res.out_len);
                    if (r > 0) { res.out_len += (size_t)r; continue; }
                    if (r == 0) { eof = TRUE; break; }
                    if (errno == EINTR) continue;
                    if (errno == EAGAIN || errno == EWOULDBLOCK) break;
                    eof = TRUE; break;
                } else {
                    ssize_t r = read(pipefd[0], discard, sizeof discard);
                    if (r > 0) { res.truncated = TRUE; continue; }
                    if (r == 0) { eof = TRUE; break; }
                    if (errno == EINTR) continue;
                    if (errno == EAGAIN || errno == EWOULDBLOCK) break;
                    eof = TRUE; break;
                }
            }
        }
    }
    close(pipefd[0]);
    if (res.timed_out) {
        kill(pid, SIGKILL);
        waitpid(pid, NULL, 0);
        res.exit_code = -1;
    } else {
        int status = 0;
        for (;;) {
            pid_t w = waitpid(pid, &status, WNOHANG);
            if (w == pid) break;
            if (w < 0) break;
            if (mono_ms() >= deadline) {
                kill(pid, SIGKILL);
                waitpid(pid, &status, 0);
                res.timed_out = TRUE;
                break;
            }
            struct timespec ts = { 0, 5 * 1000 * 1000 };
            nanosleep(&ts, NULL);
        }
        if (WIFEXITED(status)) res.exit_code = WEXITSTATUS(status);
        else res.exit_code = -1;
    }
    if (out != NULL && out_cap > 0) out[res.out_len] = '\0';
    return res;
}

static char *trim_inplace(char *s) {
    if (s == NULL) return s;
    while (*s == ' ' || *s == '\t' || *s == '\n' || *s == '\r') s++;
    size_t n = strlen(s);
    while (n > 0 && (s[n - 1] == '\n' || s[n - 1] == '\r' || s[n - 1] == ' ' || s[n - 1] == '\t')) s[--n] = '\0';
    return s;
}

/* ------------------------------------------------------ system info & D-Bus */

static void sysinfo_add(GString *s, const char *key, const char *value) {
    g_string_append_printf(s, "%s=%s\n", key, (value && *value) ? value : "unknown");
}

int32_t obs_c_sysinfo(uint8_t *out, size_t out_len) {
    GString *s = g_string_new(NULL);
    char *os_name = NULL, *os_ver = NULL;
    gchar *contents = NULL;
    if (g_file_get_contents("/etc/os-release", &contents, NULL, NULL)) {
        gchar **lines = g_strsplit(contents, "\n", -1);
        for (gsize i = 0; lines[i] != NULL; i++) {
            if (g_str_has_prefix(lines[i], "PRETTY_NAME=")) {
                char *v = lines[i] + 12;
                if (*v == '"') { v++; size_t n = strlen(v); if (n > 0 && v[n - 1] == '"') v[n - 1] = '\0'; else if (n > 0 && v[n - 1] == '\n') v[n - 1] = '\0'; }
                g_free(os_name); os_name = g_strdup(v);
            } else if (g_str_has_prefix(lines[i], "VERSION_ID=")) {
                char *v = lines[i] + 11;
                if (*v == '"') { v++; size_t n = strlen(v); if (n > 0 && v[n - 1] == '"') v[n - 1] = '\0'; }
                g_free(os_ver); os_ver = g_strdup(v);
            }
        }
        g_strfreev(lines);
        g_free(contents);
    }
    sysinfo_add(s, "os", os_name ? os_name : "unknown");
    sysinfo_add(s, "os_version", os_ver ? os_ver : "unknown");
    struct utsname uts;
    if (uname(&uts) == 0) sysinfo_add(s, "kernel", uts.release);
    else sysinfo_add(s, "kernel", "unknown");
    sysinfo_add(s, "session", getenv("XDG_SESSION_TYPE"));
    sysinfo_add(s, "desktop", getenv("XDG_CURRENT_DESKTOP"));
    char *shell_path = g_find_program_in_path("gnome-shell");
    if (shell_path != NULL) {
        const char *argv[] = { shell_path, "--version", NULL };
        char buf[256];
        CmdResult r = run_capture(argv, 2500, (uint8_t *)buf, sizeof buf);
        if (r.exit_code == 0 && r.out_len > 0) {
            sysinfo_add(s, "gnome_shell", trim_inplace(buf));
        } else sysinfo_add(s, "gnome_shell", "unknown");
        g_free(shell_path);
    } else sysinfo_add(s, "gnome_shell", "unknown");
    char gtkver[32], adwver[32];
    g_snprintf(gtkver, sizeof gtkver, "%d.%d.%d", GTK_MAJOR_VERSION, GTK_MINOR_VERSION, GTK_MICRO_VERSION);
    g_snprintf(adwver, sizeof adwver, "%d.%d.%d", ADW_MAJOR_VERSION, ADW_MINOR_VERSION, ADW_MICRO_VERSION);
    sysinfo_add(s, "gtk", gtkver);
    sysinfo_add(s, "adwaita", adwver);
    int32_t rc = copy_out_len(s->str, s->len, out, out_len);
    g_free(os_name); g_free(os_ver);
    g_string_free(s, TRUE);
    return rc;
}

static GDBusConnection *session_bus(void) {
    GError *err = NULL;
    GDBusConnection *c = g_bus_get_sync(G_BUS_TYPE_SESSION, NULL, &err);
    if (err) { g_error_free(err); return NULL; }
    return c;
}

static guint extension_state_from_props(GVariant *props) {
    GVariant *v = g_variant_lookup_value(props, "state", NULL);
    if (v == NULL) return 0;
    guint state = 0;
    const GVariantType *t = g_variant_get_type(v);
    if (g_variant_type_equal(t, G_VARIANT_TYPE_DOUBLE)) {
        double d = g_variant_get_double(v);
        if (d >= 0.0 && d < 100.0) state = (guint)(d + 0.5);
    } else {
        int64_t n = 0;
        if (variant_to_int64(v, &n) && n >= 0 && n < 100) state = (guint)n;
    }
    g_variant_unref(v);
    return state;
}

static const char *extension_state_text(guint state) {
    switch (state) {
        case 1: return "enabled";
        case 2: return "disabled";
        case 3: return "error";
        case 4: return "out of date";
        case 5: return "downloading";
        case 6: return "initialized";
        default: return "unknown";
    }
}

int32_t obs_c_extensions_list(uint8_t *out, size_t out_len) {
    if (out && out_len) out[0] = '\0';
    GDBusConnection *conn = session_bus();
    if (conn == NULL) return -1;
    GError *err = NULL;
    GVariant *reply = g_dbus_connection_call_sync(conn,
        "org.gnome.Shell.Extensions", "/org/gnome/Shell/Extensions",
        "org.gnome.Shell.Extensions", "ListExtensions", NULL,
        G_VARIANT_TYPE("(a{sa{sv}})"), G_DBUS_CALL_FLAGS_NONE, 2000, NULL, &err);
    int32_t rc = -1;
    if (reply != NULL) {
        GVariant *dict = g_variant_get_child_value(reply, 0);
        GVariantIter iter;
        const gchar *uuid;
        GVariant *props;
        GString *s = g_string_new(NULL);
        g_variant_iter_init(&iter, dict);
        while (g_variant_iter_next(&iter, "{&s@a{sv}}", &uuid, &props)) {
            guint state = extension_state_from_props(props);
            const gchar *path = "";
            g_variant_lookup(props, "path", "&s", &path);
            g_string_append_printf(s, "%s\t%s\t%s\n", uuid, extension_state_text(state), path);
            g_variant_unref(props);
        }
        if (s->len > 0) {
            rc = copy_out_len(s->str, s->len, out, out_len);
        } else {
            rc = 0;
            if (out && out_len) out[0] = '\0';
        }
        g_string_free(s, TRUE);
        g_variant_unref(dict);
        g_variant_unref(reply);
    }
    if (err) g_error_free(err);
    g_object_unref(conn);
    return rc;
}

int32_t obs_c_extension_info(const uint8_t *uuid_p, size_t uuid_len, uint8_t *out, size_t out_len) {
    char *uuid = slice_to_cstr(uuid_p, uuid_len);
    GDBusConnection *conn = session_bus();
    int32_t rc = -1;
    if (conn != NULL) {
        GError *err = NULL;
        GVariant *reply = g_dbus_connection_call_sync(conn,
            "org.gnome.Shell.Extensions", "/org/gnome/Shell/Extensions",
            "org.gnome.Shell.Extensions", "GetExtensionInfo", g_variant_new("(s)", uuid),
            G_VARIANT_TYPE("(a{sv})"), G_DBUS_CALL_FLAGS_NONE, 2000, NULL, &err);
        if (reply != NULL) {
            GVariant *props = g_variant_get_child_value(reply, 0);
            guint state = extension_state_from_props(props);
            const gchar *path = "";
            g_variant_lookup(props, "path", "&s", &path);
            gchar *text = g_strdup_printf("state=%s\npath=%s\n", extension_state_text(state), path);
            rc = copy_out(text, out, out_len);
            g_free(text);
            g_variant_unref(props);
            g_variant_unref(reply);
        }
        if (err) g_error_free(err);
        g_object_unref(conn);
    }
    g_free(uuid);
    return rc;
}

int32_t obs_c_caffeine_status(uint8_t *out, size_t out_len) {
    GDBusConnection *conn = session_bus();
    int32_t rc = -1;
    if (conn != NULL) {
        GError *err = NULL;
        GVariant *reply = g_dbus_connection_call_sync(conn,
            "org.gnome.SessionManager", "/org/gnome/SessionManager",
            "org.gnome.SessionManager", "IsInhibited", g_variant_new("(u)", 8u),
            G_VARIANT_TYPE("(b)"), G_DBUS_CALL_FLAGS_NONE, 1500, NULL, &err);
        if (reply != NULL) {
            gboolean active = FALSE;
            g_variant_get(reply, "(b)", &active);
            rc = copy_out(active ? "active" : "off", out, out_len);
            g_variant_unref(reply);
        }
        if (err) g_error_free(err);
        g_object_unref(conn);
    }
    return rc;
}

int32_t obs_c_mpris_players(uint8_t *out, size_t out_len) {
    if (out && out_len) out[0] = '\0';
    GDBusConnection *conn = session_bus();
    int32_t rc = -1;
    if (conn != NULL) {
        GError *err = NULL;
        GVariant *reply = g_dbus_connection_call_sync(conn,
            "org.freedesktop.DBus", "/org/freedesktop/DBus",
            "org.freedesktop.DBus", "ListNames", NULL,
            G_VARIANT_TYPE("(as)"), G_DBUS_CALL_FLAGS_NONE, 1500, NULL, &err);
        if (reply != NULL) {
            GVariant *names = g_variant_get_child_value(reply, 0);
            GString *s = g_string_new(NULL);
            gsize n = g_variant_n_children(names);
            for (gsize i = 0; i < n; i++) {
                const gchar *name = NULL;
                g_variant_get_child(names, i, "&s", &name);
                if (name != NULL && g_str_has_prefix(name, "org.mpris.MediaPlayer2.")) {
                    if (s->len > 0) g_string_append_c(s, '\n');
                    g_string_append(s, name);
                }
            }
            rc = copy_out_len(s->str, s->len, out, out_len);
            g_string_free(s, TRUE);
            g_variant_unref(names);
            g_variant_unref(reply);
        }
        if (err) g_error_free(err);
        g_object_unref(conn);
    }
    return rc;
}

int32_t obs_c_power_info(uint8_t *out, size_t out_len) {
    if (out && out_len) out[0] = '\0';
    char *pctl = g_find_program_in_path("powerprofilesctl");
    if (pctl == NULL) return -1;
    char active[128];
    const char *get_argv[] = { pctl, "get", NULL };
    CmdResult r = run_capture(get_argv, 2000, (uint8_t *)active, sizeof active);
    if (r.exit_code != 0) { g_free(pctl); return -1; }
    char *act = trim_inplace(active);
    char listbuf[2048];
    const char *list_argv[] = { pctl, "list", NULL };
    CmdResult lr = run_capture(list_argv, 2000, (uint8_t *)listbuf, sizeof listbuf);
    g_free(pctl);
    GString *avail = g_string_new(NULL);
    if (lr.exit_code == 0) {
        gchar **lines = g_strsplit(listbuf, "\n", -1);
        for (gsize i = 0; lines[i] != NULL; i++) {
            char *line = lines[i];
            if (strstr(line, "Driver") != NULL || strstr(line, "Degraded") != NULL) continue;
            char *colon = strchr(line, ':');
            if (colon == NULL) continue;
            *colon = '\0';
            char *name = trim_inplace(line);
            if (*name == '*') name = trim_inplace(name + 1);
            if (g_strcmp0(name, "performance") != 0 && g_strcmp0(name, "balanced") != 0 && g_strcmp0(name, "power-saver") != 0) continue;
            if (avail->len > 0) g_string_append_c(avail, ',');
            g_string_append(avail, name);
        }
        g_strfreev(lines);
    }
    char *text = g_strdup_printf("active=%s\navailable=%s\n", act, avail->str);
    int32_t rc = copy_out(text, out, out_len);
    g_free(text);
    g_string_free(avail, TRUE);
    return rc;
}

int32_t obs_c_power_set(const uint8_t *name_p, size_t name_len) {
    char *name = slice_to_cstr(name_p, name_len);
    int32_t rc = -1;
    if (g_strcmp0(name, "power-saver") == 0 || g_strcmp0(name, "balanced") == 0 || g_strcmp0(name, "performance") == 0) {
        char *pctl = g_find_program_in_path("powerprofilesctl");
        if (pctl != NULL) {
            char buf[256];
            const char *argv_set[] = { pctl, "set", name, NULL };
            CmdResult r = run_capture(argv_set, 3000, (uint8_t *)buf, sizeof buf);
            if (r.exit_code == 0) {
                const char *argv_get[] = { pctl, "get", NULL };
                CmdResult g = run_capture(argv_get, 2000, (uint8_t *)buf, sizeof buf);
                if (g.exit_code == 0 && g_strcmp0(trim_inplace(buf), name) == 0) rc = 0;
            }
            g_free(pctl);
        }
    }
    g_free(name);
    return rc;
}

int32_t obs_c_which(const uint8_t *name_p, size_t name_len, uint8_t *out, size_t out_len) {
    char *name = slice_to_cstr(name_p, name_len);
    int32_t rc = -1;
    gboolean safe = (*name != '\0' && strchr(name, '/') == NULL);
    for (const char *p = name; *p && safe; p++) {
        if (!(g_ascii_isalnum(*p) || *p == '-' || *p == '_' || *p == '.')) safe = FALSE;
    }
    if (safe) {
        char *path = g_find_program_in_path(name);
        if (path != NULL) {
            rc = copy_out(path, out, out_len);
            g_free(path);
        }
    }
    g_free(name);
    return rc;
}

/* Render bounded Fastfetch terminal output into aligned plain text.
 * Fastfetch prints the logo first, then uses CSI cursor-up/column sequences
 * to draw the system summary to the right of it.  A tiny cursor emulator
 * reconstructs that two-column layout without invoking a shell or any
 * external terminal parser.  Colors and other non-layout CSI sequences are
 * ignored; the result is UTF-8 plain text bounded to 128 x 512 cells. */
#define FF_MAX_ROWS 128
#define FF_MAX_COLS 512

static char *render_fastfetch_plain(const char *in) {
    char *grid = g_malloc0((gsize)FF_MAX_ROWS * FF_MAX_COLS);
    for (int i = 0; i < FF_MAX_ROWS * FF_MAX_COLS; i++) grid[i] = ' ';
    int row = 0, col = 0, max_content_row = -1, max_content_col = 0;
    for (size_t i = 0; in[i] != '\0'; i++) {
        unsigned char c = (unsigned char)in[i];
        if (c == 0x1b) {
            if (in[i + 1] == '[') {
                size_t j = i + 2;
                int n = 0, have_n = 0;
                while (in[j] != '\0' && ((in[j] >= '0' && in[j] <= '9') || in[j] == ';')) {
                    if (in[j] >= '0' && in[j] <= '9') {
                        have_n = 1;
                        if (n < 100000) n = n * 10 + (in[j] - '0');
                    }
                    j++;
                }
                if (!have_n) n = 1;
                if (in[j] == '\0') { i = j - 1; continue; }
                char final = in[j];
                if (final == 'G') col = (n > 0 ? n - 1 : 0);
                else if (final == 'A') row = MAX(0, row - n);
                else if (final == 'B') row += n;
                else if (final == 'C') col += n;
                else if (final == 'D') col = MAX(0, col - n);
                else if (final == 'E') { row += n; col = 0; }
                else if (final == 'F') { row = MAX(0, row - n); col = 0; }
                else if (final == 'H' || final == 'f') {
                    int r = 1, cc = 1;
                    sscanf(in + i + 2, "%d;%d", &r, &cc);
                    row = MAX(0, r - 1);
                    col = MAX(0, cc - 1);
                }
                i = j;
                continue;
            }
            i++;
            continue;
        }
        if (c == '\r') { col = 0; continue; }
        if (c == '\n') { row++; col = 0; continue; }
        if (c == '\t') { col = (col + 8) & ~7; continue; }
        if (c < 0x20 || c == 0x7f) continue;
        if (row >= 0 && row < FF_MAX_ROWS && col >= 0 && col < FF_MAX_COLS - 1) {
            grid[row * FF_MAX_COLS + col] = (char)c;
            if (col > max_content_col) max_content_col = col;
            if (row > max_content_row) max_content_row = row;
        }
        col++;
    }
    GString *s = g_string_new(NULL);
    if (max_content_row >= 0) {
        for (int r = 0; r <= max_content_row; r++) {
            int last = max_content_col;
            while (last >= 0 && grid[r * FF_MAX_COLS + last] == ' ') last--;
            if (last >= 0) g_string_append_len(s, grid + r * FF_MAX_COLS, last + 1);
            if (r < max_content_row) g_string_append_c(s, '\n');
        }
    }
    g_free(grid);
    return g_string_free(s, FALSE);
}

int32_t obs_c_debian_logo(uint8_t *out, size_t out_len) {
    if (out && out_len) out[0] = '\0';
    char *ff = g_find_program_in_path("fastfetch");
    if (ff == NULL) return -1;
    const char *argv[] = { ff, "--logo", "debian",
        "--structure", "os:kernel:de:wm:cpu:gpu:memory:uptime", NULL };
    char buf[8192];
    CmdResult r = run_capture(argv, 3000, (uint8_t *)buf, sizeof buf);
    g_free(ff);
    if (r.exit_code != 0 || r.out_len == 0) return -1;
    char *clean = render_fastfetch_plain(buf);
    int32_t rc = copy_out(clean, out, out_len);
    g_free(clean);
    return rc;
}

/* ------------------------------------------------------ UI glue helpers */

int32_t obs_c_open_folder(const uint8_t *path_p, size_t path_len) {
    char *path = slice_to_cstr(path_p, path_len);
    struct stat st;
    int32_t rc = -1;
    if (stat(path, &st) == 0 && S_ISDIR(st.st_mode)) {
        GError *err = NULL;
        char *uri = g_filename_to_uri(path, NULL, &err);
        if (uri != NULL) {
            if (g_app_info_launch_default_for_uri(uri, NULL, &err)) rc = 0;
            g_free(uri);
        }
        if (err) g_error_free(err);
    }
    g_free(path);
    return rc;
}

int32_t obs_c_open_terminal(void) {
    /* Prefer Kitty (primary translucent terminal); GNOME Terminal is the
     * installed opaque fallback. Both are fixed argv with no shell. */
    char *term = g_find_program_in_path("kitty");
    if (term == NULL) term = g_find_program_in_path("gnome-terminal");
    if (term == NULL) return -1;
    const char *argv[] = { term, NULL };
    GError *err = NULL;
    gboolean ok = g_spawn_async(NULL, (char **)argv, NULL, G_SPAWN_DEFAULT, NULL, NULL, NULL, &err);
    if (err) g_error_free(err);
    g_free(term);
    return ok ? 0 : -1;
}

int32_t obs_c_open_settings(const uint8_t *panel_p, size_t panel_len) {
    char *panel = slice_to_cstr(panel_p, panel_len);
    char *ccc = g_find_program_in_path("gnome-control-center");
    int32_t rc = -1;
    if (ccc != NULL) {
        const char *argv[] = { ccc, panel, NULL };
        GError *err = NULL;
        if (g_spawn_async(NULL, (char **)argv, NULL, G_SPAWN_DEFAULT, NULL, NULL, NULL, &err)) rc = 0;
        if (err) g_error_free(err);
        g_free(ccc);
    }
    g_free(panel);
    return rc;
}

static int copy_file_atomic(const char *src, const char *dest, mode_t mode, char *errbuf, size_t errcap) {
    int in = open(src, O_RDONLY | O_CLOEXEC);
    if (in < 0) {
        g_snprintf(errbuf, errcap, "Selected image is not readable");
        return -1;
    }
    struct stat st;
    if (fstat(in, &st) != 0 || !S_ISREG(st.st_mode)) {
        close(in);
        g_snprintf(errbuf, errcap, "Selected image is not a regular file");
        return -1;
    }
    if (st.st_size <= 0 || (uint64_t)st.st_size > 40ULL * 1024ULL * 1024ULL) {
        close(in);
        g_snprintf(errbuf, errcap, "Selected image size is outside the allowed 1 byte–40 MiB range");
        return -1;
    }
    char *dir = g_path_get_dirname(dest);
    char *base = g_path_get_basename(dest);
    char *tmp = g_strdup_printf("%s/.%s.tmp.%ld", dir, base, (long)getpid());
    int out = open(tmp, O_WRONLY | O_CREAT | O_EXCL | O_CLOEXEC, mode);
    gboolean ok = TRUE;
    if (out < 0) {
        ok = FALSE;
        g_snprintf(errbuf, errcap, "Cannot create managed wallpaper file");
    } else {
        char buf[65536];
        for (;;) {
            ssize_t r = read(in, buf, sizeof buf);
            if (r < 0) { if (errno == EINTR) continue; ok = FALSE; break; }
            if (r == 0) break;
            if (write_all_fd(out, (const uint8_t *)buf, (size_t)r) != 0) { ok = FALSE; break; }
        }
        if (ok && fsync(out) != 0) ok = FALSE;
        if (close(out) != 0) ok = FALSE;
        if (ok) {
            (void)chmod(tmp, mode);
            if (rename(tmp, dest) != 0) ok = FALSE;
            else (void)fsync_parent_dir(dest);
        }
        if (!ok) {
            unlink(tmp);
            g_snprintf(errbuf, errcap, "Failed while writing copied wallpaper");
        }
    }
    close(in);
    g_free(tmp); g_free(dir); g_free(base);
    return ok ? 0 : -1;
}

int32_t obs_c_import_wallpaper(const uint8_t *src_p, size_t src_len,
                               const uint8_t *dest_p, size_t dest_len,
                               uint8_t *out, size_t out_len) {
    char *src = slice_to_cstr(src_p, src_len);
    char *dest = slice_to_cstr(dest_p, dest_len);
    char errbuf[256];
    errbuf[0] = '\0';
    int32_t rc = -1; /* 0 ok; >0 message length; <0 generic error */
    char *managed = g_build_filename(g_get_user_data_dir(), "backgrounds", "obsidian-rice", NULL);
    size_t mlen = strlen(managed);
    gboolean dest_ok = (strncmp(dest, managed, mlen) == 0 && dest[mlen] == '/' &&
                        strstr(dest + mlen, "..") == NULL && strchr(dest + mlen + 1, '/') == NULL &&
                        strlen(dest + mlen + 1) > 0);
    int w = 0, h = 0;
    GdkPixbufFormat *fmt = NULL;
    if (!dest_ok) {
        g_snprintf(errbuf, sizeof errbuf, "Destination is outside the managed wallpaper folder");
    } else if ((fmt = gdk_pixbuf_get_file_info(src, &w, &h)) == NULL) {
        g_snprintf(errbuf, sizeof errbuf, "Selected file is not a readable supported image");
    } else {
        const char *name = gdk_pixbuf_format_get_name(fmt);
        gboolean supported = (g_strcmp0(name, "png") == 0 || g_strcmp0(name, "jpeg") == 0 || g_strcmp0(name, "webp") == 0);
        if (!supported) {
            g_snprintf(errbuf, sizeof errbuf, "Unsupported image format '%s' (expected PNG, JPEG or WebP)", name ? name : "unknown");
        } else if (w < 64 || h < 64 || w > 16384 || h > 16384) {
            g_snprintf(errbuf, sizeof errbuf, "Image dimensions %dx%d are outside the allowed 64–16384 pixel range", w, h);
        } else if (copy_file_atomic(src, dest, 0644, errbuf, sizeof errbuf) != 0) {
            /* errbuf filled */
        } else {
            rc = 0;
        }
        g_free((gpointer)name);
    }
    if (rc != 0 && errbuf[0] != '\0') {
        rc = copy_out(errbuf, out, out_len);
    } else if (rc != 0) {
        rc = -1;
    }
    g_free(src); g_free(dest); g_free(managed);
    return rc;
}

int32_t obs_c_accel_normalize(const uint8_t *text_p, size_t text_len, uint8_t *out, size_t out_len) {
    char *text = slice_to_cstr(text_p, text_len);
    guint keyval = 0;
    GdkModifierType mods = 0;
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wdeprecated-declarations"
    gtk_accelerator_parse(text, &keyval, &mods);
#pragma GCC diagnostic pop
    int32_t rc = -1;
    if (keyval != 0) {
        gchar *name = NULL;
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wdeprecated-declarations"
        name = gtk_accelerator_name(keyval, mods);
#pragma GCC diagnostic pop
        if (name != NULL) {
            rc = copy_out(name, out, out_len);
            g_free(name);
        }
    }
    g_free(text);
    return rc;
}
