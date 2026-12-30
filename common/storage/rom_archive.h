#pragma once

#include <stddef.h>

int rom_archive_is_name(const char *name);

int rom_archive_is_system_name(const char *name);

int rom_archive_split(const char *path, char *archive, size_t archive_size, char *inner, size_t inner_size);

int rom_archive_exists(const char *path, int *is_dir);

int rom_archive_count(const char *archive, const char *inner);

int rom_archive_collect(
    const char *archive, const char *inner, char ***dir_names, char ***dir_paths, int *dir_count, char ***file_names,
    char ***file_paths, int *file_count, int **dir_item_counts
);

void rom_archive_strip_name(const char *name, char *out, size_t out_size);
