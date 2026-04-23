#include "dir.h"

#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static bool names_equal_ignore_case(const char *left, const char *right) {
    while (*left != '\0' && *right != '\0') {
        if (toupper((unsigned char) *left) != toupper((unsigned char) *right)) {
            return false;
        }
        left++;
        right++;
    }

    return *left == '\0' && *right == '\0';
}

static bool should_skip_entry(const Fat32DirEntry *entry) {
    if (entry->name[0] == 0x00 || entry->name[0] == 0xE5) {
        return true;
    }

    if ((entry->attr & FAT32_ATTR_LFN) == FAT32_ATTR_LFN) {
        return true;
    }

    if ((entry->attr & FAT32_ATTR_VOLUME_ID) == FAT32_ATTR_VOLUME_ID) {
        return true;
    }

    return false;
}

static bool directory_entry_is_free(const Fat32DirEntry *entry) {
    return entry->name[0] == 0x00 || entry->name[0] == 0xE5;
}

void fat32_format_entry_name(const Fat32DirEntry *entry, char *buffer, size_t size) {
    char base[9];
    char ext[4];
    size_t base_len = 0;
    size_t ext_len = 0;
    size_t i;

    memset(base, 0, sizeof(base));
    memset(ext, 0, sizeof(ext));

    if (entry->name[0] == '.') {
        base[base_len++] = '.';
        if (entry->name[1] == '.') {
            base[base_len++] = '.';
        }
        snprintf(buffer, size, "%s", base);
        return;
    }

    for (i = 0; i < 8 && entry->name[i] != ' '; i++) {
        base[base_len++] = (char) entry->name[i];
    }

    for (i = 8; i < 11 && entry->name[i] != ' '; i++) {
        ext[ext_len++] = (char) entry->name[i];
    }

    if (ext_len > 0) {
        snprintf(buffer, size, "%s.%s", base, ext);
    } else {
        snprintf(buffer, size, "%s", base);
    }
}

bool fat32_list_directory(Fat32Image *fs, uint32_t start_cluster) {
    size_t cluster_size = (size_t) fs->bytes_per_sector * fs->sectors_per_cluster;
    uint8_t *buffer = (uint8_t *) malloc(cluster_size);
    uint32_t cluster = start_cluster;
    bool ok = true;
    bool done = false;

    if (buffer == NULL) {
        fprintf(stderr, "Failed to allocate directory buffer\n");
        return false;
    }

    while (!fat32_is_end_of_chain(cluster) && !done) {
        size_t offset;

        if (fseek(fs->image, (long) fat32_cluster_to_offset(fs, cluster), SEEK_SET) != 0) {
            perror("fseek");
            ok = false;
            break;
        }

        if (fread(buffer, cluster_size, 1, fs->image) != 1) {
            fprintf(stderr, "Failed to read directory cluster %u\n", cluster);
            ok = false;
            break;
        }

        for (offset = 0; offset < cluster_size; offset += FAT32_ENTRY_SIZE) {
            const Fat32DirEntry *entry = (const Fat32DirEntry *) (buffer + offset);
            char name[13];

            if (entry->name[0] == 0x00) {
                done = true;
                break;
            }

            if (should_skip_entry(entry)) {
                continue;
            }

            fat32_format_entry_name(entry, name, sizeof(name));
            printf("%s\n", name);
        }

        if (!done) {
            cluster = fat32_read_fat_entry(fs, cluster, &ok);
            if (!ok) {
                fprintf(stderr, "Failed to read FAT entry for cluster %u\n", cluster);
                break;
            }
        }
    }

    free(buffer);
    return ok;
}

bool fat32_find_directory_entry(
    Fat32Image *fs,
    uint32_t start_cluster,
    const char *name,
    Fat32DirEntry *entry_out,
    char *display_name_out,
    size_t display_name_size
) {
    size_t cluster_size = (size_t) fs->bytes_per_sector * fs->sectors_per_cluster;
    uint8_t *buffer = (uint8_t *) malloc(cluster_size);
    uint32_t cluster = start_cluster;
    bool ok = true;
    bool found = false;

    if (buffer == NULL) {
        fprintf(stderr, "Failed to allocate directory buffer\n");
        return false;
    }

    while (!fat32_is_end_of_chain(cluster) && !found) {
        size_t offset;

        if (fseek(fs->image, (long) fat32_cluster_to_offset(fs, cluster), SEEK_SET) != 0) {
            perror("fseek");
            break;
        }

        if (fread(buffer, cluster_size, 1, fs->image) != 1) {
            fprintf(stderr, "Failed to read directory cluster %u\n", cluster);
            break;
        }

        for (offset = 0; offset < cluster_size; offset += FAT32_ENTRY_SIZE) {
            const Fat32DirEntry *entry = (const Fat32DirEntry *) (buffer + offset);
            char entry_name[13];

            if (entry->name[0] == 0x00) {
                free(buffer);
                return false;
            }

            if (should_skip_entry(entry)) {
                continue;
            }

            fat32_format_entry_name(entry, entry_name, sizeof(entry_name));
            if (!names_equal_ignore_case(entry_name, name)) {
                continue;
            }

            if (entry_out != NULL) {
                memcpy(entry_out, entry, sizeof(*entry_out));
            }
            if (display_name_out != NULL && display_name_size > 0) {
                snprintf(display_name_out, display_name_size, "%s", entry_name);
            }
            found = true;
            break;
        }

        if (!found) {
            cluster = fat32_read_fat_entry(fs, cluster, &ok);
            if (!ok) {
                fprintf(stderr, "Failed to read FAT entry while searching for %s\n", name);
                break;
            }
        }
    }

    free(buffer);
    return found;
}

bool fat32_make_short_name(const char *input, uint8_t short_name[11]) {
    size_t length = strlen(input);
    size_t base_len = 0;
    size_t ext_len = 0;
    size_t i;
    const char *dot = strchr(input, '.');

    if (length == 0 || strchr(input, '/') != NULL || strchr(input, ' ') != NULL) {
        return false;
    }

    memset(short_name, ' ', 11);

    if (strcmp(input, ".") == 0) {
        short_name[0] = '.';
        return true;
    }

    if (strcmp(input, "..") == 0) {
        short_name[0] = '.';
        short_name[1] = '.';
        return true;
    }

    if (dot != NULL) {
        if (strchr(dot + 1, '.') != NULL) {
            return false;
        }
        base_len = (size_t) (dot - input);
        ext_len = strlen(dot + 1);
    } else {
        base_len = length;
        ext_len = 0;
    }

    if (base_len == 0 || base_len > 8 || ext_len > 3) {
        return false;
    }

    for (i = 0; i < base_len; i++) {
        if (!isalnum((unsigned char) input[i])) {
            return false;
        }
        short_name[i] = (uint8_t) toupper((unsigned char) input[i]);
    }

    for (i = 0; i < ext_len; i++) {
        unsigned char ch = (unsigned char) dot[1 + i];
        if (!isalnum(ch)) {
            return false;
        }
        short_name[8 + i] = (uint8_t) toupper(ch);
    }

    return true;
}

bool fat32_add_directory_entry(
    Fat32Image *fs,
    uint32_t directory_cluster,
    const Fat32DirEntry *entry
) {
    size_t cluster_size = (size_t) fs->bytes_per_sector * fs->sectors_per_cluster;
    uint8_t *buffer = (uint8_t *) malloc(cluster_size);
    uint32_t cluster = directory_cluster;
    bool ok = true;

    if (buffer == NULL) {
        return false;
    }

    while (!fat32_is_end_of_chain(cluster)) {
        size_t offset;
        uint32_t current_cluster = cluster;

        if (fseek(fs->image, (long) fat32_cluster_to_offset(fs, current_cluster), SEEK_SET) != 0) {
            break;
        }

        if (fread(buffer, cluster_size, 1, fs->image) != 1) {
            break;
        }

        for (offset = 0; offset < cluster_size; offset += FAT32_ENTRY_SIZE) {
            Fat32DirEntry *slot = (Fat32DirEntry *) (buffer + offset);

            if (!directory_entry_is_free(slot)) {
                continue;
            }

            memcpy(slot, entry, sizeof(*entry));

            if (fseek(fs->image, (long) (fat32_cluster_to_offset(fs, current_cluster) + offset), SEEK_SET) != 0) {
                free(buffer);
                return false;
            }

            if (fwrite(slot, sizeof(*entry), 1, fs->image) != 1) {
                free(buffer);
                return false;
            }

            fflush(fs->image);
            free(buffer);
            return true;
        }

        cluster = fat32_read_fat_entry(fs, current_cluster, &ok);
        if (!ok) {
            break;
        }

        if (fat32_is_end_of_chain(cluster)) {
            uint32_t new_cluster;
            Fat32DirEntry *new_slot;

            if (!fat32_allocate_cluster(fs, &new_cluster)) {
                break;
            }

            if (!fat32_write_fat_entry(fs, current_cluster, new_cluster)
                || !fat32_write_fat_entry(fs, new_cluster, FAT32_CLUSTER_MASK)
                || !fat32_zero_cluster(fs, new_cluster)) {
                fat32_write_fat_entry(fs, current_cluster, FAT32_CLUSTER_MASK);
                fat32_write_fat_entry(fs, new_cluster, 0);
                break;
            }

            memset(buffer, 0, cluster_size);
            new_slot = (Fat32DirEntry *) buffer;
            memcpy(new_slot, entry, sizeof(*entry));

            if (fseek(fs->image, (long) fat32_cluster_to_offset(fs, new_cluster), SEEK_SET) != 0) {
                fat32_write_fat_entry(fs, current_cluster, FAT32_CLUSTER_MASK);
                fat32_write_fat_entry(fs, new_cluster, 0);
                break;
            }

            if (fwrite(buffer, cluster_size, 1, fs->image) != 1) {
                fat32_write_fat_entry(fs, current_cluster, FAT32_CLUSTER_MASK);
                fat32_write_fat_entry(fs, new_cluster, 0);
                break;
            }

            fflush(fs->image);
            free(buffer);
            return true;
        }
    }

    free(buffer);
    return false;
}

bool fat32_mark_directory_entry_deleted(
    Fat32Image *fs,
    uint32_t start_cluster,
    const char *name
) {
    size_t cluster_size = (size_t) fs->bytes_per_sector * fs->sectors_per_cluster;
    uint8_t *buffer = (uint8_t *) malloc(cluster_size);
    uint32_t cluster = start_cluster;
    bool ok = true;

    if (buffer == NULL) {
        return false;
    }

    while (!fat32_is_end_of_chain(cluster)) {
        size_t offset;

        if (fseek(fs->image, (long) fat32_cluster_to_offset(fs, cluster), SEEK_SET) != 0) {
            break;
        }

        if (fread(buffer, cluster_size, 1, fs->image) != 1) {
            break;
        }

        for (offset = 0; offset < cluster_size; offset += FAT32_ENTRY_SIZE) {
            Fat32DirEntry *entry = (Fat32DirEntry *) (buffer + offset);
            char entry_name[13];

            if (entry->name[0] == 0x00) {
                free(buffer);
                return false;
            }

            if (should_skip_entry(entry)) {
                continue;
            }

            fat32_format_entry_name(entry, entry_name, sizeof(entry_name));
            if (!names_equal_ignore_case(entry_name, name)) {
                continue;
            }

            entry->name[0] = 0xE5;
            if (fseek(fs->image, (long) (fat32_cluster_to_offset(fs, cluster) + offset), SEEK_SET) != 0) {
                free(buffer);
                return false;
            }

            if (fwrite(entry, sizeof(*entry), 1, fs->image) != 1) {
                free(buffer);
                return false;
            }

            fflush(fs->image);
            free(buffer);
            return true;
        }

        cluster = fat32_read_fat_entry(fs, cluster, &ok);
        if (!ok) {
            break;
        }
    }

    free(buffer);
    return false;
}

bool fat32_directory_is_empty(Fat32Image *fs, uint32_t start_cluster) {
    size_t cluster_size = (size_t) fs->bytes_per_sector * fs->sectors_per_cluster;
    uint8_t *buffer = (uint8_t *) malloc(cluster_size);
    uint32_t cluster = start_cluster;
    bool ok = true;

    if (buffer == NULL) {
        return false;
    }

    while (!fat32_is_end_of_chain(cluster)) {
        size_t offset;

        if (fseek(fs->image, (long) fat32_cluster_to_offset(fs, cluster), SEEK_SET) != 0) {
            break;
        }

        if (fread(buffer, cluster_size, 1, fs->image) != 1) {
            break;
        }

        for (offset = 0; offset < cluster_size; offset += FAT32_ENTRY_SIZE) {
            Fat32DirEntry *entry = (Fat32DirEntry *) (buffer + offset);
            char entry_name[13];

            if (entry->name[0] == 0x00) {
                free(buffer);
                return true;
            }

            if (should_skip_entry(entry)) {
                continue;
            }

            fat32_format_entry_name(entry, entry_name, sizeof(entry_name));
            if (strcmp(entry_name, ".") == 0 || strcmp(entry_name, "..") == 0) {
                continue;
            }

            free(buffer);
            return false;
        }

        cluster = fat32_read_fat_entry(fs, cluster, &ok);
        if (!ok) {
            break;
        }
    }

    free(buffer);
    return false;
}

bool fat32_rename_directory_entry(
    Fat32Image *fs,
    uint32_t start_cluster,
    const char *old_name,
    const uint8_t new_short_name[11]
) {
    size_t cluster_size = (size_t) fs->bytes_per_sector * fs->sectors_per_cluster;
    uint8_t *buffer = (uint8_t *) malloc(cluster_size);
    uint32_t cluster = start_cluster;
    bool ok = true;

    if (buffer == NULL) {
        return false;
    }

    while (!fat32_is_end_of_chain(cluster)) {
        size_t offset;

        if (fseek(fs->image, (long) fat32_cluster_to_offset(fs, cluster), SEEK_SET) != 0) {
            break;
        }

        if (fread(buffer, cluster_size, 1, fs->image) != 1) {
            break;
        }

        for (offset = 0; offset < cluster_size; offset += FAT32_ENTRY_SIZE) {
            Fat32DirEntry *entry = (Fat32DirEntry *) (buffer + offset);
            char entry_name[13];

            if (entry->name[0] == 0x00) {
                free(buffer);
                return false;
            }

            if (should_skip_entry(entry)) {
                continue;
            }

            fat32_format_entry_name(entry, entry_name, sizeof(entry_name));
            if (!names_equal_ignore_case(entry_name, old_name)) {
                continue;
            }

            memcpy(entry->name, new_short_name, 11);
            if (fseek(fs->image, (long) (fat32_cluster_to_offset(fs, cluster) + offset), SEEK_SET) != 0) {
                free(buffer);
                return false;
            }

            if (fwrite(entry, sizeof(*entry), 1, fs->image) != 1) {
                free(buffer);
                return false;
            }

            fflush(fs->image);
            free(buffer);
            return true;
        }

        cluster = fat32_read_fat_entry(fs, cluster, &ok);
        if (!ok) {
            break;
        }
    }

    free(buffer);
    return false;
}
