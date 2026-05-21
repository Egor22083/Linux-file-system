#include "harness.hpp"
#include <cstring>

TEST(Boundary, ZeroLengthEntry) {
    testing::DiskImage img("/tmp/cellfs_test_bd1.raw", 2);
    EXPECT_TRUE(img.valid());
    EXPECT_TRUE(img.format_volume(10, 3));

    cellfs_header hdr;
    img.read_sector(0, &hdr);

    cellfs_entry ent;
    memset(&ent, 0, sizeof(ent));
    snprintf(ent.tag, CELLFS_LABEL_MAX, "rec_%06d", 0);
    ent.flags = CELL_OCCUPIED;
    ent.content_sz = 0;
    img.write_sector(hdr.registry_start, &ent);

    cellfs_entry readback;
    EXPECT_TRUE(img.read_sector(hdr.registry_start, &readback));
    EXPECT_EQ(readback.flags, (uint32_t)CELL_OCCUPIED);
    EXPECT_EQ(readback.content_sz, (uint32_t)0);
    return true;
}

TEST(Boundary, MaxCapacityFill) {
    testing::DiskImage img("/tmp/cellfs_test_bd2.raw", 2);
    EXPECT_TRUE(img.valid());
    EXPECT_TRUE(img.format_volume(10, 3));

    uint32_t max_bytes = 3 * CELLFS_SECTOR;
    char* payload = new char[max_bytes];
    memset(payload, 0x77, max_bytes);

    cellfs_header hdr;
    img.read_sector(0, &hdr);

    cellfs_entry ent;
    memset(&ent, 0, sizeof(ent));
    snprintf(ent.tag, CELLFS_LABEL_MAX, "rec_%06d", 4);
    ent.flags = CELL_OCCUPIED;
    ent.content_sz = max_bytes;
    img.write_sector(hdr.registry_start + 4, &ent);

    uint32_t base = hdr.storage_start + 4 * 3;
    for (int c = 0; c < 3; c++)
        img.write_sector(base + c, payload + c * CELLFS_SECTOR);

    char verify[CELLFS_SECTOR];
    for (int c = 0; c < 3; c++) {
        EXPECT_TRUE(img.read_sector(base + c, verify));
        EXPECT_EQ(memcmp(verify, payload + c * CELLFS_SECTOR, CELLFS_SECTOR), 0);
    }

    delete[] payload;
    return true;
}

TEST(Boundary, LastCellAccessible) {
    testing::DiskImage img("/tmp/cellfs_test_bd3.raw", 2);
    EXPECT_TRUE(img.valid());
    EXPECT_TRUE(img.format_volume(10, 3));

    cellfs_header hdr;
    img.read_sector(0, &hdr);

    int last = hdr.cell_count - 1;
    cellfs_entry ent;
    memset(&ent, 0, sizeof(ent));
    snprintf(ent.tag, CELLFS_LABEL_MAX, "rec_%06d", last);
    ent.flags = CELL_OCCUPIED;
    ent.content_sz = 5;
    EXPECT_TRUE(img.write_sector(hdr.registry_start + last, &ent));

    char data[CELLFS_SECTOR] = {};
    memcpy(data, "FINAL", 5);
    uint32_t sec = hdr.storage_start + last * hdr.chunks_per_cell;
    EXPECT_TRUE(img.write_sector(sec, data));

    char readback[CELLFS_SECTOR];
    EXPECT_TRUE(img.read_sector(sec, readback));
    EXPECT_EQ(memcmp(readback, "FINAL", 5), 0);
    return true;
}

TEST(Boundary, VacantCellNotCorrupted) {
    testing::DiskImage img("/tmp/cellfs_test_bd4.raw", 2);
    EXPECT_TRUE(img.valid());
    EXPECT_TRUE(img.format_volume(10, 3));

    cellfs_header hdr;
    img.read_sector(0, &hdr);

    cellfs_entry ent;
    EXPECT_TRUE(img.read_sector(hdr.registry_start + 0, &ent));
    EXPECT_EQ(ent.flags, (uint32_t)CELL_VACANT);
    EXPECT_EQ(ent.content_sz, (uint32_t)0);

    char expected[CELLFS_LABEL_MAX] = {};
    EXPECT_EQ(memcmp(ent.tag, expected, CELLFS_LABEL_MAX), 0);
    return true;
}

TEST(Boundary, HeaderSectorSizeField) {
    testing::DiskImage img("/tmp/cellfs_test_bd5.raw", 2);
    EXPECT_TRUE(img.valid());
    EXPECT_TRUE(img.format_volume(10, 3));

    cellfs_header hdr;
    EXPECT_TRUE(img.read_sector(0, &hdr));
    EXPECT_EQ(hdr.sector_sz, (uint32_t)CELLFS_SECTOR);
    return true;
}

TEST(Boundary, HeaderLocationsStored) {
    testing::DiskImage img("/tmp/cellfs_test_bd6.raw", 2);
    EXPECT_TRUE(img.valid());
    EXPECT_TRUE(img.format_volume(10, 3));

    cellfs_header hdr;
    EXPECT_TRUE(img.read_sector(0, &hdr));
    EXPECT_EQ(hdr.hdr_loc_a, (uint32_t)0);
    EXPECT_EQ(hdr.hdr_loc_b, (uint32_t)5);
    return true;
}

TEST(Boundary, AllCellsIndependent) {
    testing::DiskImage img("/tmp/cellfs_test_bd7.raw", 2);
    EXPECT_TRUE(img.valid());
    EXPECT_TRUE(img.format_volume(8, 2));

    cellfs_header hdr;
    img.read_sector(0, &hdr);

    for (uint32_t i = 0; i < hdr.cell_count; i++) {
        cellfs_entry ent;
        memset(&ent, 0, sizeof(ent));
        snprintf(ent.tag, CELLFS_LABEL_MAX, "rec_%06d", i);
        ent.flags = CELL_OCCUPIED;
        ent.content_sz = 2;
        img.write_sector(hdr.registry_start + i, &ent);

        char dat[CELLFS_SECTOR] = {};
        dat[0] = 'A' + i;
        dat[1] = '0' + i;
        img.write_sector(hdr.storage_start + i * hdr.chunks_per_cell, dat);
    }

    for (uint32_t i = 0; i < hdr.cell_count; i++) {
        char verify[CELLFS_SECTOR];
        img.read_sector(hdr.storage_start + i * hdr.chunks_per_cell, verify);
        EXPECT_EQ(verify[0], (char)('A' + i));
        EXPECT_EQ(verify[1], (char)('0' + i));
    }
    return true;
}

TEST(Boundary, EraseResetsFlags) {
    testing::DiskImage img("/tmp/cellfs_test_bd8.raw", 2);
    EXPECT_TRUE(img.valid());
    EXPECT_TRUE(img.format_volume(10, 3));

    cellfs_header hdr;
    img.read_sector(0, &hdr);

    cellfs_entry ent;
    memset(&ent, 0, sizeof(ent));
    ent.flags = CELL_OCCUPIED;
    ent.content_sz = 100;
    snprintf(ent.tag, CELLFS_LABEL_MAX, "rec_%06d", 2);
    img.write_sector(hdr.registry_start + 2, &ent);

    cellfs_entry blank;
    memset(&blank, 0, sizeof(blank));
    img.write_sector(hdr.registry_start + 2, &blank);

    cellfs_entry check;
    img.read_sector(hdr.registry_start + 2, &check);
    EXPECT_EQ(check.flags, (uint32_t)CELL_VACANT);
    EXPECT_EQ(check.content_sz, (uint32_t)0);
    return true;
}

int main()
{
    return testing::Registry::instance().execute_all();
}