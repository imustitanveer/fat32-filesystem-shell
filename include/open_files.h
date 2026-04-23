#pragma once

#include <stdbool.h>
#include <stdint.h>

#define MAX_OPEN_FILES 10

typedef struct {
    bool in_use;
    char name[13];
    char mode[4];
    uint32_t offset;
    uint32_t size;
    uint32_t start_cluster;
    char path[1024];
} OpenFileEntry;

typedef struct {
    OpenFileEntry entries[MAX_OPEN_FILES];
} OpenFileTable;

void open_file_table_init(OpenFileTable *table);
int open_file_table_add(
    OpenFileTable *table,
    const char *name,
    const char *mode,
    uint32_t size,
    uint32_t start_cluster,
    const char *path
);
int open_file_table_find(const OpenFileTable *table, const char *name, const char *path);
bool open_file_table_remove(OpenFileTable *table, int index);
bool open_file_table_mode_allows_read(const OpenFileEntry *entry);
bool open_file_table_mode_allows_write(const OpenFileEntry *entry);
void open_file_table_list(const OpenFileTable *table);
bool open_file_table_is_valid_mode(const char *mode);
bool open_file_table_has_path_prefix(const OpenFileTable *table, const char *prefix);
