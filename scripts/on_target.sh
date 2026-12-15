#!/bin/bash
# Runs a command in /data/ut on the QNX guest. usage: on_target.sh CMD...  Set TTY=1 for live screens.
exec ssh ${TTY:+-tt} -i "$HOME/.ssh/qnx" -p 2299 -o StrictHostKeyChecking=no -o UserKnownHostsFile=/dev/null -o LogLevel=ERROR -o ConnectTimeout=4 root@localhost "cd /data/ut 2>/dev/null; $*"
