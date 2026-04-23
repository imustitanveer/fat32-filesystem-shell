#pragma once

#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>

#define FAT32_ENTRY_SIZE 32
#define FAT32_ATTR_DIRECTORY 0x10
#define FAT32_ATTR_LFN 0x0F
#define FAT32_ATTR_VOLUME_ID 0x08
#define FAT32_CLUSTER_MASK 0x0FFFFFFF
#define FAT32_EOC 0x0FFFFFF8

typedef struct {
    FILE *image;
    char image_name[256];
    uint64_t image_size;
    uint16_t bytes_per_sector;
    uint8_t sectors_per_cluster;
    uint16_t reserved_sector_count;
    uint8_t fat_count;
    uint32_t fat_size_sectors;
    uint32_t root_cluster;
    uint32_t total_sectors;
    uint32_t first_data_sector;
    uint32_t total_clusters;
} Fat32Image;

typedef struct __attribute__((packed)) {
    uint8_t name[11];
    uint8_t attr;
    uint8_t nt_reserved;
    uint8_t creation_time_tenths;
    uint16_t creation_time;
    uint16_t creation_date;
    uint16_t last_access_date;
    uint16_t first_cluster_high;
    uint16_t write_time;
    uint16_t write_date;
    uint16_t first_cluster_low;
    uint32_t file_size;
} Fat32DirEntry;

bool fat32_mount(Fat32Image *fs, const char *image_path);
void fat32_unmount(Fat32Image *fs);
uint64_t fat32_cluster_to_offset(const Fat32Image *fs, uint32_t cluster);
uint32_t fat32_read_fat_entry(Fat32Image *fs, uint32_t cluster, bool *ok);
bool fat32_is_end_of_chain(uint32_t cluster);
uint32_t fat32_entry_first_cluster(const Fat32DirEntry *entry);
bool fat32_read_file_data(
    Fat32Image *fs,
    uint32_t start_cluster,
    uint32_t offset,
    uint32_t bytes_to_read,
    uint8_t *buffer,
    uint32_t *bytes_read
);
bool fat32_stream_file_data(
    Fat32Image *fs,
    uint32_t start_cluster,
    uint32_t offset,
    uint32_t bytes_to_read,
    uint32_t *bytes_read,
    uint8_t *last_byte
);
bool fat32_write_fat_entry(Fat32Image *fs, uint32_t cluster, uint32_t value);
bool fat32_allocate_cluster(Fat32Image *fs, uint32_t *cluster_out);
bool fat32_zero_cluster(Fat32Image *fs, uint32_t cluster);
bool fat32_free_cluster_chain(Fat32Image *fs, uint32_t start_cluster);
bool fat32_write_file_data(
    Fat32Image *fs,
    uint32_t start_cluster,
    uint32_t offset,
    const uint8_t *buffer,
    uint32_t bytes_to_write
);
