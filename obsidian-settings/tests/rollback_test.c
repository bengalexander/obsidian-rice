/* Fault-injected rollback/recovery test (AT-37/AT-38 style). Requires an obs_ffi.c
 * built with -DOBS_TEST_FAULT in an isolated GSETTINGS_BACKEND=memory session. */
#define _GNU_SOURCE
#include <stdio.h>
#include <string.h>
#include <stdint.h>
#include <stdlib.h>
#include <glib.h>
#include "blood_api.h"
static char out[1<<20];
static int fails=0;
#define CHECK(c,m) do{ if(!(c)){printf("FAIL: %s\n",m);fails++;} else printf("ok: %s\n",m);}while(0)
static int has(const char *a,const char *b){return a&&strstr(a,b)!=NULL;}
static const char *edit(uint64_t h,const char *id,const char *v){memset(out,0,sizeof out);obs_edit(h,(const uint8_t*)id,strlen(id),(const uint8_t*)v,strlen(v),(uint8_t*)out,sizeof out);return out;}
static const char *page(uint64_t h,const char *p){memset(out,0,sizeof out);obs_page(h,(const uint8_t*)p,strlen(p),(uint8_t*)out,sizeof out);return out;}
int main(void){
    blood_thread_enter();
    uint64_t h=obs_new();
    CHECK(h!=0 && blood_last_trap_code()==0,"state created");
    /* 1. write failure on second op -> first op rolled back and verified */
    CHECK(has(edit(h,"media.cava_bars","48"),"ok\t"),"stage cava_bars=48");
    CHECK(has(edit(h,"terminal.foreground","#ffffff"),"ok\t"),"stage foreground=#ffffff");
    setenv("OBS_FAULT_SET_KEY","foreground-color",1);
    unsetenv("OBS_FAULT_RESET_KEY");
    memset(out,0,sizeof out); obs_apply(h,(uint8_t*)out,sizeof out);
    CHECK(has(out,"result\trolledback\t") && has(out,"Spectrum bars"),"second-op write failure rolls back and reports rolledback");
    CHECK(has(page(h,"Media"),"\t48\t40\t48\tpending\t"),"UI/model still shows pending draft after rollback");
    CHECK(has(page(h,"Backup"),"Clean — no incomplete transaction"),"journal clean after verified rollback");
    { const char *tp = page(h,"Terminal"); CHECK(strstr(tp,"terminal.foreground")!=NULL && strstr(tp,"#ffffff")!=NULL && strstr(tp,"pending")!=NULL,"failed second op remains staged and not applied"); }
    unsetenv("OBS_FAULT_SET_KEY");
    /* verify cava_bars live value restored to default 40 via a fresh page read after discard? first check live via pending base: discard then read */
    memset(out,0,sizeof out); obs_discard(h,(uint8_t*)out,sizeof out);
    CHECK(has(page(h,"Media"),"\t40\t40\t"),"cava_bars live value rolled back to 40 after discard");
    const char *hist = ({ memset(out,0,sizeof out); obs_history(h,(uint8_t*)out,sizeof out); out; });
    CHECK(has(hist,"rolledback"),"history records rolledback transaction");
    /* 2. failure + rollback failure -> RecoveryRequired with journal retained and reviewed recovery */
    CHECK(has(edit(h,"media.cava_bars","48"),"ok\t"),"stage cava_bars=48 again");
    CHECK(has(edit(h,"terminal.foreground","#ffffff"),"ok\t"),"stage foreground=#ffffff again");
    setenv("OBS_FAULT_SET_KEY","foreground-color",1);
    setenv("OBS_FAULT_RESET_KEY","cava-bars",1);
    memset(out,0,sizeof out); obs_apply(h,(uint8_t*)out,sizeof out);
    CHECK(has(out,"result\trecovery_required\t"),"failed rollback reports RecoveryRequired");
    CHECK(has(page(h,"Backup"),"Incomplete transaction"),"journal retained and shown in Backup");
    unsetenv("OBS_FAULT_SET_KEY"); unsetenv("OBS_FAULT_RESET_KEY");
    memset(out,0,sizeof out); obs_discard(h,(uint8_t*)out,sizeof out);
    memset(out,0,sizeof out); obs_plan_recover(h,(uint8_t*)out,sizeof out);
    CHECK(has(out,"plan\t") && has(out,"change\tmedia.cava_bars\t"),"recovery plan offers recorded before-state");
    char copy[1<<16]; g_strlcpy(copy,out,sizeof copy);
    char token[128]=""; char *t=strchr(copy,'\t'); if(t) sscanf(t+1,"%127[^\t]",token);
    memset(out,0,sizeof out); obs_plan_apply(h,(const uint8_t*)token,strlen(token),(const uint8_t*)"media.cava_bars",strlen("media.cava_bars"),(uint8_t*)out,sizeof out);
    CHECK(has(out,"result\tcommitted\t"),"reviewed recovery transaction commits and verifies");
    CHECK(has(page(h,"Media"),"\t40\t40\t"),"cava_bars restored to 40 through recovery plan");
    CHECK(has(page(h,"Backup"),"Clean — no incomplete transaction"),"journal cleared after verified recovery");
    obs_free(h);
    blood_thread_leave();
    printf("\nROLLBACK TEST %s (%d failures)\n", fails==0?"PASS":"FAIL",fails);
    return fails==0?0:1;
}
