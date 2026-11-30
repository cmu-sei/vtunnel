/*
 * Offline unit test for parse_vmx(), which finds a VM's vsock CID in its VMware
 * .vmx file (ESXi and VMware hosts). Uses real files in a temp directory.
 *
 *   cc -g -O1 -fsanitize=address,undefined -DVERSION_STR='"test"' \
 *      -o /tmp/test_vmx tests/test_vmx.c -lpthread -lm && /tmp/test_vmx
 */
#define main vtunnel_main
#include "../src/vtunnel.c"
#undef main

static int failures;
static char root[256];

static void expect(const char *name, int ok)
{
	printf("%s  %s\n", ok ? "PASS" : "FAIL", name);
	if (!ok)
		failures++;
}

/* write <root>/<dir>/<dir>.vmx with the given contents; returns the path */
static const char *make_vmx(const char *dir, const char *contents)
{
	static char path[512];
	char d[512];
	FILE *f;

	snprintf(d, sizeof(d), "%s/%s", root, dir);
	mkdir(d, 0700);
	snprintf(path, sizeof(path), "%s/%s.vmx", d, dir);
	f = fopen(path, "w");
	fputs(contents, f);
	fclose(f);
	return path;
}

static int open_fds(void)
{
	int n = 0;
	char p[64];
	struct stat st;
	int i;

	for (i = 0; i < 256; i++) {
		snprintf(p, sizeof(p), "/proc/self/fd/%d", i);
		if (lstat(p, &st) == 0)
			n++;
	}
	return n;
}

static unsigned int cid_of(const char *path, const char *name)
{
	char buf[LINE_BUF];

	snprintf(buf, sizeof(buf), "%s", path);
	return parse_vmx(buf, (char *)name);
}

int main(void)
{
	char big[4096];
	char contents[8192];
	char longname[300];
	char quoted[600];
	int before, after, i;

	setvbuf(stdout, NULL, _IOLBF, 0);
	snprintf(root, sizeof(root), "/tmp/vtunnel-vmx-test.XXXXXX");
	if (!mkdtemp(root))
		return 2;

	expect("valid file returns the cid",
		cid_of(make_vmx("web1", "displayName = \"web1\"\nvmci0.id = \"123456789\"\n"), "web1") == 123456789);
	expect("cid line before the name is fine",
		cid_of(make_vmx("web2", "vmci0.id = \"4242\"\ndisplayName = \"web2\"\n"), "web2") == 4242);
	expect("a duplicate name 'web3 (1)' finds web3/web3.vmx",
		cid_of(make_vmx("web3", "displayName = \"web3 (1)\"\nvmci0.id = \"777\"\n"), "web3 (1)") == 777);
	expect("other lines are ignored",
		cid_of(make_vmx("web4", ".encoding = \"UTF-8\"\nmemSize = \"512\"\ndisplayName = \"web4\"\nvmci0.id = \"99\"\nguestOS = \"other\"\n"), "web4") == 99);

	/* the display name must match exactly */
	expect("'web1' does not match the file of 'web10' (was a prefix match)",
		cid_of(make_vmx("web10", "displayName = \"web10\"\nvmci0.id = \"555\"\n"), "web1") == 1);
	expect("a longer requested name does not match either",
		cid_of(make_vmx("web5", "displayName = \"web5\"\nvmci0.id = \"555\"\n"), "web5x") == 1);
	expect("a different display name in a matching directory is refused",
		cid_of(make_vmx("web6", "displayName = \"other\"\nvmci0.id = \"555\"\n"), "web6") == 1);
	expect("no displayName line: the cid is not trusted",
		cid_of(make_vmx("web7", "vmci0.id = \"555\"\n"), "web7") == 1);
	expect("no vmci0.id line", cid_of(make_vmx("web8", "displayName = \"web8\"\n"), "web8") == 1);

	/* malformed input must not crash or overflow */
	expect("displayName without quotes", cid_of(make_vmx("m1", "displayName = m1\nvmci0.id = \"5\"\n"), "m1") == 1);
	expect("displayName with one quote", cid_of(make_vmx("m2", "displayName = \"m2\nvmci0.id = \"5\"\n"), "m2") == 1);
	expect("empty displayName", cid_of(make_vmx("m3", "displayName = \"\"\nvmci0.id = \"5\"\n"), "m3") == 1);
	expect("vmci0.id without quotes", cid_of(make_vmx("m4", "displayName = \"m4\"\nvmci0.id = 5\n"), "m4") == 1);
	expect("vmci0.id not a number", cid_of(make_vmx("m5", "displayName = \"m5\"\nvmci0.id = \"abc\"\n"), "m5") == 1);
	expect("vmci0.id of zero or negative", cid_of(make_vmx("m6", "displayName = \"m6\"\nvmci0.id = \"-3\"\n"), "m6") == 1);
	memset(big, '7', sizeof(big) - 1);
	big[sizeof(big) - 1] = '\0';
	snprintf(contents, sizeof(contents), "displayName = \"m7\"\nvmci0.id = \"%s\"\n", big);
	cid_of(make_vmx("m7", contents), "m7");
	expect("a 4000 digit vmci0.id (overflowed a 16 byte buffer) is survived", 1);
	snprintf(contents, sizeof(contents), "displayName = \"m8\"\nvmci0.id = \"%.1000s\n", big);
	cid_of(make_vmx("m8", contents), "m8");
	expect("a vmci0.id line longer than the read buffer is survived", 1);
	snprintf(contents, sizeof(contents), "displayName = \"%s\"\n", big);
	expect("a 4000 character displayName does not match or overflow", cid_of(make_vmx("m9", contents), "m9") == 1);

	/* long requested names */
	memset(longname, 'n', sizeof(longname) - 1);
	longname[sizeof(longname) - 1] = '\0';
	expect("a 299 character requested name is survived", cid_of(make_vmx("m10", "displayName = \"m10\"\n"), longname) == 1);
	snprintf(longname, sizeof(longname), "%255s (1)", "x");
	expect("a long name with a duplicate suffix is survived", cid_of(make_vmx("m11", "displayName = \"m11\"\n"), longname) == 1);
	expect("an empty requested name is survived", cid_of(make_vmx("m12", "displayName = \"m12\"\n"), "") == 1 ||
		cid_of(make_vmx("m12", "displayName = \"m12\"\n"), "") != 0);

	/* paths */
	expect("a file that does not exist", cid_of("/nonexistent/web9/web9.vmx", "web9") == 1);
	expect("a path with no component for the name is refused", cid_of(make_vmx("web11", "displayName = \"zzz\"\nvmci0.id = \"5\"\n"), "zzz") == 1);
	snprintf(quoted, sizeof(quoted), "\"%s\"", make_vmx("q1", "displayName = \"q1\"\nvmci0.id = \"31337\"\n"));
	expect("surrounding quotes (Windows style) are removed", cid_of(quoted, "q1") == 31337);
	{
		char hugepath[1500];

		memset(hugepath, 'p', sizeof(hugepath) - 1);
		hugepath[sizeof(hugepath) - 1] = '\0';
		parse_vmx(hugepath, "p");
		expect("a path longer than the buffer is survived", 1);
	}

	/* the file must be closed on every path (it used to leak when the name was not found) */
	make_vmx("leak", "displayName = \"other\"\nvmci0.id = \"5\"\n");
	before = open_fds();
	for (i = 0; i < 300; i++)
		cid_of(make_vmx("leak", "displayName = \"other\"\nvmci0.id = \"5\"\n"), "leak");
	after = open_fds();
	expect("300 lookups that do not match leave no file open", after == before);
	before = open_fds();
	for (i = 0; i < 300; i++)
		cid_of(make_vmx("leak", "displayName = \"leak\"\nvmci0.id = \"5\"\n"), "leak");
	after = open_fds();
	expect("300 lookups that match leave no file open", after == before);

	{
		char cmd[300];

		snprintf(cmd, sizeof(cmd), "rm -rf %s", root);
		if (system(cmd) != 0)
			perror("cleanup");
	}
	printf("%s (%d failure%s)\n", failures ? "FAILED" : "ALL PASSED",
		failures, failures == 1 ? "" : "s");
	return failures ? 1 : 0;
}
