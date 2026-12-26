#include <stdio.h>
#include <string.h>
#include <sys/utsname.h>
#include <unistd.h>
#include <common/ui/fs_choice.h>
#include <module/muxshare.h>
#include <common/display/language.h>
#include <common/base/options.h>
#include <common/ui/common.h>

typedef enum { fs_vfat = 0, fs_exfat, fs_ext4 } fs_opt;

static const char *fs_name[FS_CHOICE_COUNT] = {"vfat", "exfat", "ext4"};

// The name shown to the user
static const char *fs_label(const fs_opt opt) {
    switch (opt) {
        case fs_exfat:
            return lang.generic.filesystem.exfat;
        case fs_ext4:
            return lang.generic.filesystem.ext4;
        default:
            return lang.generic.filesystem.vfat;
    }
}

// The line describing what the filesystem is good for
static const char *fs_about(const fs_opt opt) {
    switch (opt) {
        case fs_exfat:
            return lang.generic.filesystem.about_exfat;
        case fs_ext4:
            return lang.generic.filesystem.about_ext4;
        default:
            return lang.generic.filesystem.about_vfat;
    }
}

static int fs_offer[FS_CHOICE_COUNT];
static int fs_offered = 0;

static int mkfs_exists(const char *type) {
    if (strncmp(type, "ext", 3) == 0 && access("/usr/sbin/mke2fs", X_OK) == 0) return 1;

    static const char *dirs[] = {"/sbin/", "/usr/sbin/", "/bin/", "/usr/bin/"};

    for (size_t i = 0; i < A_SIZE(dirs); i++) {
        char path[MAX_BUFFER_SIZE];
        snprintf(path, sizeof(path), "%smkfs.%s", dirs[i], type);

        if (access(path, X_OK) == 0) return 1;
    }

    return 0;
}

static int file_has_text(const char *path, const char *text) {
    FILE *file = fopen(path, "r");
    if (!file) return 0;

    char line[MAX_BUFFER_SIZE];
    int found = 0;
    while (!found && fgets(line, sizeof(line), file))
        found = strstr(line, text) != NULL;

    fclose(file);
    return found;
}

static int kernel_supports(const char *type) {
    char wanted[64];
    snprintf(wanted, sizeof(wanted), "\t%s\n", type);
    if (file_has_text("/proc/filesystems", wanted)) return 1;

    struct utsname uts;
    if (uname(&uts) != 0) return 0;

    char dep[MAX_BUFFER_SIZE];
    snprintf(dep, sizeof(dep), "/lib/modules/%s/modules.dep", uts.release);
    snprintf(wanted, sizeof(wanted), "/%s.ko", type);

    return file_has_text(dep, wanted);
}

// Devices whose kernel has no exFAT (the G350) set device storage/exfat to fuse and mount it with fuse-exfat
static int exfat_uses_fuse(void) {
    return file_has_text(CONF_DEVICE_PATH "storage/exfat", "fuse");
}

static int fs_mountable(const char *type) {
    if (strcmp(type, "exfat") == 0 && exfat_uses_fuse())
        return access("/sbin/mount.exfat-fuse", X_OK) == 0 && kernel_supports("fuse");

    return kernel_supports(type);
}

static void fs_choice_message(char *out, const size_t len, const fs_choice_text *text, const int selected) {
    const int slot = selected >= 0 && selected < fs_offered ? selected : 0;

    snprintf(out, len, "%s\n\n%s", text->description, fs_about(fs_offer[slot]));
}

const char *fs_choice_name(const int slot) {
    if (slot < 0 || slot >= fs_offered) return NULL;

    return fs_name[fs_offer[slot]];
}

const char *fs_choice_label(const int slot) {
    if (slot < 0 || slot >= fs_offered) return NULL;

    return fs_label(fs_offer[slot]);
}

void fs_choice_describe(mux_dialogue *dlg, const fs_choice_text *text) {
    char message[MAX_BUFFER_SIZE];
    fs_choice_message(message, sizeof(message), text, dlg->selected);

    dialogue_set_description(dlg, message);
}

int fs_choice_open(mux_dialogue *dlg, struct theme_config *t, mux_item_t *parent, const fs_choice_text *text) {
    const char *labels[FS_CHOICE_COUNT];
    fs_offered = 0;

    for (int i = 0; i < FS_CHOICE_COUNT; i++) {
        if (!mkfs_exists(fs_name[i]) || !fs_mountable(fs_name[i])) continue;

        fs_offer[fs_offered] = i;
        labels[fs_offered] = fs_label(i);
        fs_offered++;
    }

    if (fs_offered == 0) {
        play_sound(snd_error);
        toast_message(lang.generic.filesystem.no_tooling, tst_wait_m);

        return 0;
    }

    int start = 0;
    for (int i = 0; i < fs_offered; i++) {
        if (fs_offer[i] != fs_exfat) continue;

        start = i;
        break;
    }

    char message[MAX_BUFFER_SIZE];
    fs_choice_message(message, sizeof(message), text, start);

    dialogue_init_choice(
        dlg, t, parent, text->title, message, labels, fs_offered, lang.generic.select, lang.generic.cancel
    );

    dialogue_open_at(dlg, t, start);

    return 1;
}
