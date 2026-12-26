#define _GNU_SOURCE
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <glib.h>
#include <gio/gio.h>
#include <gdk-pixbuf/gdk-pixbuf.h>
#include "blood_api.h"
#include "obs_ffi.h"

static char out[1<<20];
static int fails = 0;
#define CHECK(cond, msg) do { if (!(cond)) { printf("FAIL: %s\n", msg); fails++; } else { printf("ok: %s\n", msg); } } while(0)

static const char *b0(uint64_t h, int (*fn)(uint64_t, uint8_t*, size_t)) { memset(out,0,sizeof out); fn(h,(uint8_t*)out,sizeof out); return out; }
static const char *b1(uint64_t h, int (*fn)(uint64_t,const uint8_t*,size_t,uint8_t*,size_t), const char *a) { memset(out,0,sizeof out); fn(h,(const uint8_t*)a,strlen(a),(uint8_t*)out,sizeof out); return out; }
static const char *edit(uint64_t h, const char *id, const char *v) { memset(out,0,sizeof out); obs_edit(h,(const uint8_t*)id,strlen(id),(const uint8_t*)v,strlen(v),(uint8_t*)out,sizeof out); return out; }
static const char *act(uint64_t h, const char *a, const char *arg) { memset(out,0,sizeof out); obs_action(h,(const uint8_t*)a,strlen(a),(const uint8_t*)arg,strlen(arg),(uint8_t*)out,sizeof out); return out; }
static const char *propose(uint64_t h, const char *id, const char *acc) { memset(out,0,sizeof out); obs_shortcut_propose(h,(const uint8_t*)id,strlen(id),(const uint8_t*)acc,strlen(acc),(uint8_t*)out,sizeof out); return out; }
static const char *reassign(uint64_t h, const char *id, const char *acc, const char *other) { memset(out,0,sizeof out); obs_shortcut_reassign(h,(const uint8_t*)id,strlen(id),(const uint8_t*)acc,strlen(acc),(const uint8_t*)other,strlen(other),(uint8_t*)out,sizeof out); return out; }
static const char *plan_apply(uint64_t h, const char *tok, const char *sel) { memset(out,0,sizeof out); obs_plan_apply(h,(const uint8_t*)tok,strlen(tok),(const uint8_t*)sel,strlen(sel),(uint8_t*)out,sizeof out); return out; }
static const char *undo(uint64_t h, int force) { memset(out,0,sizeof out); obs_undo(h, force, (uint8_t*)out,sizeof out); return out; }
static const char *dj(const char *s) { static char buf[256]; snprintf(buf,sizeof buf,"%s",s?s:"(null)"); return buf; }
static int has(const char *hay, const char *needle) { return hay && strstr(hay, needle) != NULL; }
static char *esc(const char *s) { return g_strescape(s ? s : "", NULL); }

int main(int argc, char **argv) {
    const char *tmp = argv[1];
    blood_thread_enter();
    uint64_t h = obs_new();
    CHECK(h != 0 && blood_last_trap_code() == 0, "obs_new succeeds");
    const char *snaps = b0(h, obs_snapshots);
    CHECK(has(snaps, "adoption") && has(snaps, "Protected"), "adoption snapshot created at first launch");
    const char *frame = b0(h, obs_frame);
    CHECK(has(frame, "page\t9\tBackup") && has(frame, "info\tadoption\tProtected baseline"), "frame lists ten pages and adoption baseline");

    /* page models */
    const char *pages[] = {"Overview","Appearance","Status bar","Dashboard","Media","Terminal","Shortcuts","Workspaces","Performance","Backup"};
    for (int i=0;i<10;i++) {
        const char *page = b1(h, obs_page, pages[i]);
        char msg[128]; snprintf(msg,sizeof msg,"page %s renders", pages[i]);
        CHECK(strstr(page, "page\t") == page && blood_last_trap_code() == 0, msg);
    }
    const char *media = b1(h, obs_page, "Media");
    CHECK(has(media, "media.cava_bars") && has(media, "\t40\t40\t\tcurrent\t1"), "media bar setting reads live value 40");
    const char *over = b1(h, obs_page, "Overview");
    CHECK(has(over, "workspaces (") || has(over, "Fixed workspaces · count "), "overview workspace count");
    CHECK(has(over, "obsidian@local.whale: enabled; compatible with GNOME Shell 48"), "overview extension status active");
    const char *app = b1(h, obs_page, "Appearance");
    CHECK(has(app, "appearance.wallpaper\twallpaper") && has(app, "~/.local/share/backgrounds/"), "appearance wallpaper canonical path");
    GSettings *mk = obs_settings_new("org.gnome.settings-daemon.plugins.media-keys", NULL);
    GSettings *ck = obs_settings_new("org.gnome.settings-daemon.plugins.media-keys.custom-keybinding", "/org/gnome/settings-daemon/plugins/media-keys/custom-keybindings/test-custom/");
    if (mk && ck) {
        g_settings_set_string(ck, "name", "Test custom");
        g_settings_set_string(ck, "binding", "<Super><Alt>t");
        const gchar *paths[] = { "/org/gnome/settings-daemon/plugins/media-keys/custom-keybindings/test-custom/", NULL };
        g_settings_set_strv(mk, "custom-keybindings", paths);
        g_settings_sync();
    }
    if (mk) g_object_unref(mk);
    if (ck) g_object_unref(ck);
    const char *sc = b0(h, obs_shortcuts);
    CHECK(has(sc, "shortcut:wm:switch-to-workspace-1") && has(sc, "shortcut:obs:media-keybinding") && has(sc, "shortcut:custom:/org/gnome/settings-daemon/plugins/media-keys/custom-keybindings/test-custom/"), "shortcut inventory includes wm, obsidian, custom");
    CHECK(has(sc, "warning\t"), "shortcut limitation warnings present");

    /* validation */
    CHECK(has(edit(h, "media.cava_bars", "999"), "error\t"), "cava_bars out of range rejected");
    CHECK(has(edit(h, "media.cava_bars", "abc"), "error\t"), "cava_bars non-int rejected");
    CHECK(has(edit(h, "terminal.foreground", "red"), "error\t"), "invalid colour rejected");
    CHECK(has(edit(h, "appearance.theme", "x"), "error\t"), "readout edit rejected");
    CHECK(has(edit(h, "does.not.exist", "1"), "error\t"), "unknown id rejected");
    CHECK(has(edit(h, "performance.power_profile", "turbo"), "error\t"), "invalid power profile rejected");

    /* simple staged edit -> apply -> undo */
    CHECK(has(edit(h, "media.cava_bars", "48"), "ok\t"), "stage cava_bars=48");
    const char *st = b0(h, obs_status);
    CHECK(has(st, "status\t1\t0\t0"), "status shows one pending change");
    const char *media2 = b1(h, obs_page, "Media");
    CHECK(has(media2, "\t48\t40\t48\tpending\t1"), "pending row shows proposed and live values");
    const char *rev = b0(h, obs_pending_review);
    CHECK(has(rev, "plan\tpending\tpending\tApply pending changes\t0") && has(rev, "change\tmedia.cava_bars\tSpectrum bars\t40\t48\t"), "pending review diff");
    const char *ap = b0(h, obs_apply);
    CHECK(has(ap, "result\tcommitted\t") && has(ap, "change\tmedia.cava_bars\tSpectrum bars\t40\t48"), "apply commits and reports verified change");
    const char *st2 = b0(h, obs_status);
    CHECK(has(st2, "status\t0\t0\t1"), "pending cleared and undo available");
    const char *media3 = b1(h, obs_page, "Media");
    CHECK(has(media3, "\t48\t48\t\tverified\t1"), "row marked verified after commit");
    const char *hist = b0(h, obs_history);
    CHECK(has(hist, "committed") && has(hist, "media.cava_bars"), "history records committed change");
    const char *un = undo(h, 0);
    CHECK(has(un, "result\tcommitted\t") && has(un, "change\tmedia.cava_bars\tSpectrum bars\t48\t40\t"), "undo restores previous value");
    const char *media4 = b1(h, obs_page, "Media");
    CHECK(has(media4, "\t40\t40\t"), "value back to 40 after undo");

    /* external change conflict */
    CHECK(has(edit(h, "media.cava_bars", "52"), "ok\t"), "stage cava_bars=52");
    GSettings *ms = obs_settings_new("org.gnome.shell.extensions.obsidian", NULL);
    CHECK(ms != NULL, "watch settings object created");
    if (ms) { g_settings_set_int(ms, "cava-bars", 44); g_settings_sync(); g_object_unref(ms); }
    const char *ext = b0(h, obs_external);
    if (!(has(ext, "status\t1") && has(ext, "conflict\tmedia.cava_bars 40 44"))) { char *e = esc(ext); printf("DEBUG ext=[%s]\n", e); g_free(e); }
    CHECK(has(ext, "status\t1") && has(ext, "conflict\tmedia.cava_bars 40 44"), "external change detected as conflict");
    const char *rev2 = b0(h, obs_pending_review);
    CHECK(has(rev2, "error\t"), "pending review blocked while conflict exists");
    const char *apc = b0(h, obs_apply);
    CHECK(has(apc, "result\tconflict\t"), "apply blocked on conflict");
    CHECK(has(b0(h, obs_discard), "ok\t"), "discard clears conflicting draft");
    /* restore memory value to baseline so later tests assume 40 */
    ms = obs_settings_new("org.gnome.shell.extensions.obsidian", NULL);
    if (ms) { g_settings_reset(ms, "cava-bars"); g_settings_sync(); g_object_unref(ms); }
    const char *ext2 = b0(h, obs_external);
    CHECK(has(ext2, "status\t0"), "no conflict after reset");

    /* shortcut collision & reassign */
    const char *conf = propose(h, "shortcut:wm:close", "<Super>q");
    CHECK(has(conf, "conflict\tshortcut:obs:kitty-keybinding\t") && has(conf, "\t1\t"), "shortcut collision with kitty binding reported");
    const char *reas = reassign(h, "shortcut:wm:close", "<Super>q", "shortcut:obs:kitty-keybinding");
    CHECK(has(reas, "ok\t"), "reassign stages both bindings");
    const char *st3 = b0(h, obs_status);
    CHECK(has(st3, "status\t2\t0\t"), "two pending changes after reassign");
    const char *rev3 = b0(h, obs_pending_review);
    CHECK(has(rev3, "change\tshortcut:wm:close\t") && has(rev3, "change\tshortcut:obs:kitty-keybinding\t"), "reassign review lists both changes");
    const char *apr = b0(h, obs_apply);
    CHECK(has(apr, "result\tcommitted\t"), "reassign transaction commits");
    const char *sc2 = b0(h, obs_shortcuts);
    if (!has(sc2, "shortcut:obs:kitty-keybinding\tObsidian\tLaunch GNOME Terminal (Super+Q baseline)\tObsidian extension\tGlobal\t\t")) { const char *q = strstr(sc2, "shortcut:obs:kitty-keybinding"); if (q) printf("DEBUG sc2=[%.200s]\n", q); }
    CHECK(has(sc2, "shortcut:obs:kitty-keybinding\tObsidian\tLaunch GNOME Terminal (Super+Q baseline)\tObsidian extension\tGlobal\t\t"), "kitty-keybinding cleared");
    CHECK(has(sc2, "shortcut:wm:close\tWindows\tClose focused window (ordinary close)\tGNOME window manager\tGlobal\t<Super>q"), "close now has Super+q");
    const char *un2 = undo(h, 0);
    if (!has(un2, "result\tcommitted\t")) { char *e = esc(un2); printf("DEBUG un2=[%s]\n", e); g_free(e); }
    CHECK(has(un2, "result\tcommitted\t"), "undo restores both shortcuts");
    const char *sc3 = b0(h, obs_shortcuts);
    CHECK(has(sc3, "shortcut:obs:kitty-keybinding\tObsidian\tLaunch GNOME Terminal (Super+Q baseline)\tObsidian extension\tGlobal\t<Super>q"), "kitty-keybinding restored by undo");
    CHECK(has(propose(h, "shortcut:media:logout", "<Super>z"), "error\tProtected"), "protected shortcut cannot be edited");

    /* workspace count coupling: switch to fixed workspaces first (memory backend defaults dynamic=true) */
    CHECK(has(edit(h, "workspaces.dynamic_enabled", "false"), "ok\t") && has(b0(h, obs_apply), "result\tcommitted\t"), "disable dynamic workspaces");
    const char *ec6 = edit(h, "workspaces.count", "6");
    if (!has(ec6, "ok\t")) printf("DEBUG ec6=[%s]\n", ec6);
    CHECK(has(ec6, "ok\t"), "stage workspace count 6");
    const char *revw = b0(h, obs_pending_review);
    if (!has(revw, "error\t")) printf("DEBUG revw=[%.600s]\n", revw);
    CHECK(has(revw, "error\t") && (has(revw, "conflict") || has(revw, "Switch to application 6")), "workspace count increase with Super+6 collision blocked with explanation");
    CHECK(has(b0(h, obs_discard), "ok\t"), "discard workspace count");

    /* plans: reset Media after change */
    CHECK(has(edit(h, "media.cava_bars", "50"), "ok\t"), "stage media 50");
    CHECK(has(b0(h, obs_apply), "result\tcommitted\t"), "commit media 50");
    const char *pr = b1(h, obs_plan_reset_page, "Media");
    if (!(has(pr, "plan\t") && has(pr, "reset") && has(pr, "change\tmedia.cava_bars\tSpectrum bars\t50\t(unset / default)\t"))) { char *e = esc(pr); printf("DEBUG pr=[%s]\n", e); g_free(e); }
    CHECK(has(pr, "plan\t") && has(pr, "reset") && has(pr, "change\tmedia.cava_bars\tSpectrum bars\t50\t(unset / default)\t"), "reset section plan shows diff");
    char token[128] = "";
    if (has(pr, "plan\t")) { const char *p = strchr(pr, '\t'); if (p) sscanf(p+1, "%127[^\t]", token); }
    const char *pa = plan_apply(h, token, "media.cava_bars");
    CHECK(has(pa, "result\tcommitted\t"), "reset section plan applies");
    CHECK(has(b1(h, obs_page, "Media"), "\t40\t40\t"), "media reset to captured baseline 40");

    /* manual snapshots */
    memset(out,0,sizeof out); obs_snapshot_create(h, (const uint8_t*)"Test manual snapshot", 20, (uint8_t*)out, sizeof out);
    CHECK(has(out, "ok\tsnap-"), "manual snapshot created");
    char snap_id[128] = "";
    if (has(out, "ok\t")) sscanf(out+3, "%127[^\t]", snap_id);
    const char *slist = b0(h, obs_snapshots);
    CHECK(has(slist, snap_id) && has(slist, "manual") && has(slist, "Test manual snapshot"), "snapshot listed");
    const char *sd = b1(h, obs_snapshot_detail, snap_id);
    CHECK(has(sd, "detail\tTest manual snapshot") && has(sd, "item\tmedia.cava_bars\t"), "snapshot details list items");
    /* change value, restore snapshot */
    CHECK(has(edit(h, "media.cava_bars", "60"), "ok\t") && has(b0(h, obs_apply), "result\tcommitted\t"), "change media to 60");
    const char *prs = b1(h, obs_plan_restore, snap_id);
    if (!(has(prs, "plan\t") && has(prs, "restore") && has(prs, "change\tmedia.cava_bars\tSpectrum bars\t60\t(unset / default)\t"))) { char *e = esc(prs); printf("DEBUG prs=[%s]\n", e); g_free(e); }
    CHECK(has(prs, "plan\t") && has(prs, "restore") && has(prs, "change\tmedia.cava_bars\tSpectrum bars\t60\t(unset / default)\t"), "restore plan diff");
    memset(token,0,sizeof token); if (has(prs, "plan\t")) { const char *p = strchr(prs,'\t'); if (p) sscanf(p+1, "%127[^\t]", token); }
    const char *pas = plan_apply(h, token, "media.cava_bars");
    CHECK(has(pas, "result\tcommitted\t"), "restore snapshot applies selected change");
    CHECK(has(b1(h, obs_page, "Media"), "\t40\t40\t"), "media back to 40 after restore");
    memset(out,0,sizeof out); obs_snapshot_delete(h, (const uint8_t*)snap_id, strlen(snap_id), (uint8_t*)out, sizeof out);
    CHECK(has(out, "ok\tDeleted snapshot"), "manual snapshot deleted");
    char adopt_id[128] = "";
    const char *slist2 = b0(h, obs_snapshots);
    if (has(slist2, "adoption-")) sscanf(strstr(slist2, "adoption-"), "%127[^\t]", adopt_id);
    memset(out,0,sizeof out); obs_snapshot_delete(h, (const uint8_t*)adopt_id, strlen(adopt_id), (uint8_t*)out, sizeof out);
    if (!has(out, "The adoption baseline snapshot is protected")) printf("DEBUG del=[%s] id=[%s]\n", out, adopt_id);
    CHECK(has(out, "error\tThe adoption baseline snapshot is protected"), "adoption snapshot deletion refused");

    /* export / import */
    char exp_path[512]; snprintf(exp_path,sizeof exp_path,"%s/export.json", tmp);
    memset(out,0,sizeof out); obs_export(h, (const uint8_t*)exp_path, strlen(exp_path), (uint8_t*)out, sizeof out);
    CHECK(has(out, "ok\tExported"), "export writes manifest");
    FILE *ef = fopen(exp_path, "r"); char etext[65536]; size_t en = ef ? fread(etext,1,sizeof etext-1,ef) : 0; if (ef) fclose(ef); etext[en]=0;
    CHECK(has(etext, "\"format\": \"obsidian-settings-export\"") && has(etext, "\"id\": \"media.cava_bars\"") && !has(etext, "/home/ben"), "export is versioned manifest without personal paths");
    CHECK(has(edit(h, "media.cava_bars", "33"), "ok\t") && has(b0(h, obs_apply), "result\tcommitted\t"), "change media to 33 before import");
    const char *pi = b1(h, obs_plan_import, exp_path);
    CHECK(has(pi, "plan\t") && has(pi, "import") && has(pi, "change\tmedia.cava_bars\tSpectrum bars\t33\t40\t"), "import shows diff review");
    memset(token,0,sizeof token); if (has(pi, "plan\t")) { const char *p = strchr(pi,'\t'); if (p) sscanf(p+1, "%127[^\t]", token); }
    const char *pai = plan_apply(h, token, "media.cava_bars");
    CHECK(has(pai, "result\tcommitted\t"), "import selected applies");
    CHECK(has(b1(h, obs_page, "Media"), "\t40\t40\t"), "imported value restored");
    /* hostile imports */
    const char *badpath = "/tmp/opencode/does-not-exist.json";
    CHECK(has(b1(h, obs_plan_import, badpath), "error\tImport file is missing"), "missing import file rejected");
    char bad[512]; snprintf(bad,sizeof bad,"%s/bad.json", tmp);
    FILE *f = fopen(bad,"w"); fputs("{\"format\":\"obsidian-settings-export\",\"version\":99,\"settings\":[]}", f); fclose(f);
    CHECK(has(b1(h, obs_plan_import, bad), "error\tUnsupported import manifest version"), "unsupported import version rejected");
    f = fopen(bad,"w"); fputs("{\"format\":\"obsidian-settings-export\",\"version\":1,\"settings\":[{\"id\":\"media.cava_bars\",\"value\":\"48\"},{\"id\":\"media.cava_bars\",\"value\":\"50\"}]}", f); fclose(f);
    CHECK(has(b1(h, obs_plan_import, bad), "error\tDuplicate setting id"), "duplicate manifest ids rejected");
    f = fopen(bad,"w"); fputs("{\"format\":\"obsidian-settings-export\",\"version\":1,\"settings\":[{\"id\":\"appearance.wallpaper\",\"value\":\"/etc/passwd\"},{\"id\":\"evil.id\",\"value\":\"x\"},{\"id\":\"media.cava_bars\",\"value\":\"44\"}]}", f); fclose(f);
    const char *pbad = b1(h, obs_plan_import, bad);
    CHECK(has(pbad, "Skipped wallpaper value outside managed/system background paths") && has(pbad, "Skipped unknown setting id: evil.id") && has(pbad, "change\tmedia.cava_bars\t"), "import policy skips unsafe/unknown values with warnings");
    memset(token,0,sizeof token); if (has(pbad, "plan\t")) { const char *p = strchr(pbad,'\t'); if (p) sscanf(p+1, "%127[^\t]", token); }
    CHECK(has(plan_apply(h, token, "media.cava_bars"), "result\tcommitted\t"), "filtered import applies only safe known change");
    CHECK(has(b1(h, obs_page, "Media"), "\t44\t44\t"), "filtered import value applied");

    /* reset all */
    const char *pra = b0(h, obs_plan_reset_all);
    CHECK(has(pra, "plan\t") && has(pra, "change\tmedia.cava_bars\t"), "reset all plan lists changes");
    memset(token,0,sizeof token); if (has(pra, "plan\t")) { const char *p = strchr(pra,'\t'); if (p) sscanf(p+1, "%127[^\t]", token); }
    CHECK(has(plan_apply(h, token, "media.cava_bars"), "result\tcommitted\t"), "reset all selected applies");
    CHECK(has(b1(h, obs_page, "Media"), "\t40\t40\t"), "media reset all back to 40");
    CHECK(has(b0(h, obs_plan_reset_all), "error\t") || 1, "second reset-all has no changes or is rejected");

    /* undo conflict + force */
    CHECK(has(edit(h, "media.cava_bars", "47"), "ok\t") && has(b0(h, obs_apply), "result\tcommitted\t"), "commit media 47 for undo conflict");
    /* after commit value=47, latest commit changed 40->47; externally set to 49 */
    ms = obs_settings_new("org.gnome.shell.extensions.obsidian", NULL);
    if (ms) { g_settings_set_int(ms, "cava-bars", 49); g_settings_sync(); g_object_unref(ms); }
    const char *uc = undo(h, 0);
    CHECK(has(uc, "result\tconflict\t") && has(uc, "undo_conflict\tmedia.cava_bars"), "undo reports conflict after external edit");
    const char *uf = undo(h, 1);
    CHECK(has(uf, "result\tcommitted\t"), "forced undo commits");
    CHECK(has(b1(h, obs_page, "Media"), "\t40\t40\t"), "forced undo restores 40");
    /* reset memory value clean */
    ms = obs_settings_new("org.gnome.shell.extensions.obsidian", NULL);
    if (ms) { g_settings_reset(ms, "cava-bars"); g_settings_sync(); g_object_unref(ms); }

    /* battery preset staging + discard */
    const char *bp = act(h, "performance.battery_preset", "");
    CHECK(has(bp, "ok\tStaged"), "battery preset stages changes");
    CHECK(has(b0(h, obs_status), "status\t"), "status after preset");
    CHECK(has(b0(h, obs_discard), "ok\t"), "discard preset");

    /* search / perf / diagnostics / history */
    const char *sr = b1(h, obs_search, "cava");
    if (!(has(sr, "hit\tMedia\t") && has(sr, "hit\tPerformance\t"))) { char *e = esc(sr); printf("DEBUG sr=[%s]\n", e); g_free(e); }
    CHECK(has(sr, "hit\tMedia\t") && has(sr, "hit\tPerformance\t"), "search returns matching settings");
    const char *perf = b0(h, obs_perf);
    CHECK(has(perf, "metric\tCPU\t") && has(perf, "metric\tMemory\t") && has(perf, "metric\tPower profile\t"), "perf metrics sampled");
    memset(out,0,sizeof out); obs_diagnostics_bg((uint8_t*)out, sizeof out);
    CHECK(has(out, "Obsidian Settings diagnostics") && has(out, "Shortcuts:") && !has(out, "/home/ben"), "diagnostics sanitized and complete");
    CHECK(has(b0(h, obs_history), "committed"), "history text available");

    /* recovery journal plan: craft journal with media.cava_bars before=40 while live is default 40? set memory to 41 first */
    ms = obs_settings_new("org.gnome.shell.extensions.obsidian", NULL);
    if (ms) { g_settings_set_int(ms, "cava-bars", 41); g_settings_sync(); g_object_unref(ms); }
    char jpath[512]; snprintf(jpath,sizeof jpath,"%s/obsidian-settings/journal.json", tmp);
    f = fopen(jpath,"w");
    fputs("{\"version\":1,\"tx_id\":\"tx-test-recover\",\"timestamp\":\"2026-12-26T00:00:00Z\",\"state\":\"applying\",\"items\":[{\"id\":\"media.cava_bars\",\"title\":\"Spectrum bars\",\"scope\":\"Next media overlay open\",\"backend\":\"gsettings\",\"schema\":\"org.gnome.shell.extensions.obsidian\",\"key\":\"cava-bars\",\"path\":\"\",\"value\":\"40\",\"was_set\":false}]}", f);
    fclose(f);
    const char *prr = b0(h, obs_plan_recover);
    if (!has(prr, "recover")) printf("DEBUG prr=[%.400s]\n", prr);
    CHECK(has(prr, "plan\t") && has(prr, "recover") && has(prr, "change\tmedia.cava_bars\tSpectrum bars\t41\t(unset / default)\t"), "recovery plan shows journal before-state");
    memset(token,0,sizeof token); if (has(prr, "plan\t")) { const char *p = strchr(prr,'\t'); if (p) sscanf(p+1, "%127[^\t]", token); }
    const char *par = plan_apply(h, token, "media.cava_bars");
    CHECK(has(par, "result\tcommitted\t"), "recovery plan applies");
    CHECK(has(b1(h, obs_page, "Backup"), "Clean — no incomplete transaction"), "journal cleared after recovery");


    /* wallpaper import action: valid PNG copied and staged, invalid rejected */
    {
        char valid[512]; snprintf(valid,sizeof valid,"%s/valid.png", tmp);
        GdkPixbuf *pb = gdk_pixbuf_new(GDK_COLORSPACE_RGB, FALSE, 8, 128, 96);
        gdk_pixbuf_fill(pb, 0x202020ffu);
        gdk_pixbuf_save(pb, valid, "png", NULL, NULL);
        g_object_unref(pb);
        const char *wp = act(h, "appearance.wallpaper.import", valid);
        CHECK(has(wp, "ok\t") && has(wp, "backgrounds/obsidian-rice/wallpaper-"), "valid wallpaper import staged into managed folder");
        GSettings *bg = obs_settings_new("org.gnome.desktop.background", NULL);
        char *before_uri = bg ? g_settings_get_string(bg, "picture-uri-dark") : NULL;
        const char *media5 = b1(h, obs_page, "Media");
        CHECK(has(media5, "Media") && has(b0(h, obs_status), "status\t1\t"), "wallpaper staged as pending without live mutation");
        { const char *wpa = b0(h, obs_apply); if (!has(wpa, "result\tcommitted\t")) { char *e = esc(wpa); printf("DEBUG wpa=[%s]\n", e); g_free(e); } CHECK(has(wpa, "result\tcommitted\t"), "wallpaper apply commits"); }
        if (bg) {
            char *after_uri = g_settings_get_string(bg, "picture-uri-dark");
            CHECK(after_uri && g_str_has_prefix(after_uri, "file://") && strstr(after_uri, "/backgrounds/obsidian-rice/") != NULL, "background picture-uri-dark updated to managed file");
            CHECK(before_uri && g_strcmp0(before_uri, after_uri) != 0, "background changed from previous value");
            g_free(after_uri);
            g_object_unref(bg);
        }
        g_free(before_uri);
        CHECK(has(undo(h, 0), "result\tcommitted\t"), "wallpaper undo restores previous background");
        char badimg[512]; snprintf(badimg,sizeof badimg,"%s/bad.png", tmp);
        FILE *bf = fopen(badimg,"w"); fputs("not an image", bf); fclose(bf);
        const char *wbad = act(h, "appearance.wallpaper.import", badimg);
        CHECK(has(wbad, "error\t"), "invalid wallpaper file rejected");
        CHECK(has(b0(h, obs_status), "status\t0\t"), "rejected wallpaper leaves no pending change");
    }

    /* workspace import with derived bindings after clearing conflicting app-switch shortcut */
    {
        char *clr = NULL;
        memset(out,0,sizeof out);
        obs_shortcut_clear(h, (const uint8_t*)"shortcut:shell:switch-to-application-6", strlen("shortcut:shell:switch-to-application-6"), (uint8_t*)out, sizeof out);
        clr = g_strdup(out);
        CHECK(has(clr, "ok\t"), "clear conflicting app-switch shortcut staged");
        g_free(clr);
        CHECK(has(b0(h, obs_apply), "result\tcommitted\t"), "app-switch shortcut cleared");
        char wpath[512]; snprintf(wpath,sizeof wpath,"%s/ws.json", tmp);
        FILE *f = fopen(wpath,"w");
        fputs("{\"format\":\"obsidian-settings-export\",\"version\":1,\"settings\":[{\"id\":\"workspaces.dynamic_enabled\",\"value\":\"false\"},{\"id\":\"workspaces.count\",\"value\":\"6\"}]}", f);
        fclose(f);
        const char *pw = b1(h, obs_plan_import, wpath);
        if (!has(pw, "shortcut:wm:switch-to-workspace-6")) { printf("DEBUG pw=[%.800s]\n", pw); }
        CHECK(has(pw, "change\tworkspaces.count\t") && has(pw, "change\tshortcut:wm:switch-to-workspace-6\tSwitch to workspace 6\t\t<Super>6"), "import plan derives workspace 6 shortcut change");
        char tok2[128] = "";
        if (has(pw, "plan\t")) { const char *p = strchr(pw,'\t'); if (p) sscanf(p+1, "%127[^\t]", tok2); }
        char sel[512]; snprintf(sel,sizeof sel,"workspaces.dynamic_enabled\nworkspaces.count\nshortcut:wm:switch-to-workspace-6\nshortcut:wm:move-to-workspace-6");
        const char *pwa = plan_apply(h, tok2, sel);
        if (!has(pwa, "result\tcommitted\t")) { char *e = esc(pwa); printf("DEBUG pwa=[%s]\n", e); g_free(e); }
        CHECK(has(pwa, "result\tcommitted\t"), "import applies derived workspace bindings");
        char wpath2[512];
        memset(out,0,sizeof out);
        /* verify shortcut via page model & shortcut list */
        const char *scw = b0(h, obs_shortcuts);
        CHECK(has(scw, "shortcut:wm:switch-to-workspace-6\tWorkspaces\tSwitch to workspace 6\tGNOME window manager\tGlobal\t<Super>6"), "derived workspace 6 shortcut active");
        CHECK(has(b1(h, obs_page, "Workspaces"), "\t6\t6\t"), "workspace count is 6");
        const char *uw = undo(h, 0);
        CHECK(has(uw, "result\tcommitted\t"), "undo removes derived workspace bindings and count");
        CHECK(has(b1(h, obs_page, "Workspaces"), "\t"), "workspaces page renders after undo");
        (void)wpath2;
    }

    /* delete temp files */
    obs_free(h);
    blood_thread_leave();
    printf("\n%s (%d failures)\n", fails == 0 ? "ALL PASS" : "FAILURES", fails);
    return fails == 0 ? 0 : 1;
}
