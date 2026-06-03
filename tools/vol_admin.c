#define _GNU_SOURCE
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include <fcntl.h>
#include <unistd.h>
#include <sys/stat.h>
#include <sys/ioctl.h>
#include <linux/fs.h>

#include "../include/disk_layout.h"

#define CFG_HDR_A 0
#define CFG_HDR_B 5
#define CFG_LABEL_CAP 64
#define CFG_CHUNKS 3
#define CFG_CELL_LIMIT 128

static uint64_t probe_capacity(int fd)
{
    uint64_t bytes = 0;
    if (ioctl(fd, BLKGETSIZE64, &bytes) == 0)
        return bytes / CELLFS_SECTOR;
    off_t end = lseek(fd, 0, SEEK_END);
    lseek(fd, 0, SEEK_SET);
    return end > 0 ? (uint64_t)end / CELLFS_SECTOR : 0;
}

static int sector_get(int fd, uint64_t sec, void *buf)
{
    if (lseek(fd, sec * CELLFS_SECTOR, SEEK_SET) < 0) return -1;
    return (read(fd, buf, CELLFS_SECTOR) == CELLFS_SECTOR) ? 0 : -1;
}

static int sector_put(int fd, uint64_t sec, const void *buf)
{
    if (lseek(fd, sec * CELLFS_SECTOR, SEEK_SET) < 0) return -1;
    return (write(fd, buf, CELLFS_SECTOR) == CELLFS_SECTOR) ? 0 : -1;
}

static int resolve_device(const char *arg, char *resolved, size_t sz)
{
    struct stat st;
    FILE *fp;
    char line[1024], dv[256], mp[256];

    if (stat(arg, &st) < 0) return -1;

    if (S_ISBLK(st.st_mode)) {
        strncpy(resolved, arg, sz - 1);
        resolved[sz - 1] = '\0';
        return 0;
    }

    fp = fopen("/proc/mounts", "r");
    if (!fp) return -1;

    while (fgets(line, sizeof(line), fp)) {
        if (sscanf(line, "%255s %255s", dv, mp) == 2 && strcmp(mp, arg) == 0) {
            strncpy(resolved, dv, sz - 1);
            resolved[sz - 1] = '\0';
            fclose(fp);
            return 0;
        }
    }
    fclose(fp);
    return -1;
}

static int cmd_init(int fd, int argc, char **argv)
{
    struct cellfs_header hdr;
    struct cellfs_entry blank;
    char zero_blk[CELLFS_SECTOR];
    uint64_t capacity = probe_capacity(fd);
    uint32_t reg_off, dat_off, cells, i;

    uint32_t chunks = CFG_CHUNKS;
    uint32_t label_cap = CFG_LABEL_CAP;
    uint32_t hdr_a = CFG_HDR_A;
    uint32_t hdr_b = CFG_HDR_B;
    long     want_cells = -1;

    if (argc >= 4) chunks = (uint32_t)strtoul(argv[3], NULL, 0);
    if (argc >= 5) label_cap = (uint32_t)strtoul(argv[4], NULL, 0);
    if (argc >= 6) hdr_a = (uint32_t)strtoul(argv[5], NULL, 0);
    if (argc >= 7) hdr_b = (uint32_t)strtoul(argv[6], NULL, 0);
    if (argc >= 8) want_cells = strtol(argv[7], NULL, 0);

    if (capacity == 0) {
        fprintf(stderr, "ERR: device capacity unknown\n");
        return 1;
    }
    if (chunks < 1 || chunks > CELLFS_CHUNK_LIMIT) {
        fprintf(stderr, "ERR: chunks must be in 1..%d\n", CELLFS_CHUNK_LIMIT);
        return 1;
    }
    if (label_cap < 1 || label_cap > CELLFS_LABEL_MAX) {
        fprintf(stderr, "ERR: label_cap must be in 1..%d\n", CELLFS_LABEL_MAX);
        return 1;
    }
    if (hdr_a == hdr_b) {
        fprintf(stderr, "ERR: primary and mirror header sectors must differ\n");
        return 1;
    }

    reg_off = (hdr_a > hdr_b ? hdr_a : hdr_b) + 1;

    if (capacity <= reg_off) {
        fprintf(stderr, "ERR: device too small for chosen header layout\n");
        return 1;
    }

    {
        uint64_t available = capacity - reg_off;
        uint64_t per_cell = 1 + chunks;
        uint64_t max_fit = available / per_cell;
        cells = (max_fit > CFG_CELL_LIMIT) ? CFG_CELL_LIMIT : (uint32_t)max_fit;
        if (want_cells >= 0) {
            if ((uint64_t)want_cells > max_fit) {
                fprintf(stderr, "ERR: requested %ld cells, max fit %lu\n",
                        want_cells, (unsigned long)max_fit);
                return 1;
            }
            cells = (uint32_t)want_cells;
        }
    }
    dat_off = reg_off + cells;

    printf("=== CellFS Initialize ===\n");
    printf("  Device sectors:  %lu\n", (unsigned long)capacity);
    printf("  Header A / B:    %u / %u\n", hdr_a, hdr_b);
    printf("  Registry offset: %u\n", reg_off);
    printf("  Storage offset:  %u\n", dat_off);
    printf("  Cell slots:      %u\n", cells);
    printf("  Chunks/cell:     %u\n", chunks);
    printf("  Label capacity:  %u\n", label_cap);
    printf("  Bytes/cell:      %u\n", chunks * CELLFS_SECTOR);

    memset(&hdr, 0, sizeof(hdr));
    hdr.magic = CELLFS_MAGIC;
    hdr.revision = CELLFS_REVISION;
    hdr.sector_sz = CELLFS_SECTOR;
    hdr.cell_count = cells;
    hdr.label_capacity = label_cap;
    hdr.chunks_per_cell = chunks;
    hdr.registry_start = reg_off;
    hdr.storage_start = dat_off;
    hdr.device_sectors = capacity;
    hdr.hdr_loc_a = hdr_a;
    hdr.hdr_loc_b = hdr_b;

    if (sector_put(fd, hdr_a, &hdr) < 0) {
        perror("ERR: write header A");
        return 1;
    }
    if (sector_put(fd, hdr_b, &hdr) < 0) {
        perror("ERR: write header B");
        return 1;
    }

    memset(&blank, 0, sizeof(blank));
    for (i = 0; i < cells; i++) {
        if (sector_put(fd, reg_off + i, &blank) < 0) {
            perror("ERR: registry clear");
            return 1;
        }
    }

    memset(zero_blk, 0, sizeof(zero_blk));
    for (i = 0; i < cells * chunks; i++) {
        if (sector_put(fd, dat_off + i, zero_blk) < 0) {
            perror("ERR: storage clear");
            return 1;
        }
    }

    fsync(fd);
    printf("  [OK] Volume initialized\n");
    return 0;
}

static int cmd_check(int fd)
{
    struct cellfs_header ha, hb;
    int ok = 1;

    printf("=== CellFS Integrity Check ===\n");

    if (sector_get(fd, CFG_HDR_A, &ha) < 0) {
        printf("  [ERR] Header A unreadable\n");
        return 1;
    }
    if (ha.magic != CELLFS_MAGIC) {
        printf("  [ERR] Header A magic: 0x%08x\n", ha.magic);
        ok = 0;
    } else {
        printf("  [OK ] Header A magic valid\n");
    }
    if (ha.revision != CELLFS_REVISION) {
        printf("  [ERR] Header A revision: %u\n", ha.revision);
        ok = 0;
    } else {
        printf("  [OK ] Header A revision valid\n");
    }

    if (sector_get(fd, ha.hdr_loc_b ? ha.hdr_loc_b : CFG_HDR_B, &hb) < 0) {
        printf("  [ERR] Header B unreadable\n");
        return 1;
    }
    if (hb.magic != CELLFS_MAGIC) {
        printf("  [ERR] Header B magic invalid\n");
        ok = 0;
    } else {
        printf("  [OK ] Header B magic valid\n");
    }

    if (memcmp(&ha, &hb, sizeof(ha)) == 0)
        printf("  [OK ] Headers A and B match\n");
    else {
        printf("  [WRN] Headers differ\n");
        ok = 0;
    }

    printf("\n  Result: %s\n", ok ? "PASSED" : "ISSUES DETECTED");
    return ok ? 0 : 1;
}

static int cmd_info(int fd)
{
    struct cellfs_header hdr;
    uint32_t occupied = 0, i;

    if (sector_get(fd, CFG_HDR_A, &hdr) < 0) {
        fprintf(stderr, "ERR: cannot read header\n");
        return 1;
    }
    if (hdr.magic != CELLFS_MAGIC) {
        fprintf(stderr, "ERR: not a CellFS volume\n");
        return 1;
    }

    for (i = 0; i < hdr.cell_count; i++) {
        struct cellfs_entry ent;
        if (sector_get(fd, hdr.registry_start + i, &ent) == 0 &&
            ent.flags == CELL_OCCUPIED)
            occupied++;
    }

    printf("=== CellFS Volume Info ===\n");
    printf("  Magic:           0x%08x\n", hdr.magic);
    printf("  Revision:        %u\n", hdr.revision);
    printf("  Sector size:     %u\n", hdr.sector_sz);
    printf("  Device sectors:  %lu\n", (unsigned long)hdr.device_sectors);
    printf("  Cell count:      %u\n", hdr.cell_count);
    printf("  Occupied:        %u\n", occupied);
    printf("  Available:       %u\n", hdr.cell_count - occupied);
    printf("  Label capacity:  %u\n", hdr.label_capacity);
    printf("  Chunks/cell:     %u\n", hdr.chunks_per_cell);
    printf("  Registry at:     sector %u\n", hdr.registry_start);
    printf("  Storage at:      sector %u\n", hdr.storage_start);
    printf("  Header A at:     sector %u\n", hdr.hdr_loc_a);
    printf("  Header B at:     sector %u\n", hdr.hdr_loc_b);
    printf("  Max file size:   %u bytes\n", hdr.chunks_per_cell * CELLFS_SECTOR);
    return 0;
}

static int cmd_layout(int fd, int cell_num)
{
    struct cellfs_header hdr;
    struct cellfs_entry ent;
    int k;

    if (sector_get(fd, CFG_HDR_A, &hdr) < 0 || hdr.magic != CELLFS_MAGIC) {
        fprintf(stderr, "ERR: invalid volume\n");
        return 1;
    }
    if ((uint32_t)cell_num >= hdr.cell_count) {
        fprintf(stderr, "ERR: cell %d out of range (max %u)\n",
                cell_num, hdr.cell_count - 1);
        return 1;
    }

    if (sector_get(fd, hdr.registry_start + cell_num, &ent) < 0) {
        fprintf(stderr, "ERR: registry read failed\n");
        return 1;
    }

    printf("=== Cell %d Layout ===\n", cell_num);
    printf("  Tag:            %.*s\n", CELLFS_LABEL_MAX, ent.tag);
    printf("  State:          %s (%u)\n",
           ent.flags == CELL_OCCUPIED ? "OCCUPIED" :
           ent.flags == CELL_VACANT ? "VACANT" : "UNKNOWN", ent.flags);
    printf("  Content bytes:  %u\n", ent.content_sz);
    printf("  Registry sec:   %u\n", hdr.registry_start + cell_num);
    printf("  Storage secs:  ");
    for (k = 0; k < (int)hdr.chunks_per_cell && k < CELLFS_CHUNK_LIMIT; k++)
        printf(" %u", hdr.storage_start + cell_num * hdr.chunks_per_cell + k);
    printf("\n");
    return 0;
}

static int cmd_erase(int fd)
{
    struct cellfs_header hdr;
    struct cellfs_entry blank;
    uint32_t i;

    if (sector_get(fd, CFG_HDR_A, &hdr) < 0 || hdr.magic != CELLFS_MAGIC) {
        fprintf(stderr, "ERR: invalid volume\n");
        return 1;
    }

    memset(&blank, 0, sizeof(blank));
    for (i = 0; i < hdr.cell_count; i++) {
        if (sector_put(fd, hdr.registry_start + i, &blank) < 0) {
            fprintf(stderr, "ERR: erase failed at cell %u\n", i);
            return 1;
        }
    }

    fsync(fd);
    printf("[OK] Cleared %u registry entries\n", hdr.cell_count);
    return 0;
}

static void usage(const char *prog)
{
    fprintf(stderr,
        "CellFS Volume Admin\n\n"
        "Usage: %s <device|mountpoint> <command> [args]\n\n"
        "Commands:\n"
        "  init [chunks] [label_cap] [hdr_a] [hdr_b] [cells]\n"
        "               Format device with CellFS layout.\n"
        "               Defaults: chunks=%d label_cap=%d hdr_a=%d hdr_b=%d\n"
        "               (cells: auto if omitted)\n"
        "  erase        Clear all registry entries\n"
        "  check        Verify header integrity\n"
        "  info         Show volume parameters\n"
        "  layout <N>   Display cell N storage map\n",
        prog, CFG_CHUNKS, CFG_LABEL_CAP, CFG_HDR_A, CFG_HDR_B);
}

int main(int argc, char **argv)
{
    char device[256];
    const char *cmd;
    int fd, ret;

    if (argc < 3) {
        usage(argv[0]);
        return 1;
    }

    if (resolve_device(argv[1], device, sizeof(device)) < 0) {
        strncpy(device, argv[1], sizeof(device) - 1);
        device[sizeof(device) - 1] = '\0';
    }

    cmd = argv[2];

    fd = open(device, O_RDWR | O_SYNC);
    if (fd < 0) {
        fd = open(device, O_RDONLY);
        if (fd < 0) {
            perror(device);
            return 1;
        }
        if (strcmp(cmd, "init") == 0 || strcmp(cmd, "erase") == 0) {
            fprintf(stderr, "ERR: need write access for '%s'\n", cmd);
            close(fd);
            return 1;
        }
    }

    if (strcmp(cmd, "init") == 0)
        ret = cmd_init(fd, argc, argv);
    else if (strcmp(cmd, "erase") == 0)
        ret = cmd_erase(fd);
    else if (strcmp(cmd, "check") == 0)
        ret = cmd_check(fd);
    else if (strcmp(cmd, "info") == 0)
        ret = cmd_info(fd);
    else if (strcmp(cmd, "layout") == 0) {
        if (argc < 4) {
            fprintf(stderr, "ERR: specify cell number\n");
            close(fd);
            return 1;
        }
        ret = cmd_layout(fd, atoi(argv[3]));
    } else {
        fprintf(stderr, "ERR: unknown command '%s'\n", cmd);
        usage(argv[0]);
        ret = 1;
    }

    close(fd);
    return ret;
}