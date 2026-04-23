#include "open_files.h"

#include <stdio.h>
#include <string.h>

void open_file_table_init(OpenFileTable *table) {
    memset(table, 0, sizeof(*table));
}

bool open_file_table_is_valid_mode(const char *mode) {
    return strcmp(mode, "-r") == 0
        || strcmp(mode, "-w") == 0
        || strcmp(mode, "-rw") == 0
        || strcmp(mode, "-wr") == 0;
}

int open_file_table_find(const OpenFileTable *table, const char *name, const char *path) {
    int i;

    for (i = 0; i < MAX_OPEN_FILES; i++) {
        if (!table->entries[i].in_use) {
            continue;
        }

        if (strcmp(table->entries[i].name, name) == 0 && strcmp(table->entries[i].path, path) == 0) {
            return i;
        }
    }

    return -1;
}

int open_file_table_add(
    OpenFileTable *table,
    const char *name,
    const char *mode,
    uint32_t size,
    uint32_t start_cluster,
    const char *path
) {
    int i;

    for (i = 0; i < MAX_OPEN_FILES; i++) {
        if (table->entries[i].in_use) {
            continue;
        }

        table->entries[i].in_use = true;
        snprintf(table->entries[i].name, sizeof(table->entries[i].name), "%s", name);
        snprintf(table->entries[i].mode, sizeof(table->entries[i].mode), "%s", mode);
        table->entries[i].offset = 0;
        table->entries[i].size = size;
        table->entries[i].start_cluster = start_cluster;
        snprintf(table->entries[i].path, sizeof(table->entries[i].path), "%s", path);
        return i;
    }

    return -1;
}

bool open_file_table_remove(OpenFileTable *table, int index) {
    if (index < 0 || index >= MAX_OPEN_FILES || !table->entries[index].in_use) {
        return false;
    }

    memset(&table->entries[index], 0, sizeof(table->entries[index]));
    return true;
}

bool open_file_table_mode_allows_read(const OpenFileEntry *entry) {
    return strchr(entry->mode, 'r') != NULL;
}

bool open_file_table_mode_allows_write(const OpenFileEntry *entry) {
    return strchr(entry->mode, 'w') != NULL;
}

void open_file_table_list(const OpenFileTable *table) {
    int i;
    bool any_open = false;

    for (i = 0; i < MAX_OPEN_FILES; i++) {
        if (!table->entries[i].in_use) {
            continue;
        }

        if (!any_open) {
            printf("Index Name Mode Offset Path\n");
            any_open = true;
        }

        printf(
            "%d %s %s %u %s\n",
            i,
            table->entries[i].name,
            table->entries[i].mode,
            table->entries[i].offset,
            table->entries[i].path
        );
    }

    if (!any_open) {
        printf("No files are currently open.\n");
    }
}

bool open_file_table_has_path_prefix(const OpenFileTable *table, const char *prefix) {
    size_t prefix_len = strlen(prefix);
    int i;

    for (i = 0; i < MAX_OPEN_FILES; i++) {
        if (!table->entries[i].in_use) {
            continue;
        }

        if (strncmp(table->entries[i].path, prefix, prefix_len) != 0) {
            continue;
        }

        if (table->entries[i].path[prefix_len] == '\0' || table->entries[i].path[prefix_len] == '/') {
            return true;
        }
    }

    return false;
}
