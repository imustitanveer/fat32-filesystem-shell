#include "fat32.h"

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

enum {
    BPB_BYTES_PER_SECTOR_OFFSET = 11,
    BPB_SECTORS_PER_CLUSTER_OFFSET = 13,
    BPB_RESERVED_SECTOR_COUNT_OFFSET = 14,
    BPB_FAT_COUNT_OFFSET = 16,
    BPB_TOTAL_SECTORS_16_OFFSET = 19,
    BPB_TOTAL_SECTORS_32_OFFSET = 32,
    BPB_FAT_SIZE_16_OFFSET = 22,
    BPB_FAT_SIZE_32_OFFSET = 36,
    BPB_ROOT_CLUSTER_OFFSET = 44
};

static uint16_t read_le16(const uint8_t *bytes) {
    return (uint16_t) bytes[0] | ((uint16_t) bytes[1] << 8);
}

static uint32_t read_le32(const uint8_t *bytes) {
    return (uint32_t) bytes[0]
        | ((uint32_t) bytes[1] << 8)
        | ((uint32_t) bytes[2] << 16)
        | ((uint32_t) bytes[3] << 24);
}

static const char *basename_from_path(const char *path) {
    const char *slash = strrchr(path, '/');
    if (slash == NULL || slash[1] == '\0') {
        return path;
    }
    return slash + 1;
}

bool fat32_mount(Fat32Image *fs, const char *image_path) {
    uint8_t boot_sector[512];
    uint32_t total_sectors_16;
    uint32_t fat_size_16;

    memset(fs, 0, sizeof(*fs));
    fs->image = fopen(image_path, "r+b");
    if (fs->image == NULL) {
        fprintf(stderr, "%s does not exist\n", image_path);
        return false;
    }

    if (fseek(fs->image, 0, SEEK_END) != 0) {
        perror("fseek");
        fat32_unmount(fs);
        return false;
    }

    fs->image_size = (uint64_t) ftell(fs->image);
    if (fseek(fs->image, 0, SEEK_SET) != 0) {
        perror("fseek");
        fat32_unmount(fs);
        return false;
    }

    if (fread(boot_sector, sizeof(boot_sector), 1, fs->image) != 1) {
        fprintf(stderr, "Failed to read FAT32 boot sector\n");
        fat32_unmount(fs);
        return false;
    }

    fs->bytes_per_sector = read_le16(&boot_sector[BPB_BYTES_PER_SECTOR_OFFSET]);
    fs->sectors_per_cluster = boot_sector[BPB_SECTORS_PER_CLUSTER_OFFSET];
    fs->reserved_sector_count = read_le16(&boot_sector[BPB_RESERVED_SECTOR_COUNT_OFFSET]);
    fs->fat_count = boot_sector[BPB_FAT_COUNT_OFFSET];
    total_sectors_16 = read_le16(&boot_sector[BPB_TOTAL_SECTORS_16_OFFSET]);
    fs->total_sectors = total_sectors_16 != 0
        ? total_sectors_16
        : read_le32(&boot_sector[BPB_TOTAL_SECTORS_32_OFFSET]);
    fat_size_16 = read_le16(&boot_sector[BPB_FAT_SIZE_16_OFFSET]);
    fs->fat_size_sectors = fat_size_16 != 0
        ? fat_size_16
        : read_le32(&boot_sector[BPB_FAT_SIZE_32_OFFSET]);
    fs->root_cluster = read_le32(&boot_sector[BPB_ROOT_CLUSTER_OFFSET]) & FAT32_CLUSTER_MASK;

    if (fs->bytes_per_sector == 0 || fs->sectors_per_cluster == 0 || fs->fat_size_sectors == 0) {
        fprintf(stderr, "Invalid FAT32 boot sector\n");
        fat32_unmount(fs);
        return false;
    }

    fs->first_data_sector = fs->reserved_sector_count + ((uint32_t) fs->fat_count * fs->fat_size_sectors);
    fs->total_clusters = (fs->total_sectors - fs->first_data_sector) / fs->sectors_per_cluster;

    strncpy(fs->image_name, basename_from_path(image_path), sizeof(fs->image_name) - 1);
    fs->image_name[sizeof(fs->image_name) - 1] = '\0';

    if (fseek(fs->image, 0, SEEK_SET) != 0) {
        perror("fseek");
        fat32_unmount(fs);
        return false;
    }

    return true;
}

void fat32_unmount(Fat32Image *fs) {
    if (fs->image != NULL) {
        fclose(fs->image);
        fs->image = NULL;
    }
}

uint64_t fat32_cluster_to_offset(const Fat32Image *fs, uint32_t cluster) {
    uint32_t first_sector_of_cluster = ((cluster - 2U) * fs->sectors_per_cluster) + fs->first_data_sector;
    return (uint64_t) first_sector_of_cluster * fs->bytes_per_sector;
}

uint32_t fat32_read_fat_entry(Fat32Image *fs, uint32_t cluster, bool *ok) {
    uint8_t bytes[4];
    uint64_t fat_offset = (uint64_t) fs->reserved_sector_count * fs->bytes_per_sector + ((uint64_t) cluster * 4U);

    if (fseek(fs->image, (long) fat_offset, SEEK_SET) != 0) {
        if (ok != NULL) {
            *ok = false;
        }
        return 0;
    }

    if (fread(bytes, sizeof(bytes), 1, fs->image) != 1) {
        if (ok != NULL) {
            *ok = false;
        }
        return 0;
    }

    if (ok != NULL) {
        *ok = true;
    }

    return read_le32(bytes) & FAT32_CLUSTER_MASK;
}

bool fat32_is_end_of_chain(uint32_t cluster) {
    return cluster >= FAT32_EOC;
}

uint32_t fat32_entry_first_cluster(const Fat32DirEntry *entry) {
    return (((uint32_t) entry->first_cluster_high << 16) | entry->first_cluster_low) & FAT32_CLUSTER_MASK;
}

bool fat32_read_file_data(
    Fat32Image *fs,
    uint32_t start_cluster,
    uint32_t offset,
    uint32_t bytes_to_read,
    uint8_t *buffer,
    uint32_t *bytes_read
) {
    uint32_t cluster_size = (uint32_t) fs->bytes_per_sector * fs->sectors_per_cluster;
    uint32_t cluster = start_cluster;
    uint32_t remaining = bytes_to_read;
    uint32_t copied = 0;
    uint32_t skip_bytes = offset;
    bool ok = true;

    if (bytes_read != NULL) {
        *bytes_read = 0;
    }

    if (bytes_to_read == 0) {
        return true;
    }

    if (cluster == 0) {
        return true;
    }

    while (skip_bytes >= cluster_size) {
        cluster = fat32_read_fat_entry(fs, cluster, &ok);
        if (!ok || fat32_is_end_of_chain(cluster)) {
            return ok;
        }
        skip_bytes -= cluster_size;
    }

    while (remaining > 0 && !fat32_is_end_of_chain(cluster)) {
        uint64_t cluster_offset = fat32_cluster_to_offset(fs, cluster);
        uint32_t chunk = cluster_size - skip_bytes;

        if (chunk > remaining) {
            chunk = remaining;
        }

        if (fseek(fs->image, (long) (cluster_offset + skip_bytes), SEEK_SET) != 0) {
            return false;
        }

        if (fread(buffer + copied, 1, chunk, fs->image) != chunk) {
            return false;
        }

        copied += chunk;
        remaining -= chunk;
        skip_bytes = 0;

        if (remaining > 0) {
            cluster = fat32_read_fat_entry(fs, cluster, &ok);
            if (!ok) {
                return false;
            }
        }
    }

    if (bytes_read != NULL) {
        *bytes_read = copied;
    }

    return true;
}

static bool write_all_stdout(const uint8_t *buffer, uint32_t size) {
    uint32_t written = 0;

    while (written < size) {
        ssize_t result = write(STDOUT_FILENO, buffer + written, size - written);
        if (result < 0) {
            return false;
        }
        written += (uint32_t) result;
    }

    return true;
}

bool fat32_stream_file_data(
    Fat32Image *fs,
    uint32_t start_cluster,
    uint32_t offset,
    uint32_t bytes_to_read,
    uint32_t *bytes_read,
    uint8_t *last_byte
) {
    uint32_t cluster_size = (uint32_t) fs->bytes_per_sector * fs->sectors_per_cluster;
    uint8_t *buffer;
    uint32_t cluster = start_cluster;
    uint32_t copied = 0;
    uint32_t skip_bytes = offset;
    bool ok = true;

    if (bytes_read != NULL) {
        *bytes_read = 0;
    }

    if (last_byte != NULL) {
        *last_byte = 0;
    }

    if (bytes_to_read == 0 || cluster == 0) {
        return true;
    }

    buffer = (uint8_t *) malloc(cluster_size);
    if (buffer == NULL) {
        return false;
    }

    while (skip_bytes >= cluster_size) {
        cluster = fat32_read_fat_entry(fs, cluster, &ok);
        if (!ok || fat32_is_end_of_chain(cluster)) {
            free(buffer);
            return ok;
        }
        skip_bytes -= cluster_size;
    }

    while (copied < bytes_to_read && !fat32_is_end_of_chain(cluster)) {
        uint64_t cluster_offset = fat32_cluster_to_offset(fs, cluster);
        uint32_t cluster_remaining = cluster_size - skip_bytes;
        uint32_t chunk = bytes_to_read - copied;

        if (chunk > cluster_remaining) {
            chunk = cluster_remaining;
        }

        if (fseek(fs->image, (long) (cluster_offset + skip_bytes), SEEK_SET) != 0) {
            free(buffer);
            return false;
        }

        if (fread(buffer, 1, chunk, fs->image) != chunk) {
            free(buffer);
            return false;
        }

        if (!write_all_stdout(buffer, chunk)) {
            free(buffer);
            return false;
        }

        copied += chunk;
        if (last_byte != NULL && chunk > 0) {
            *last_byte = buffer[chunk - 1];
        }
        skip_bytes = 0;

        if (copied < bytes_to_read) {
            cluster = fat32_read_fat_entry(fs, cluster, &ok);
            if (!ok) {
                free(buffer);
                return false;
            }
        }
    }

    free(buffer);

    if (bytes_read != NULL) {
        *bytes_read = copied;
    }

    return true;
}

bool fat32_write_fat_entry(Fat32Image *fs, uint32_t cluster, uint32_t value) {
    uint8_t bytes[4];
    uint32_t fat_index;

    bytes[0] = (uint8_t) (value & 0xFF);
    bytes[1] = (uint8_t) ((value >> 8) & 0xFF);
    bytes[2] = (uint8_t) ((value >> 16) & 0xFF);
    bytes[3] = (uint8_t) ((value >> 24) & 0xFF);

    for (fat_index = 0; fat_index < fs->fat_count; fat_index++) {
        uint64_t fat_offset = (uint64_t) (fs->reserved_sector_count + (fat_index * fs->fat_size_sectors))
            * fs->bytes_per_sector
            + ((uint64_t) cluster * 4U);

        if (fseek(fs->image, (long) fat_offset, SEEK_SET) != 0) {
            return false;
        }

        if (fwrite(bytes, sizeof(bytes), 1, fs->image) != 1) {
            return false;
        }
    }

    fflush(fs->image);
    return true;
}

bool fat32_allocate_cluster(Fat32Image *fs, uint32_t *cluster_out) {
    uint32_t cluster;
    bool ok = true;
    uint32_t max_cluster = fs->total_clusters + 1U;

    for (cluster = 2; cluster <= max_cluster; cluster++) {
        uint32_t value = fat32_read_fat_entry(fs, cluster, &ok);
        if (!ok) {
            return false;
        }

        if (value != 0) {
            continue;
        }

        if (!fat32_write_fat_entry(fs, cluster, FAT32_CLUSTER_MASK)) {
            return false;
        }

        if (cluster_out != NULL) {
            *cluster_out = cluster;
        }
        return true;
    }

    return false;
}

bool fat32_zero_cluster(Fat32Image *fs, uint32_t cluster) {
    size_t cluster_size = (size_t) fs->bytes_per_sector * fs->sectors_per_cluster;
    uint8_t *buffer = (uint8_t *) calloc(cluster_size, 1);
    bool ok = false;

    if (buffer == NULL) {
        return false;
    }

    if (fseek(fs->image, (long) fat32_cluster_to_offset(fs, cluster), SEEK_SET) == 0
        && fwrite(buffer, cluster_size, 1, fs->image) == 1) {
        fflush(fs->image);
        ok = true;
    }

    free(buffer);
    return ok;
}

bool fat32_free_cluster_chain(Fat32Image *fs, uint32_t start_cluster) {
    uint32_t cluster = start_cluster;
    bool ok = true;

    if (cluster == 0) {
        return true;
    }

    while (!fat32_is_end_of_chain(cluster) && cluster >= 2) {
        uint32_t next = fat32_read_fat_entry(fs, cluster, &ok);
        if (!ok) {
            return false;
        }

        if (!fat32_write_fat_entry(fs, cluster, 0)) {
            return false;
        }

        if (fat32_is_end_of_chain(next) || next == 0) {
            break;
        }

        cluster = next;
    }

    return true;
}

bool fat32_write_file_data(
    Fat32Image *fs,
    uint32_t start_cluster,
    uint32_t offset,
    const uint8_t *buffer,
    uint32_t bytes_to_write
) {
    uint32_t cluster_size = (uint32_t) fs->bytes_per_sector * fs->sectors_per_cluster;
    uint32_t cluster = start_cluster;
    uint32_t written = 0;
    uint32_t skip_bytes = offset;
    bool ok = true;

    if (bytes_to_write == 0) {
        return true;
    }

    if (cluster == 0) {
        return false;
    }

    while (skip_bytes >= cluster_size) {
        cluster = fat32_read_fat_entry(fs, cluster, &ok);
        if (!ok || fat32_is_end_of_chain(cluster)) {
            return false;
        }
        skip_bytes -= cluster_size;
    }

    while (written < bytes_to_write && !fat32_is_end_of_chain(cluster)) {
        uint64_t cluster_offset = fat32_cluster_to_offset(fs, cluster);
        uint32_t cluster_remaining = cluster_size - skip_bytes;
        uint32_t chunk = bytes_to_write - written;

        if (chunk > cluster_remaining) {
            chunk = cluster_remaining;
        }

        if (fseek(fs->image, (long) (cluster_offset + skip_bytes), SEEK_SET) != 0) {
            return false;
        }

        if (fwrite(buffer + written, 1, chunk, fs->image) != chunk) {
            return false;
        }

        written += chunk;
        skip_bytes = 0;

        if (written < bytes_to_write) {
            cluster = fat32_read_fat_entry(fs, cluster, &ok);
            if (!ok) {
                return false;
            }
        }
    }

    fflush(fs->image);
    return written == bytes_to_write;
}
