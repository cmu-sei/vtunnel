/*
 * Offline unit test for parse_request() (no sockets, no network).
 *
 *   cc -g -O1 -fsanitize=address,undefined -DVERSION_STR='"test"' \
 *      -o /tmp/test_request tests/test_request.c -lpthread -lm \
 *      && /tmp/test_request
 *
 * vtunnel.c is included so the real function is tested; its main() is renamed.
 */
#define main vtunnel_main
#include "../src/vtunnel.c"
#undef main

static int failures;

static void check(const char *name, const char *req, int want_ok,
	const char *want_auth, const char *want_addr, int want_port,
	const char *want_proto)
{
	char buf[2048];
	char auth[32];
	char addr[INET_ADDRSTRLEN];
	char proto[4];
	int port = 0;
	int rc;

	snprintf(buf, sizeof(buf), "%s", req);
	memset(auth, 0, sizeof(auth));
	memset(addr, 0, sizeof(addr));
	memset(proto, 0, sizeof(proto));
	rc = parse_request(buf, auth, sizeof(auth), addr, sizeof(addr),
		&port, proto, sizeof(proto));
	if ((rc == 0) != want_ok) {
		printf("FAIL  %s: rc=%d, wanted %s\n", name, rc,
			want_ok ? "ok" : "reject");
		failures++;
		return;
	}
	if (want_ok && (strcmp(auth, want_auth) || strcmp(addr, want_addr) ||
			port != want_port || strcmp(proto, want_proto))) {
		printf("FAIL  %s: got '%s' '%s' %d '%s'\n", name, auth, addr,
			port, proto);
		failures++;
		return;
	}
	printf("PASS  %s\n", name);
}

int main(void)
{
	char big[1100];
	char req[2048];

	check("valid tcp", "VTUNNEL 127.0.0.1 22 tcp", 1,
		"VTUNNEL", "127.0.0.1", 22, "tcp");
	check("valid udp", "s3cret 10.0.0.1 53 udp", 1,
		"s3cret", "10.0.0.1", 53, "udp");
	check("trailing newline", "VTUNNEL 127.0.0.1 22 tcp\n", 1,
		"VTUNNEL", "127.0.0.1", 22, "tcp");
	check("max port", "a 1.1.1.1 65535 tcp", 1, "a", "1.1.1.1", 65535, "tcp");
	check("auth 31 chars (max)", "1234567890123456789012345678901 1.1.1.1 1 tcp",
		1, "1234567890123456789012345678901", "1.1.1.1", 1, "tcp");
	check("addr 15 chars (max)", "a 255.255.255.255 1 tcp", 1,
		"a", "255.255.255.255", 1, "tcp");

	check("auth 32 chars", "12345678901234567890123456789012 1.1.1.1 1 tcp", 0, 0, 0, 0, 0);
	check("addr 16 chars", "a 1234567890123456 1 tcp", 0, 0, 0, 0, 0);
	check("proto too long", "a 1.1.1.1 1 tcpx", 0, 0, 0, 0, 0);
	check("proto unknown", "a 1.1.1.1 1 icmp", 0, 0, 0, 0, 0);
	check("port 0", "a 1.1.1.1 0 tcp", 0, 0, 0, 0, 0);
	check("port 65536", "a 1.1.1.1 65536 tcp", 0, 0, 0, 0, 0);
	check("port negative", "a 1.1.1.1 -1 tcp", 0, 0, 0, 0, 0);
	check("port junk", "a 1.1.1.1 22x tcp", 0, 0, 0, 0, 0);
	check("port huge", "a 1.1.1.1 99999999999999999999 tcp", 0, 0, 0, 0, 0);
	check("missing proto", "a 1.1.1.1 22", 0, 0, 0, 0, 0);
	check("missing all", "", 0, 0, 0, 0, 0);
	check("whitespace only", "   \t\n", 0, 0, 0, 0, 0);
	check("extra field", "a 1.1.1.1 22 tcp extra", 0, 0, 0, 0, 0);

	/* long inputs: must be rejected (and not touch memory past the buffers) */
	memset(big, 'A', sizeof(big) - 1);
	big[sizeof(big) - 1] = '\0';
	check("1 KiB single token", big, 0, 0, 0, 0, 0);
	snprintf(req, sizeof(req), "%s 1.1.1.1 22 tcp", big);
	check("1 KiB auth", req, 0, 0, 0, 0, 0);
	snprintf(req, sizeof(req), "a %s 22 tcp", big);
	check("1 KiB addr", req, 0, 0, 0, 0, 0);
	snprintf(req, sizeof(req), "a 1.1.1.1 22 %s", big);
	check("1 KiB proto", req, 0, 0, 0, 0, 0);

	printf("%s (%d failure%s)\n", failures ? "FAILED" : "ALL PASSED",
		failures, failures == 1 ? "" : "s");
	return failures ? 1 : 0;
}
