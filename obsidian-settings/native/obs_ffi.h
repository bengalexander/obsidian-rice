#ifndef OBS_FFI_H
#define OBS_FFI_H

#include <glib.h>
#include <gio/gio.h>
#include <stdint.h>
#include <stddef.h>

/* Shared by native/obs_ffi.c (Blood FFI adapters) and native/gtk_host.c (GTK UI).
 * This header contains no application logic; it only exposes the schema lookup
 * helper that both sides need for the extension schema directory. */
GSettings *obs_settings_new(const char *schema_id, const char *path);

#endif
