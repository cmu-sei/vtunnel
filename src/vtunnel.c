/*
 * vtunnel
 *
 * Copyright 2018 Carnegie Mellon University. All Rights Reserved.
 *
 * NO WARRANTY. THIS CARNEGIE MELLON UNIVERSITY AND SOFTWARE ENGINEERING INSTITUTE MATERIAL IS FURNISHED ON AN "AS-IS" BASIS. CARNEGIE MELLON UNIVERSITY MAKES NO WARRANTIES OF ANY KIND, EITHER EXPRESSED OR IMPLIED, AS TO ANY MATTER INCLUDING, BUT NOT LIMITED TO, WARRANTY OF FITNESS FOR PURPOSE OR MERCHANTABILITY, EXCLUSIVITY, OR RESULTS OBTAINED FROM USE OF THE MATERIAL. CARNEGIE MELLON UNIVERSITY DOES NOT MAKE ANY WARRANTY OF ANY KIND WITH RESPECT TO FREEDOM FROM PATENT, TRADEMARK, OR COPYRIGHT INFRINGEMENT.
 *
 * Released under a BSD (SEI)-style license, please see license.txt or contact permission@sei.cmu.edu for full terms.
 *
 * [DISTRIBUTION STATEMENT A] This material has been approved for public release and unlimited distribution.  Please see Copyright notice for non-US Government use and distribution.
 *
 * Carnegie Mellon® and CERT® are registered in the U.S. Patent and Trademark Office by Carnegie Mellon University.
 *
 * This Software includes and/or makes use of the following Third-Party Software subject to its own license:
 * 1. open-vm-tools (https://github.com/vmware/open-vm-tools/blob/9369f1d77fdd90f50b60b44f1ba8c8da00ef55ca/open-vm-tools/LICENSE) Copyright 2018 VMware, Inc..
 * 
 * DM18-1221
 */

#include "vtunnel.h"

/** for running as a daemon */
int daemonize;
/** verbose mode */
int verbose;
/** for tracking whether we are on esx */
int esx;
/** for tracking whether we are using virtio */
int virtio;
/** for tracking whether we are on windows */
int windows;
/** for accepting vsock connections */
int vsock_port;
/** for af vsock */
int af;
/** for udp or tcp tunnel */
int udp;
/** my local cid */
unsigned int my_cid;
/** for stopping loops and threads */
int running;
/** for authentiation of client connections */
char auth_string[AUTH_MAX];
/** for tunnel destination IP */
char dst_address[INET_ADDRSTRLEN];
/** for acceptable tunnel destinations */
char accept_string[19];
/** fail instead of trying the next port when the local port is busy */
int strict_port;
/** seconds without traffic before a UDP tunnel session is closed */
int udp_timeout;
/** CIDs allowed to connect to a server (empty = any) */
unsigned int allow_cids[16];
/** number of entries in allow_cids */
int n_allow_cids;
/** for tunnel destination port */
int dst_port;
/** for destination machine CID */
unsigned int dst_cid;
/** allowed network address */
unsigned int netip;
/** allowed network mask */
unsigned int netmask;
/** whether to run in server mode */
int server;
/** local address to which client will bind */
char local_address[INET_ADDRSTRLEN];
/** local port to which client will bind */
int local_port;
/** name of destination machine */
char dst_name[256];
/** control socket for vsock ioctl */
int vsock_dev_fd;

/**
 *      @brief Prints the CLI help
 *      @param exval - exit code
 *      @return - void, calls exit()
 */
void show_usage(int exval)
{
	printf("vtunnel - vsock tunnel\n\n");

	printf("Usage:  vtunnel --server (--auth <string>|--auth-file <path>) [--accept <ip/prefix>]\n");
	printf("\t\t[--allow-cid <cid,...>] [--verbose]\n");
	printf("\tvtunnel [--name <vm_name>|--cid <#>] [--tcp|--udp] [--local-ip <ip>]\n");
	printf("\t\t<--local-port <port>|--dst-port <port>> [--dst-ip <ip>]\n");
	printf("\t\t(--auth <string>|--auth-file <path>) [--background]\n\n");
	printf("An authentication string is required in both modes (there is no default).\n");
	printf("Prefer --auth-file: --auth is visible in the process list.\n");
	printf("A server only relays to 127.0.0.1 unless --accept allows more.\n\n");

	printf("Options:\n");
	printf("  -h, --help		print this help and exit\n");
	printf("  -v, --verbose		print verbose output\n");
	printf("  -V, --version		print version and exit\n");
	printf("  -s, --server		program will run in server mode\n");
	printf("  -t, --tcp		tunnel will be TCP (default)\n");
	printf("  -u, --udp 		tunnel will be UDP\n");
	printf("  -b, --background	daemonize and return bound port\n");
	printf("  -l, --local-ip	local bind address for the tunnel\n");
	printf("  -p, --local-port	local bind port for the tunnel\n");
	printf("  -n, --name		name of destination machine\n");
	printf("  -c, --cid		cid of destination machine\n");
	printf("  -r, --dst-ip		tunnel destination address\n");
	printf("  -d, --dst-port	tunnel destination port\n");
	printf("  -a, --auth		authentication string (max 126 chars)\n");
	printf("  -f, --auth-file	read the authentication string from a file\n");
	printf("  -A, --accept		acceptable destinations, ip/prefix (server;\n");
	printf("			default 127.0.0.1/32, use 0.0.0.0/0 to allow any)\n");
	printf("  -S, --strict-port	fail if the local port is busy instead of using the\n");
	printf("			next free one\n");
	printf("  -T, --udp-timeout	close idle UDP sessions after this many seconds\n");
	printf("			(default 60)\n");
	printf("  -C, --allow-cid	only accept tunnel requests from these CIDs\n");
	printf("			(server; comma separated, default any)\n\n");


	printf("Copyright 2018-2024 Carnegie Mellon University. All Rights Reserved.\n\n");
	printf("NO WARRANTY. THIS CARNEGIE MELLON UNIVERSITY AND SOFTWARE ENGINEERING INSTITUTE MATERIAL IS FURNISHED ON AN \"AS-IS\" BASIS. CARNEGIE MELLON UNIVERSITY MAKES NO WARRANTIES OF ANY KIND, EITHER EXPRESSED OR IMPLIED, AS TO ANY MATTER INCLUDING, BUT NOT LIMITED TO, WARRANTY OF FITNESS FOR PURPOSE OR MERCHANTABILITY, EXCLUSIVITY, OR RESULTS OBTAINED FROM USE OF THE MATERIAL. CARNEGIE MELLON UNIVERSITY DOES NOT MAKE ANY WARRANTY OF ANY KIND WITH RESPECT TO FREEDOM FROM PATENT, TRADEMARK, OR COPYRIGHT INFRINGEMENT.\n\n");
	printf("Released under a BSD (SEI)-style license, please see LICENSE.txt or contact permission@sei.cmu.edu for full terms.\n\n");
	printf("Report bugs to <arwelle@cert.org>\n\n");

	/* _exit() does not flush stdio; without this nothing printed above is
	 * seen when stdout is a pipe or the journal */
	fflush(stdout);
	_exit(exval);
}

/*
 *      @brief Parse the vmx file for cid
 *      @param vmx - pointer to path of vmx file
 *      @param name - pointer to machine name
 *      @return unsigned int cid
 */
unsigned int parse_vmx(char *vmx, char *name)
{
	FILE *fp;
	unsigned int cid;
	int value;
	char line[LINE_BUF];
	int found;
	char tempname[256];
	char vmx_file[LINE_BUF];
	char path_copy[LINE_BUF];
	const char *space;
	size_t name_len;
	size_t i;
	size_t out;

	cid = 1;
	found = 0;
	memset(line, 0, sizeof(line));

	if (verbose)
		printf("vtunnel: checking vmx %s\n", vmx);

	/* a dup has a number like "name (1)": test the file name without it */
	memset(tempname, 0, sizeof(tempname));
	space = strchr(name, ' ');
	name_len = space ? (size_t)(space - name) : strlen(name);
	if (name_len >= sizeof(tempname))
		name_len = sizeof(tempname) - 1;
	memcpy(tempname, name, name_len);

	/* we only checks for dups on esx, not windows */
#ifndef _WIN32
	{
		char *path;

		snprintf(path_copy, sizeof(path_copy), "%s", vmx);
		path = strtok(path_copy, "/");
		while (path) {
			/* use temp name without dup number to test vmx filename */
			if (strncmp(path, tempname, strlen(tempname)) == 0) {
				found = 1;
				break;
			} else if (verbose) {
				printf("%s %s\n", path, tempname);
			}
			path = strtok(NULL, "/");
		}
	}

	/* this may not be the correct for dups yet... */
	if (!found)
		return cid;
#else
	(void)path_copy;
#endif

	/* reset found for proper display name check in file */
	found = 0;

	/* remove quotes from vmx file name (windows issue) */
	out = 0;
	for (i = 0; vmx[i] != '\0' && out < sizeof(vmx_file) - 1; i++) {
		if (vmx[i] == '"')
			continue;
		vmx_file[out++] = vmx[i];
	}
	vmx_file[out] = '\0';

	fp = fopen(vmx_file, "r");
	if (!fp) {
		perror("vtunnel: fopen");
		printf("vtunnel: could not open %s\n", vmx_file);
		return cid;
	} else if (verbose) {
		printf("vtunnel: parsing %s\n", vmx);
	}

	while (fgets(line, sizeof(line), fp)) {
		if (strncmp(line, "displayName = ", 14) == 0) {
			const char *beg = strchr(line, '"');
			const char *end = strrchr(line, '"');

			/* the name must be exactly the one asked for */
			if (beg && end && end > beg + 1 &&
					(size_t)(end - beg - 1) == strlen(name) &&
					strncmp(beg + 1, name, strlen(name)) == 0) {
				found = 1;
			} else {
				cid = 1;
				found = 0;
				break;
			}
		} else if (strncmp(line, "vmci0.id = ", 11) == 0) {
			const char *quote = strchr(line, '"');

			if (quote && sscanf(quote + 1, "%d", &value) == 1 && value > 0) {
				cid = (unsigned int)value;
			} else {
				printf("vtunnel: unknown error parsing cid\n");
				cid = 1;
			}
			if (found)
				break;
		}
	}
	if (fclose(fp) == EOF)
		perror("vtunnel: fclose");

	/* without a matching display name the cid belongs to some other vm */
	if (!found)
		return 1;
	return cid;
}

/**
 *	@brief does this `qm list` line describe the VM called name?
 *	The NAME column must match exactly ("web-1" must not match "web-10").
 *	The header line has no numeric VMID and never matches.
 *	@return 1 and *vmid if it matches, 0 otherwise
 */
int qm_line_matches(const char *line, const char *name, unsigned int *vmid)
{
	unsigned int id;
	char vm_name[256];

	if (sscanf(line, "%u %255s", &id, vm_name) != 2)
		return 0;
	if (strcmp(vm_name, name) != 0)
		return 0;
	*vmid = id;
	return 1;
}

/**
 *	@brief guest-cid from the "args:" line of a Proxmox VM config
 *	(args: -device vhost-vsock-pci,guest-cid=9110)
 *	@return the CID, or 0 if the line has none
 */
unsigned int qm_args_guest_cid(const char *line)
{
	const char *p;
	char *end;
	unsigned long value;

	if (strncmp(line, "args:", 5) != 0)
		return 0;
	p = strstr(line, "guest-cid=");
	if (!p)
		return 0;
	p += strlen("guest-cid=");
	value = strtoul(p, &end, 10);
	if (end == p || value < 3 || value > 0xFFFFFFFEul)
		return 0;
	return (unsigned int)value;
}

/**
 *	@brief the vsock CID of a Proxmox VM: the guest-cid in its config if
 *	there is one, otherwise its VMID (the convention used for new VMs)
 */
unsigned int qm_guest_cid(unsigned int vmid)
{
	char path[64];
	char line[LINE_BUF];
	unsigned int cid;
	FILE *fp;

	snprintf(path, sizeof(path), "/etc/pve/qemu-server/%u.conf", vmid);
	fp = fopen(path, "r");
	if (!fp)
		return vmid;
	while (fgets(line, sizeof(line), fp)) {
		/* snapshots follow in [name] sections: only the live config counts */
		if (line[0] == '[')
			break;
		cid = qm_args_guest_cid(line);
		if (cid) {
			fclose(fp);
			return cid;
		}
	}
	fclose(fp);
	return vmid;
}

/*
 *      @brief Get cid of machine with given name
 *      @param name - name of vm
 *      @return unsigned int cid
 *	TODO: implement a lookup when using qemu
 */
unsigned int get_dst_cid(char *name)
{
	unsigned int cid;
	FILE *pipe;
	char line[LINE_BUF];
	char vmx[LINE_BUF];
	int line_len;
	int ret;
	int qm_matches = 0;
	unsigned int qm_vmid = 0;

	ret = 0;
	cid = 1;
	line_len = 0;
	memset(line, 0, LINE_BUF);

#ifdef _WIN32
	/*
	 * the vmrun.exe command returns the list of running vms for the
	 * user which ran vmrun.exe. In my case, where I run wmasterd as the
	 * administrator and the VMs as a user, this fails. When running as the
	 * same user, an error is currently received when attempting to fopen
	 * the vms file produced by vmrun.exe
	 */

	pipe = popen("\"C:/Program Files (x86)/VMware/VMware Workstation/vmrun.exe\" list", "rt");

#else
	if (esx) {
		pipe = popen("/bin/esxcli vm process list", "r");
	} else if (virtio) {
		int euid = geteuid();
		if (euid != 0) {
			printf("vtunnel: must run as root to list vms\n");
			_exit(EXIT_FAILURE);
		}
		pipe = popen("/usr/sbin/qm list", "r");
	} else {
		printf("vtunnel: only proxmox esx hosts are processed right now\n");
		return cid;
	}
#endif

	if (!pipe) {
		perror("vtunnel: pipe");
		return cid;
	}

	while (fgets(line, LINE_BUF, pipe)) {
#ifdef _WIN32
		/* continue if cid found or first line of output */
		if ((cid != 1) || (strncmp(line, "Total", 5) == 0))
			continue;
		/* strip the line ending; the old "strlen - 1" wrote line[-1] for a
		 * line starting with NUL and cut the last character of a final line
		 * without a newline */
		line[strcspn(line, "\r\n")] = '\0';
		snprintf(vmx, LINE_BUF, "\"%s\"", line);
		cid = parse_vmx(vmx, name);
		if (verbose)
			printf("vtunnel: parse_vmx returned\n");
#else
		/* process if cid not yet found and this is config file line */
		if (esx && (cid == 1) &&
				(strncmp(line, "   Config File:", 15) == 0)) {
			/* "   Config File: /vmfs/.../name.vmx" */
			line[strcspn(line, "\r\n")] = '\0';
			line_len = strnlen(line, LINE_BUF);
			memset(vmx, 0, LINE_BUF);
			if (line_len > 16)
				snprintf(vmx, LINE_BUF, "%s", line + 16);
			cid = parse_vmx(vmx, name);
			if (cid != 1)
				break;
		} else if (virtio) {
			unsigned int vmid;

			line[strcspn(line, "\r\n")] = '\0';
			if (verbose) {
				printf("vtunnel: parsing qm output: '%s'\n", line);
			}
			/* read all of it: a second match means the name is ambiguous */
			if (qm_line_matches(line, name, &vmid)) {
				if (qm_matches++ == 0)
					qm_vmid = vmid;
			}
		}
#endif
	}

#ifdef _WIN32
	ret = _pclose(pipe);
#else
	ret = pclose(pipe);
#endif

	if (ret < 0)
		perror("vtunnel: pclose");

#ifndef _WIN32
	if (virtio && !esx) {
		if (qm_matches > 1) {
			printf("vtunnel: name %s matches %d VMs, refusing to guess\n",
				name, qm_matches);
		} else if (qm_matches == 1) {
			cid = qm_guest_cid(qm_vmid);
			if (verbose)
				printf("vtunnel: cid for %s (vmid %u): %u\n",
					name, qm_vmid, cid);
		}
	}
#endif

	return cid;
}

/**
 *	@brief closes socket and handles windows/linux
 */
int close_socket(int fd)
{
	int ret;
#ifdef _WIN32
	ret = closesocket(fd);
#else
	ret = close(fd);
#endif
	return ret;
}

/**
 *	@brief send the whole buffer, retrying on short writes
 *	@return 0 on success, -1 on error
 */
static int send_all(int fd, const char *buf, int len)
{
	int sent = 0;
	int n;

	while (sent < len) {
		n = send(fd, buf + sent, len - sent, 0);
		if (n <= 0)
			return -1;
		sent += n;
	}
	return 0;
}


/*
 * Challenge-response authentication.
 *
 * The shared secret is never sent. The server opens every connection with a
 * fresh random nonce ("vt1 <64 hex>\n"); the client answers with
 *   HMAC-SHA256(secret, nonce || "<dst ip> <dst port> <tcp|udp>")
 * as 64 hex characters, in the request line. Binding the destination means
 * a captured answer is useless for any other connection or destination.
 */

struct sha256_ctx {
	uint32_t h[8];
	uint64_t bits;
	unsigned char buf[64];
	size_t n;
};

static const uint32_t sha256_k[64] = {
	0x428a2f98, 0x71374491, 0xb5c0fbcf, 0xe9b5dba5, 0x3956c25b, 0x59f111f1,
	0x923f82a4, 0xab1c5ed5, 0xd807aa98, 0x12835b01, 0x243185be, 0x550c7dc3,
	0x72be5d74, 0x80deb1fe, 0x9bdc06a7, 0xc19bf174, 0xe49b69c1, 0xefbe4786,
	0x0fc19dc6, 0x240ca1cc, 0x2de92c6f, 0x4a7484aa, 0x5cb0a9dc, 0x76f988da,
	0x983e5152, 0xa831c66d, 0xb00327c8, 0xbf597fc7, 0xc6e00bf3, 0xd5a79147,
	0x06ca6351, 0x14292967, 0x27b70a85, 0x2e1b2138, 0x4d2c6dfc, 0x53380d13,
	0x650a7354, 0x766a0abb, 0x81c2c92e, 0x92722c85, 0xa2bfe8a1, 0xa81a664b,
	0xc24b8b70, 0xc76c51a3, 0xd192e819, 0xd6990624, 0xf40e3585, 0x106aa070,
	0x19a4c116, 0x1e376c08, 0x2748774c, 0x34b0bcb5, 0x391c0cb3, 0x4ed8aa4a,
	0x5b9cca4f, 0x682e6ff3, 0x748f82ee, 0x78a5636f, 0x84c87814, 0x8cc70208,
	0x90befffa, 0xa4506ceb, 0xbef9a3f7, 0xc67178f2
};

#define SHA_ROR(x, n) (((x) >> (n)) | ((x) << (32 - (n))))

static void sha256_block(struct sha256_ctx *ctx, const unsigned char *p)
{
	uint32_t w[64];
	uint32_t v[8];
	uint32_t t1, t2, s0, s1;
	int i;

	for (i = 0; i < 16; i++)
		w[i] = ((uint32_t)p[4 * i] << 24) | ((uint32_t)p[4 * i + 1] << 16) |
			((uint32_t)p[4 * i + 2] << 8) | (uint32_t)p[4 * i + 3];
	for (i = 16; i < 64; i++) {
		s0 = SHA_ROR(w[i - 15], 7) ^ SHA_ROR(w[i - 15], 18) ^ (w[i - 15] >> 3);
		s1 = SHA_ROR(w[i - 2], 17) ^ SHA_ROR(w[i - 2], 19) ^ (w[i - 2] >> 10);
		w[i] = w[i - 16] + s0 + w[i - 7] + s1;
	}
	memcpy(v, ctx->h, sizeof(v));
	for (i = 0; i < 64; i++) {
		s1 = SHA_ROR(v[4], 6) ^ SHA_ROR(v[4], 11) ^ SHA_ROR(v[4], 25);
		t1 = v[7] + s1 + ((v[4] & v[5]) ^ (~v[4] & v[6])) + sha256_k[i] + w[i];
		s0 = SHA_ROR(v[0], 2) ^ SHA_ROR(v[0], 13) ^ SHA_ROR(v[0], 22);
		t2 = s0 + ((v[0] & v[1]) ^ (v[0] & v[2]) ^ (v[1] & v[2]));
		v[7] = v[6]; v[6] = v[5]; v[5] = v[4]; v[4] = v[3] + t1;
		v[3] = v[2]; v[2] = v[1]; v[1] = v[0]; v[0] = t1 + t2;
	}
	for (i = 0; i < 8; i++)
		ctx->h[i] += v[i];
}

void sha256_init(struct sha256_ctx *ctx)
{
	static const uint32_t iv[8] = {
		0x6a09e667, 0xbb67ae85, 0x3c6ef372, 0xa54ff53a,
		0x510e527f, 0x9b05688c, 0x1f83d9ab, 0x5be0cd19
	};

	memcpy(ctx->h, iv, sizeof(iv));
	ctx->bits = 0;
	ctx->n = 0;
}

void sha256_update(struct sha256_ctx *ctx, const void *data, size_t len)
{
	const unsigned char *p = data;
	size_t take;

	ctx->bits += (uint64_t)len * 8;
	while (len > 0) {
		take = 64 - ctx->n;
		if (take > len)
			take = len;
		memcpy(ctx->buf + ctx->n, p, take);
		ctx->n += take;
		p += take;
		len -= take;
		if (ctx->n == 64) {
			sha256_block(ctx, ctx->buf);
			ctx->n = 0;
		}
	}
}

void sha256_final(struct sha256_ctx *ctx, unsigned char *out)
{
	uint64_t bits = ctx->bits;
	unsigned char pad = 0x80;
	unsigned char lenbytes[8];
	int i;

	sha256_update(ctx, &pad, 1);
	pad = 0;
	while (ctx->n != 56)
		sha256_update(ctx, &pad, 1);
	for (i = 0; i < 8; i++)
		lenbytes[i] = (unsigned char)(bits >> (56 - 8 * i));
	sha256_update(ctx, lenbytes, 8);
	for (i = 0; i < 8; i++) {
		out[4 * i] = (unsigned char)(ctx->h[i] >> 24);
		out[4 * i + 1] = (unsigned char)(ctx->h[i] >> 16);
		out[4 * i + 2] = (unsigned char)(ctx->h[i] >> 8);
		out[4 * i + 3] = (unsigned char)ctx->h[i];
	}
}

void hmac_sha256(const unsigned char *key, size_t key_len,
	const unsigned char *msg, size_t msg_len, unsigned char *out)
{
	unsigned char k[64];
	unsigned char pad[64];
	unsigned char inner[32];
	struct sha256_ctx ctx;
	size_t i;

	memset(k, 0, sizeof(k));
	if (key_len > sizeof(k)) {
		sha256_init(&ctx);
		sha256_update(&ctx, key, key_len);
		sha256_final(&ctx, k);
	} else {
		memcpy(k, key, key_len);
	}
	for (i = 0; i < sizeof(pad); i++)
		pad[i] = k[i] ^ 0x36;
	sha256_init(&ctx);
	sha256_update(&ctx, pad, sizeof(pad));
	sha256_update(&ctx, msg, msg_len);
	sha256_final(&ctx, inner);
	for (i = 0; i < sizeof(pad); i++)
		pad[i] = k[i] ^ 0x5c;
	sha256_init(&ctx);
	sha256_update(&ctx, pad, sizeof(pad));
	sha256_update(&ctx, inner, sizeof(inner));
	sha256_final(&ctx, out);
	memset(k, 0, sizeof(k));
}

/** lower case hex of n bytes into out (2n + 1 bytes) */
void hex_encode(const unsigned char *in, size_t n, char *out)
{
	static const char digits[] = "0123456789abcdef";
	size_t i;

	for (i = 0; i < n; i++) {
		out[2 * i] = digits[in[i] >> 4];
		out[2 * i + 1] = digits[in[i] & 0xf];
	}
	out[2 * n] = '\0';
}

/** @return 0 if str is exactly 2n hex digits, filling out; -1 otherwise */
int hex_decode(const char *str, unsigned char *out, size_t n)
{
	size_t i;
	int hi, lo;

	if (strlen(str) != 2 * n)
		return -1;
	for (i = 0; i < n; i++) {
		hi = isxdigit((unsigned char)str[2 * i]) ?
			(isdigit((unsigned char)str[2 * i]) ? str[2 * i] - '0' :
			(tolower((unsigned char)str[2 * i]) - 'a' + 10)) : -1;
		lo = isxdigit((unsigned char)str[2 * i + 1]) ?
			(isdigit((unsigned char)str[2 * i + 1]) ? str[2 * i + 1] - '0' :
			(tolower((unsigned char)str[2 * i + 1]) - 'a' + 10)) : -1;
		if (hi < 0 || lo < 0)
			return -1;
		out[i] = (unsigned char)((hi << 4) | lo);
	}
	return 0;
}

/**
 *	@brief the answer to a challenge, as 64 hex characters (+ NUL)
 *	@param secret - the shared authentication string
 *	@param nonce - NONCE_LEN random bytes sent by the server
 */
void auth_mac_hex(const char *secret, const unsigned char *nonce,
	const char *addr, int port, const char *proto, char *out)
{
	unsigned char msg[NONCE_LEN + 128];
	unsigned char mac[32];
	int n;

	memcpy(msg, nonce, NONCE_LEN);
	n = snprintf((char *)msg + NONCE_LEN, sizeof(msg) - NONCE_LEN, "%s %d %s",
		addr, port, proto);
	if (n < 0 || (size_t)n >= sizeof(msg) - NONCE_LEN)
		n = (int)(sizeof(msg) - NONCE_LEN - 1);	/* truncated: never matches */
	hmac_sha256((const unsigned char *)secret, strlen(secret), msg,
		NONCE_LEN + n, mac);
	hex_encode(mac, sizeof(mac), out);
}

/** @return 0 and fills nonce if line is "vt1 " + 64 hex digits, else -1 */
int parse_challenge(const char *line, unsigned char *nonce)
{
	if (strncmp(line, "vt1 ", 4) != 0)
		return -1;
	return hex_decode(line + 4, nonce, NONCE_LEN);
}

/** @return 0 if len random bytes were written to buf, -1 otherwise */
int fill_random(unsigned char *buf, size_t len)
{
#ifdef _WIN32
	size_t i;
	unsigned int r;

	for (i = 0; i < len; i++) {
		if (rand_s(&r) != 0)
			return -1;
		buf[i] = (unsigned char)(r >> 8);
	}
	return 0;
#else
	size_t got = 0;
	ssize_t n;
	int fd = open("/dev/urandom", O_RDONLY);

	if (fd < 0)
		return -1;
	while (got < len) {
		n = read(fd, buf + got, len - got);
		if (n <= 0) {
			close(fd);
			return -1;
		}
		got += (size_t)n;
	}
	close(fd);
	return 0;
#endif
}

/**
 *	@brief read one line (up to the newline) without reading past it
 *	Bytes after the newline are payload and must stay in the socket, so this
 *	reads one byte at a time; it is only used for the short handshake.
 *	@param timeout_sec - total time allowed for the whole line
 *	@return line length (newline and CR removed, NUL terminated), or -1 on
 *		timeout, EOF, error or a line that does not fit
 */
int recv_line(int fd, char *buf, int size, int timeout_sec)
{
	int len = 0;
	time_t deadline = time(NULL) + timeout_sec;
	fd_set rfds;
	struct timeval tv;
	time_t left;
	char c;
	int r;

	while (len < size - 1) {
		left = deadline - time(NULL);
		if (left <= 0)
			return -1;
		FD_ZERO(&rfds);
		FD_SET(fd, &rfds);
		tv.tv_sec = left;
		tv.tv_usec = 0;
		r = select(fd + 1, &rfds, NULL, NULL, &tv);
		if (r < 0) {
#ifndef _WIN32
			if (errno == EINTR)
				continue;
#endif
			return -1;
		}
		if (r == 0)
			return -1;
		r = recv(fd, &c, 1, 0);
		if (r <= 0)
			return -1;
		if (c == '\n') {
			if (len > 0 && buf[len - 1] == '\r')
				len--;
			buf[len] = '\0';
			return len;
		}
		buf[len++] = c;
	}
	return -1;
}

#ifdef _WIN32
/**
 *	@brief process tunnels data
 *	relays data between two sockets
 */
void *process_tunnel_win(void *args)
{
	int *socks = (int *)args;
	int src = socks[0];
	int dst = socks[1];
	int bytes;
	char buf[8192];

	/*
	 * Copy src -> dst. The two threads of a tunnel must never close a socket:
	 * each used to close "the other" one, so a socket was closed twice, and
	 * Windows reuses handle numbers at once, so the second close could hit the
	 * next connection's new socket. They only shutdown(); the handler closes
	 * both sockets exactly once, after both threads have ended.
	 */
	while (running) {
		bytes = recv(src, buf, sizeof(buf), 0);
		if (bytes < 0) {
			/* a reset is how many peers say goodbye */
			if (verbose || WSAGetLastError() != WSAECONNRESET)
				sock_error("vtunnel: recv");
			break;
		} else if (bytes == 0) {
			if (verbose)
				printf("vtunnel: socket closed\n");
			/* pass the EOF on and let the other direction finish (half-close) */
			shutdown(dst, SD_SEND);
			return ((void *)0);
		}
		if (verbose)
			printf("vtunnel: bytes read: %d\n", bytes);

		if (send_all(dst, buf, bytes) != 0) {
			if (verbose || WSAGetLastError() != WSAECONNRESET)
				sock_error("vtunnel: send");
			break;
		}
		if (verbose)
			printf("vtunnel: bytes sent: %d\n", bytes);
	}

	/* error or stop: wake the other thread, which is blocked in recv() */
	shutdown(src, SD_BOTH);
	shutdown(dst, SD_BOTH);
	return ((void *)0);
}
#else
/**
 *	@brief relay data between two stream sockets until both are done
 *
 *	Each direction has its own buffer and only reads more once its buffer
 *	has been written out, so a slow reader on one side cannot stall the
 *	other direction. EOF on one side is passed on with shutdown(SHUT_WR)
 *	after the buffered data, and the opposite direction keeps flowing, so
 *	request/response protocols that half-close (HTTP/1.0, nc -N) still get
 *	their reply. Writes use MSG_DONTWAIT and handle short writes; select()
 *	errors other than EINTR end the tunnel.
 */
void process_tunnel(int inet_sock, int vsock_sock)
{
	/* direction d copies fds[d] -> fds[1 - d] */
	struct {
		char buf[8192];
		int off;	/* first unsent byte */
		int len;	/* unsent bytes in buf */
		int eof;	/* source reached EOF */
		int shut;	/* destination write side shut down */
	} dir[2];
	int fds[2];
	fd_set rfds;
	fd_set wfds;
	struct timeval tv;
	int nfds;
	int retval;
	int bytes;
	int d;

	memset(dir, 0, sizeof(dir));
	fds[0] = inet_sock;
	fds[1] = vsock_sock;
	nfds = (inet_sock > vsock_sock ? inet_sock : vsock_sock) + 1;

	while (running && !(dir[0].shut && dir[1].shut)) {
		tv.tv_sec = 10;
		tv.tv_usec = 0;

		FD_ZERO(&rfds);
		FD_ZERO(&wfds);
		for (d = 0; d < 2; d++) {
			if (dir[d].len > 0)
				FD_SET(fds[1 - d], &wfds);	/* drain first */
			else if (!dir[d].eof)
				FD_SET(fds[d], &rfds);
		}

		retval = select(nfds, &rfds, &wfds, NULL, &tv);
		if (retval < 0) {
			if (errno == EINTR)
				continue;
			/* EBADF etc. cannot fix themselves: do not spin */
			perror("vtunnel: select");
			return;
		}

		for (d = 0; d < 2; d++) {
			if (dir[d].len == 0 && !dir[d].eof &&
					FD_ISSET(fds[d], &rfds)) {
				bytes = recv(fds[d], dir[d].buf,
					sizeof(dir[d].buf), 0);
				if (bytes < 0) {
					if (errno == EINTR || errno == EAGAIN)
						continue;
					/* a reset is how many peers say goodbye */
					if (verbose || (errno != ECONNRESET &&
							errno != EPIPE))
						sock_error("vtunnel: recv");
					return;
				} else if (bytes == 0) {
					if (verbose)
						printf("vtunnel: %s closed its sending side\n",
							d == 0 ? "inet_sock" : "vsock_sock");
					dir[d].eof = 1;
				} else {
					if (verbose)
						printf("vtunnel: %s bytes read: %d\n",
							d == 0 ? "inet_sock" : "vsock_sock", bytes);
					dir[d].off = 0;
					dir[d].len = bytes;
				}
			}

			if (dir[d].len > 0 && FD_ISSET(fds[1 - d], &wfds)) {
				bytes = send(fds[1 - d], dir[d].buf + dir[d].off,
					dir[d].len, MSG_DONTWAIT);
				if (bytes < 0) {
					if (errno == EINTR || errno == EAGAIN)
						continue;
					if (verbose || (errno != ECONNRESET &&
							errno != EPIPE))
						sock_error("vtunnel: send");
					return;
				}
				dir[d].off += bytes;
				dir[d].len -= bytes;
			}

			/* source finished and everything delivered: pass EOF on */
			if (dir[d].eof && dir[d].len == 0 && !dir[d].shut) {
				shutdown(fds[1 - d], SHUT_WR);
				dir[d].shut = 1;
			}
		}
	}
	if (verbose)
		printf("vtunnel: process tunnel exiting\n");
}
#endif

/**
 *	@brief connect to the vsock server and request a tunnel
 *	@param extra - receives payload bytes that arrived in the same read as
 *		the server's "ready" (server-speaks-first protocols); the
 *		caller must forward them to the local client
 *	@param extra_len - number of bytes stored in extra
 */
int connect_vsock(int vsock_client_fd, struct sockaddr_vm server_vm,
	char *dst_address, int dst_port, char *extra, int *extra_len)
{
	char buf[1024];
	int bytes;
	int total;
	int ret;

	*extra_len = 0;

	/* connect to vsock server (remote machine) on vsock client fd */
	ret = connect(vsock_client_fd, (struct sockaddr *)&server_vm,
			sizeof(struct sockaddr));
	if (ret < 0) {
		printf("vtunnel: could not connect to vsock server\n");
		sock_error("vtunnel: connect");
		if (errno == ENODEV) {
			printf("vtunnel: vsock device not found\n");
			_exit(EXIT_FAILURE);
		}
		return -1;
	} else if (verbose) {
		printf("vtunnel: connect success to vsock server\n");
	}

	/* the server speaks first with a one-time challenge */
	unsigned char nonce[NONCE_LEN];
	char mac[AUTH_MAC_HEX + 1];
	const char *proto_str = udp ? "udp" : "tcp";

	if (recv_line(vsock_client_fd, buf, sizeof(buf), 5) < 0 ||
			parse_challenge(buf, nonce) != 0) {
		fprintf(stderr, "vtunnel: no valid challenge from the server "
			"(wrong version, or nothing is listening?)\n");
		return -1;
	}

	auth_mac_hex(auth_string, nonce, dst_address, dst_port, proto_str, mac);
	snprintf(buf, sizeof(buf), "%s %s %d %s\n", mac, dst_address, dst_port,
		proto_str);

	if (send_all(vsock_client_fd, buf, (int)strlen(buf)) != 0) {
		sock_error("vtunnel: send");
		return -1;
	}
	if (verbose)
		printf("vtunnel: answered the challenge for %s:%d %s\n",
			dst_address, dst_port, proto_str);

	memset(buf, 0, 1024);

	/* this blocks until the server replies back. The reply is "ready" or
	 * a 4/5 byte error word, but a server that speaks first can have its
	 * first payload bytes coalesced into the same read, so read until at
	 * least 5 bytes (or EOF) and keep anything after "ready" as payload. */
	total = 0;
	while (total < 5) {
		bytes = recv(vsock_client_fd, buf + total, 1024 - total, 0);
		if (bytes < 0) {
			sock_error("vtunnel: recv");
			return -1;
		} else if (bytes == 0) {
			break;
		}
		total += bytes;
	}

	if (total >= 5 && strncmp(buf, "ready", 5) == 0) {
		if (total > 5) {
			memcpy(extra, buf + 5, total - 5);
			*extra_len = total - 5;
		}
	} else if (total >= 4 && strncmp(buf, "addr", 4) == 0) {
		printf("vtunnel: remote addr failed\n");
		return -1;
	} else if (total >= 4 && strncmp(buf, "auth", 4) == 0) {
		printf("vtunnel: remote auth failed\n");
		return -1;
	} else if (total >= 4 && strncmp(buf, "fail", 4) == 0) {
		printf("vtunnel: remote destination line failed to parse\n");
		return -1;
	} else if (total >= 5 && strncmp(buf, "error", 5) == 0) {
		printf("vtunnel: remote connect failed\n");
		return -1;
	} else {
		printf("vtunnel: invalid notification size %d\n", total);
		return -1;
	}
	bytes = total;

	if (verbose)
		printf("vtunnel: read %d byte notification '%s'\n", bytes, buf);

	/* TODO: determine how long we should allow this to hang */
	return 0;
}


/*
 * UDP tunnels.
 *
 * A vsock stream has no message boundaries, so each datagram travels as a
 * 2 byte big-endian length followed by the payload. The client opens one vsock
 * connection per local source address/port (a "session") so that replies go
 * back to the right sender; the server relays one session to one connected
 * UDP socket. Sessions are closed after udp_timeout seconds without traffic.
 */
#define UDP_MAX_PAYLOAD		65535
#define UDP_FRAME_BUF		(2 + UDP_MAX_PAYLOAD)
#define UDP_MAX_SESSIONS	64

/**
 *	@brief write one frame (length prefix + payload) into out
 *	@param out - buffer of at least n + 2 bytes
 *	@return bytes written (n + 2)
 */
int udp_frame_push(unsigned char *out, const unsigned char *payload, int n)
{
	out[0] = (unsigned char)(n >> 8);
	out[1] = (unsigned char)(n & 0xff);
	memcpy(out + 2, payload, n);
	return n + 2;
}

/**
 *	@brief remove the first complete frame from a receive buffer
 *	@param buf - receive buffer; consumed bytes are moved out
 *	@param len - bytes held in buf (updated)
 *	@param out - receives the payload (at least UDP_MAX_PAYLOAD bytes)
 *	@param outlen - payload length
 *	@return 1 if a frame was returned, 0 if more data is needed
 */
int udp_frame_pop(unsigned char *buf, int *len, unsigned char *out,
	int *outlen)
{
	int n;

	if (*len < 2)
		return 0;
	n = (buf[0] << 8) | buf[1];
	if (*len < 2 + n)
		return 0;
	memcpy(out, buf + 2, n);
	*outlen = n;
	memmove(buf, buf + 2 + n, *len - 2 - n);
	*len -= 2 + n;
	return 1;
}

/** @return 1 if a datagram socket error should be ignored (no listener yet) */
static int udp_soft_error(void)
{
#ifdef _WIN32
	return WSAGetLastError() == WSAECONNRESET;
#else
	return errno == ECONNREFUSED || errno == EINTR || errno == EAGAIN;
#endif
}

/**
 *	@brief server side of a UDP tunnel: vsock frames <-> connected UDP socket
 */
void udp_server_relay(int dst_fd, int vsock_fd)
{
	unsigned char *inbuf = malloc(UDP_FRAME_BUF);
	unsigned char *payload = malloc(UDP_MAX_PAYLOAD);
	unsigned char *frame = malloc(UDP_FRAME_BUF);
	int inlen = 0;
	int plen;
	int bytes;
	int nfds;
	time_t last = time(NULL);
	fd_set rfds;
	struct timeval tv;

	if (!inbuf || !payload || !frame) {
		perror("vtunnel: malloc");
		goto out;
	}
	nfds = (dst_fd > vsock_fd ? dst_fd : vsock_fd) + 1;

	while (running) {
		tv.tv_sec = 1;
		tv.tv_usec = 0;
		FD_ZERO(&rfds);
		FD_SET(dst_fd, &rfds);
		FD_SET(vsock_fd, &rfds);
		if (select(nfds, &rfds, NULL, NULL, &tv) < 0) {
#ifndef _WIN32
			if (errno == EINTR)
				continue;
#endif
			perror("vtunnel: select");
			break;
		}
		if (time(NULL) - last >= udp_timeout) {
			if (verbose)
				printf("vtunnel: udp session idle, closing\n");
			break;
		}

		if (FD_ISSET(vsock_fd, &rfds)) {
			bytes = recv(vsock_fd, (char *)inbuf + inlen,
				UDP_FRAME_BUF - inlen, 0);
			if (bytes <= 0)
				break;
			inlen += bytes;
			last = time(NULL);
			while (udp_frame_pop(inbuf, &inlen, payload, &plen)) {
				if (send(dst_fd, (char *)payload, plen, 0) < 0 &&
						!udp_soft_error()) {
					sock_error("vtunnel: send");
					goto out;
				}
			}
		}
		if (FD_ISSET(dst_fd, &rfds)) {
			bytes = recv(dst_fd, (char *)payload, UDP_MAX_PAYLOAD, 0);
			if (bytes < 0) {
				if (udp_soft_error())
					continue;
				sock_error("vtunnel: recv");
				break;
			}
			last = time(NULL);
			plen = udp_frame_push(frame, payload, bytes);
			if (send_all(vsock_fd, (char *)frame, plen) != 0)
				break;
		}
	}
out:
	free(inbuf);
	free(payload);
	free(frame);
}


/**
 *	@brief handle ip connections that initiate tunnels
 */
void *client_handler(void *arg)
{

	/** client vsock fd that connects to vsock server */
	int vsock_client_fd;
	/** sockaddr_vm for vsock server */
	struct sockaddr_vm server_vm;
	/** connection from local ip client */
	int local_client_fd;

	/* set vsock server address */
	memset(&server_vm, 0, sizeof(server_vm));
	server_vm.svm_cid = dst_cid;
	server_vm.svm_port = vsock_port;
	server_vm.svm_family = af;

	local_client_fd  = *(int *)arg;
	free(arg);

	if (local_client_fd < 0)
	{
		printf("vtunnel: client_handler was passed invalid local_client_fd\n");
		return ((void *)0);
	}

	/* create vsock */
	vsock_client_fd = socket(af, SOCK_STREAM, 0);
	if (vsock_client_fd < 0) {
		sock_error("vtunnel: socket");
		printf("vtunnel: could not create vsock client socket\n");
		close_socket(local_client_fd);
		return ((void *)0);
	}

	char extra[1024];
	int extra_len;

	if (connect_vsock(vsock_client_fd, server_vm,
		dst_address, dst_port, extra, &extra_len) != 0) {
		close_socket(local_client_fd);
		close_socket(vsock_client_fd);
		printf("vtunnel: could not setup tunnel\n");
		return ((void *)0);
	}

	/* payload that arrived together with "ready" belongs to the client */
	if (extra_len > 0) {
		if (verbose)
			printf("vtunnel: forwarding %d early bytes\n", extra_len);
		if (send_all(local_client_fd, extra, extra_len) != 0) {
			sock_error("vtunnel: send");
			close_socket(local_client_fd);
			close_socket(vsock_client_fd);
			return ((void *)0);
		}
	}

	/* foward from ip client to vsock server */

#ifdef _WIN32
	pthread_t inet_thread;
	pthread_t vsock_thread;
	int ret;
	int inet_args[2];
	int vsock_args[2];
	inet_args[0] = local_client_fd;
	inet_args[1] = vsock_client_fd;
	ret = pthread_create(&inet_thread, NULL,
		process_tunnel_win, (void *)&inet_args);
	if (ret != 0) {
		fprintf(stderr, "vtunnel: pthread_create: %s\n", strerror(ret));
		/* close client connection */
		close_socket(vsock_client_fd);
		close_socket(local_client_fd);
		return ((void *)0);
	}
	vsock_args[0] = vsock_client_fd;
	vsock_args[1] = local_client_fd;
	ret = pthread_create(&vsock_thread, NULL,
		process_tunnel_win, (void *)&vsock_args);
	if (ret != 0) {
		fprintf(stderr, "vtunnel: pthread_create: %s\n", strerror(ret));
		/* stop the thread that is already running, then close once */
		shutdown(vsock_client_fd, SD_BOTH);
		shutdown(local_client_fd, SD_BOTH);
		pthread_join(inet_thread, NULL);
		close_socket(vsock_client_fd);
		close_socket(local_client_fd);
		return ((void *)0);
	}

	/* wait for the two relay threads to finish, then close each socket once */
	pthread_join(inet_thread, NULL);
	pthread_join(vsock_thread, NULL);
	close_socket(local_client_fd);
	close_socket(vsock_client_fd);
#else
	process_tunnel(local_client_fd, vsock_client_fd);

	close_socket(local_client_fd);
	close_socket(vsock_client_fd);

#endif

	printf("vtunnel: finished processing tunnel, thread exiting\n");

	return ((void *)0);
}


/**
 *      @brief check for valid ip address string
 *	this will also set the netip and netmask
 *      @param address_string - string from user
 *      @return success of failure
 */
int check_address(char *address_string)
{
	char *ip;
	char *cidr;
	int prefix;

	ip = strtok(address_string, "/");
	cidr = strtok(NULL, "\0");

	if ((!ip) || (!cidr)) {
		printf("vtunnel: could not parse address string\n");
		return -1;
	}
#ifndef _WIN32
	if (!inet_pton(AF_INET, ip, &netip)) {
		printf("vtunnel: invalid ip given\n");
		return -1;
	}
#else
	struct sockaddr_in winip;
	int size = sizeof(winip);
	if (WSAStringToAddress(ip, AF_INET, NULL, (struct sockaddr *)&winip, &size)) {
		printf("vtunnel: invalid ip given\n");
		sock_error("vtunnel: WSAStringToAddress");
		return -1;
	}
	netip = winip.sin_addr.s_addr;
#endif
	char *end;
	long value = strtol(cidr, &end, 10);
	if ((*cidr == '\0') || (*end != '\0') || (value < 0) || (value > 32)) {
		printf("vtunnel: invalid prefix given\n");
		return -1;
	}
	prefix = (int)value;

	/* shifting a 32 bit value by 32 is undefined, so /0 is special */
	if (prefix == 0)
		netmask = 0;
	else
		netmask = htonl(0xFFFFFFFFu << (32 - prefix));

	return 0;
}

/**
 *      @brief check whether requested destination is in acceptable range
 *      @param address - string from client
 *      @return good or bad
 */
int compare_address(char *address)
{
	unsigned int ip;
#ifndef _WIN32
	if (!inet_pton(AF_INET, address, &ip)) {
		printf("vtunnel: invalid address passed\n");
		return -1;
	}
#else
	struct sockaddr_in winip;
	int size = sizeof(winip);
	if (WSAStringToAddress(address, AF_INET, NULL, (struct sockaddr *)&winip, &size)) {
		printf("vtunnel: invalid address passed\n");
		sock_error("vtunnel: WSAStringToAddress");
		return -1;
	}
	ip = winip.sin_addr.s_addr;
#endif
	if ((netip & netmask) == (ip & netmask))
		return 0;
	else
		return -1;
}

/** pending connections a listening socket may queue (a backlog of 10 refused bursts of 30) */
#define LISTEN_BACKLOG	128

/** address family of AF_VSOCK on Linux and in the Windows virtio-vsock driver (viosock) */
#define AF_VSOCK_NUMBER	40

/**
 *	@brief choose the address family for vsock on Windows
 *	VMware's VMCI is tried first, so VMware hosts and guests behave as before.
 *	Without VMCI (KVM, Proxmox), Windows' own AF_VSOCK from the virtio-win
 *	"viosock" driver is used if a socket of that family can be created.
 *	@param vmci_af - what VMCISock_GetAFValue() returned (-1 if there is no VMCI)
 *	@param af_vsock_ok - non-zero if socket(AF_VSOCK_NUMBER, ...) succeeded
 *	@return the family to use, or -1 if there is no vsock transport at all
 */
int pick_vsock_af(int vmci_af, int af_vsock_ok)
{
	if (vmci_af != -1)
		return vmci_af;
	return af_vsock_ok ? AF_VSOCK_NUMBER : -1;
}

/**
 *	@brief compare two fixed-size buffers without an early exit
 *	@return 1 if equal, 0 otherwise
 */
int ct_equal(const char *a, const char *b, size_t len)
{
	unsigned char diff = 0;
	size_t i;

	for (i = 0; i < len; i++)
		diff |= (unsigned char)a[i] ^ (unsigned char)b[i];
	return diff == 0;
}

/**
 *	@brief parse "cid[,cid...]" into allow_cids
 *	@return 0 on success, -1 on a bad or too long list
 */
int parse_cid_list(char *list)
{
	char *save = NULL;
	char *tok;
	char *end;
	unsigned long value;

	n_allow_cids = 0;
	for (tok = strtok_r(list, ",", &save); tok;
			tok = strtok_r(NULL, ",", &save)) {
		if (n_allow_cids >= (int)(sizeof(allow_cids) / sizeof(allow_cids[0])))
			return -1;
		value = strtoul(tok, &end, 10);
		if (*tok == '\0' || *end != '\0' || value > 0xFFFFFFFEul)
			return -1;
		allow_cids[n_allow_cids++] = (unsigned int)value;
	}
	return n_allow_cids > 0 ? 0 : -1;
}

/**
 *	@brief is this st_mode acceptable for a file holding the secret?
 *	It must be a regular file that group and others cannot access.
 */
int auth_file_mode_ok(unsigned int mode)
{
	return S_ISREG(mode) && (mode & 077) == 0;
}

/** @return 1 if a request from this CID may be served */
int cid_allowed(unsigned int cid)
{
	int i;

	if (n_allow_cids == 0)
		return 1;
	for (i = 0; i < n_allow_cids; i++)
		if (allow_cids[i] == cid)
			return 1;
	return 0;
}

/**
 *	@brief parse a tunnel request "<auth> <ip> <port> <tcp|udp>"
 *	Every field is length-checked against its destination buffer; the
 *	request must be NUL-terminated and contain exactly four fields.
 *	@param req - request text (modified: tokenised in place)
 *	@return 0 if valid, -1 otherwise (outputs are then unspecified)
 */
int parse_request(char *req, char *auth, size_t auth_size,
	char *addr, size_t addr_size, int *port, char *proto,
	size_t proto_size)
{
	char *save = NULL;
	char *tok;
	char *end;
	long value;

	/* auth */
	tok = strtok_r(req, " \t\r\n", &save);
	if (tok == NULL || strlen(tok) >= auth_size)
		return -1;
	strcpy(auth, tok);

	/* destination address */
	tok = strtok_r(NULL, " \t\r\n", &save);
	if (tok == NULL || strlen(tok) >= addr_size)
		return -1;
	strcpy(addr, tok);

	/* destination port */
	tok = strtok_r(NULL, " \t\r\n", &save);
	if (tok == NULL)
		return -1;
	value = strtol(tok, &end, 10);
	if (*end != '\0' || value < 1 || value > 65535)
		return -1;
	*port = (int)value;

	/* protocol */
	tok = strtok_r(NULL, " \t\r\n", &save);
	if (tok == NULL || strlen(tok) >= proto_size)
		return -1;
	if (strcmp(tok, "tcp") != 0 && strcmp(tok, "udp") != 0)
		return -1;
	strcpy(proto, tok);

	/* nothing may follow */
	if (strtok_r(NULL, " \t\r\n", &save) != NULL)
		return -1;

	return 0;
}

/**
 *	@brief handles vsock connections that request tunnels
 */
void *server_handler(void *arg)
{
	char buf[1024];
	int bytes;
	char dst_address[INET_ADDRSTRLEN];
	int dst_port;
	struct sockaddr_in dst_server;
	int dst_server_fd;
	int ret;
	int vsock_client_fd;
	char proto[4];
	char auth[AUTH_MAC_HEX + 1];

	vsock_client_fd = *(int *)arg;
	free(arg);
	memset(buf, 0, 1024);
	memset(&dst_server, 0, sizeof(struct sockaddr_in));
	dst_server_fd = -1;

	if (vsock_client_fd < 0)
	{
		printf("vtunnel: socket passed invalid");
		_exit(EXIT_FAILURE);
	}

	/* challenge: a fresh random nonce for this connection only */
	unsigned char nonce[NONCE_LEN];
	char challenge[16 + 2 * NONCE_LEN];
	char expected[AUTH_MAC_HEX + 1];
	char hex[2 * NONCE_LEN + 1];

	if (fill_random(nonce, sizeof(nonce)) != 0) {
		fprintf(stderr, "vtunnel: could not get random bytes\n");
		close_socket(vsock_client_fd);
		return ((void *)0);
	}
	hex_encode(nonce, sizeof(nonce), hex);
	snprintf(challenge, sizeof(challenge), "vt1 %s\n", hex);
	if (send_all(vsock_client_fd, challenge, (int)strlen(challenge)) != 0) {
		close_socket(vsock_client_fd);
		return ((void *)0);
	}

	/* read the request line: 5 seconds in total, so a silent peer cannot
	 * hold this thread */
	bytes = recv_line(vsock_client_fd, buf, sizeof(buf), 5);
	if (bytes < 0) {
		if (verbose)
			printf("vtunnel: no valid request line from peer\n");
		close_socket(vsock_client_fd);
		return ((void *)0);
	} else if (verbose) {
		printf("vtunnel: read a %d byte request line\n", bytes);
	}

	memset(proto, 0, 4);
	memset(auth, 0, sizeof(auth));

	ret = parse_request(buf, auth, sizeof(auth), dst_address,
		sizeof(dst_address), &dst_port, proto, sizeof(proto));
	if (ret != 0) {
		printf("vtunnel: did not receive valid destination\n");

		memset(buf, 0, 1024);
		snprintf(buf, 1024, "fail");
		bytes = send(vsock_client_fd, buf, strnlen(buf, 1024), 0);

		if (bytes != 4) {
			printf("vtunnel: could not send notification\n");
		} else if (verbose) {
			printf("vtunnel: sent %d bytes notification\n", bytes);
		}
		close_socket(vsock_client_fd);
		return ((void *)0);
	}

	/* authenticate before revealing anything about the destination policy */
	auth_mac_hex(auth_string, nonce, dst_address, dst_port, proto, expected);
	if (!ct_equal(expected, auth, sizeof(expected))) {
		/* never log what the peer sent: it may be a real secret */
		printf("vtunnel: invalid authentication from peer\n");

		memset(buf, 0, 1024);
		snprintf(buf, 1024, "auth");
		bytes = send(vsock_client_fd, buf, strnlen(buf, 1024), 0);

		if (bytes != 4) {
			printf("vtunnel: could not send notification\n");
			close_socket(vsock_client_fd);
			return ((void *)0);
		} else if (verbose) {
			printf("vtunnel: sent %d bytes notification\n", bytes);
		}
		close_socket(vsock_client_fd);
		return ((void *)0);
	}


	/* destination must be inside the allowed range (default 127.0.0.1/32) */
	if (compare_address(dst_address) != 0) {
		printf("vtunnel: destination address invalid or not allowed %s\n",
			dst_address);

		memset(buf, 0, 1024);
		snprintf(buf, 1024, "addr");
		bytes = send(vsock_client_fd, buf, strnlen(buf, 1024), 0);

		if (bytes != 4) {
			printf("vtunnel: could not send notification\n");
			close_socket(vsock_client_fd);
			return ((void *)0);
		} else if (verbose) {
			printf("vtunnel: sent %d bytes notification\n", bytes);
		}
		close_socket(vsock_client_fd);
		return ((void *)0);
	}

	/* per request, not the global: concurrent requests must not share it */
	int is_udp = (strcmp(proto, "udp") == 0);

	printf("vtunnel: setting up tunnel to %s:%d %s\n",
		dst_address, dst_port, proto);

	dst_server.sin_family = AF_INET;
	dst_server.sin_addr.s_addr = inet_addr(dst_address);
	dst_server.sin_port = htons(dst_port);

	/* setup ip socket */
	if (is_udp)
		dst_server_fd = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
	else
		dst_server_fd = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);

	if (dst_server_fd < 0) {
		sock_error("vtunnel: socket");
		printf("vtunnel: could not create ip client socket\n");
		close_socket(vsock_client_fd);
		return ((void *)0);
	}

	/* connect to destination */
	ret = connect(dst_server_fd, (struct sockaddr *)&dst_server,
		sizeof(dst_server));
	if (ret < 0) {
		sock_error("vtunnel: connect");
		close_socket(dst_server_fd);

		// inform client of failure
		memset(buf, 0, 1024);
		snprintf(buf, 1024, "error");
		bytes = send(vsock_client_fd, buf, strnlen(buf, 1024), 0);
		if (bytes != 5) {
			printf("vtunnel: could not send error\n");
		} else if (verbose) {
			printf("vtunnel: sent %d bytes notification\n", bytes);
		}

		close_socket(vsock_client_fd);
		return ((void *)0);
	}
	if (verbose) {
		printf("vtunnel: connection to tunnel destination succeeded\n");
	}

	memset(buf, 0, 1024);
	snprintf(buf, 1024, "ready");

	bytes = send(vsock_client_fd, buf, strnlen(buf, 1024), 0);

	if (bytes != 5) {
		printf("vtunnel: could not send confirmation\n");
		close_socket(vsock_client_fd);
		close_socket(dst_server_fd);
		return ((void *)0);
	} else if (verbose) {
		printf("vtunnel: sent %d bytes notification\n", bytes);
	}

	if (verbose) {
		printf("vtunnel: connection success notification succeeded\n");
	}

	/* UDP keeps datagram boundaries with length-prefixed frames */
	if (is_udp) {
		udp_server_relay(dst_server_fd, vsock_client_fd);
		close_socket(dst_server_fd);
		close_socket(vsock_client_fd);
		printf("vtunnel: finished processing tunnel, thread exiting\n");
		return ((void *)0);
	}

	/* forward data from vsock server to destination ip socket */
#ifdef _WIN32
	pthread_t inet_thread;
	pthread_t vsock_thread;
	int inet_args[2];
	int vsock_args[2];
	inet_args[0] = dst_server_fd;
	inet_args[1] = vsock_client_fd;
	ret = pthread_create(&inet_thread, NULL,
		process_tunnel_win, (void *)&inet_args);
	if (ret != 0) {
		fprintf(stderr, "vtunnel: pthread_create: %s\n", strerror(ret));
		close_socket(vsock_client_fd);
		close_socket(dst_server_fd);
		return ((void *)0);
	}
	vsock_args[0] = vsock_client_fd;
	vsock_args[1] = dst_server_fd;
	ret = pthread_create(&vsock_thread, NULL,
		process_tunnel_win, (void *)&vsock_args);
	if (ret != 0) {
		fprintf(stderr, "vtunnel: pthread_create: %s\n", strerror(ret));
		/* stop the thread that is already running, then close once */
		shutdown(vsock_client_fd, SD_BOTH);
		shutdown(dst_server_fd, SD_BOTH);
		pthread_join(inet_thread, NULL);
		close_socket(vsock_client_fd);
		close_socket(dst_server_fd);
		return ((void *)0);
	}

	pthread_join(inet_thread, NULL);
	pthread_join(vsock_thread, NULL);
	close_socket(dst_server_fd);
	close_socket(vsock_client_fd);
#else
	process_tunnel(dst_server_fd, vsock_client_fd);

	close_socket(dst_server_fd);
	close_socket(vsock_client_fd);
#endif

	printf("vtunnel: finished processing tunnel, thread exiting\n");

	return ((void *)0);
}

/**
 *	@brief act as a server
 *	the program will listen for a vsock connection that will provide
 *	the destination ip/port for the tunnel's remote endpoint. this will
 *	be used on the guest to process tunnel requests from the host, or on
 *	the host to process tunnel requests from the guests. as such, it must
 *	be able to process multiple requests at once.
 */
void *run_as_server(void *arg)
{
	/** for error checking */
	int ret;
	/** sockaddr_vm for vmci server started here */
	struct sockaddr_vm server_vm;
	/** fd of this vsock server */
	int vsock_server_fd;
	/** needed for accept */
	socklen_t client_len;

	/* setup vsock server */
	vsock_server_fd = socket(af, SOCK_STREAM, 0);
	if (vsock_server_fd < 0) {
		sock_error("vtunnel: socket");
		printf("vtunnel: could not create vsock server socket\n");
		_exit(EXIT_FAILURE);
	}

	/* set our vsock server address */
	memset(&server_vm, 0, sizeof(server_vm));
	server_vm.svm_cid = VMADDR_CID_ANY;
	server_vm.svm_port = vsock_port;
	server_vm.svm_family = af;

	/* bind our vsock server */
	ret = bind(vsock_server_fd, (struct sockaddr *)&server_vm,
		sizeof(struct sockaddr));
	if (ret < 0) {
		sock_error("vtunnel: bind");
		close_socket(vsock_server_fd);
		_exit(EXIT_FAILURE);
	}

	/* a burst of connections must not be refused while the accept loop spawns threads */
	ret = listen(vsock_server_fd, LISTEN_BACKLOG);
	if (ret < 0) {
		sock_error("vtunnel: listen");
		close_socket(vsock_server_fd);
		_exit(EXIT_FAILURE);
	}

	printf("vtunnel: listening on vsock %u:%d\n",
		my_cid, vsock_port);
	fflush(stdout);

	/* daemonize server */
#ifndef _WIN32
	if (daemonize) {
		pid_t child = fork();
		if (child < 0) {
			perror("vtunnel: fork");
			_exit(EXIT_FAILURE);
		} else if (child > 0) {
			_exit(EXIT_SUCCESS);
		}
		/* now executing in child */
		if (chdir("/") < 0)
			perror("vtunnel: chdir");
		close(0);
		close(1);
		close(2);
		open("/dev/null", O_WRONLY, NULL);
		open("/dev/null", O_WRONLY, NULL);
		open("/dev/null", O_WRONLY, NULL);
	}
#endif

	/* accept loop */
	while (running) {
#ifdef _WIN32
		/*
		 * Block in accept() instead of select()ing first. With the virtio-win
		 * VirtIO Socket driver (100.103.104.30200), select() reports a
		 * listening socket readable once per arriving connection, not while
		 * connections are queued: after two connections arrive together the
		 * loop stays one connection behind for good, accepting each client
		 * only after the next one has arrived and the earlier one has given
		 * up. A non-blocking listener that drains the queue does not help
		 * either, because accepted sockets then stay non-blocking even after
		 * FIONBIO is cleared. A blocking accept() works with both VMCI and
		 * viosock; the service stop handler ends this thread, so the loop
		 * does not need a timeout to notice that.
		 */
#else
		fd_set rfds;
		struct timeval tv;
		int nfds;

		nfds = vsock_server_fd + 1;
		tv.tv_sec = 10;
		tv.tv_usec = 0;

		FD_ZERO(&rfds);
		FD_SET(vsock_server_fd, &rfds);
		ret = select(nfds, &rfds, NULL, NULL, &tv);

		if (ret < 0) {
			perror("vtunnel: select");
			continue;
		} else if (ret > 0) {
			if (!FD_ISSET(vsock_server_fd, &rfds)) {
				continue;
			} else if (verbose) {
				printf("vtunnel: connection attempt\n");
			}
		} else {
			continue;
		}
#endif

		int vsock_client_fd;
		/** sockaddr_vm for vmci client connecting to here */
		struct sockaddr_vm client_vm;

		client_len = sizeof(client_vm);

		/* clear/reset client address information */
		memset(&client_vm, 0, sizeof(client_vm));
		vsock_client_fd = -1;

		/* accept vsock connection */
		vsock_client_fd = accept(vsock_server_fd,
			(struct sockaddr *)&client_vm, &client_len);

		if (vsock_client_fd < 0) {
			printf("vtunnel: vsock accept failed\n");
			sock_error("vtunnel: accept");
			continue;
		} else if (verbose) {
			printf("vtunnel: vsock connection accepted\n");
		}

		if (!cid_allowed(client_vm.svm_cid)) {
			printf("vtunnel: rejecting connection from cid %u (not in --allow-cid)\n",
				client_vm.svm_cid);
			close_socket(vsock_client_fd);
			continue;
		}

		/* pass client socket off to handler */
		/* each handler gets its own copy of the fd: the loop variable is
		 * overwritten by the next accept() before the thread may run */
		int *fdp = malloc(sizeof(int));
		if (fdp == NULL) {
			perror("vtunnel: malloc");
			close_socket(vsock_client_fd);
			continue;
		}
		*fdp = vsock_client_fd;
		pthread_t tunnel_thread;
		pthread_attr_t tattr;
		pthread_attr_init(&tattr);
		pthread_attr_setdetachstate(&tattr, PTHREAD_CREATE_DETACHED);
		ret = pthread_create(&tunnel_thread, &tattr,
			server_handler, fdp);
		pthread_attr_destroy(&tattr);
 		if (ret != 0) {
 			fprintf(stderr, "vtunnel: pthread_create: %s\n", strerror(ret));
			/* close client connection */
			free(fdp);
			close_socket(vsock_client_fd);
 		}
	}
	if (verbose)
		printf("vtunnel: vsock accept loop closed\n");

	close_socket(vsock_server_fd);

	return ((void *)0);
}

/** one local UDP sender and its vsock connection to the server */
struct udp_session {
	struct sockaddr_in src;
	int fd;
	time_t last;
	int len;
	unsigned char buf[UDP_FRAME_BUF];
};

static void udp_session_close(struct udp_session **table, int i)
{
	if (verbose)
		printf("vtunnel: closing udp session %s:%d\n",
			inet_ntoa(table[i]->src.sin_addr),
			ntohs(table[i]->src.sin_port));
	close_socket(table[i]->fd);
	free(table[i]);
	table[i] = NULL;
}

/**
 *	@brief open the vsock connection for a new local UDP sender
 *	@return the new session or NULL
 */
static struct udp_session *udp_session_open(const struct sockaddr_in *src)
{
	struct sockaddr_vm server_vm;
	struct udp_session *sess;
	char extra[1024];
	int extra_len;
	int fd;

	memset(&server_vm, 0, sizeof(server_vm));
	server_vm.svm_cid = dst_cid;
	server_vm.svm_port = vsock_port;
	server_vm.svm_family = af;

	fd = socket(af, SOCK_STREAM, 0);
	if (fd < 0) {
		sock_error("vtunnel: socket");
		return NULL;
	}
#ifndef _WIN32
	/* the handshake must not stall the whole UDP loop */
	struct timeval to = { 5, 0 };
	setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &to, sizeof(to));
	setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &to, sizeof(to));
#endif
	if (connect_vsock(fd, server_vm, dst_address, dst_port, extra,
			&extra_len) != 0) {
		close_socket(fd);
		return NULL;
	}
#ifndef _WIN32
	to.tv_sec = 0;
	setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &to, sizeof(to));
	setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &to, sizeof(to));
#endif
	sess = calloc(1, sizeof(*sess));
	if (!sess) {
		perror("vtunnel: calloc");
		close_socket(fd);
		return NULL;
	}
	sess->src = *src;
	sess->fd = fd;
	sess->last = time(NULL);
	/* bytes that came with "ready" are the start of the frame stream */
	if (extra_len > 0) {
		memcpy(sess->buf, extra, extra_len);
		sess->len = extra_len;
	}
	if (verbose)
		printf("vtunnel: new udp session %s:%d\n",
			inet_ntoa(src->sin_addr), ntohs(src->sin_port));
	return sess;
}

/**
 *	@brief client side of UDP tunnels: local datagrams <-> one vsock
 *	connection per local sender
 */
static void run_udp_client(int local_fd)
{
	struct udp_session *table[UDP_MAX_SESSIONS];
	unsigned char *payload = malloc(UDP_MAX_PAYLOAD);
	unsigned char *frame = malloc(UDP_FRAME_BUF);
	struct sockaddr_in src;
	socklen_t srclen;
	fd_set rfds;
	struct timeval tv;
	int nfds;
	int bytes;
	int plen;
	int i;
	time_t now;

	memset(table, 0, sizeof(table));
	if (!payload || !frame) {
		perror("vtunnel: malloc");
		goto out;
	}

	while (running) {
		nfds = local_fd;
		FD_ZERO(&rfds);
		FD_SET(local_fd, &rfds);
		for (i = 0; i < UDP_MAX_SESSIONS; i++) {
			if (!table[i])
				continue;
			FD_SET(table[i]->fd, &rfds);
			if (table[i]->fd > nfds)
				nfds = table[i]->fd;
		}
		tv.tv_sec = 1;
		tv.tv_usec = 0;
		if (select(nfds + 1, &rfds, NULL, NULL, &tv) < 0) {
#ifndef _WIN32
			if (errno == EINTR)
				continue;
#endif
			perror("vtunnel: select");
			break;
		}
		now = time(NULL);

		/* datagram from a local sender */
		if (FD_ISSET(local_fd, &rfds)) {
			srclen = sizeof(src);
			bytes = recvfrom(local_fd, (char *)payload,
				UDP_MAX_PAYLOAD, 0, (struct sockaddr *)&src,
				&srclen);
			if (bytes >= 0) {
				int idx = -1;
				int oldest = 0;

				for (i = 0; i < UDP_MAX_SESSIONS; i++) {
					if (!table[i])
						continue;
					if (table[i]->src.sin_addr.s_addr ==
						src.sin_addr.s_addr &&
						table[i]->src.sin_port ==
						src.sin_port) {
						idx = i;
						break;
					}
				}
				if (idx < 0) {
					/* free slot, else evict the least recently used */
					for (i = 0; i < UDP_MAX_SESSIONS; i++) {
						if (!table[i]) {
							idx = i;
							break;
						}
						if (table[i]->last < table[oldest]->last)
							oldest = i;
					}
					if (idx < 0) {
						udp_session_close(table, oldest);
						idx = oldest;
					}
					table[idx] = udp_session_open(&src);
				}
				if (table[idx]) {
					plen = udp_frame_push(frame, payload, bytes);
					table[idx]->last = now;
					if (send_all(table[idx]->fd, (char *)frame, plen) != 0)
						udp_session_close(table, idx);
				}
			}
		}

		/* frames coming back from the server */
		for (i = 0; i < UDP_MAX_SESSIONS; i++) {
			if (!table[i] || !FD_ISSET(table[i]->fd, &rfds))
				continue;
			bytes = recv(table[i]->fd, (char *)table[i]->buf + table[i]->len,
				UDP_FRAME_BUF - table[i]->len, 0);
			if (bytes <= 0) {
				udp_session_close(table, i);
				continue;
			}
			table[i]->len += bytes;
			table[i]->last = now;
			while (udp_frame_pop(table[i]->buf, &table[i]->len,
					payload, &plen))
				sendto(local_fd, (char *)payload, plen, 0,
					(struct sockaddr *)&table[i]->src,
					sizeof(table[i]->src));
		}

		/* expire idle sessions */
		for (i = 0; i < UDP_MAX_SESSIONS; i++)
			if (table[i] && now - table[i]->last >= udp_timeout)
				udp_session_close(table, i);
	}
out:
	for (i = 0; i < UDP_MAX_SESSIONS; i++)
		if (table[i])
			udp_session_close(table, i);
	free(payload);
	free(frame);
}

/*
 *	this function is the thread ran by the windows service control manager
 *	and also as a normal function if not running as a windows server.
 *	it also runs as a normal function when using linux, both in forground
 *	and daemonized.
 */
void *run_as_client(void *arg) {
	int ret;
	int bound_local_port;

	/** local ip server */
	struct sockaddr_in local_server;
	/** local ip socket */
	int local_server_fd;
	/* soocket options */
	int sock_opts;

	sock_opts = 1;
	ret = 0;
	bound_local_port = -1;

	/* set local ip socket information */
	memset(&local_server, 0, sizeof(struct sockaddr_in));
	local_server.sin_addr.s_addr = inet_addr(local_address);
	local_server.sin_port = htons(local_port);
	local_server.sin_family = AF_INET;

	/* create local ip socket */
	if (udp)
		local_server_fd = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
	else
		local_server_fd = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);

	if (local_server_fd < 0) {
		sock_error("vtunnel: socket");
		printf("vtunnel: could not create ip server socket\n");
		_exit(EXIT_FAILURE);
	}

	ret = setsockopt(local_server_fd, SOL_SOCKET, SO_REUSEADDR,
		(const char *)&sock_opts, sizeof(int));
	if (ret < 0) {
		sock_error("vtunnel: setsockopt");
		_exit(EXIT_FAILURE);
	}

	/* bind local ip socket */
	/* TODO: consider a commandline arg to set the max or not doing this */
	while (bound_local_port < 0){
		if (local_port < 0 || local_port > 65535) {
			printf("vtunnel: invalid local port\n");
			_exit(EXIT_FAILURE);
		}
		ret = bind(local_server_fd, (struct sockaddr *)&local_server,
			sizeof(struct sockaddr));
		if (ret < 0) {
			if (strict_port) {
				sock_error("vtunnel: bind");
				fprintf(stderr, "vtunnel: could not bind %s:%d (--strict-port)\n",
					local_address, local_port);
				_exit(EXIT_FAILURE);
			}
			if (verbose)
				printf("vtunnel: failed to bind %d\n",
					local_port);
			local_port++;
			local_server.sin_port = htons(local_port);
		} else {
			bound_local_port = local_port;
		}
	}

	printf("vtunnel: pid %d listening on %s %s:%d\n",
		getpid(), udp ? "udp" : "tcp", local_address, bound_local_port);

	fflush(stdout);

	/* daemonize client */
#ifndef _WIN32
	if (daemonize) {
		if (verbose) {
			printf("vtunnel: does not daemonize when verbose\n"),
			daemonize = 0;
		}

		pid_t child = fork();
		if (child < 0) {
			perror("vtunnel: fork");
			_exit(EXIT_FAILURE);
		} else if (child > 0) {
			_exit(EXIT_SUCCESS);
		}
		/* now executing in child */
		if (chdir("/") < 0)
			perror("vtunnel: chdir");
		close(0);
		close(1);
		close(2);
		open("/dev/null", O_WRONLY, NULL);
		open("/dev/null", O_WRONLY, NULL);
		open("/dev/null", O_WRONLY, NULL);
	}
#endif

	/* listen */
	if (!udp) {
		/* begin to listen on local ip socket */
		ret = listen(local_server_fd, LISTEN_BACKLOG);
		if (ret < 0) {
			sock_error("vtunnel: listen");
			_exit(EXIT_FAILURE);
		}

		/* loop for accept */
		while (running) {
			fd_set rfds;
			struct timeval tv;
			int nfds;

			nfds = local_server_fd + 1;
			tv.tv_sec = 10;
			tv.tv_usec = 0;

			FD_ZERO(&rfds);
			FD_SET(local_server_fd, &rfds);

			ret = select(nfds, &rfds, NULL, NULL, &tv);

			if (ret < 0) {
				perror("vtunnel: select");
				continue;
			} else if (ret > 0) {
				if (!FD_ISSET(local_server_fd, &rfds)) {
					continue;
				} else if (verbose) {
					printf("vtunnel: connection attempt\n");
				}
			} else {
				continue;
			}

			/** connection from local ip client */
			int local_client_fd;
			/** local ip client address */
			struct sockaddr_in local_client;
			/** length of local ip client address information */
			socklen_t local_client_len;

			local_client_len = sizeof(local_client);

			/* clear/reset local ip client address information */
			memset(&local_client, 0, sizeof(struct sockaddr_in));
			local_client_fd = -1;

			/* accept client connection on local ip socket */
			local_client_fd = accept(local_server_fd,
				(struct sockaddr *)&local_client,
				&local_client_len);
			if (local_client_fd < 0) {
				sock_error("vtunnel: accept");
				printf("vtunnel: error accepting client connection\n");
				continue;
			}

			printf("vtunnel: received connection on %s:%d tcp\n",
				local_address, local_port);

			/* own copy of the fd for the handler (see run_as_server) */
			int *fdp = malloc(sizeof(int));
			if (fdp == NULL) {
				perror("vtunnel: malloc");
				close_socket(local_client_fd);
				continue;
			}
			*fdp = local_client_fd;
			pthread_t tunnel_thread;
			pthread_attr_t tattr;
			pthread_attr_init(&tattr);
			pthread_attr_setdetachstate(&tattr,
				PTHREAD_CREATE_DETACHED);
			ret = pthread_create(&tunnel_thread, &tattr,
				client_handler, fdp);
			pthread_attr_destroy(&tattr);
			if (ret != 0) {
				fprintf(stderr, "vtunnel: pthread_create: %s\n", strerror(ret));
				/* close client connection */
				free(fdp);
				close_socket(local_client_fd);
			}
		}
	} else {
		run_udp_client(local_server_fd);
	}
	if (verbose)
		printf("vtunnel: accept loop closed\n");

	close_socket(vsock_dev_fd);

	return ((void *)0);
}

#ifndef _WIN32
/**
 *      @brief Signal handler which causes program to exit
 *      @return void - calls exit()
 */
void kill_handler(void)
{
	if (verbose)
		printf("vtunnel: ctrl-c received...\n");

	running = 0;
}
#else
/**
 *	receives and handles requests from the windows service control manager
 */
VOID WINAPI ServiceCtrlHandler(DWORD CtrlCode)
{
	switch (CtrlCode) {
	case SERVICE_CONTROL_STOP :
		if (g_ServiceStatus.dwCurrentState != SERVICE_RUNNING)
			break;

		/* Perform tasks necessary to stop the service here  */
		running = 0;

		DWORD dwExitCode = NO_ERROR;
		TerminateThread(hThread, dwExitCode);

		g_ServiceStatus.dwControlsAccepted = 0;
		g_ServiceStatus.dwCurrentState = SERVICE_STOP_PENDING;
		g_ServiceStatus.dwWin32ExitCode = NO_ERROR;
		g_ServiceStatus.dwCheckPoint = 4;

		if (SetServiceStatus(g_StatusHandle, &g_ServiceStatus) == FALSE) {
			OutputDebugString(
				"vtunnel: ServiceCtrlHandler: SetServiceStatus returned error");
		}

		SetEvent(g_ServiceStopEvent);
		break;
	default:
		break;
	}
}

/**
 *	main windows service function
 *	calls run_as_client or run_as_server
 */
VOID WINAPI ServiceMain(DWORD argc, LPTSTR *argv)
{
	DWORD Status = E_FAIL;
	g_StatusHandle = RegisterServiceCtrlHandler(SERVICE_NAME,
		ServiceCtrlHandler);
	DWORD lpExitCode;

	if (g_StatusHandle == NULL)  {
		goto EXIT;
	}

	ZeroMemory(&g_ServiceStatus, sizeof(g_ServiceStatus));
	g_ServiceStatus.dwServiceType = SERVICE_WIN32_OWN_PROCESS;
	g_ServiceStatus.dwControlsAccepted = 0;
	g_ServiceStatus.dwCurrentState = SERVICE_START_PENDING;
	g_ServiceStatus.dwWin32ExitCode = NO_ERROR;
	g_ServiceStatus.dwServiceSpecificExitCode = 0;
	g_ServiceStatus.dwCheckPoint = 0;

	if (SetServiceStatus(g_StatusHandle, &g_ServiceStatus) == FALSE) {
		OutputDebugString(
			"vtunnel: ServiceMain: SetServiceStatus returned error");
	}

	g_ServiceStopEvent = CreateEvent(NULL, TRUE, FALSE, NULL);

	if (g_ServiceStopEvent == NULL) {
		g_ServiceStatus.dwControlsAccepted = 0;
		g_ServiceStatus.dwCurrentState = SERVICE_STOPPED;
		g_ServiceStatus.dwWin32ExitCode = GetLastError();
		g_ServiceStatus.dwCheckPoint = 1;

		if (SetServiceStatus(g_StatusHandle, &g_ServiceStatus) == FALSE) {
			OutputDebugString(
				"vtunnel: ServiceMain: SetServiceStatus returned error");
		}
		goto EXIT;
	}

	/* start thread before listing service as started */
	if (server)
		hThread = CreateThread(NULL, 0, (LPVOID) run_as_server, NULL, 0, NULL);
	else
		hThread = CreateThread(NULL, 0, (LPVOID) run_as_client, NULL, 0, NULL);

	/* if thread started, service is running, wait for termination */
	if (hThread) {
		g_ServiceStatus.dwControlsAccepted = SERVICE_ACCEPT_STOP;
		g_ServiceStatus.dwCurrentState = SERVICE_RUNNING;
		g_ServiceStatus.dwWin32ExitCode = NO_ERROR;
		g_ServiceStatus.dwCheckPoint = 0;

		if (SetServiceStatus(g_StatusHandle, &g_ServiceStatus) == FALSE) {
			OutputDebugString(
				"vtunnel: ServiceMain: SetServiceStatus returned error");
		}

		/* worker thread exits signaling that the service needs to stop */
		WaitForSingleObject(hThread, INFINITE);

		/* get exit code from main thread */
		GetExitCodeThread(hThread, &lpExitCode);
	} else {
		lpExitCode = 1;
	}

	/* Perform any cleanup tasks */

	CloseHandle(g_ServiceStopEvent);

	/* Tell the service controller we are stopped */
    	g_ServiceStatus.dwControlsAccepted = 0;
	g_ServiceStatus.dwCurrentState = SERVICE_STOPPED;
	g_ServiceStatus.dwWin32ExitCode = lpExitCode;
	g_ServiceStatus.dwCheckPoint = 3;

	if (SetServiceStatus(g_StatusHandle, &g_ServiceStatus) == FALSE) {
		OutputDebugString(
			"vtunnel: ServiceMain: SetServiceStatus returned error");
	}

EXIT:
	return;
}
#endif



/**
 *      @brief main function
 */
int main(int argc, char *argv[])
{
	int opt;
	int long_index;
	int host;
	int guest;
	char proto[4];
	int auth;
	int opt_t;
	int opt_n;
	int opt_c;
	int opt_l;
	int opt_p;
	int opt_r;
	int opt_d;
	int opt_A;
	int opt_C;
	int vsock_fallback;
	char auth_file[256];

#ifdef _WIN32
	SERVICE_TABLE_ENTRY ServiceTable[] =  {
		{SERVICE_NAME, (LPSERVICE_MAIN_FUNCTION) ServiceMain},
		{NULL, NULL}
	};
#else
	struct utsname uts_buf;
#endif

	static struct option long_options[] = {
		{"help",	no_argument, 0, 'h'},
		{"version",	no_argument, 0, 'V'},
		{"verbose",	no_argument, 0, 'v'},
		{"server",	no_argument, 0, 's'},
		{"tcp",		no_argument, 0, 't'},
		{"udp",		no_argument, 0, 'u'},
		{"background",	no_argument, 0, 'b'},
		{"local-ip",	required_argument, 0, 'l'},
		{"local-port",	required_argument, 0, 'p'},
		{"name",	required_argument, 0, 'n'},
		{"cid",		required_argument, 0, 'c'},
		{"dst-ip",	required_argument, 0, 'r'},
		{"dst-port",	required_argument, 0, 'd'},
		{"auth",	required_argument, 0, 'a'},
		{"accept",	required_argument, 0, 'A'},
		{"auth-file",	required_argument, 0, 'f'},
		{"allow-cid",	required_argument, 0, 'C'},
		{"udp-timeout",	required_argument, 0, 'T'},
		{"strict-port",	no_argument, 0, 'S'},
		{0, 0, 0, 0}
	};

	daemonize = 0;
	opt_n = 0;
	opt_c = 0;
	opt_t = 0;
	opt_l = 0;
	opt_p = 0;
	opt_r = 0;
	opt_d = 0;
	opt_A = 0;
	opt_C = 0;
	vsock_fallback = 0;
	auth_file[0] = '\0';
	udp_timeout = 60;
	strict_port = 0;
	auth = 0;
	running = 1;
	long_index = 0;
	verbose = 0;
	udp = 0;
	server = 0;
	my_cid = 1;
	af = -1;
	dst_cid = 1;
	esx = 0;
	virtio = 0;
	host = 0;
	guest = 0;
	memset(&local_address, 0, INET_ADDRSTRLEN);
	memset(&dst_name, 0, 256);
	memset(&dst_address, 0, INET_ADDRSTRLEN);
	local_port = 0;
	dst_port = 0;
	vsock_port = 6666;
	strncpy(local_address, "127.0.0.1", INET_ADDRSTRLEN);
	strncpy(dst_address, "127.0.0.1", INET_ADDRSTRLEN);
	strncpy(accept_string, "0.0.0.0/0", 19);
	memset(proto, 9, 4);

#ifdef _WIN32
	windows = 1;
#else
	windows = 0;
#endif

	/* -h and -V must work on any machine, including ones without /dev/vsock */
	for (opt = 1; opt < argc; opt++) {
		if (strcmp(argv[opt], "--") == 0)
			break;
		if (strcmp(argv[opt], "-V") == 0 ||
				strcmp(argv[opt], "--version") == 0) {
			printf("vtunnel: version %s\n", VERSION_STR);
			fflush(stdout);
			_exit(EXIT_SUCCESS);
		}
		if (strcmp(argv[opt], "-h") == 0 ||
				strcmp(argv[opt], "--help") == 0)
			show_usage(EXIT_SUCCESS);
	}

	/* deterime if we are a guest machine */
#ifndef _WIN32
	/* use ioctl to get our CID */
	vsock_dev_fd = open("/dev/vsock", O_RDONLY);
	if (vsock_dev_fd < 0) {
		perror("vtunnel: open");
		printf("vtunnel: could not open /dev/vsock\n");
		_exit(EXIT_FAILURE);
	}
	if (ioctl(vsock_dev_fd, IOCTL_VM_SOCKETS_GET_LOCAL_CID, &my_cid) < 0)
		perror("vtunnel: ioctl IOCTL_VM_SOCKETS_GET_LOCAL_CID");
	/* only VMCI (ESXi, VMware) answers this; plain AF_VSOCK on KVM does not,
	 * and af then falls back to the right value below, so stay quiet */
	if (ioctl(vsock_dev_fd, IOCTL_VMCI_SOCKETS_GET_AF_VALUE, &af) < 0)
		af = -1;

	uname(&uts_buf);

	if (strncmp(uts_buf.sysname, "VMkernel", 8) == 0) {
		esx = 1;
		host = 1;
	} else {
		struct stat buf_stat;
		if (stat("/dev/vhost-vsock", &buf_stat) == 0) {
			/* when qemu is used */
			if (verbose) {
				printf("vtunnel: virtio is availble\n");
			}
			virtio = 1;
		}
	}
	if (af == -1) {
		if (verbose)
			printf("vtunnel: could not get af_vsock via ioctl\n");

		/* take a guess */
		if (esx)
			af = 53;
		else
			af = 40;
	}

#else
	WSADATA wsa_data;
	WSAStartup(MAKEWORD(2,2), &wsa_data);
	af = VMCISock_GetAFValue();
	if (af == -1) {
		/* no VMCI: not VMware. On KVM the virtio-win "viosock" driver provides
		 * AF_VSOCK; see whether a socket of that family can be created */
		SOCKET probe = socket(AF_VSOCK_NUMBER, SOCK_STREAM, 0);
		int probe_ok = (probe != INVALID_SOCKET);
		int probe_err = probe_ok ? 0 : WSAGetLastError();

		if (probe_ok)
			closesocket(probe);
		af = pick_vsock_af(af, probe_ok);
		if (af == -1) {
			printf("vtunnel: no vsock transport: VMCI is not present and AF_VSOCK "
				"failed (WSA error %d); on KVM install the virtio-win "
				"VirtIO Socket driver\n", probe_err);
		} else {
			vsock_fallback = 1;
			/* the local CID cannot be read without VMCI; it is not needed to tunnel */
			my_cid = VMADDR_CID_ANY;
		}
	} else {
		my_cid = VMCISock_GetLocalCID();
	}
#endif
	if (my_cid == VMADDR_CID_ANY && !vsock_fallback) {
		/* we might be a host or we might be a client without virtio device */
		printf("vtunnel: my_cid %u is VMADDR_CID_ANY\n", my_cid);
	}

	/* check for host */
	if (my_cid == 2) {
		host = 1;
	} else {
#ifndef _WIN32
		/* test hardware to see if virtual */
		char line[256];
		FILE *file;
		file = fopen("/sys/devices/virtual/dmi/id/sys_vendor", "r");
		if (file) {
			int ret;
			ret = fscanf(file, "%255s", line);
			if (ret == 1) {
				if ((strncmp(line, "QEMU", 4) == 0) || (strncmp(line, "VMware", 6) == 0)) {
					printf("vtunnel: verified running on a virtual machine\n");
					guest = 1;
				}
			}
			fclose(file);
		}
		/* test vsock to see if we can bind with host address */
		struct sockaddr_vm server_vm;
		int vsock_server_fd;
		int ret;
	
		vsock_server_fd = socket(af, SOCK_STREAM, 0);
		if (vsock_server_fd < 0) {
			sock_error("vtunnel: socket");
			_exit(EXIT_FAILURE);
		}
	
		memset(&server_vm, 0, sizeof(server_vm));
		server_vm.svm_cid = VMADDR_CID_HOST;
		server_vm.svm_port = VMADDR_PORT_ANY;
		server_vm.svm_family = af;
		ret = bind(vsock_server_fd, (struct sockaddr *)&server_vm,
				sizeof(struct sockaddr));
		if (ret < 0) {
			sock_error("vtunnel: bind");
			printf("vtunnel: verified cannot run as host\n");
			host = 0;
		} else {
			printf("vtunnel: verified can run as host\n");
			host = 1;
		}
		close_socket(vsock_server_fd);

		if ((my_cid == VMADDR_CID_ANY) && (guest == 1)) {
			/* guest client without virtio device */
			printf("vtunnel: warning: guest may not have virtio device\n");
		}

#endif
	}

	struct in_addr ip;
	while ((opt = getopt_long(argc, argv, "hVvstubl:p:n:c:r:d:a:A:f:C:T:S",
			long_options, &long_index)) != -1) {
		switch (opt) {
		case 'h':
			show_usage(EXIT_SUCCESS);
			break;
		case 'V':
			printf("vtunnel: version %s\n", VERSION_STR);
			fflush(stdout);	/* _exit() does not flush */
			_exit(EXIT_SUCCESS);
			break;
		case 'v':
			verbose = 1;
			break;
		case 's':
			server = 1;
			break;
		case 't':
			opt_t = 1;
			break;
		case 'u':
			udp = 1;
			break;
		case 'l':
			opt_l = 1;
			strncpy(local_address, optarg, INET_ADDRSTRLEN);
			local_address[15] = '\0';
			if (inet_pton(AF_INET, optarg, &ip) == 0) {
				printf("vtunnel: invalid ip address\n");
				show_usage(EXIT_FAILURE);
			}
			break;
		case 'b':
			if (windows) {
				printf("vtunnel: running as service\n");
			}
			daemonize = 1;
			break;
		case 'p':
			opt_p = 1;
			local_port = atoi(optarg);
			break;
		case 'n':
			opt_n = 1;
			strncpy(dst_name, optarg, 256);
			dst_name[255] = '\0';
			break;
		case 'c':
			opt_c = 1;
			dst_cid = atoi(optarg);
			break;
		case 'r':
			opt_r = 1;
			strncpy(dst_address, optarg, INET_ADDRSTRLEN);
			dst_address[15] = '\0';
			if (inet_pton(AF_INET, optarg, &ip) == 0) {
				printf("vtunnel: invalid ip address\n");
				show_usage(EXIT_FAILURE);
			}
			break;
		case 'd':
			opt_d = 1;
			dst_port = atoi(optarg);
			break;
		case 'a':
			auth = 1;
			strncpy(auth_string, optarg, AUTH_MAX);
			auth_string[AUTH_MAX - 1] = '\0';
			break;
		case 'A':
			opt_A = 1;
			strncpy(accept_string, optarg, 19);
			accept_string[18] = '\0';
			if (check_address(accept_string) < 0) {
				printf("vtunnel: invalid address for accept\n");
				show_usage(EXIT_FAILURE);
			}
			break;
		case 'f':
			strncpy(auth_file, optarg, sizeof(auth_file));
			auth_file[sizeof(auth_file) - 1] = '\0';
			break;
		case 'S':
			strict_port = 1;
			break;
		case 'T': {
			char *tend;
			long t = strtol(optarg, &tend, 10);
			if (*optarg == '\0' || *tend != '\0' || t < 1 || t > 86400) {
				printf("vtunnel: invalid udp timeout (1-86400 seconds)\n");
				show_usage(EXIT_FAILURE);
			}
			udp_timeout = (int)t;
			break;
		}
		case 'C':
			opt_C = 1;
			if (parse_cid_list(optarg) < 0) {
				printf("vtunnel: invalid cid list\n");
				show_usage(EXIT_FAILURE);
			}
			break;
		}
	}

	if (optind < argc)
		show_usage(EXIT_FAILURE);

	/* there is no default secret: a well known default is no protection */
	if (auth_file[0] != '\0') {
		if (auth) {
			fprintf(stderr, "vtunnel: use only one of --auth and --auth-file\n");
			show_usage(EXIT_FAILURE);
		}
		FILE *af = fopen(auth_file, "r");
		if (!af) {
			perror("vtunnel: auth file");
			_exit(EXIT_FAILURE);
		}
#ifndef _WIN32
		struct stat af_stat;
		if (fstat(fileno(af), &af_stat) < 0) {
			perror("vtunnel: auth file");
			_exit(EXIT_FAILURE);
		}
		if (!auth_file_mode_ok(af_stat.st_mode)) {
			fprintf(stderr, "vtunnel: auth file %s must be a regular file "
				"not accessible by group or others (chmod 600)\n", auth_file);
			_exit(EXIT_FAILURE);
		}
#endif
		char line[LINE_BUF];
		if (!fgets(line, sizeof(line), af)) {
			fprintf(stderr, "vtunnel: auth file is empty\n");
			fclose(af);
			_exit(EXIT_FAILURE);
		}
		fclose(af);
		line[strcspn(line, "\r\n")] = '\0';
		if (strlen(line) >= sizeof(auth_string)) {
			fprintf(stderr, "vtunnel: authentication string too long (max %d)\n",
				(int)sizeof(auth_string) - 1);
			_exit(EXIT_FAILURE);
		}
		strcpy(auth_string, line);
		memset(line, 0, sizeof(line));
		auth = 1;
	} else if (auth && strlen(auth_string) >= sizeof(auth_string) - 1) {
		/* -a is cut at 31 characters while parsing: refuse silently
		 * truncated secrets */
		fprintf(stderr, "vtunnel: authentication string too long (max %d)\n",
			(int)sizeof(auth_string) - 1);
		_exit(EXIT_FAILURE);
	}
	if (!auth || auth_string[0] == '\0') {
		fprintf(stderr, "vtunnel: an authentication string is required (--auth or --auth-file)\n");
		show_usage(EXIT_FAILURE);
	}

	if (verbose)
		printf("vtunnel: authentication string set (%d characters)\n",
			(int)strlen(auth_string));
	if (verbose && vsock_fallback)
		printf("vtunnel: no VMCI; using AF_VSOCK from the virtio vsock driver\n");

	/*Handle kill signals*/
#ifndef _WIN32
	signal(SIGINT, (void *)kill_handler);
	signal(SIGTERM, (void *)kill_handler);
	signal(SIGQUIT, (void *)kill_handler);
	signal(SIGHUP, SIG_IGN);
	/* writing to a peer that already closed must fail with EPIPE, not kill
	 * the whole process (and every other tunnel) */
	signal(SIGPIPE, SIG_IGN);
#endif

	/* if server mode, bind vsock and loop until exit */
	if (server) {
		/* validate options */
		if (udp || opt_t || opt_l || opt_p || opt_r || opt_d ||
				opt_n || opt_c) {
			printf("vtunnel: invalid option set for server mode\n");
			show_usage(EXIT_FAILURE);
		}

		/* default policy: only relay to the local machine */
		if (!opt_A) {
			strncpy(accept_string, "127.0.0.1/32", sizeof(accept_string));
			accept_string[sizeof(accept_string) - 1] = '\0';
			if (check_address(accept_string) < 0)
				_exit(EXIT_FAILURE);
			printf("vtunnel: allowed destinations 127.0.0.1/32 (default)\n");
		} else {
			printf("vtunnel: allowed destinations from --accept\n");
		}
		if (n_allow_cids > 0)
			printf("vtunnel: accepting requests from %d listed cid(s) only\n",
				n_allow_cids);

		if (daemonize && verbose && !windows) {
			printf("vtunnel: does not daemonize when verbose\n"),
			daemonize = 0;
		}

#ifdef _WIN32
		if (daemonize) {
			if (StartServiceCtrlDispatcher(ServiceTable) == FALSE) {
				printf("StartServiceCtrlDispatcher error %ld",
					GetLastError());
				_exit(EXIT_FAILURE);
			}
		} else {
			run_as_server(NULL);
		}
#else
		run_as_server(NULL);
#endif

		if (verbose)
			printf("vtunnel: now exiting server\n");
		_exit(EXIT_SUCCESS);
	} else {
		/* validate options */
		if (opt_A || opt_C) {
			printf("vtunnel: invalid option set for client mode\n");
			show_usage(EXIT_FAILURE);
		}
	}

	/* make sure we get required args */
	if ((!dst_port) && (!local_port)) {
		printf("vtunnel: neither local nor destination port set\n");
		show_usage(EXIT_FAILURE);
	} else if (dst_port && (!local_port)) {
		local_port = dst_port;
	} else if (local_port && (!dst_port)) {
		dst_port = local_port;
	}

	/* the README says a guest tunnels to its host unless told otherwise */
	if (!host && !opt_c && !opt_n) {
		dst_cid = VMADDR_CID_HOST;
		if (verbose)
			printf("vtunnel: not a host: defaulting to the host cid %u\n",
				dst_cid);
	}

	if (host) {
		if (verbose)
			printf("vtunnel: running on a host\n");
	} else if (guest) {
		if (verbose)
			printf("vtunnel: running on a guest\n");
	} else {
		if (verbose)
			printf("vtunnel: running on unknown system\n");
	}
	if (opt_n) {
		if (verbose)
			printf("vtunnel: dst name %s\n", dst_name);
		/* lookup cid (only when on host) */
		dst_cid = get_dst_cid(dst_name);
		if (dst_cid == 1) {
			/* stderr: stdout is lost by _exit() when it is a pipe */
			fprintf(stderr, "vtunnel: could not determine destination for %s\n",
				dst_name);
			_exit(EXIT_FAILURE);
		}
	}

	if (verbose) {
		printf("vtunnel: connection settings:\n");
		printf("vtunnel:\tlocal_address\t%s\n", local_address);
		printf("vtunnel:\tlocal_port\t%d\n", local_port);
		printf("vtunnel:\tdst_address\t%s\n", dst_address);
		printf("vtunnel:\tdst_port\t%d\n", dst_port);
		printf("vtunnel:\tlocal cid\t%u\n", my_cid);
		printf("vtunnel:\tdst_cid\t\t%u\n", dst_cid);
		printf("vtunnel:\tvsock_port\t%d\n", vsock_port);
		if (udp)
			printf("vtunnel:\tprotocol:\tcp\n");
		else
			printf("vtunnel:\tprotocol:\ttcp\n");
	}


#ifdef _WIN32
	if (daemonize) {
		/* Connects the main thread of a service process to the
		 * service control manager, which causes the thread to be
		 * the service control dispatcher thread for the calling
		 * process.
		 */
		if (StartServiceCtrlDispatcher(ServiceTable) == FALSE) {
			printf("StartServiceCtrlDispatcher error %ld",
				GetLastError());
			_exit(EXIT_FAILURE);
		}
	} else {
		run_as_client(NULL);
	}
#else
	run_as_client(NULL);
#endif

	if (verbose)
		printf("vtunnel: now exiting client\n");

}



