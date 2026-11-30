/*
 * Offline unit test for the destination/auth/CID policy helpers
 * (check_address, compare_address, ct_equal, parse_cid_list, cid_allowed).
 * No sockets, no network.
 *
 *   cc -g -O1 -fsanitize=address,undefined -DVERSION_STR='"test"' \
 *      -o /tmp/test_policy tests/test_policy.c -lpthread -lm \
 *      && /tmp/test_policy
 */
#define main vtunnel_main
#include "../src/vtunnel.c"
#undef main

static int failures;

static void expect(const char *name, int ok)
{
	if (ok) {
		printf("PASS  %s\n", name);
	} else {
		printf("FAIL  %s\n", name);
		failures++;
	}
}

/* set the allowed range, then ask whether `dst` is inside it (1 = allowed,
 * 0 = refused, -1 = the range itself was rejected) */
static int allowed(const char *range, const char *dst)
{
	char r[64];

	snprintf(r, sizeof(r), "%s", range);
	if (check_address(r) < 0)
		return -1;
	return compare_address((char *)dst) == 0;
}

int main(void)
{
	char list[64];
	char big[200];
	int i;

	/* default policy: 127.0.0.1/32 */
	expect("/32 allows itself", allowed("127.0.0.1/32", "127.0.0.1") == 1);
	expect("/32 refuses a neighbour", allowed("127.0.0.1/32", "127.0.0.2") == 0);
	expect("/32 refuses the LAN", allowed("127.0.0.1/32", "10.0.100.2") == 0);
	expect("/24 allows inside", allowed("10.0.100.0/24", "10.0.100.93") == 1);
	expect("/24 refuses outside", allowed("10.0.100.0/24", "10.0.101.1") == 0);
	expect("/8 allows inside", allowed("10.0.0.0/8", "10.200.1.1") == 1);
	expect("/0 allows anything (explicit opt-in)", allowed("0.0.0.0/0", "8.8.8.8") == 1);

	/* bad ranges must be rejected, never silently become /0 */
	expect("prefix letters rejected", allowed("1.2.3.4/x", "8.8.8.8") == -1);
	expect("prefix empty rejected", allowed("1.2.3.4/", "8.8.8.8") == -1);
	expect("prefix 33 rejected", allowed("1.2.3.4/33", "8.8.8.8") == -1);
	expect("prefix negative rejected", allowed("1.2.3.4/-1", "8.8.8.8") == -1);
	expect("prefix trailing junk rejected", allowed("1.2.3.4/8x", "8.8.8.8") == -1);
	expect("no prefix rejected", allowed("1.2.3.4", "1.2.3.4") == -1);
	expect("bad ip rejected", allowed("999.1.1.1/8", "1.1.1.1") == -1);

	/* destinations that aren't IPs */
	check_address(strcpy((char[32]){0}, "127.0.0.1/32"));
	expect("non-ip destination refused", compare_address("localhost") != 0);
	expect("empty destination refused", compare_address("") != 0);

	/* the file that holds the secret */
	expect("auth file 0600 accepted", auth_file_mode_ok(S_IFREG | 0600) == 1);
	expect("auth file 0400 accepted", auth_file_mode_ok(S_IFREG | 0400) == 1);
	expect("auth file 0640 (group read) refused", auth_file_mode_ok(S_IFREG | 0640) == 0);
	expect("auth file 0604 (other read) refused", auth_file_mode_ok(S_IFREG | 0604) == 0);
	expect("auth file 0644 refused", auth_file_mode_ok(S_IFREG | 0644) == 0);
	expect("auth file 0660 refused", auth_file_mode_ok(S_IFREG | 0660) == 0);
	expect("directory refused", auth_file_mode_ok(S_IFDIR | 0700) == 0);
	expect("device node refused", auth_file_mode_ok(S_IFCHR | 0600) == 0);

	/* constant time compare */
	expect("ct_equal same", ct_equal("secret\0\0\0", "secret\0\0\0", 9) == 1);
	expect("ct_equal differs in last byte", ct_equal("secreT\0\0\0", "secret\0\0\0", 9) == 0);
	expect("ct_equal differs in first byte", ct_equal("Secret\0\0\0", "secret\0\0\0", 9) == 0);

	/* CID allowlist */
	n_allow_cids = 0;
	expect("empty list allows any cid", cid_allowed(1234) == 1);
	snprintf(list, sizeof(list), "9110");
	expect("single cid parses", parse_cid_list(list) == 0 && n_allow_cids == 1);
	expect("listed cid allowed", cid_allowed(9110) == 1);
	expect("other cid refused", cid_allowed(9111) == 0);
	snprintf(list, sizeof(list), "3,4,5");
	expect("list parses", parse_cid_list(list) == 0 && n_allow_cids == 3);
	expect("middle entry allowed", cid_allowed(4) == 1);
	list[0] = '\0';
	expect("empty list string rejected", parse_cid_list(list) < 0);
	snprintf(list, sizeof(list), "abc");
	expect("non-numeric rejected", parse_cid_list(list) < 0);
	snprintf(list, sizeof(list), "5,x");
	expect("partly numeric rejected", parse_cid_list(list) < 0);
	snprintf(list, sizeof(list), "4294967295");
	expect("VMADDR_CID_ANY rejected", parse_cid_list(list) < 0);
	big[0] = '\0';
	for (i = 0; i < 17; i++)
		sprintf(big + strlen(big), "%s%d", i ? "," : "", i + 3);
	expect("17 entries rejected (table holds 16)", parse_cid_list(big) < 0);

	printf("%s (%d failure%s)\n", failures ? "FAILED" : "ALL PASSED",
		failures, failures == 1 ? "" : "s");
	return failures ? 1 : 0;
}
