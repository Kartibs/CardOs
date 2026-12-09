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
	echo '/dev/mmcblk0p1	/boot	vfat	rw,noauto,sync	0	0' >> "${TARGET_DIR}/etc/fstab"
fi

# Rootfs en lecture seule : la config Wi-Fi vit dans /data.
ln -sfn /data/etc/wpa_supplicant.conf "${TARGET_DIR}/etc/wpa_supplicant.conf"

# Ethernet (adaptateur USB integre) : DHCP en tache de fond, pour retrouver
# la carte sur le reseau et s'y connecter en SSH meme sans ecran.
if ! grep -q 'eth0' "${TARGET_DIR}/etc/network/interfaces" 2>/dev/null; then
	printf '\nauto eth0\niface eth0 inet dhcp\n\tudhcpc_opts -b -t 5\n' >> "${TARGET_DIR}/etc/network/interfaces"
fi

# Cles SSH de root dans /data (rootfs en lecture seule) : /root/.ssh -> /data/ssh
rm -rf "${TARGET_DIR}/root/.ssh"
ln -sfn /data/ssh "${TARGET_DIR}/root/.ssh"

# Cles d'hote SSH persistantes (sinon nouvelles a chaque demarrage et
# avertissement "host key changed") : /etc/dropbear -> /data/ssh/hostkeys
rm -rf "${TARGET_DIR}/etc/dropbear"
ln -sfn /data/ssh/hostkeys "${TARGET_DIR}/etc/dropbear"

# Dossier personnel de root dans /data/home (modifiable)
sed -i 's#^\(root:[^:]*:[^:]*:[^:]*:[^:]*:\)[^:]*:#\1/data/home:#' "${TARGET_DIR}/etc/passwd"

# Bash comme shell de root (/bin/sh reste BusyBox pour les scripts)
if [ -x "${TARGET_DIR}/bin/bash" ]; then
	sed -i 's#^\(root:[^:]*:[^:]*:[^:]*:[^:]*:[^:]*:\).*#\1/bin/bash#' "${TARGET_DIR}/etc/passwd"
	grep -qx /bin/bash "${TARGET_DIR}/etc/shells" 2>/dev/null || echo /bin/bash >> "${TARGET_DIR}/etc/shells"
fi
