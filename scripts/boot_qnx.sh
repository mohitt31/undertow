#!/bin/bash
# Builds a QNX 8.0 image and boots it under QEMU/KVM with SSH on port 2299.
# usage: boot_qnx.sh SDP_DIR VM_DIR
set -eu
here=$(cd "$(dirname "$0")/.." && pwd); source "${1:?sdp dir}/qnxsdp-env.sh" >/dev/null; V=${2:?vm dir}; K=$HOME/.ssh/qnx
[ -f "$K" ] || ssh-keygen -q -t ed25519 -N "" -f "$K"
mkdir -p "$V"; cd "$V"
mkqnximage --noprompt --force --type=qemu --arch=x86_64 --ssh-ident="$K.pub" --clean --build >"$V.log" 2>&1 </dev/null || { tail "$V.log"; exit 1; }
nohup qemu-system-x86_64 -name undertow,debug-threads=on -accel kvm -cpu host -smp 4 -m 4G \
  -drive file="$(ls output/disk-qemu* | head -1)",if=ide,id=drv0 \
  -netdev user,id=n0,hostfwd=tcp:127.0.0.1:2299-:22 -device virtio-net-pci,netdev=n0 \
  -display none -serial file:serial.log -kernel output/ifs.bin \
  -object rng-random,filename=/dev/urandom,id=r0 -device virtio-rng-pci,rng=r0 >qemu.log 2>&1 </dev/null &
Q=$!
for _ in $(seq 25); do "$here/scripts/on_target.sh" true 2>/dev/null && break; sleep 3; done
# One virtual CPU per host CPU, so the CPU map in experiment.sh is real.
for t in /proc/$Q/task/*; do n=$(cat "$t/comm"); case "$n" in "CPU "*) c=${n#CPU }; taskset -pc "${c%%/*}" "${t##*/}" >/dev/null ;; esac; done
"$here/scripts/on_target.sh" uname -a
tar -C "$here" -cf - build-qnx scripts/experiment.sh scripts/live.sh | ssh -i "$K" -p 2299 -o StrictHostKeyChecking=no -o UserKnownHostsFile=/dev/null -o LogLevel=ERROR root@localhost 'mkdir -p /data/ut && cd /data/ut && tar -xf - && mv build-qnx/* scripts/*.sh . && chmod +x gate_* work undertow'
