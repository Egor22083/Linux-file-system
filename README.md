# Таланин 1303

## Установка Системных зависимостей

```bash
sudo apt update && sudo apt install -y build-essential g++ flex bison libelf-dev libssl-dev bc busybox-static qemu-system-x86 wget cpio gzip
```

## Скачивание ядра

```bash
cd ~/ws
wget https://cdn.kernel.org/pub/linux/kernel/v6.x/linux-6.12.90.tar.xz
tar -xf linux-6.12.90.tar.xz
```

## Конфигурация ядра

```bash
cd linux-6.12.90
make defconfig
```


```bash
scripts/config --enable CONFIG_BLK_DEV_LOOP
scripts/config --enable CONFIG_VIRTIO_BLK
scripts/config --enable CONFIG_VIRTIO_PCI
scripts/config --enable CONFIG_EXT4_FS
scripts/config --enable CONFIG_CRC32
scripts/config --enable CONFIG_BLOCK
scripts/config --enable CONFIG_MODULES
scripts/config --enable CONFIG_MODULE_UNLOAD
scripts/config --set-str CONFIG_INITRAMFS_SOURCE ""
```

```bash
make olddefconfig
```


## Сборка ядра

```bash
make -j$(nproc)
```

## Сборка проекта

```bash
cd ~/ws
make everything
```

## Запуск тестов

```bash
make run_tests
```

## Загрузка виртуальной машины

```bash
make vm
```

## Внутри виртуальной машины

```bash
insmod /lib/cellfs_module.ko
backing_path="/dev/vda"
hdr_sector=0
mirror_sector=5
label_cap=64
chunks_each=3
```

```bash
mount -t cellfs /dev/vda /mnt
```

```bash
echo "payload" > /mnt/rec_000000
cat /mnt/rec_000000
ls /mnt
```

```bash
vol_admin /dev/vda info
vol_admin /dev/vda check
vol_admin /dev/vda layout 0
vol_admin /dev/vda erase
vol_admin /dev/vda init
```

```bash
umount /mnt
rmmod cellfs_module
```