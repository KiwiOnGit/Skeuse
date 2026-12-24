#!/bin/bash
# run a command on the live iOS 6 system (not the ramdisk) over usbmux, own port 2225
L=$HOME/Legacy-iOS-Kit; B=$L/bin/linux/x86_64; export LD_LIBRARY_PATH=$B/lib SSHPASS=alpine
pgrep -f "iproxy 2225 22" >/dev/null || { nohup $B/iproxy 2225 22 -s 127.0.0.1 >/tmp/iproxy2225.log 2>&1 & sleep 1; }
exec $B/sshpass -e $B/ssh -F $L/resources/ssh_config -o ConnectTimeout=20 -o PubkeyAcceptedKeyTypes=+ssh-rsa -o KexAlgorithms=+diffie-hellman-group1-sha1,diffie-hellman-group14-sha1 -o PubkeyAuthentication=no -o ControlMaster=auto -o ControlPath=/tmp/ip6.sock -o ControlPersist=1800 -p 2225 root@127.0.0.1 "$@"
