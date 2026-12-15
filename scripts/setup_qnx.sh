#!/bin/bash
# Installs QNX Software Center and SDP 8.0 on x86-64 Ubuntu.
# You type your own myQNX login. It stays in this script's memory only: it is
# never written to disk by the script and is filtered out of the log.
# usage: setup_qnx.sh INSTALLER.run [PREFIX]
set -u
RUN=${1:?installer .run file}; P=${2:-/tmp}; LOG=$P/qnx-setup.log; Q=$P/qnx-queue
C=$P/qnx/qnxsoftwarecenter/qnxsoftwarecenter_clt
if [ ! -x "$C" ]; then
  read -rp "Type 'agree' to accept the QNX Software Center licence terms: " A
  [ "$A" = agree ] || { echo "stopped"; exit 1; }
  "$RUN" force-override disable-auto-start agree-to-license-terms "$P/qnx" >"$LOG" 2>&1
  [ -x "$C" ] || { echo "installer failed"; tail -15 "$LOG"; exit 1; }
fi
read -rp "myQNX email: " U; read -rsp "myQNX password (hidden): " W; echo
[ -n "$W" ] || { echo "empty password"; exit 1; }
clt() { echo "== $(date +%T) $*"; timeout 3000 "$C" "$@" -myqnx.user "$U" -myqnx.password "$W" 2>&1 | grep --line-buffered -vF -- "$W"; }
echo "Checking the login..."
clt -syncLicenseKeys | tail -4
if clt -mirrorBaseline qnx800 | tee "$P/mirror.txt" | grep -qi "requires authorization"; then echo "LOGIN REJECTED by qnx.com. Run again."; exit 1; fi
tail -3 "$P/mirror.txt"; echo "Login works. The rest runs in the background; you can leave this terminal."
worker() {
  trap '' HUP; : >"$Q"
  clt -listAccessible >"$P/packages.txt"
  clt -installBaseline com.qnx.qnx800 -destination "$P/qnx800" -cleanInstall
  [ -f "$P/qnx800/qnxsdp-env.sh" ] && echo "SDP INSTALLED" || echo "SDP NOT INSTALLED"
  # Later additions: one package id per line in the queue file, or "quit".
  # Only package installs are accepted. The login is dropped after 60 minutes.
  local end=$((SECONDS + 3600)) n=0 line
  while [ $SECONDS -lt $end ]; do
    while read -r line; do n=$((n + 1)); [ "$line" = quit ] && return
      [[ $line =~ ^com\.qnx\.[A-Za-z0-9._/-]+$ ]] && clt -installPackage "$line" -destination "$P/qnx800"; echo "QUEUE DONE $line"
    done < <(tail -n +$((n + 1)) "$Q"); sleep 3
  done
}
worker </dev/null >>"$LOG" 2>&1 & disown
unset W
