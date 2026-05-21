KERNEL_SRC ?= $(PROJECT_DIR)/linux-6.12.90
PROJECT_DIR := $(shell pwd)

CXX      := g++
CC       := gcc
CXXFLAGS := -std=c++17 -Wall -Wextra -O2 -I$(PROJECT_DIR)/include
CFLAGS   := -Wall -Wextra -O2 -I$(PROJECT_DIR)/include

.PHONY: everything module vol_admin cellfs_tests clean run_tests vm

everything: module vol_admin cellfs_tests

module:
	$(MAKE) -C $(KERNEL_SRC) M=$(PROJECT_DIR)/kernel modules

vol_admin: tools/vol_admin.c include/disk_layout.h
	$(CC) $(CFLAGS) -static -o vol_admin tools/vol_admin.c

cellfs_tests: tests/suite_format.cpp tests/suite_readwrite.cpp \
              tests/suite_boundary.cpp tests/harness.hpp include/disk_layout.h
	$(CXX) $(CXXFLAGS) -o cellfs_tests \
		tests/suite_format.cpp \
		tests/suite_readwrite.cpp \
		tests/suite_boundary.cpp

run_tests: cellfs_tests
	@echo ""
	@./cellfs_tests
	@echo ""

vm: module vol_admin
	chmod +x scripts/boot_vm.sh
	./scripts/boot_vm.sh

clean:
	$(MAKE) -C $(KERNEL_SRC) M=$(PROJECT_DIR)/kernel clean
	rm -f vol_admin cellfs_tests
	rm -f kernel/*.o kernel/.*.cmd kernel/modules.order kernel/Module.symvers