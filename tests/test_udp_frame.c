/*
 * Offline unit test for the UDP frame helpers (udp_frame_push/udp_frame_pop):
 * split reads, several frames in one read, zero-length and maximum datagrams.
 * No sockets, no network.
 *
 *   cc -g -O1 -fsanitize=address,undefined -DVERSION_STR='"test"' \
 *      -o /tmp/test_udp_frame tests/test_udp_frame.c -lpthread -lm \
 *      && /tmp/test_udp_frame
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
	unsigned char *buf = malloc(UDP_FRAME_BUF * 2);
	unsigned char *out = malloc(UDP_MAX_PAYLOAD);
	unsigned char *src = malloc(UDP_MAX_PAYLOAD);
	int len = 0, outlen = 0, n, i, ok;

	for (i = 0; i < UDP_MAX_PAYLOAD; i++)
		src[i] = (unsigned char)(i * 7 + 3);

	/* round trip */
	len = udp_frame_push(buf, (unsigned char *)"hello", 5);
	expect("push returns payload + 2", len == 7);
	expect("length prefix is big-endian", buf[0] == 0 && buf[1] == 5);
	expect("pop returns the frame", udp_frame_pop(buf, &len, out, &outlen) == 1);
	expect("payload intact", outlen == 5 && memcmp(out, "hello", 5) == 0);
	expect("buffer empty afterwards", len == 0);
	expect("pop on empty buffer", udp_frame_pop(buf, &len, out, &outlen) == 0);

	/* split reads: header alone, then payload in two parts */
	len = udp_frame_push(buf, src, 300);
	n = len;
	len = 1;
	expect("1 byte of header is not a frame", udp_frame_pop(buf, &len, out, &outlen) == 0);
	len = 2;
	expect("header only is not a frame", udp_frame_pop(buf, &len, out, &outlen) == 0);
	len = n - 1;
	expect("one byte short is not a frame", udp_frame_pop(buf, &len, out, &outlen) == 0);
	len = n;
	expect("complete frame pops", udp_frame_pop(buf, &len, out, &outlen) == 1 &&
		outlen == 300 && memcmp(out, src, 300) == 0 && len == 0);

	/* three frames in one buffer, with a partial fourth */
	len = 0;
	len += udp_frame_push(buf + len, src, 10);
	len += udp_frame_push(buf + len, src + 10, 0);
	len += udp_frame_push(buf + len, src + 20, 1400);
	n = udp_frame_push(buf + len, src + 5, 50);
	len += n - 7;			/* cut the fourth frame short */
	ok = udp_frame_pop(buf, &len, out, &outlen) && outlen == 10 &&
		memcmp(out, src, 10) == 0;
	expect("first of several frames", ok);
	ok = udp_frame_pop(buf, &len, out, &outlen) && outlen == 0;
	expect("zero-length datagram is a valid frame", ok);
	ok = udp_frame_pop(buf, &len, out, &outlen) && outlen == 1400 &&
		memcmp(out, src + 20, 1400) == 0;
	expect("third frame intact", ok);
	expect("partial fourth frame is kept, not returned", udp_frame_pop(buf, &len, out, &outlen) == 0 && len == n - 7);

	/* maximum size */
	len = udp_frame_push(buf, src, UDP_MAX_PAYLOAD);
	expect("65535 byte frame length", len == UDP_FRAME_BUF);
	expect("65535 byte payload round trip", udp_frame_pop(buf, &len, out, &outlen) == 1 &&
		outlen == UDP_MAX_PAYLOAD && memcmp(out, src, UDP_MAX_PAYLOAD) == 0 && len == 0);

	/* many frames, fed one byte at a time (worst-case stream splitting) */
	{
		int got = 0, fed = 0, total = 0;
		unsigned char *stream = malloc(4096);

		for (i = 0; i < 20; i++)
			total += udp_frame_push(stream + total, src + i, i * 3);
		len = 0;
		for (fed = 0; fed < total; fed++) {
			buf[len++] = stream[fed];
			while (udp_frame_pop(buf, &len, out, &outlen)) {
				if (outlen != got * 3 || memcmp(out, src + got, outlen))
					failures++;
				got++;
			}
		}
		expect("20 frames survive 1-byte reads", got == 20 && len == 0);
		free(stream);
	}

	free(buf);
	free(out);
	free(src);
	printf("%s (%d failure%s)\n", failures ? "FAILED" : "ALL PASSED",
		failures, failures == 1 ? "" : "s");
	return failures ? 1 : 0;
}
