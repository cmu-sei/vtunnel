/*
 * Offline test of udp_server_relay() using socketpair()s instead of a network:
 *   vs[1] <-> vs[0]  stands in for the vsock stream (SOCK_STREAM)
 *   ds[1] <-> ds[0]  stands in for the connected UDP socket (SOCK_DGRAM)
 * The relay runs in a thread on vs[0]/ds[0]; the test plays both peers.
 *
 *   cc -g -O1 -fsanitize=address,undefined -DVERSION_STR='"test"' \
 *      -o /tmp/test_udp_relay tests/test_udp_relay.c -lpthread -lm \
 *      && /tmp/test_udp_relay
 */
#define main vtunnel_main
#include "../src/vtunnel.c"
#undef main

static int failures;
static int vs[2], ds[2];

static void expect(const char *name, int ok)
{
	printf("%s  %s\n", ok ? "PASS" : "FAIL", name);
	if (!ok)
		failures++;
}

static void *relay_thread(void *arg)
{
	(void)arg;
	udp_server_relay(ds[0], vs[0]);
	return NULL;
}

static int start(pthread_t *t)
{
	if (socketpair(AF_UNIX, SOCK_STREAM, 0, vs) < 0 ||
			socketpair(AF_UNIX, SOCK_DGRAM, 0, ds) < 0)
		return -1;
	return pthread_create(t, NULL, relay_thread, NULL);
}

/* read exactly n bytes from a stream, with a deadline */
static int read_n(int fd, unsigned char *buf, int n)
{
	int got = 0, r;
	struct timeval tv = { 3, 0 };

	setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));
	while (got < n) {
		r = recv(fd, buf + got, n - got, 0);
		if (r <= 0)
			return -1;
		got += r;
	}
	return got;
}

int main(void)
{
	pthread_t t;
	unsigned char *a = malloc(UDP_FRAME_BUF);
	unsigned char *b = malloc(UDP_FRAME_BUF);
	unsigned char *data = malloc(UDP_MAX_PAYLOAD);
	struct timeval tv = { 3, 0 };
	int n, i;
	time_t t0;

	setvbuf(stdout, NULL, _IOLBF, 0);
	running = 1;
	verbose = 0;
	udp_timeout = 60;
	for (i = 0; i < UDP_MAX_PAYLOAD; i++)
		data[i] = (unsigned char)(i * 13 + 1);

	expect("relay thread starts", start(&t) == 0);

	/* vsock frame -> UDP datagram */
	n = udp_frame_push(a, data, 700);
	send(vs[1], a, n, 0);
	setsockopt(ds[1], SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));
	n = recv(ds[1], b, UDP_MAX_PAYLOAD, 0);
	expect("frame becomes one datagram of the same bytes", n == 700 && memcmp(b, data, 700) == 0);

	/* UDP datagram -> vsock frame */
	send(ds[1], data + 5, 1234, 0);
	expect("datagram becomes a length-prefixed frame", read_n(vs[1], a, 2) == 2 &&
		((a[0] << 8) | a[1]) == 1234 && read_n(vs[1], a + 2, 1234) == 1234 &&
		memcmp(a + 2, data + 5, 1234) == 0);

	/* a frame delivered one byte at a time */
	n = udp_frame_push(a, data + 9, 50);
	for (i = 0; i < n; i++) {
		send(vs[1], a + i, 1, 0);
		usleep(2000);
	}
	n = recv(ds[1], b, UDP_MAX_PAYLOAD, 0);
	expect("byte-at-a-time frame still yields one datagram", n == 50 && memcmp(b, data + 9, 50) == 0);

	/* two frames in a single write keep their boundaries */
	n = udp_frame_push(a, data, 10);
	n += udp_frame_push(a + n, data + 100, 20);
	send(vs[1], a, n, 0);
	i = recv(ds[1], b, UDP_MAX_PAYLOAD, 0);
	expect("first of two frames is its own datagram", i == 10 && memcmp(b, data, 10) == 0);
	i = recv(ds[1], b, UDP_MAX_PAYLOAD, 0);
	expect("second of two frames is its own datagram", i == 20 && memcmp(b, data + 100, 20) == 0);

	/* zero-length datagram survives */
	send(ds[1], "", 0, 0);
	expect("empty datagram becomes a zero-length frame", read_n(vs[1], a, 2) == 2 && a[0] == 0 && a[1] == 0);

	/* large datagram */
	send(ds[1], data, 60000, 0);
	expect("60000 byte datagram relayed intact", read_n(vs[1], a, 2) == 2 &&
		((a[0] << 8) | a[1]) == 60000 && read_n(vs[1], a + 2, 60000) == 60000 &&
		memcmp(a + 2, data, 60000) == 0);

	/* closing the vsock side ends the relay */
	close(vs[1]);
	pthread_join(t, NULL);
	expect("relay returns when the vsock peer closes", 1);
	close(vs[0]); close(ds[0]); close(ds[1]);

	/* idle timeout ends the relay */
	udp_timeout = 1;
	start(&t);
	t0 = time(NULL);
	pthread_join(t, NULL);
	expect("relay returns after the idle timeout", time(NULL) - t0 >= 1 && time(NULL) - t0 <= 4);
	close(vs[0]); close(vs[1]); close(ds[0]); close(ds[1]);

	/* running = 0 ends the relay */
	udp_timeout = 60;
	start(&t);
	running = 0;
	pthread_join(t, NULL);
	expect("relay returns when the process is stopping", 1);
	close(vs[0]); close(vs[1]); close(ds[0]); close(ds[1]);

	free(a); free(b); free(data);
	printf("%s (%d failure%s)\n", failures ? "FAILED" : "ALL PASSED",
		failures, failures == 1 ? "" : "s");
	return failures ? 1 : 0;
}
