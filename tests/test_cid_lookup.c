/*
 * Offline unit test for the Proxmox name -> CID lookup helpers
 * (qm_line_matches, qm_args_guest_cid, qm_guest_cid). No network, no qm.
 *
 *   cc -g -O1 -fsanitize=address,undefined -DVERSION_STR='"test"' \
 *      -o /tmp/test_cid_lookup tests/test_cid_lookup.c -lpthread -lm \
 *      && /tmp/test_cid_lookup
 */
#define main vtunnel_main
#include "../src/vtunnel.c"
#undef main

static int failures;

static void expect(const char *name, int ok)
{
	printf("%s  %s\n", ok ? "PASS" : "FAIL", name);
	if (!ok)
		failures++;
}

static int match(const char *line, const char *name, unsigned int want)
{
	unsigned int id = 0;
	int m = qm_line_matches(line, name, &id);

	return want ? (m == 1 && id == want) : (m == 0);
}

int main(void)
{
	char big[2000];
	const char *l1 = "      9110 vtunnel-test-1       running    512                6.00 2425275   ";
	const char *l2 = "      9101 welled-test-1        running    768                6.00 2431628   ";
	const char *l3 = "       100 tinycore-caster-c135c69a-9dca-4351-86e5-70116596 running    512                0.00 2947367   ";
	const char *l4 = "       200 web-10               stopped    512                8.00 0         ";
	const char *hdr = "      VMID NAME                 STATUS     MEM(MB)    BOOTDISK(GB) PID       ";

	setvbuf(stdout, NULL, _IOLBF, 0);

	/* qm list lines */
	expect("exact name matches and returns the VMID", match(l1, "vtunnel-test-1", 9110));
	expect("another VM", match(l2, "welled-test-1", 9101));
	expect("long name", match(l3, "tinycore-caster-c135c69a-9dca-4351-86e5-70116596", 100));
	expect("prefix does not match (was a substring match)", match(l1, "vtunnel-test", 0));
	expect("suffix does not match", match(l1, "test-1", 0));
	expect("'web-1' does not match 'web-10'", match(l4, "web-1", 0));
	expect("'web-10' matches itself", match(l4, "web-10", 200));
	expect("name is case sensitive", match(l1, "VTUNNEL-TEST-1", 0));
	expect("header line never matches", match(hdr, "NAME", 0) && match(hdr, "VMID", 0));
	expect("empty line", match("", "x", 0));
	expect("blank line", match("   \n", "x", 0));
	expect("no VMID", match("name-only running", "name-only", 0));
	memset(big, 'z', sizeof(big) - 1);
	big[sizeof(big) - 1] = '\0';
	{
		char line[2100];

		snprintf(line, sizeof(line), "  42 %s running", big);
		expect("2000 character name does not overflow or match", match(line, "z", 0));
	}

	/* guest-cid in a VM config */
	expect("args with guest-cid", qm_args_guest_cid("args: -device vhost-vsock-pci,guest-cid=9110") == 9110);
	expect("guest-cid followed by more options", qm_args_guest_cid("args: -device vhost-vsock-pci,guest-cid=12,id=v") == 12);
	expect("smallest valid guest cid is 3", qm_args_guest_cid("args: -device vhost-vsock-pci,guest-cid=3") == 3);
	expect("cid 2 (the host) is not a guest cid", qm_args_guest_cid("args: -device vhost-vsock-pci,guest-cid=2") == 0);
	expect("cid 0 and 1 are reserved", qm_args_guest_cid("args: x,guest-cid=0") == 0 && qm_args_guest_cid("args: x,guest-cid=1") == 0);
	expect("non numeric", qm_args_guest_cid("args: x,guest-cid=abc") == 0);
	expect("4294967295 (any) refused", qm_args_guest_cid("args: x,guest-cid=4294967295") == 0);
	expect("other config lines ignored", qm_args_guest_cid("memory: 512") == 0 && qm_args_guest_cid("net0: virtio=BC:24") == 0);
	expect("a commented line is ignored", qm_args_guest_cid("#args: x,guest-cid=5") == 0);
	expect("args without guest-cid", qm_args_guest_cid("args: -foo") == 0);

	/* no Proxmox config on this machine: fall back to the VMID */
	expect("missing config falls back to the VMID", qm_guest_cid(987654) == 987654);

	printf("%s (%d failure%s)\n", failures ? "FAILED" : "ALL PASSED",
		failures, failures == 1 ? "" : "s");
	return failures ? 1 : 0;
}
