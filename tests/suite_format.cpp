#include "harness.hpp"
#include <cstring>

TEST(Format, HeaderMagicWritten) {
    testing::DiskImage img("/tmp/cellfs_test_fmt1.raw", 2);
    EXPECT_TRUE(img.valid());
    EXPECT_TRUE(img.format_volume(16, 3));

    cellfs_header hdr;
    EXPECT_TRUE(img.read_sector(0, &hdr));
    EXPECT_EQ(hdr.magic, (uint32_t)CELLFS_MAGIC);
    return true;
}

TEST(Format, HeaderRevisionCorrect) {
    testing::DiskImage img("/tmp/cellfs_test_fmt2.raw", 2);
    EXPECT_TRUE(img.valid());
    EXPECT_TRUE(img.format_volume(16, 3));

    cellfs_header hdr;
    EXPECT_TRUE(img.read_sector(0, &hdr));
    EXPECT_EQ(hdr.revision, (uint32_t)CELLFS_REVISION);
    return true;
}

TEST(Format, MirrorMatchesPrimary) {
    testing::DiskImage img("/tmp/cellfs_test_fmt3.raw", 2);
    EXPECT_TRUE(img.valid());
    EXPECT_TRUE(img.format_volume(24, 3));

    cellfs_header primary, mirror;
    EXPECT_TRUE(img.read_sector(0, &primary));
    EXPECT_TRUE(img.read_sector(5, &mirror));
    EXPECT_EQ(memcmp(&primary, &mirror, sizeof(primary)), 0);
    return true;
}

TEST(Format, CellCountStored) {
    testing::DiskImage img("/tmp/cellfs_test_fmt4.raw", 2);
    EXPECT_TRUE(img.valid());
    EXPECT_TRUE(img.format_volume(50, 3));

    cellfs_header hdr;
    EXPECT_TRUE(img.read_sector(0, &hdr));
    EXPECT_EQ(hdr.cell_count, (uint32_t)50);
    return true;
}

TEST(Format, ChunksPerCellStored) {
    testing::DiskImage img("/tmp/cellfs_test_fmt5.raw", 2);
    EXPECT_TRUE(img.valid());
    EXPECT_TRUE(img.format_volume(20, 5));

    cellfs_header hdr;
    EXPECT_TRUE(img.read_sector(0, &hdr));
    EXPECT_EQ(hdr.chunks_per_cell, (uint32_t)5);
    return true;
}

TEST(Format, RegistryOffsetCalculated) {
    testing::DiskImage img("/tmp/cellfs_test_fmt6.raw", 2);
    EXPECT_TRUE(img.valid());
    EXPECT_TRUE(img.format_volume(10, 3));

    cellfs_header hdr;
    EXPECT_TRUE(img.read_sector(0, &hdr));
    EXPECT_EQ(hdr.registry_start, (uint32_t)6);
    return true;
}

TEST(Format, StorageOffsetAfterRegistry) {
    testing::DiskImage img("/tmp/cellfs_test_fmt7.raw", 2);
    EXPECT_TRUE(img.valid());
    EXPECT_TRUE(img.format_volume(30, 3));

    cellfs_header hdr;
    EXPECT_TRUE(img.read_sector(0, &hdr));
    EXPECT_EQ(hdr.storage_start, hdr.registry_start + hdr.cell_count);
    return true;
}

TEST(Format, RegistryInitiallyVacant) {
    testing::DiskImage img("/tmp/cellfs_test_fmt8.raw", 2);
    EXPECT_TRUE(img.valid());
    EXPECT_TRUE(img.format_volume(10, 3));

    cellfs_header hdr;
    EXPECT_TRUE(img.read_sector(0, &hdr));

    for (uint32_t i = 0; i < hdr.cell_count; i++) {
        cellfs_entry ent;
        EXPECT_TRUE(img.read_sector(hdr.registry_start + i, &ent));
        EXPECT_EQ(ent.flags, (uint32_t)CELL_VACANT);
    }
    return true;
}

TEST(Format, DeviceSectorsRecorded) {
    testing::DiskImage img("/tmp/cellfs_test_fmt9.raw", 4);
    EXPECT_TRUE(img.valid());
    EXPECT_TRUE(img.format_volume(20, 3));

    cellfs_header hdr;
    EXPECT_TRUE(img.read_sector(0, &hdr));
    EXPECT_EQ(hdr.device_sectors, img.sectors());
    return true;
}

TEST(Format, LabelCapacityStored) {
    testing::DiskImage img("/tmp/cellfs_test_fmt10.raw", 2);
    EXPECT_TRUE(img.valid());
    EXPECT_TRUE(img.format_volume(10, 3));

    cellfs_header hdr;
    EXPECT_TRUE(img.read_sector(0, &hdr));
    EXPECT_EQ(hdr.label_capacity, (uint32_t)CELLFS_LABEL_MAX);
    return true;
}