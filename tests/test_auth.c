/*
 * Offline unit test for the challenge-response authentication: SHA-256 and
 * HMAC-SHA256 against the published test vectors (FIPS 180-4, RFC 4231), the
 * answer binding (nonce, destination, secret), the challenge parser, the
 * random source and the line reader (over socketpair()s). No network.
 *
 *   cc -g -O1 -fsanitize=address,undefined -DVERSION_STR='"test"' \
 *      -o /tmp/test_auth tests/test_auth.c -lpthread -lm && /tmp/test_auth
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

static void sha_hex(const void *data, size_t len, char out[65])
{
	struct sha256_ctx c;
	unsigned char d[32];

	sha256_init(&c);
	sha256_update(&c, data, len);
	sha256_final(&c, d);
	hex_encode(d, 32, out);
}

static void hmac_hex(const void *key, size_t kl, const void *msg, size_t ml, char out[65])
{
	unsigned char d[32];

	hmac_sha256(key, kl, msg, ml, d);
	hex_encode(d, 32, out);
}

int main(void)
{
	char h[65], h2[65], h3[65];
	unsigned char key[200], nonce[NONCE_LEN], nonce2[NONCE_LEN], dec[NONCE_LEN];
	char line[256], chal[200];
	int sv[2];
	size_t i;

	setvbuf(stdout, NULL, _IOLBF, 0);

	/* SHA-256 (FIPS 180-4 examples) */
	sha_hex("", 0, h);
	expect("sha256 of the empty string", !strcmp(h, "e3b0c44298fc1c149afbf4c8996fb92427ae41e4649b934ca495991b7852b855"));
	sha_hex("abc", 3, h);
	expect("sha256 of 'abc'", !strcmp(h, "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad"));
	sha_hex("abcdbcdecdefdefgefghfghighijhijkijkljklmklmnlmnomnopnopq", 56, h);
	expect("sha256 of the 448-bit message (two blocks)", !strcmp(h, "248d6a61d20638b8e5c026930c3e6039a33ce45964ff2167f6ecedd419db06c1"));
	{
		struct sha256_ctx c;
		unsigned char d[32], block[1000];

		memset(block, 'a', sizeof(block));
		sha256_init(&c);
		for (i = 0; i < 1000; i++)
			sha256_update(&c, block, sizeof(block));
		sha256_final(&c, d);
		hex_encode(d, 32, h);
		expect("sha256 of one million 'a' (streamed)", !strcmp(h, "cdc76e5c9914fb9281a1c7e284d73e67f1809a48a497200e046d39ccc7112cd0"));
	}
	{
		/* the same message fed in odd-sized pieces must hash identically */
		struct sha256_ctx c;
		unsigned char d[32];
		const char *m = "abcdbcdecdefdefgefghfghighijhijkijkljklmklmnlmnomnopnopq";

		sha256_init(&c);
		for (i = 0; i < 56; i += 7)
			sha256_update(&c, m + i, 7);
		sha256_final(&c, d);
		hex_encode(d, 32, h);
		expect("sha256 is independent of how the input is split", !strcmp(h, "248d6a61d20638b8e5c026930c3e6039a33ce45964ff2167f6ecedd419db06c1"));
	}

	/* HMAC-SHA256 (RFC 4231) */
	memset(key, 0x0b, 20);
	hmac_hex(key, 20, "Hi There", 8, h);
	expect("hmac RFC 4231 case 1", !strcmp(h, "b0344c61d8db38535ca8afceaf0bf12b881dc200c9833da726e9376c2e32cff7"));
	hmac_hex("Jefe", 4, "what do ya want for nothing?", 28, h);
	expect("hmac RFC 4231 case 2", !strcmp(h, "5bdcc146bf60754e6a042426089575c75a003f089d2739839dec58b964ec3843"));
	{
		unsigned char data[50];

		memset(key, 0xaa, 20);
		memset(data, 0xdd, 50);
		hmac_hex(key, 20, data, 50, h);
		expect("hmac RFC 4231 case 3", !strcmp(h, "773ea91e36800e46854db8ebd09181a72959098b3ef8c122d9635514ced565fe"));
	}
	memset(key, 0xaa, 131);
	hmac_hex(key, 131, "Test Using Larger Than Block-Size Key - Hash Key First", 54, h);
	expect("hmac RFC 4231 case 6 (key longer than the block)", !strcmp(h, "60e431591ee0b67f0d8a26aacbf5b77f8e0bc6213728c5140546040f0ee37f54"));

	/* the answer to a challenge */
	for (i = 0; i < NONCE_LEN; i++)
		nonce[i] = (unsigned char)i;
	memcpy(nonce2, nonce, NONCE_LEN);
	nonce2[31] ^= 1;
	auth_mac_hex("s3cret", nonce, "127.0.0.1", 22, "tcp", h);
	expect("answer is 64 lower-case hex characters", strlen(h) == 64 && strspn(h, "0123456789abcdef") == 64);
	auth_mac_hex("s3cret", nonce, "127.0.0.1", 22, "tcp", h2);
	expect("same inputs give the same answer", !strcmp(h, h2));
	auth_mac_hex("s3cret", nonce2, "127.0.0.1", 22, "tcp", h2);
	expect("a different nonce gives a different answer (no replay)", strcmp(h, h2) != 0);
	auth_mac_hex("s3creT", nonce, "127.0.0.1", 22, "tcp", h2);
	expect("a different secret gives a different answer", strcmp(h, h2) != 0);
	auth_mac_hex("s3cret", nonce, "127.0.0.2", 22, "tcp", h2);
	expect("a different destination address is bound", strcmp(h, h2) != 0);
	auth_mac_hex("s3cret", nonce, "127.0.0.1", 23, "tcp", h2);
	expect("a different port is bound", strcmp(h, h2) != 0);
	auth_mac_hex("s3cret", nonce, "127.0.0.1", 22, "udp", h2);
	expect("a different protocol is bound", strcmp(h, h2) != 0);
	auth_mac_hex("s3cret", nonce, "127.0.0.1", 2, "2tcp", h2);
	auth_mac_hex("s3cret", nonce, "127.0.0.1", 22, "tcp", h3);
	expect("fields cannot be shifted into each other", strcmp(h2, h3) != 0);
	auth_mac_hex("a-secret-longer-than-sixty-four-characters-long-enough-to-be-hashed-first-xx", nonce, "127.0.0.1", 22, "tcp", h2);
	expect("a secret longer than the hash block works", strlen(h2) == 64 && strcmp(h, h2) != 0);

	/* the request line a client sends must not contain the secret */
	snprintf(line, sizeof(line), "%s %s %d %s\n", h, "127.0.0.1", 22, "tcp");
	expect("request line does not contain the secret", strstr(line, "s3cret") == NULL);

	/* challenge parsing */
	hex_encode(nonce, NONCE_LEN, h2);
	snprintf(chal, sizeof(chal), "vt1 %s", h2);
	expect("valid challenge parses", parse_challenge(chal, dec) == 0 && memcmp(dec, nonce, NONCE_LEN) == 0);
	snprintf(chal, sizeof(chal), "vt1 %.62s", h2);
	expect("short challenge rejected", parse_challenge(chal, dec) < 0);
	snprintf(chal, sizeof(chal), "vt1 %s00", h2);
	expect("long challenge rejected", parse_challenge(chal, dec) < 0);
	snprintf(chal, sizeof(chal), "vt2 %s", h2);
	expect("wrong version tag rejected", parse_challenge(chal, dec) < 0);
	snprintf(chal, sizeof(chal), "vt1 %.63sz", h2);
	expect("non-hex character rejected", parse_challenge(chal, dec) < 0);
	expect("an old-style reply is not a challenge", parse_challenge("ready", dec) < 0 && parse_challenge("", dec) < 0);

	/* randomness */
	expect("fill_random succeeds and varies", fill_random(nonce, NONCE_LEN) == 0 &&
		fill_random(nonce2, NONCE_LEN) == 0 && memcmp(nonce, nonce2, NONCE_LEN) != 0);
	{
		int zero = 1;

		for (i = 0; i < NONCE_LEN; i++)
			if (nonce[i])
				zero = 0;
		expect("random bytes are not all zero", !zero);
	}

	/* line reader */
	socketpair(AF_UNIX, SOCK_STREAM, 0, sv);
	send(sv[1], "hello\nPAYLOAD", 13, 0);
	expect("line is returned without the newline", recv_line(sv[0], line, sizeof(line), 2) == 5 && !strcmp(line, "hello"));
	{
		char rest[16] = { 0 };
		int n = recv(sv[0], rest, sizeof(rest), 0);

		expect("bytes after the newline stay in the socket", n == 7 && !memcmp(rest, "PAYLOAD", 7));
	}
	send(sv[1], "crlf\r\n", 6, 0);
	expect("CRLF is accepted", recv_line(sv[0], line, sizeof(line), 2) == 4 && !strcmp(line, "crlf"));
	send(sv[1], "no-newline-yet", 14, 0);
	expect("a line without a newline times out", recv_line(sv[0], line, sizeof(line), 1) == -1);
	close(sv[0]); close(sv[1]);

	socketpair(AF_UNIX, SOCK_STREAM, 0, sv);
	memset(line, 0, sizeof(line));
	{
		char big[600];

		memset(big, 'x', sizeof(big));
		big[sizeof(big) - 1] = '\n';
		send(sv[1], big, sizeof(big), 0);
		expect("a line longer than the buffer is refused", recv_line(sv[0], line, 100, 2) == -1);
	}
	close(sv[0]); close(sv[1]);

	socketpair(AF_UNIX, SOCK_STREAM, 0, sv);
	send(sv[1], "abc", 3, 0);
	close(sv[1]);
	expect("EOF before the newline is an error", recv_line(sv[0], line, sizeof(line), 2) == -1);
	close(sv[0]);

	printf("%s (%d failure%s)\n", failures ? "FAILED" : "ALL PASSED",
		failures, failures == 1 ? "" : "s");
	return failures ? 1 : 0;
}
