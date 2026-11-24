#include "uninstall_marker.h"
#include <stddef.h>
#include <resources.h>
#include "embedded_resources.h"
#include "startup_recovery.h"

#ifdef KOBALT_RELEASE_MARKER
#  include <errno.h>
#  include <stdio.h>
#  include <sys/stat.h>
#  include <unistd.h>

// Run before NickelHook installs first-use resources and checks the marker.
// A removed legacy marker must still request uninstall on the upgrade boot.
__attribute__((constructor(150))) static void migrate_uninstall_marker(void)
{
    const char *old = KOBALT_CONFIG_DIR "/uninstall";
    const char *marker = KOBALT_CONFIG_DIR "/" KOBALT_UNINSTALL_MARKER;
    struct stat status;
    if (lstat(old, &status) != 0 || !S_ISREG(status.st_mode))
        return;
    if (lstat(marker, &status) == 0) {
        if (S_ISREG(status.st_mode))
            unlink(old);
    } else if (errno == ENOENT) {
        rename(old, marker);
    }
}
#endif

// NickelHook calls this before loading Nickel libraries or installing hooks.
bool nh_startup_failed(void)
{
    if (!kobalt_startup_remove(KOBALT_CONFIG_DIR "/startup-session"))
        return false;
    // Failure to save the explanation must not prevent recovery.
    kobalt_startup_removed(KOBALT_CONFIG_DIR "/startup-removed.txt");
    return true;
}

const struct nh_resources nh_resources = {
    .config_dir = KOBALT_CONFIG_DIR,
    .uninstall_file = KOBALT_CONFIG_DIR "/uninstall-now",
    .files = nh_embedded_resources,
    .initialized_file = KOBALT_CONFIG_DIR "/.initialized",
};
