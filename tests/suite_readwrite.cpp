#include "harness.hpp"
#include <cstring>
#include <string>

static void mark_cell_occupied(testing::DiskImage& img, int cell_id,
                               const char* payload, uint32_t pay_sz)
{
    cellfs_header hdr;
    img.read_sector(0, &hdr);

    cellfs_entry ent;
    memset(&ent, 0, sizeof(ent));
    snprintf(ent.tag, CELLFS_LABEL_MAX, "rec_%06d", cell_id);
    ent.flags = CELL_OCCUPIED;
    ent.content_sz = pay_sz;
    img.write_sector(hdr.registry_start + cell_id, &ent);

    uint32_t dat_sec = hdr.storage_start + cell_id * hdr.chunks_per_cell;
    uint32_t offset = 0;
    while (offset < pay_sz) {
        char block[CELLFS_SECTOR] = {};
        uint32_t chunk = offset / CELLFS_SECTOR;
        uint32_t piece = pay_sz - offset;
        if (piece > CELLFS_SECTOR) piece = CELLFS_SECTOR;
        memcpy(block, payload + offset, piece);
        img.write_sector(dat_sec + chunk, block);
        offset += piece;
    }
    fsync(img.handle());
}

TEST(ReadWrite, SingleByteStorage) {
    testing::DiskImage img("/tmp/cellfs_test_rw1.raw", 2);
    EXPECT_TRUE(img.valid());
    EXPECT_TRUE(img.format_volume(10, 3));

    mark_cell_occupied(img, 0, "X", 1);

    cellfs_header hdr;
    img.read_sector(0, &hdr);
    char blk[CELLFS_SECTOR];
    EXPECT_TRUE(img.read_sector(hdr.storage_start, blk));
    EXPECT_EQ(blk[0], 'X');
    return true;
}

TEST(ReadWrite, FullSectorPayload) {
    testing::DiskImage img("/tmp/cellfs_test_rw2.raw", 2);
    EXPECT_TRUE(img.valid());
    EXPECT_TRUE(img.format_volume(10, 3));

    char data[CELLFS_SECTOR];
    memset(data, 0xAB, CELLFS_SECTOR);
    mark_cell_occupied(img, 1, data, CELLFS_SECTOR);

    cellfs_header hdr;
    img.read_sector(0, &hdr);
    char readback[CELLFS_SECTOR];
    uint32_t sec = hdr.storage_start + 1 * hdr.chunks_per_cell;
    EXPECT_TRUE(img.read_sector(sec, readback));
    EXPECT_EQ(memcmp(data, readback, CELLFS_SECTOR), 0);
    return true;
}

TEST(ReadWrite, MultiChunkSpan) {
    testing::DiskImage img("/tmp/cellfs_test_rw3.raw", 2);
    EXPECT_TRUE(img.valid());
    EXPECT_TRUE(img.format_volume(10, 3));

    char bigdata[CELLFS_SECTOR * 3];
    for (int i = 0; i < (int)sizeof(bigdata); i++)
        bigdata[i] = (char)(i % 251);

    mark_cell_occupied(img, 2, bigdata, sizeof(bigdata));

    cellfs_header hdr;
    img.read_sector(0, &hdr);
    uint32_t base = hdr.storage_start + 2 * hdr.chunks_per_cell;

    for (int c = 0; c < 3; c++) {
        char chunk[CELLFS_SECTOR];
        EXPECT_TRUE(img.read_sector(base + c, chunk));
        EXPECT_EQ(memcmp(chunk, bigdata + c * CELLFS_SECTOR, CELLFS_SECTOR), 0);
    }
    return true;
}

TEST(ReadWrite, ContentSizePersisted) {
    testing::DiskImage img("/tmp/cellfs_test_rw4.raw", 2);
    EXPECT_TRUE(img.valid());
    EXPECT_TRUE(img.format_volume(10, 3));

    mark_cell_occupied(img, 5, "Hello CellFS!", 13);

    cellfs_header hdr;
    img.read_sector(0, &hdr);
    cellfs_entry ent;
    EXPECT_TRUE(img.read_sector(hdr.registry_start + 5, &ent));
    EXPECT_EQ(ent.content_sz, (uint32_t)13);
    return true;
}

TEST(ReadWrite, TagMatchesIndex) {
    testing::DiskImage img("/tmp/cellfs_test_rw5.raw", 2);
    EXPECT_TRUE(img.valid());
    EXPECT_TRUE(img.format_volume(10, 3));

    mark_cell_occupied(img, 7, "data", 4);

    cellfs_header hdr;
    img.read_sector(0, &hdr);
    cellfs_entry ent;
    EXPECT_TRUE(img.read_sector(hdr.registry_start + 7, &ent));
    EXPECT_EQ(std::string(ent.tag), std::string("rec_000007"));
    return true;
}

TEST(ReadWrite, DifferentCellsIndependent) {
    testing::DiskImage img("/tmp/cellfs_test_rw6.raw", 2);
    EXPECT_TRUE(img.valid());
    EXPECT_TRUE(img.format_volume(10, 3));

    mark_cell_occupied(img, 0, "AAAA", 4);
    mark_cell_occupied(img, 1, "BBBB", 4);

    cellfs_header hdr;
    img.read_sector(0, &hdr);

    char blk0[CELLFS_SECTOR], blk1[CELLFS_SECTOR];
    EXPECT_TRUE(img.read_sector(hdr.storage_start + 0 * 3, blk0));
    EXPECT_TRUE(img.read_sector(hdr.storage_start + 1 * 3, blk1));
    EXPECT_EQ(memcmp(blk0, "AAAA", 4), 0);
    EXPECT_EQ(memcmp(blk1, "BBBB", 4), 0);
    return true;
}

TEST(ReadWrite, OverwritePreservesStructure) {
    testing::DiskImage img("/tmp/cellfs_test_rw7.raw", 2);
    EXPECT_TRUE(img.valid());
    EXPECT_TRUE(img.format_volume(10, 3));

    mark_cell_occupied(img, 3, "first", 5);
    mark_cell_occupied(img, 3, "second_value", 12);

    cellfs_header hdr;
    img.read_sector(0, &hdr);
    cellfs_entry ent;
    EXPECT_TRUE(img.read_sector(hdr.registry_start + 3, &ent));
    EXPECT_EQ(ent.content_sz, (uint32_t)12);
    EXPECT_EQ(ent.flags, (uint32_t)CELL_OCCUPIED);

    char blk[CELLFS_SECTOR];
    EXPECT_TRUE(img.read_sector(hdr.storage_start + 3 * 3, blk));
    EXPECT_EQ(memcmp(blk, "second_value", 12), 0);
    return true;
}