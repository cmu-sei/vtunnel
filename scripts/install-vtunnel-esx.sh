#!/bin/sh

cp vtunnel.tgz /bootbank/vtunnel.tgz
tar -xzvf /bootbank/vtunnel.tgz -C /
grep vtunnel.tgz /bootbank/boot.cfg >/dev/null
if [ $? -eq 1 ]; then
  echo "Adding vtunnel.tgz to /bootbank/boot.cfg"
  sed -i "s/state.tgz/vtunnel.tgz --- state.tgz/" /bootbank/boot.cfg
  /etc/init.d/vtunnel enable
  esxcli network firewall refresh
fi
if [ ! -s /etc/vtunnel/auth ]; then
  echo "WARNING: /etc/vtunnel/auth does not exist, so vtunnel will not start."
  echo "         Create it (mode 600) with the secret the clients use. /etc is not kept"
  echo "         across reboots on ESXi unless the file is part of vtunnel.tgz."
fi
/etc/init.d/vtunnel restart
/etc/init.d/vtunnel status
esxcli network firewall refresh
