#include "commands.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <errno.h>
#include <limits.h>

#include "dir.h"
#include "lexer.h"
#include "open_files.h"

typedef struct {
    uint32_t current_cluster;
    char current_path[1024];
    OpenFileTable open_files;
    bool prompt_on_new_line;
} ShellState;

static void print_prompt(const Fat32Image *fs, const ShellState *state) {
    if (state->prompt_on_new_line) {
        printf("\n");
    }
    printf("%s%s/> ", fs->image_name, state->current_path);
    fflush(stdout);
}

static void print_info(const Fat32Image *fs) {
    printf("Root cluster: %u\n", fs->root_cluster);
    printf("Bytes per sector: %u\n", fs->bytes_per_sector);
    printf("Sectors per cluster: %u\n", fs->sectors_per_cluster);
    printf("Total clusters in data region: %u\n", fs->total_clusters);
    printf("Entries in one FAT: %u\n", (fs->fat_size_sectors * fs->bytes_per_sector) / 4U);
    printf("Image size in bytes: %llu\n", (unsigned long long) fs->image_size);
}

static void build_current_item_path(const ShellState *state, const char *name, char *buffer, size_t size) {
    if (state->current_path[0] == '\0') {
        snprintf(buffer, size, "/%s", name);
        return;
    }

    snprintf(buffer, size, "%s/%s", state->current_path, name);
}

static void push_path(ShellState *state, const char *segment) {
    size_t current_len = strlen(state->current_path);

    if (current_len == 0) {
        snprintf(state->current_path, sizeof(state->current_path), "/%s", segment);
        return;
    }

    snprintf(
        state->current_path + current_len,
        sizeof(state->current_path) - current_len,
        "/%s",
        segment
    );
}

static void pop_path(ShellState *state) {
    char *last_slash;

    if (state->current_path[0] == '\0') {
        return;
    }

    last_slash = strrchr(state->current_path, '/');
    if (last_slash == state->current_path) {
        state->current_path[0] = '\0';
        return;
    }

    if (last_slash != NULL) {
        *last_slash = '\0';
    }
}

static bool handle_cd(Fat32Image *fs, ShellState *state, tokenlist *tokens) {
    Fat32DirEntry entry;
    char display_name[13];
    uint32_t next_cluster;

    if (tokens->size != 2) {
        fprintf(stderr, "Usage: cd <dirname>\n");
        return true;
    }

    if (strcmp(tokens->items[1], ".") == 0) {
        return true;
    }

    if (strcmp(tokens->items[1], "..") == 0 && state->current_cluster == fs->root_cluster) {
        state->current_path[0] = '\0';
        return true;
    }

    if (!fat32_find_directory_entry(
            fs,
            state->current_cluster,
            tokens->items[1],
            &entry,
            display_name,
            sizeof(display_name))) {
        fprintf(stderr, "%s is not a directory in the current path\n", tokens->items[1]);
        return true;
    }

    if ((entry.attr & FAT32_ATTR_DIRECTORY) == 0) {
        fprintf(stderr, "%s is not a directory\n", display_name);
        return true;
    }

    next_cluster = fat32_entry_first_cluster(&entry);
    if (next_cluster == 0) {
        next_cluster = fs->root_cluster;
    }

    state->current_cluster = next_cluster;

    if (strcmp(display_name, "..") == 0) {
        if (state->current_cluster == fs->root_cluster) {
            state->current_path[0] = '\0';
        } else {
            pop_path(state);
        }
    } else if (strcmp(display_name, ".") != 0) {
        push_path(state, display_name);
    }

    return true;
}

static bool lookup_current_file(
    Fat32Image *fs,
    ShellState *state,
    const char *name,
    Fat32DirEntry *entry_out,
    char *display_name,
    size_t display_name_size,
    char *full_path,
    size_t full_path_size
) {
    if (!fat32_find_directory_entry(
            fs,
            state->current_cluster,
            name,
            entry_out,
            display_name,
            display_name_size)) {
        return false;
    }

    if (full_path != NULL && full_path_size > 0) {
        build_current_item_path(state, display_name, full_path, full_path_size);
    }

    return true;
}

static bool handle_open(Fat32Image *fs, ShellState *state, tokenlist *tokens) {
    Fat32DirEntry entry;
    char display_name[13];
    char full_path[1024];
    uint32_t start_cluster;

    if (tokens->size != 3) {
        fprintf(stderr, "Usage: open <filename> <flags>\n");
        return true;
    }

    if (!open_file_table_is_valid_mode(tokens->items[2])) {
        fprintf(stderr, "Invalid mode: %s\n", tokens->items[2]);
        return true;
    }

    if (!lookup_current_file(
            fs,
            state,
            tokens->items[1],
            &entry,
            display_name,
            sizeof(display_name),
            full_path,
            sizeof(full_path))) {
        fprintf(stderr, "%s does not exist\n", tokens->items[1]);
        return true;
    }

    if ((entry.attr & FAT32_ATTR_DIRECTORY) != 0) {
        fprintf(stderr, "%s is a directory\n", display_name);
        return true;
    }

    if (open_file_table_find(&state->open_files, display_name, full_path) >= 0) {
        fprintf(stderr, "%s is already open\n", display_name);
        return true;
    }

    start_cluster = fat32_entry_first_cluster(&entry);
    if (open_file_table_add(
            &state->open_files,
            display_name,
            tokens->items[2],
            entry.file_size,
            start_cluster,
            full_path) < 0) {
        fprintf(stderr, "Open file table is full\n");
        return true;
    }

    return true;
}

static bool handle_close(Fat32Image *fs, ShellState *state, tokenlist *tokens) {
    Fat32DirEntry entry;
    char display_name[13];
    char full_path[1024];
    int open_index;

    if (tokens->size != 2) {
        fprintf(stderr, "Usage: close <filename>\n");
        return true;
    }

    if (!lookup_current_file(
            fs,
            state,
            tokens->items[1],
            &entry,
            display_name,
            sizeof(display_name),
            full_path,
            sizeof(full_path))) {
        fprintf(stderr, "%s does not exist\n", tokens->items[1]);
        return true;
    }

    if ((entry.attr & FAT32_ATTR_DIRECTORY) != 0) {
        fprintf(stderr, "%s is a directory\n", display_name);
        return true;
    }

    open_index = open_file_table_find(&state->open_files, display_name, full_path);
    if (open_index < 0) {
        fprintf(stderr, "%s is not open\n", display_name);
        return true;
    }

    open_file_table_remove(&state->open_files, open_index);
    return true;
}

static bool parse_uint32(const char *text, uint32_t *value) {
    char *end = NULL;
    unsigned long parsed;

    if (text[0] == '\0') {
        return false;
    }

    errno = 0;
    parsed = strtoul(text, &end, 10);
    if (errno != 0 || *end != '\0' || parsed > UINT_MAX) {
        return false;
    }

    *value = (uint32_t) parsed;
    return true;
}

static bool handle_lseek(Fat32Image *fs, ShellState *state, tokenlist *tokens) {
    Fat32DirEntry entry;
    char display_name[13];
    char full_path[1024];
    uint32_t new_offset;
    uint32_t file_size;
    int open_index;

    if (tokens->size != 3) {
        fprintf(stderr, "Usage: lseek <filename> <offset>\n");
        return true;
    }

    if (!parse_uint32(tokens->items[2], &new_offset)) {
        fprintf(stderr, "Invalid offset: %s\n", tokens->items[2]);
        return true;
    }

    if (!lookup_current_file(
            fs,
            state,
            tokens->items[1],
            &entry,
            display_name,
            sizeof(display_name),
            full_path,
            sizeof(full_path))) {
        fprintf(stderr, "%s does not exist\n", tokens->items[1]);
        return true;
    }

    if ((entry.attr & FAT32_ATTR_DIRECTORY) != 0) {
        fprintf(stderr, "%s is a directory\n", display_name);
        return true;
    }

    open_index = open_file_table_find(&state->open_files, display_name, full_path);
    if (open_index < 0) {
        fprintf(stderr, "%s is not open\n", display_name);
        return true;
    }

    file_size = entry.file_size;
    state->open_files.entries[open_index].size = file_size;

    if (new_offset > file_size) {
        fprintf(stderr, "Offset is larger than file size\n");
        return true;
    }

    state->open_files.entries[open_index].offset = new_offset;
    return true;
}

static bool handle_read(Fat32Image *fs, ShellState *state, tokenlist *tokens) {
    Fat32DirEntry entry;
    char display_name[13];
    char full_path[1024];
    uint32_t requested_size;
    int open_index;
    OpenFileEntry *open_entry;
    uint32_t file_size;
    uint32_t remaining;
    uint32_t bytes_to_read;
    uint32_t bytes_read;
    uint8_t last_byte = 0;

    if (tokens->size != 3) {
        fprintf(stderr, "Usage: read <filename> <size>\n");
        return true;
    }

    if (!parse_uint32(tokens->items[2], &requested_size)) {
        fprintf(stderr, "Invalid size: %s\n", tokens->items[2]);
        return true;
    }

    if (!lookup_current_file(
            fs,
            state,
            tokens->items[1],
            &entry,
            display_name,
            sizeof(display_name),
            full_path,
            sizeof(full_path))) {
        fprintf(stderr, "%s does not exist\n", tokens->items[1]);
        return true;
    }

    if ((entry.attr & FAT32_ATTR_DIRECTORY) != 0) {
        fprintf(stderr, "%s is a directory\n", display_name);
        return true;
    }

    open_index = open_file_table_find(&state->open_files, display_name, full_path);
    if (open_index < 0) {
        fprintf(stderr, "%s is not open\n", display_name);
        return true;
    }

    open_entry = &state->open_files.entries[open_index];
    if (!open_file_table_mode_allows_read(open_entry)) {
        fprintf(stderr, "%s is not open for reading\n", display_name);
        return true;
    }

    file_size = entry.file_size;
    open_entry->size = file_size;

    if (open_entry->offset >= file_size || requested_size == 0) {
        state->prompt_on_new_line = false;
        return true;
    }

    remaining = file_size - open_entry->offset;
    bytes_to_read = requested_size;
    if (bytes_to_read > remaining) {
        bytes_to_read = remaining;
    }

    if (!fat32_stream_file_data(
            fs,
            open_entry->start_cluster,
            open_entry->offset,
            bytes_to_read,
            &bytes_read,
            &last_byte)) {
        fprintf(stderr, "Failed to read %s\n", display_name);
        return true;
    }

    open_entry->offset += bytes_read;
    state->prompt_on_new_line = (bytes_read > 0 && last_byte != '\n');
    return true;
}

static bool create_directory_record(
    Fat32Image *fs,
    uint32_t cluster,
    const char *name,
    uint8_t attr,
    uint32_t first_cluster,
    uint32_t file_size
) {
    Fat32DirEntry entry;

    memset(&entry, 0, sizeof(entry));
    if (!fat32_make_short_name(name, entry.name)) {
        fprintf(stderr, "Invalid 8.3 name: %s\n", name);
        return false;
    }

    entry.attr = attr;
    entry.first_cluster_high = (uint16_t) ((first_cluster >> 16) & 0xFFFF);
    entry.first_cluster_low = (uint16_t) (first_cluster & 0xFFFF);
    entry.file_size = file_size;

    if (!fat32_add_directory_entry(fs, cluster, &entry)) {
        fprintf(stderr, "No free directory entry available\n");
        return false;
    }

    return true;
}

static bool initialize_new_directory(Fat32Image *fs, uint32_t cluster, uint32_t parent_cluster) {
    size_t cluster_size = (size_t) fs->bytes_per_sector * fs->sectors_per_cluster;
    uint8_t *buffer = (uint8_t *) calloc(cluster_size, 1);
    Fat32DirEntry *dot;
    Fat32DirEntry *dotdot;

    if (buffer == NULL) {
        fprintf(stderr, "Failed to allocate directory cluster buffer\n");
        return false;
    }

    dot = (Fat32DirEntry *) buffer;
    dotdot = (Fat32DirEntry *) (buffer + FAT32_ENTRY_SIZE);

    fat32_make_short_name(".", dot->name);
    dot->attr = FAT32_ATTR_DIRECTORY;
    dot->first_cluster_high = (uint16_t) ((cluster >> 16) & 0xFFFF);
    dot->first_cluster_low = (uint16_t) (cluster & 0xFFFF);

    fat32_make_short_name("..", dotdot->name);
    dotdot->attr = FAT32_ATTR_DIRECTORY;
    dotdot->first_cluster_high = (uint16_t) ((parent_cluster >> 16) & 0xFFFF);
    dotdot->first_cluster_low = (uint16_t) (parent_cluster & 0xFFFF);

    if (fseek(fs->image, (long) fat32_cluster_to_offset(fs, cluster), SEEK_SET) != 0) {
        free(buffer);
        return false;
    }

    if (fwrite(buffer, cluster_size, 1, fs->image) != 1) {
        free(buffer);
        return false;
    }

    fflush(fs->image);
    free(buffer);
    return true;
}

static bool handle_creat(Fat32Image *fs, ShellState *state, tokenlist *tokens) {
    Fat32DirEntry existing;
    char display_name[13];

    if (tokens->size != 2) {
        fprintf(stderr, "Usage: creat <filename>\n");
        return true;
    }

    if (fat32_find_directory_entry(
            fs,
            state->current_cluster,
            tokens->items[1],
            &existing,
            display_name,
            sizeof(display_name))) {
        fprintf(stderr, "%s already exists\n", display_name);
        return true;
    }

    if (!create_directory_record(fs, state->current_cluster, tokens->items[1], 0x00, 0, 0)) {
        return true;
    }

    state->prompt_on_new_line = false;
    return true;
}

static bool handle_mkdir(Fat32Image *fs, ShellState *state, tokenlist *tokens) {
    Fat32DirEntry existing;
    char display_name[13];
    uint32_t new_cluster;

    if (tokens->size != 2) {
        fprintf(stderr, "Usage: mkdir <dirname>\n");
        return true;
    }

    if (fat32_find_directory_entry(
            fs,
            state->current_cluster,
            tokens->items[1],
            &existing,
            display_name,
            sizeof(display_name))) {
        fprintf(stderr, "%s already exists\n", display_name);
        return true;
    }

    if (!fat32_allocate_cluster(fs, &new_cluster)) {
        fprintf(stderr, "Unable to allocate cluster for new directory\n");
        return true;
    }

    if (!fat32_zero_cluster(fs, new_cluster)
        || !initialize_new_directory(fs, new_cluster, state->current_cluster)
        || !create_directory_record(
            fs,
            state->current_cluster,
            tokens->items[1],
            FAT32_ATTR_DIRECTORY,
            new_cluster,
            0)) {
        fat32_write_fat_entry(fs, new_cluster, 0);
        fprintf(stderr, "Failed to create directory %s\n", tokens->items[1]);
        return true;
    }

    state->prompt_on_new_line = false;
    return true;
}

static bool handle_rm(Fat32Image *fs, ShellState *state, tokenlist *tokens) {
    Fat32DirEntry entry;
    char display_name[13];
    char full_path[1024];
    uint32_t first_cluster;

    if (tokens->size != 2) {
        fprintf(stderr, "Usage: rm <filename>\n");
        return true;
    }

    if (!lookup_current_file(
            fs,
            state,
            tokens->items[1],
            &entry,
            display_name,
            sizeof(display_name),
            full_path,
            sizeof(full_path))) {
        fprintf(stderr, "%s does not exist\n", tokens->items[1]);
        return true;
    }

    if ((entry.attr & FAT32_ATTR_DIRECTORY) != 0) {
        fprintf(stderr, "%s is a directory\n", display_name);
        return true;
    }

    if (open_file_table_find(&state->open_files, display_name, full_path) >= 0) {
        fprintf(stderr, "%s is currently open\n", display_name);
        return true;
    }

    first_cluster = fat32_entry_first_cluster(&entry);
    if (!fat32_mark_directory_entry_deleted(fs, state->current_cluster, display_name)) {
        fprintf(stderr, "Failed to remove %s\n", display_name);
        return true;
    }

    if (!fat32_free_cluster_chain(fs, first_cluster)) {
        fprintf(stderr, "Failed to free clusters for %s\n", display_name);
        return true;
    }

    state->prompt_on_new_line = false;
    return true;
}

static bool handle_rmdir(Fat32Image *fs, ShellState *state, tokenlist *tokens) {
    Fat32DirEntry entry;
    char display_name[13];
    char full_path[1024];
    uint32_t first_cluster;

    if (tokens->size != 2) {
        fprintf(stderr, "Usage: rmdir <dirname>\n");
        return true;
    }

    if (!lookup_current_file(
            fs,
            state,
            tokens->items[1],
            &entry,
            display_name,
            sizeof(display_name),
            full_path,
            sizeof(full_path))) {
        fprintf(stderr, "%s does not exist\n", tokens->items[1]);
        return true;
    }

    if ((entry.attr & FAT32_ATTR_DIRECTORY) == 0) {
        fprintf(stderr, "%s is not a directory\n", display_name);
        return true;
    }

    if (strcmp(display_name, ".") == 0 || strcmp(display_name, "..") == 0) {
        fprintf(stderr, "Cannot remove %s\n", display_name);
        return true;
    }

    if (open_file_table_has_path_prefix(&state->open_files, full_path)) {
        fprintf(stderr, "A file inside %s is currently open\n", display_name);
        return true;
    }

    first_cluster = fat32_entry_first_cluster(&entry);
    if (!fat32_directory_is_empty(fs, first_cluster)) {
        fprintf(stderr, "%s is not empty\n", display_name);
        return true;
    }

    if (!fat32_mark_directory_entry_deleted(fs, state->current_cluster, display_name)) {
        fprintf(stderr, "Failed to remove %s\n", display_name);
        return true;
    }

    if (!fat32_free_cluster_chain(fs, first_cluster)) {
        fprintf(stderr, "Failed to free clusters for %s\n", display_name);
        return true;
    }

    state->prompt_on_new_line = false;
    return true;
}

static bool handle_mv(Fat32Image *fs, ShellState *state, tokenlist *tokens) {
    Fat32DirEntry old_entry;
    char old_display_name[13];
    char old_full_path[1024];
    uint8_t new_short_name[11];
    Fat32DirEntry new_entry;
    char new_display_name[13];

    if (tokens->size != 3) {
        fprintf(stderr, "Usage: mv <oldname> <newname>\n");
        return true;
    }

    if (!lookup_current_file(
            fs,
            state,
            tokens->items[1],
            &old_entry,
            old_display_name,
            sizeof(old_display_name),
            old_full_path,
            sizeof(old_full_path))) {
        fprintf(stderr, "%s does not exist\n", tokens->items[1]);
        return true;
    }

    if (fat32_find_directory_entry(
            fs,
            state->current_cluster,
            tokens->items[2],
            &new_entry,
            new_display_name,
            sizeof(new_display_name))) {
        fprintf(stderr, "%s already exists\n", new_display_name);
        return true;
    }

    if (open_file_table_find(&state->open_files, old_display_name, old_full_path) >= 0) {
        fprintf(stderr, "%s is currently open\n", old_display_name);
        return true;
    }

    if (!fat32_make_short_name(tokens->items[2], new_short_name)) {
        fprintf(stderr, "Invalid 8.3 name: %s\n", tokens->items[2]);
        return true;
    }

    if (!fat32_rename_directory_entry(fs, state->current_cluster, old_display_name, new_short_name)) {
        fprintf(stderr, "Failed to rename %s\n", old_display_name);
        return true;
    }

    state->prompt_on_new_line = false;
    return true;
}

static bool parse_write_command(
    const char *input,
    char *filename,
    size_t filename_size,
    const char **data_start,
    uint32_t *data_length
) {
    const char *cursor = input;
    const char *filename_start;
    const char *filename_end;
    const char *quote_start;
    const char *quote_end;
    const char *trailing;

    while (*cursor == ' ') {
        cursor++;
    }

    if (strncmp(cursor, "write", 5) != 0 || (cursor[5] != ' ' && cursor[5] != '\0')) {
        return false;
    }

    cursor += 5;
    while (*cursor == ' ') {
        cursor++;
    }

    filename_start = cursor;
    while (*cursor != '\0' && *cursor != ' ') {
        cursor++;
    }
    filename_end = cursor;

    if (filename_start == filename_end) {
        return false;
    }

    while (*cursor == ' ') {
        cursor++;
    }

    if (*cursor != '"') {
        return false;
    }
    quote_start = cursor + 1;
    quote_end = strrchr(quote_start, '"');
    if (quote_end == NULL) {
        return false;
    }

    trailing = quote_end + 1;
    while (*trailing == ' ') {
        trailing++;
    }

    if (*trailing != '\0') {
        return false;
    }

    if ((size_t) (filename_end - filename_start) >= filename_size) {
        return false;
    }

    memcpy(filename, filename_start, (size_t) (filename_end - filename_start));
    filename[filename_end - filename_start] = '\0';
    *data_start = quote_start;
    *data_length = (uint32_t) (strrchr(quote_start, '"') - quote_start);
    return true;
}

static bool handle_write(Fat32Image *fs, ShellState *state, const char *input) {
    Fat32DirEntry entry;
    char filename[256];
    char display_name[13];
    char full_path[1024];
    const char *data_start;
    uint32_t data_length;
    uint32_t file_size;
    int open_index;
    OpenFileEntry *open_entry;

    if (!parse_write_command(input, filename, sizeof(filename), &data_start, &data_length)) {
        fprintf(stderr, "Usage: write <filename> \"STRING\"\n");
        return true;
    }

    if (!lookup_current_file(
            fs,
            state,
            filename,
            &entry,
            display_name,
            sizeof(display_name),
            full_path,
            sizeof(full_path))) {
        fprintf(stderr, "%s does not exist\n", filename);
        return true;
    }

    if ((entry.attr & FAT32_ATTR_DIRECTORY) != 0) {
        fprintf(stderr, "%s is a directory\n", display_name);
        return true;
    }

    open_index = open_file_table_find(&state->open_files, display_name, full_path);
    if (open_index < 0) {
        fprintf(stderr, "%s is not open\n", display_name);
        return true;
    }

    open_entry = &state->open_files.entries[open_index];
    if (!open_file_table_mode_allows_write(open_entry)) {
        fprintf(stderr, "%s is not open for writing\n", display_name);
        return true;
    }

    file_size = entry.file_size;
    open_entry->size = file_size;

    if (open_entry->offset > file_size || data_length > file_size - open_entry->offset) {
        fprintf(stderr, "Write would exceed current file size\n");
        return true;
    }

    if (!fat32_write_file_data(
            fs,
            open_entry->start_cluster,
            open_entry->offset,
            (const uint8_t *) data_start,
            data_length)) {
        fprintf(stderr, "Failed to write %s\n", display_name);
        return true;
    }

    open_entry->offset += data_length;
    state->prompt_on_new_line = false;
    return true;
}

static bool execute_command(Fat32Image *fs, ShellState *state, tokenlist *tokens, const char *input) {
    if (tokens->size == 0) {
        return true;
    }

    if (strcmp(tokens->items[0], "exit") == 0) {
        return false;
    }

    if (strcmp(tokens->items[0], "info") == 0) {
        if (tokens->size != 1) {
            fprintf(stderr, "Usage: info\n");
            return true;
        }
        print_info(fs);
        return true;
    }

    if (strcmp(tokens->items[0], "ls") == 0) {
        if (tokens->size != 1) {
            fprintf(stderr, "Usage: ls\n");
            return true;
        }
        fat32_list_directory(fs, state->current_cluster);
        return true;
    }

    if (strcmp(tokens->items[0], "cd") == 0) {
        return handle_cd(fs, state, tokens);
    }

    if (strcmp(tokens->items[0], "open") == 0) {
        return handle_open(fs, state, tokens);
    }

    if (strcmp(tokens->items[0], "close") == 0) {
        return handle_close(fs, state, tokens);
    }

    if (strcmp(tokens->items[0], "lsof") == 0) {
        if (tokens->size != 1) {
            fprintf(stderr, "Usage: lsof\n");
            return true;
        }
        open_file_table_list(&state->open_files);
        return true;
    }

    if (strcmp(tokens->items[0], "lseek") == 0) {
        return handle_lseek(fs, state, tokens);
    }

    if (strcmp(tokens->items[0], "read") == 0) {
        return handle_read(fs, state, tokens);
    }

    if (strcmp(tokens->items[0], "creat") == 0) {
        return handle_creat(fs, state, tokens);
    }

    if (strcmp(tokens->items[0], "mkdir") == 0) {
        return handle_mkdir(fs, state, tokens);
    }

    if (strcmp(tokens->items[0], "pwd") == 0) {
        if (tokens->size != 1) {
            fprintf(stderr, "Usage: pwd\n");
            return true;
        }
        printf("%s\n", state->current_path[0] == '\0' ? "/" : state->current_path);
        return true;
    }

    if (strcmp(tokens->items[0], "rm") == 0) {
        return handle_rm(fs, state, tokens);
    }

    if (strcmp(tokens->items[0], "rmdir") == 0) {
        return handle_rmdir(fs, state, tokens);
    }

    if (strcmp(tokens->items[0], "mv") == 0) {
        return handle_mv(fs, state, tokens);
    }

    if (strcmp(tokens->items[0], "write") == 0) {
        return handle_write(fs, state, input);
    }

    fprintf(stderr, "Unknown command: %s\n", tokens->items[0]);
    return true;
}

int run_shell(Fat32Image *fs) {
    ShellState state;
    bool keep_running = true;

    state.current_cluster = fs->root_cluster;
    state.current_path[0] = '\0';
    open_file_table_init(&state.open_files);
    state.prompt_on_new_line = false;

    while (keep_running) {
        char *input;
        tokenlist *tokens;

        print_prompt(fs, &state);
        input = get_input();
        if (input == NULL) {
            break;
        }

        if (input[0] == '\0' && feof(stdin)) {
            free(input);
            break;
        }

        tokens = get_tokens(input);
        keep_running = execute_command(fs, &state, tokens, input);

        free(input);
        free_tokens(tokens);
    }

    return 0;
}
