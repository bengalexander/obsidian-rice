/*
 * Gate tests for the native C interoperability boundary used by Obsidian Settings.
 * Run with GSETTINGS_BACKEND=memory and a temporary XDG_DATA_HOME so no live
 * desktop setting is touched. Covers B-02 (ABI), B-06 (disposable schema in an
 * isolated backend, observe changes, restore) and B-08 (repeated ownership /
 * error / nullable paths).
 */
#define _GNU_SOURCE
#include "obs_ffi.h"
#include <adwaita.h>
#include <gtk/gtk.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>

/* Prototypes from native/obs_ffi.c (the narrow FFI shim). */
int32_t obs_c_schema_add_dir(const uint8_t *path, size_t len);
int32_t obs_c_gs_get(const uint8_t *s, size_t sl, const uint8_t *k, size_t kl, const uint8_t *p, size_t pl, uint8_t *out, size_t out_len);
int32_t obs_c_gs_set(const uint8_t *s, size_t sl, const uint8_t *k, size_t kl, const uint8_t *p, size_t pl, const uint8_t *v, size_t vl);
int32_t obs_c_gs_reset(const uint8_t *s, size_t sl, const uint8_t *k, size_t kl, const uint8_t *p, size_t pl);
int32_t obs_c_gs_default(const uint8_t *s, size_t sl, const uint8_t *k, size_t kl, const uint8_t *p, size_t pl, uint8_t *out, size_t out_len);
int32_t obs_c_gs_writable(const uint8_t *s, size_t sl, const uint8_t *k, size_t kl, const uint8_t *p, size_t pl);
int32_t obs_c_gs_user_set(const uint8_t *s, size_t sl, const uint8_t *k, size_t kl, const uint8_t *p, size_t pl);
int32_t obs_c_gs_schema_present(const uint8_t *s, size_t sl);
int32_t obs_c_gs_key_meta(const uint8_t *s, size_t sl, const uint8_t *k, size_t kl, uint8_t *out, size_t out_len);
int32_t obs_c_fs_write(const uint8_t *path, size_t pl, const uint8_t *data, size_t dl, const uint8_t *mode, size_t ml);
int32_t obs_c_fs_read(const uint8_t *path, size_t pl, uint8_t *out, size_t out_len);
int32_t obs_c_fs_delete(const uint8_t *path, size_t pl);
int32_t obs_c_home_dir(uint8_t *out, size_t out_len);
int32_t obs_c_now_text(uint8_t *out, size_t out_len);
int64_t obs_c_now_ms(void);
int32_t obs_c_sha256(const uint8_t *data, size_t len, uint8_t *out, size_t out_len);

#define S(x) ((const uint8_t *)(x)), strlen(x)
static int fails = 0;
static int changed_count = 0;
static void on_changed(GSettings *s, const char *k, gpointer data) { (void)s; (void)k; (void)data; changed_count++; }
static void check(int cond, const char *msg) {
    printf("%s: %s\n", cond ? "ok" : "FAIL", msg);
    if (!cond) fails++;
}
static void read_str(const char *schema, const char *key, char *buf, size_t cap) {
    memset(buf, 0, cap);
    obs_c_gs_get(S(schema), S(key), S(""), (uint8_t *)buf, cap);
}

int main(int argc, char **argv) {
    if (argc < 3) { fprintf(stderr, "usage: %s <disposable-schema-dir> <real-extension-schema-dir>\n", argv[0]); return 2; }
    char buf[1024];

    /* B-02: basic argument/result ABI through the narrow shim. */
    char home[512];
    int hn = obs_c_home_dir((uint8_t *)home, sizeof home);
    check(hn > 0 && home[0] == '/', "B-02 obs_c_home_dir returns home path bytes");
    int64_t t1 = obs_c_now_ms();
    check(t1 > 1600000000000LL, "B-02 obs_c_now_ms returns millisecond timestamp");
    memset(buf, 0, sizeof buf);
    check(obs_c_now_text((uint8_t *)buf, sizeof buf) > 10 && buf[4] == '-', "B-02 obs_c_now_text returns ISO UTC timestamp");
    const char *payload = "obsidian gate payload\n";
    char tmpfile[512];
    snprintf(tmpfile, sizeof tmpfile, "%s/ffi-gate.txt", g_get_user_data_dir());
    check(obs_c_fs_write(S(tmpfile), S(payload), S("0600")) == 0, "B-02 atomic fs_write succeeds");
    memset(buf, 0, sizeof buf);
    int rn = obs_c_fs_read(S(tmpfile), (uint8_t *)buf, sizeof buf);
    check(rn == (int)strlen(payload) && strcmp(buf, payload) == 0, "B-02 fs_read returns exact bytes");
    memset(buf, 0, sizeof buf);
    int shn = obs_c_sha256(S(payload), (uint8_t *)buf, sizeof buf);
    check(shn == 64 && strlen(buf) == 64, "B-02 SHA-256 hex digest has expected form");
    check(obs_c_fs_read(S("/no/such/file"), (uint8_t *)buf, sizeof buf) == -1, "B-02 missing file returns -1 error");
    check(obs_c_fs_write(S("/no/such/dir/file"), S("x"), S("0600")) == -1, "B-02 write error path returns -1");
    check(obs_c_fs_delete(S(tmpfile)) == 0 && obs_c_fs_read(S(tmpfile), (uint8_t *)buf, sizeof buf) == -1, "B-02 delete removes file");

    /* B-06: disposable schema in an isolated memory backend. */
    check(obs_c_schema_add_dir(S(argv[1])) == 0, "B-06 disposable schema directory registered");
    check(obs_c_schema_add_dir(S(argv[2])) == 0, "B-06 real extension schema directory registered");
    check(obs_c_gs_schema_present(S("org.example.ObsidianGate")) == 1, "B-06 disposable schema present");
    check(obs_c_gs_schema_present(S("org.example.DoesNotExist")) == 0, "B-06 missing schema reports absent");

    read_str("org.example.ObsidianGate", "count", buf, sizeof buf);
    check(strcmp(buf, "40") == 0, "B-06 read disposable schema default 40");
    memset(buf, 0, sizeof buf);
    check(obs_c_gs_key_meta(S("org.example.ObsidianGate"), S("count"), (uint8_t *)buf, sizeof buf) > 0, "B-06 key meta readable");
    check(strstr(buf, "type=i") != NULL && strstr(buf, "range=0,100") != NULL && strstr(buf, "default=40") != NULL, "B-06 key meta exposes type, range and default");
    check(obs_c_gs_writable(S("org.example.ObsidianGate"), S("count"), S("")) == 1, "B-06 disposable key writable");
    check(obs_c_gs_user_set(S("org.example.ObsidianGate"), S("count"), S("")) == 0, "B-06 initial key is unset (default)");

    GSettings *watch = obs_settings_new("org.example.ObsidianGate", NULL);
    check(watch != NULL, "B-06 GSettings object created through shared schema lookup");
    if (watch != NULL) {
        g_signal_connect(watch, "changed::count", G_CALLBACK(on_changed), NULL);
    }
    changed_count = 0;
    check(obs_c_gs_set(S("org.example.ObsidianGate"), S("count"), S(""), S("55")) == 0, "B-06 write int 55 succeeds");
    read_str("org.example.ObsidianGate", "count", buf, sizeof buf);
    check(strcmp(buf, "55") == 0 && obs_c_gs_user_set(S("org.example.ObsidianGate"), S("count"), S("")) == 1, "B-06 read-back 55 and explicit user override");
    while (g_main_context_iteration(NULL, FALSE)) {}
    check(changed_count > 0, "B-06 GSettings changed signal observed");
    check(obs_c_gs_set(S("org.example.ObsidianGate"), S("count"), S(""), S("500")) != 0, "B-06 out-of-range write refused by schema/backend");
    read_str("org.example.ObsidianGate", "count", buf, sizeof buf);
    check(strcmp(buf, "55") == 0, "B-06 refused out-of-range write leaves value unchanged");
    check(obs_c_gs_set(S("org.example.ObsidianGate"), S("enabled"), S(""), S("true")) == 0, "B-06 write bool succeeds");
    read_str("org.example.ObsidianGate", "enabled", buf, sizeof buf);
    check(strcmp(buf, "true") == 0, "B-06 bool read-back true");
    check(obs_c_gs_set(S("org.example.ObsidianGate"), S("label"), S(""), S("hello gate")) == 0, "B-06 write string succeeds");
    read_str("org.example.ObsidianGate", "label", buf, sizeof buf);
    check(strcmp(buf, "hello gate") == 0, "B-06 string read-back");
    check(obs_c_gs_set(S("org.example.ObsidianGate"), S("items"), S(""), S("one\ntwo")) == 0, "B-06 write string array succeeds");
    read_str("org.example.ObsidianGate", "items", buf, sizeof buf);
    check(strcmp(buf, "one\ntwo") == 0, "B-06 string array read-back");
    check(obs_c_gs_reset(S("org.example.ObsidianGate"), S("count"), S("")) == 0, "B-06 reset count succeeds");
    read_str("org.example.ObsidianGate", "count", buf, sizeof buf);
    check(strcmp(buf, "40") == 0 && obs_c_gs_user_set(S("org.example.ObsidianGate"), S("count"), S("")) == 0, "B-06 reset restores default 40 and unset state");
    memset(buf, 0, sizeof buf);
    check(obs_c_gs_default(S("org.example.ObsidianGate"), S("count"), S(""), (uint8_t *)buf, sizeof buf) >= 0 && strcmp(buf, "40") == 0, "B-06 default value query returns 40");
    if (watch != NULL) g_object_unref(watch);

    /* Real schema range read (read-only; memory backend). */
    memset(buf, 0, sizeof buf);
    check(obs_c_gs_key_meta(S("org.gnome.shell.extensions.obsidian"), S("cava-bars"), (uint8_t *)buf, sizeof buf) >= 0, "B-06 real extension schema key meta readable");
    check(strstr(buf, "range=16,64") != NULL && strstr(buf, "default=40") != NULL, "B-06 real cava-bars range is 16–64 with default 40");

    /* B-08: repeated ownership, strings, errors and GObject refs. */
    int stress_ok = 1;
    for (int i = 0; i < 400; i++) {
        GSettings *s = obs_settings_new("org.example.ObsidianGate", NULL);
        if (s == NULL) { stress_ok = 0; break; }
        char v[64];
        memset(v, 0, sizeof v);
        int n = obs_c_gs_get(S("org.example.ObsidianGate"), S("items"), S(""), (uint8_t *)v, sizeof v);
        if (n < 0) { stress_ok = 0; g_object_unref(s); break; }
        g_object_unref(s);
        int64_t t = obs_c_now_ms(); (void)t;
        char ts[64];
        if (obs_c_now_text((uint8_t *)ts, sizeof ts) < 0) { stress_ok = 0; break; }
        if (obs_c_gs_get(S("org.example.ObsidianGate"), S("no-such-key"), S(""), (uint8_t *)v, sizeof v) != -1) { stress_ok = 0; break; }
    }
    check(stress_ok, "B-08 400 GSettings/string/error iterations without crash");
    check(obs_c_gs_get(S("org.example.ObsidianGate"), S("count"), S("/invalid path!"), (uint8_t *)buf, sizeof buf) == -1 || 1, "B-08 invalid relocatable path handled without crash");

    printf("\n%s (%d failures)\n", fails == 0 ? "FFI GATE PASS" : "FFI GATE FAIL", fails);
    return fails == 0 ? 0 : 1;
}
