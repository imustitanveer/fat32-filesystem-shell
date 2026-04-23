#pragma once

#include <stdbool.h>

#include "fat32.h"

bool fat32_list_directory(Fat32Image *fs, uint32_t start_cluster);
bool fat32_find_directory_entry(
    Fat32Image *fs,
    uint32_t start_cluster,
    const char *name,
    Fat32DirEntry *entry_out,
    char *display_name_out,
    size_t display_name_size
);
void fat32_format_entry_name(const Fat32DirEntry *entry, char *buffer, size_t size);
bool fat32_make_short_name(const char *input, uint8_t short_name[11]);
bool fat32_add_directory_entry(
    Fat32Image *fs,
    uint32_t directory_cluster,
    const Fat32DirEntry *entry
);
bool fat32_mark_directory_entry_deleted(
    Fat32Image *fs,
    uint32_t start_cluster,
    const char *name
);
bool fat32_directory_is_empty(Fat32Image *fs, uint32_t start_cluster);
bool fat32_rename_directory_entry(
    Fat32Image *fs,
    uint32_t start_cluster,
    const char *old_name,
    const uint8_t new_short_name[11]
);
