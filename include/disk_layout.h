#ifndef DISK_LAYOUT_H
#define DISK_LAYOUT_H

#ifdef __KERNEL__
#include <linux/types.h>
#else
#include <stdint.h>
#endif

#define CELLFS_MAGIC 0xCE110F5A
#define CELLFS_REVISION 2
#define CELLFS_SECTOR 512

#define CELLFS_TAG "rec_"
#define CELLFS_TAG_SZ 4
#define CELLFS_DIGITS 6
#define CELLFS_NAME_TOTAL 10

#define CELL_VACANT 0x00
#define CELL_OCCUPIED 0x01

#define CELLFS_LABEL_MAX 64
#define CELLFS_CHUNK_LIMIT 16

struct cellfs_header {
    __u32 magic;
    __u32 revision;  
    __u32 sector_sz;
    __u32 cell_count;
    __u32 label_capacity;
    __u32 chunks_per_cell;
    __u32 registry_start; 
    __u32 storage_start;
    __u64 device_sectors;
    __u32 hdr_loc_a;
    __u32 hdr_loc_b;
    __u8 reserved[464];
};

struct cellfs_entry {
    char tag[CELLFS_LABEL_MAX];
    __u32 flags;
    __u32 content_sz;
    __u32 chunk_map[CELLFS_CHUNK_LIMIT];
    __u8 reserved[512 - CELLFS_LABEL_MAX - 8 - CELLFS_CHUNK_LIMIT * 4];
};

#endif