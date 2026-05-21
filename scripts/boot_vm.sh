#!/bin/bash

set -e

BASE="$(cd "$(dirname "$0")/.." && pwd)"
KSRC="${BASE}/linux-6.12.90"
DISK="${BASE}/test_volume.img"
RAMFS_DIR="${BASE}/.initrd_work"
RAMFS_ARC="${BASE}/initrd.cpio.gz"
DISK_MB=64

echo "──── [1/6] Compiling module ────"
cd "${BASE}"
make KERNEL_SRC="${KSRC}" module

echo "──── [2/6] Compiling admin tool ────"
make vol_admin

echo "──── [3/6] Creating disk image (${DISK_MB}M) ────"
dd if=/dev/zero of="${DISK}" bs=1M count=${DISK_MB} status=none
echo "     Created: ${DISK}"

echo "──── [4/6] Formatting CellFS volume ────"
./vol_admin "${DISK}" init

echo "──── [5/6] Packing initramfs ────"
rm -rf "${RAMFS_DIR}"
mkdir -p "${RAMFS_DIR}"/{bin,sbin,proc,sys,dev,mnt,lib,etc,tmp}

cp /bin/busybox "${RAMFS_DIR}/bin/"
cd "${RAMFS_DIR}/bin"
for cmd in sh ls cat echo mount umount mkdir rm cp mv grep wc head tail \
           dmesg insmod rmmod lsmod find hexdump dd; do
    ln -sf busybox "${cmd}"
done
cd "${BASE}"

cp "${BASE}/kernel/cellfs_module.ko" "${RAMFS_DIR}/lib/"
cp "${BASE}/vol_admin"               "${RAMFS_DIR}/bin/"

cat > "${RAMFS_DIR}/init" << 'STARTUP'
#!/bin/sh
mount -t proc none /proc
mount -t sysfs none /sys
mount -t devtmpfs none /dev
mkdir -p /dev/pts
mount -t devpts none /dev/pts

export PATH="/bin:/sbin"

exec /bin/sh
STARTUP
chmod +x "${RAMFS_DIR}/init"

cd "${RAMFS_DIR}"
find . | cpio -H newc -o 2>/dev/null | gzip > "${RAMFS_ARC}"
cd "${BASE}"
rm -rf "${RAMFS_DIR}"

echo "     Initrd: $(du -h "${RAMFS_ARC}" | cut -f1)"

echo "──── [6/6] Starting QEMU (Ctrl-A X to exit) ────"
echo ""

qemu-system-x86_64 \
    -kernel "${KSRC}/arch/x86/boot/bzImage" \
    -initrd "${RAMFS_ARC}" \
    -append "console=ttyS0 rdinit=/init" \
    -nographic \
    -m 512M \
    -drive file="${DISK}",format=raw,if=virtio

echo ""
echo "──── VM terminated ────"