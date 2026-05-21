#ifndef HARNESS_HPP
#define HARNESS_HPP

#include <iostream>
#include <string>
#include <vector>
#include <functional>
#include <sstream>
#include <cstring>
#include <cstdio>
#include <cstdlib>
#include <fcntl.h>
#include <unistd.h>
#include <sys/stat.h>

extern "C" {
#include "../include/disk_layout.h"
}

namespace testing {

struct TestCase {
    std::string group;
    std::string title;
    std::function<bool()> body;
};

class Registry {
public:
    static Registry& instance() {
        static Registry r;
        return r;
    }

    void add(const std::string& grp, const std::string& name,
             std::function<bool()> fn) {
        cases_.push_back({grp, name, fn});
    }

    int execute_all() {
        int passed = 0, failed = 0;
        std::cout <<   "CellFS Test Suite     \n";

        for (auto& tc : cases_) {
            std::cout << "  [RUN ] " << tc.group << " / " << tc.title << std::flush;
            bool ok = false;
            try {
                ok = tc.body();
            } catch (const std::exception& e) {
                std::cout << "\nEXCEPTION: " << e.what();
                ok = false;
            }
            if (ok) {
                std::cout << " ... PASS\n";
                passed++;
            } else {
                std::cout << " ... FAIL\n";
                failed++;
            }
        }

        std::cout << "\n─────────────────────────────────────────\n";
        std::cout << "  Total: " << (passed + failed)
                  << "  Passed: " << passed
                  << "  Failed: " << failed << "\n\n";
        return failed == 0 ? 0 : 1;
    }

private:
    std::vector<TestCase> cases_;
};

struct AutoRegister {
    AutoRegister(const std::string& grp, const std::string& name,
                 std::function<bool()> fn) {
        Registry::instance().add(grp, name, fn);
    }
};

#define TEST(group, name) \
    static bool _test_##group##_##name(); \
    static testing::AutoRegister _reg_##group##_##name( \
        #group, #name, _test_##group##_##name); \
    static bool _test_##group##_##name()

#define EXPECT_TRUE(cond) do { \
    if (!(cond)) { std::cout << "\n    ASSERT FAILED: " #cond \
        " [" << __FILE__ << ":" << __LINE__ << "]"; return false; } \
} while(0)

#define EXPECT_EQ(a, b) do { \
    auto _a = (a); auto _b = (b); \
    if (_a != _b) { std::cout << "\n    EXPECT_EQ FAILED: " #a " == " #b \
        " (" << _a << " vs " << _b << ")" \
        " [" << __FILE__ << ":" << __LINE__ << "]"; return false; } \
} while(0)

#define EXPECT_NE(a, b) do { \
    auto _a = (a); auto _b = (b); \
    if (_a == _b) { std::cout << "\n    EXPECT_NE FAILED: " #a " != " #b \
        " [" << __FILE__ << ":" << __LINE__ << "]"; return false; } \
} while(0)

class DiskImage {
public:
    explicit DiskImage(const std::string& path, size_t mb = 4)
        : path_(path)
    {
        size_t bytes = mb * 1024 * 1024;
        fd_ = open(path.c_str(), O_RDWR | O_CREAT | O_TRUNC, 0644);
        if (fd_ >= 0) {
            ftruncate(fd_, bytes);
            total_sectors_ = bytes / CELLFS_SECTOR;
        }
    }

    ~DiskImage() {
        if (fd_ >= 0) close(fd_);
        unlink(path_.c_str());
    }

    int handle() const { return fd_; }
    uint64_t sectors() const { return total_sectors_; }
    bool valid() const { return fd_ >= 0; }

    bool read_sector(uint64_t sec, void* buf) {
        if (lseek(fd_, sec * CELLFS_SECTOR, SEEK_SET) < 0) return false;
        return ::read(fd_, buf, CELLFS_SECTOR) == CELLFS_SECTOR;
    }

    bool write_sector(uint64_t sec, const void* buf) {
        if (lseek(fd_, sec * CELLFS_SECTOR, SEEK_SET) < 0) return false;
        return ::write(fd_, buf, CELLFS_SECTOR) == CELLFS_SECTOR;
    }

    bool format_volume(uint32_t cells = 32, uint32_t chunks = 3) {
        uint32_t reg_start = 6;
        uint32_t dat_start = reg_start + cells;

        cellfs_header hdr;
        memset(&hdr, 0, sizeof(hdr));
        hdr.magic = CELLFS_MAGIC;
        hdr.revision = CELLFS_REVISION;
        hdr.sector_sz = CELLFS_SECTOR;
        hdr.cell_count = cells;
        hdr.label_capacity = CELLFS_LABEL_MAX;
        hdr.chunks_per_cell = chunks;
        hdr.registry_start = reg_start;
        hdr.storage_start = dat_start;
        hdr.device_sectors = total_sectors_;
        hdr.hdr_loc_a = 0;
        hdr.hdr_loc_b = 5;

        if (!write_sector(0, &hdr)) return false;
        if (!write_sector(5, &hdr)) return false;

        cellfs_entry blank;
        memset(&blank, 0, sizeof(blank));
        for (uint32_t i = 0; i < cells; i++) {
            if (!write_sector(reg_start + i, &blank)) return false;
        }

        char zero[CELLFS_SECTOR] = {};
        for (uint32_t i = 0; i < cells * chunks; i++) {
            if (!write_sector(dat_start + i, zero)) return false;
        }
        fsync(fd_);
        return true;
    }

private:
    std::string path_;
    int fd_ = -1;
    uint64_t total_sectors_ = 0;
};

}

#endif