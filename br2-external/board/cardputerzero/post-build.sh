#!/bin/sh
# Ajustements du rootfs avant creation de l'image.
# $1 = TARGET_DIR
set -e
TARGET_DIR="$1"

# Point de montage de la partition de donnees + fstab
mkdir -p "${TARGET_DIR}/data"
if ! grep -q '/data' "${TARGET_DIR}/etc/fstab"; then
	echo '/dev/mmcblk0p3	/data	ext4	rw,noatime	0	2' >> "${TARGET_DIR}/etc/fstab"
fi
if ! grep -q '/boot' "${TARGET_DIR}/etc/fstab"; then
	mkdir -p "${TARGET_DIR}/boot"
	echo '/dev/mmcblk0p1	/boot	vfat	ro,noauto	0	0' >> "${TARGET_DIR}/etc/fstab"
fi

# Rootfs en lecture seule : la config Wi-Fi vit dans /data.
ln -sfn /data/etc/wpa_supplicant.conf "${TARGET_DIR}/etc/wpa_supplicant.conf"
