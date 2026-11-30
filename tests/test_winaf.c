/*
 * Offline unit test for pick_vsock_af(): which address family the Windows build uses.
 *
 *   cc -g -O1 -fsanitize=address,undefined -DVERSION_STR='"test"' \
 *      -o /tmp/test_winaf tests/test_winaf.c -lpthread -lm && /tmp/test_winaf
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

int main(void)
{
	setvbuf(stdout, NULL, _IOLBF, 0);

	/* VMware: VMCI answers, whatever the AF_VSOCK probe says; behaviour is unchanged */
	expect("VMCI family 53 is used", pick_vsock_af(53, 0) == 53);
	expect("VMCI wins even when AF_VSOCK also works", pick_vsock_af(53, 1) == 53);
	expect("a VMCI family of 0 is still a family", pick_vsock_af(0, 1) == 0);
	expect("a VMCI family of 40 stays 40", pick_vsock_af(40, 0) == 40);

	/* KVM: no VMCI, the virtio vsock driver gives AF_VSOCK */
	expect("no VMCI, AF_VSOCK works: family 40", pick_vsock_af(-1, 1) == 40);
	expect("family 40 is the one Linux and viosock use", AF_VSOCK_NUMBER == 40);

	/* neither */
	expect("no VMCI and no AF_VSOCK: -1", pick_vsock_af(-1, 0) == -1);
	expect("any non-zero probe result counts as working", pick_vsock_af(-1, 7) == 40);

	printf("%s (%d failure%s)\n", failures ? "FAILED" : "ALL PASSED",
		failures, failures == 1 ? "" : "s");
	return failures ? 1 : 0;
}
