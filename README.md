# Introduction
This project provides the ability to tunnel IP traffic through the hypervisor
so that connections can be proxied into or out of virtual machines.

vtunnel - initiates vsock tunnels

# Layout of this repo
This repo is laid out so that it may be dropped into the build tree for various
operating systems and compiled with their build system rather than the usual
automake process (./configure; make; make install).

The structure of this project's repository is as follows:
```
vtunnel/ - files in this directory exist for building the .ipkg for OpenWrt, the .deb for Debian variants, and the .rpm for RHEL variants.
vtunnel/Android.mk - android makefile
vtunnel/Config.in - used in OpenWrt build system to populate menu for `make menuconfig`
vtunnel/Doxygen - used to generate html files for documentation
vtunnel/rpmmacros - used to build the .rpm package
vtunnel/Makefile - OpenWrt Makefile
vtunnel/vtunnel.spec = used to build the .rpm package
```

Other Directories:
```
vtunnel/bin - binary output directory when running `make` inside of `vtunnel/src/`
vtunnel/DEBIAN - files used for .deb package
vtunnel/dist - compiled binaries and packages for various systems
vtunnel/html - documentation created by Doxygen
vtunnel/scripts - sysV init scripts, systemd unit files, and installation scripts
vtunnel/src - source code
```

# Building vtunnel
You can use the src/Makefile to build vtunnel for some distributions provided
that you have installed all dependencies. mingw is used to cross compile this
code for the Windows operating system.

Windows
```
make windows
```

ESXi
```
make esx
```

Generic Linux using libc
```
make linux
```

Debian package for vyos
```
make vyos
```


# Usage for vtunnel
```
Usage:  vtunnel --server (--auth <string>|--auth-file <path>) [--accept <ip/prefix>]
		[--allow-cid <cid,...>] [--verbose]
	vtunnel [--name <vm_name>|--cid <#>] [--tcp|--udp] [--local-ip <ip>]
		<--local-port <port>|--dst-port <port>> [--dst-ip <ip>]
		(--auth <string>|--auth-file <path>) [--background]

An authentication string is required in both modes (there is no default).
Prefer --auth-file: --auth is visible in the process list.
A server only relays to 127.0.0.1 unless --accept allows more.

Options:
  -h, --help		print this help and exit
  -v, --verbose		print verbose output
  -V, --version		print version and exit
  -s, --server		program will run in server mode
  -t, --tcp		tunnel will be TCP (default)
  -u, --udp 		tunnel will be UDP
  -b, --background	daemonize and return bound port
  -l, --local-ip	local bind address for the tunnel
  -p, --local-port	local bind port for the tunnel
  -n, --name		name of destination machine
  -c, --cid		cid of destination machine
  -r, --dst-ip		tunnel destination address
  -d, --dst-port	tunnel destination port
  -a, --auth		authentication string (max 126 chars)
  -f, --auth-file	read the authentication string from a file
  -A, --accept		acceptable destinations, ip/prefix (server;
			default 127.0.0.1/32, use 0.0.0.0/0 to allow any)
  -S, --strict-port	fail if the local port is busy instead of using the
			next free one
  -T, --udp-timeout	close idle UDP sessions after this many seconds
			(default 60)
  -C, --allow-cid	only accept tunnel requests from these CIDs
			(server; comma separated, default any)
```

# Usage for server mode
```
vtunnel -s -f /etc/vtunnel/auth [-A <ip/prefix>] [-C <cid,...>] [-b]
```
This program will listen on a VSOCK port for a tunnel request to instruct it.
Each tunnel request will be handled by a new thread so that multiple tunnels
can be configured at the same time. It will continue to process an infinite
number of tunnel requests until the process is killed.

It currently listens on VSOCK port 6666.

By default a server only relays to `127.0.0.1`. Use `-A <ip/prefix>` to allow
a range (`-A 10.0.0.0/24`; `-A 0.0.0.0/0` allows any destination) and
`-C <cid,...>` to serve only requests from those VMs; a request from any other
CID is refused and logged. On a host the server cannot be told apart from a
guest's, so treat everything a guest can reach through it as reachable by any
process in that guest that knows the secret.

# Usage for client mode
On guest:
```
vtunnel [-d|-p] [-b]
```
On host:
```
vtunnel [-d|-p] [-c|-n] [-b]
```
The client mode will listen on a local IP socket and once a connection is
accepted it will connect to the vtunnel server process using VSOCK. It will pass
the settings for destination address, destination port, and protocol. Once the
server process confirms that the destination of the tunnel is setup on the
server side, the client will forward begin to accept connections on a local IP
socket. The specific port to be bound locally with IP may vary from that passed
by the user if the requested port is already bound (use `-S` to fail instead). The client will continue to
accept additional connections until the process is killed.

If you need two tunnels at once, setup multiple vtunnel client instances.

The local and destination IP addresses will default to 127.0.0.1. The local and
destination ports will default to each other, and as such one of the two is
required.

When running on a guest, the destination machine's CID defaults to the value
for a host, which is 2 (verified on KVM/QEMU with vhost-vsock). When running on
a host, the CID must be either passed as an argument or else the name argument
becomes mandatory as it will be used to look up the CID using esxcli, vmrun.exe
or `qm list` depending upon the host's operating system. The name must match
exactly; on Proxmox it is the VM name and the CID is the `guest-cid` in the VM's
config, or the VMID if there is none (see below).

It will output one line indicating the address and procotol on which it bound

# Authentication
An authentication string is required by both the server and the client; there is
no default. Put it in a file readable only by its owner and pass `-f`, because
`-a` shows it in the process list:
```
install -d -m 700 /etc/vtunnel
head -c 24 /dev/urandom | base64 > /etc/vtunnel/auth && chmod 600 /etc/vtunnel/auth
```
The file must be a regular file that group and others cannot access (on Windows
this is not checked: restrict it to the service account). The secret is never
sent: the server opens each connection with a random challenge and the client
answers with an HMAC-SHA256 of the challenge and the requested destination, so
an answer cannot be replayed for another connection or destination. **Version
0.9.0 is not compatible with earlier versions**, so upgrade both ends together;
a mismatch fails with a clear message.

The Debian and RPM packages and the OpenWrt package create `/etc/vtunnel/auth` when they
are installed, if there is none, with `/bin/vtunnel-create-secret` (32 random characters,
mode 600; an existing secret is never replaced). Each machine gets its **own** secret, so copy
the server's file to every machine that runs a client. On ESXi nothing is created: `/etc` is
not kept across reboots there, so put the file in `vtunnel.tgz` or recreate it at boot.

# UDP tunnels
`-u` tunnels UDP. Each datagram (up to 65535 bytes) is sent over the vsock
stream with a length prefix, and one vsock connection is kept for each local
sender so replies return to the right place; idle senders are closed after
`-T` seconds (default 60). Both ends must be 0.7.0 or newer.

# On Proxmox / KVM
Proxmox has no vsock option of its own: give each VM a vhost-vsock device whose
CID is its VMID, then `-n <vm name>` works on the host (as root, it runs `qm list`):
```
qm set 9110 --args '-device vhost-vsock-pci,guest-cid=9110'
vtunnel -n vm-name -f /etc/vtunnel/auth -p 10022 -d 22
```

# On Windows guests on KVM / Proxmox
vtunnel first asks VMware's VMCI for the vsock address family, as before. Without VMCI it
uses Windows' own `AF_VSOCK` (family 40), which the **VirtIO Socket driver** from the
[virtio-win](https://fedorapeople.org/groups/virt/virtio-win/direct-downloads/stable-virtio/)
ISO provides (install it, and give the VM a vhost-vsock device, see "On Proxmox / KVM").

Tested on Windows Server 2022 under Proxmox: a Windows **client** (guest to host) tunnels to a
Linux server on the host (`vtunnel.exe -f auth -c 2 -p 10022 -d 22`): 4,800 of 4,800 connections
in bursts of 30, 8 MiB through it with an identical checksum, a wrong secret and a destination
outside the server's range are refused. A Windows **server** reached from the
host works too (`vtunnel.exe --server --auth-file C:\path\auth --background`, installed as a
service): Windows' own sshd banner through it, 300 sequential connections, 300 in bursts of 30,
8 MiB with an identical checksum. Run it as a service or scheduled task: a process started from
an ssh session ends with that session. The local CID is not available without VMCI, so it is
shown as unknown.

# On ESXi
The installation tarball contains a firewall configuration for vtunnel. It will
open 1000 ports on the ESXi host, 10000-10999. Use a port within this range if
you wish to connect to the vtunnel entrance via an external system, such as the
EMMET VM running ansible.
Example:
```
/bin/vtunnel-esx -f /etc/vtunnel/auth -l 172.16.1.120 -p 10010 -d 22 -n blue.centos6.test -b
```

# On Windows as a service
This executable can run as a Windows service. To install the service:
```
sc create vtunnel binpath= "c:\program files\exercise\vtunnel-x86_64-w64-mingw32.exe --server --auth-file c:\programdata\vtunnel\auth --background" start= auto
sc failure vtunnel reset= 1 actions= restart/1000
sc start vtunnel
```
or, to create a tunnel outbound from the Windows guest:
```
sc create vtunnel binpath= "c:\program files\exercise\vtunnel-x86_64-w64-mingw32
.exe --dst-port 22 --auth-file c:\programdata\vtunnel\auth --background" start= auto
sc failure vtunnel reset= 1 actions= restart/1000
sc start vtunnel
```

# Threads on Windows
When running as either a client or a server, there is one main thread that will
always be running. A total of three additional threads per tunnel are used for
processing of the tunnel data. One thread is created to handle the connection
and that thread creates two additonal threads, one for each socket, that will
block on recv() until the socket can be read closes. The thread that detects
a closed socket will close the other socket, causing the other thread to exit.
When both of these socket-handing threads exit, the tunnel thread will close.

```
Tunnels to threads:
0	1
1	4
2	7
3	10
```

# Threads on Linux
When running as either a client or a server, there is one main thread that will
always be running. One additional thread is created for each tunnel. This thread
uses `select()` with a separate buffer for each direction, so a slow reader on
one side does not stall the other. When one side closes its sending end, that is
passed on with `shutdown()` and the other direction keeps flowing until it ends
too, so request/response protocols that half-close still get their reply.

```
Tunnels to threads:
0	1
1	2
2	3
3	4
```

# Other notes
vtunnel has been tested with one server handling simultaneous connections from
two vtunnel clients on the same guest: port 80 out to a web server and port 3389
to localhost on the host.

# Use Cases
* Host-Guest: Configure systems with ansible via winrm/ssh
* Guest-Host: Log student activity to a central location
* Guest-Host: Allow third party monitoring agents to communicate with server
* Guest-Host: Allow control of NPC solutions such as Ghosts

# TODO
* Adding support for logging to a file
* The server does not prove itself to the client (the hypervisor already decides which CID answers)
* Per-guest secrets; rate limiting of failed attempts; IPv6
* The Windows and ESXi builds are only compiled in CI, not run

# Testing
The unit tests need no network, VM or `/dev/vsock`. Each one includes `src/vtunnel.c` and
exercises the real code (request parser, destination policy, SHA-256/HMAC authentication,
the TCP and UDP relays over `socketpair()`s, Proxmox name lookup) under AddressSanitizer and
UBSan:
```
make -C tests
```
The same tests run in GitHub Actions together with a build of every target (`.github/workflows/ci.yml`).
Tunnels between a real host and guest are not covered by CI because they need vsock.

Copyright 2018 Carnegie Mellon University. See LICENSE.txt for terms.
