/*
 * Offline test of process_tunnel() (the TCP relay) using socketpair()s:
 *   a1 <-> a0   plays the local IP client / destination (inet_sock = a0)
 *   v1 <-> v0   plays the vsock peer                    (vsock_sock = v0)
 * The relay runs in a thread; the test plays both outer ends.
 *
 *   cc -g -O1 -fsanitize=address,undefined -DVERSION_STR='"test"' \
 *      -o /tmp/test_tcp_relay tests/test_tcp_relay.c -lpthread -lm \
 *      && /tmp/test_tcp_relay
 */
#define main vtunnel_main
#include "../src/vtunnel.c"
#undef main

static int failures;
static int a[2], v[2];

static void expect(const char *name, int ok)
{
	printf("%s  %s\n", ok ? "PASS" : "FAIL", name);
	if (!ok)
		failures++;
}

static void *relay_thread(void *arg)
{
	(void)arg;
	process_tunnel(a[0], v[0]);
	return NULL;
}

static int start(pthread_t *t)
{
	if (socketpair(AF_UNIX, SOCK_STREAM, 0, a) < 0 ||
			socketpair(AF_UNIX, SOCK_STREAM, 0, v) < 0)
		return -1;
	return pthread_create(t, NULL, relay_thread, NULL);
}

static void stop_all(void)
{
	close(a[0]); close(a[1]); close(v[0]); close(v[1]);
}

static void set_timeout(int fd, int secs)
{
	struct timeval tv = { secs, 0 };

	setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));
}

/* read until EOF (or timeout); returns bytes read, -1 on timeout/error */
static long read_all(int fd, unsigned char *buf, long cap)
{
	long got = 0;
	int r;

	set_timeout(fd, 5);
	for (;;) {
		r = recv(fd, buf + got, cap - got, 0);
		if (r < 0)
			return -1;
		if (r == 0)
			return got;
		got += r;
	}
}

struct xfer {
	int fd;
	unsigned char *data;
	long len;
};

static void *writer(void *arg)
{
	struct xfer *x = arg;

	send_all(x->fd, (char *)x->data, (int)x->len);
	shutdown(x->fd, SHUT_WR);
	return NULL;
}

int main(void)
{
	pthread_t t, w1, w2;
	unsigned char buf[64];
	long n;
	time_t t0;

	setvbuf(stdout, NULL, _IOLBF, 0);
	running = 1;
	verbose = 0;

	/* data flows both ways */
	start(&t);
	send(a[1], "to-vsock", 8, 0);
	set_timeout(v[1], 3);
	n = recv(v[1], buf, sizeof(buf), 0);
	expect("a -> v", n == 8 && memcmp(buf, "to-vsock", 8) == 0);
	send(v[1], "to-inet", 7, 0);
	set_timeout(a[1], 3);
	n = recv(a[1], buf, sizeof(buf), 0);
	expect("v -> a", n == 7 && memcmp(buf, "to-inet", 7) == 0);

	/* half-close: request, shutdown(WR), then the reply must still arrive */
	send(a[1], "REQUEST", 7, 0);
	shutdown(a[1], SHUT_WR);
	n = read_all(v[1], buf, sizeof(buf));
	expect("EOF from a is passed on to v (v sees data then EOF)", n == 7 && memcmp(buf, "REQUEST", 7) == 0);
	send(v[1], "RESPONSE", 8, 0);
	shutdown(v[1], SHUT_WR);
	n = read_all(a[1], buf, sizeof(buf));
	expect("reply still reaches a after a half-closed", n == 8 && memcmp(buf, "RESPONSE", 8) == 0);
	pthread_join(t, NULL);
	expect("relay returns when both directions are done", 1);
	stop_all();

	/* the other direction half-closes first */
	start(&t);
	send(v[1], "SERVER-FIRST", 12, 0);
	shutdown(v[1], SHUT_WR);
	n = read_all(a[1], buf, sizeof(buf));
	expect("EOF from v is passed on to a (a sees data then EOF)", n == 12 && memcmp(buf, "SERVER-FIRST", 12) == 0);
	send(a[1], "ACK", 3, 0);
	shutdown(a[1], SHUT_WR);
	n = read_all(v[1], buf, sizeof(buf));
	expect("reply still reaches v after v half-closed", n == 3 && memcmp(buf, "ACK", 3) == 0);
	pthread_join(t, NULL);
	stop_all();

	/* a full close on one side ends the relay once the other side finishes */
	start(&t);
	close(a[1]);
	n = read_all(v[1], buf, sizeof(buf));
	expect("full close of a is seen as EOF on v", n == 0);
	close(v[1]);
	pthread_join(t, NULL);
	expect("relay returns after both sides close", 1);
	close(a[0]); close(v[0]);

	/* 4 MiB in both directions at once, byte-exact */
	{
		long total = 4L * 1024 * 1024;
		unsigned char *d1 = malloc(total), *d2 = malloc(total);
		unsigned char *r1 = malloc(total), *r2 = malloc(total);
		struct xfer x1, x2;
		long i, g1, g2;

		for (i = 0; i < total; i++) {
			d1[i] = (unsigned char)(i * 31 + 7);
			d2[i] = (unsigned char)(i * 17 + 3);
		}
		start(&t);
		x1.fd = a[1]; x1.data = d1; x1.len = total;
		x2.fd = v[1]; x2.data = d2; x2.len = total;
		pthread_create(&w1, NULL, writer, &x1);	/* a -> v */
		pthread_create(&w2, NULL, writer, &x2);	/* v -> a */
		g2 = read_all(v[1], r1, total);
		g1 = read_all(a[1], r2, total);
		pthread_join(w1, NULL);
		pthread_join(w2, NULL);
		expect("4 MiB a -> v arrives byte-exact", g2 == total && memcmp(r1, d1, total) == 0);
		expect("4 MiB v -> a arrives byte-exact", g1 == total && memcmp(r2, d2, total) == 0);
		pthread_join(t, NULL);
		stop_all();
		free(d1); free(d2); free(r1); free(r2);
	}

	/* a bad descriptor used to make select() fail forever (busy loop) */
	{
		int p[2], q[2], bad;

		socketpair(AF_UNIX, SOCK_STREAM, 0, p);
		socketpair(AF_UNIX, SOCK_STREAM, 0, q);
		bad = p[0];
		close(p[0]);
		t0 = time(NULL);
		process_tunnel(bad, q[0]);
		expect("select() error returns instead of spinning", time(NULL) - t0 <= 2);
		close(p[1]); close(q[0]); close(q[1]);
	}

	printf("%s (%d failure%s)\n", failures ? "FAILED" : "ALL PASSED",
		failures, failures == 1 ? "" : "s");
	return failures ? 1 : 0;
}
