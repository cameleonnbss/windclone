/* WindClone — /bin/unixsocktest: exercice des sockets AF_UNIX.
 *
 *   unixsocktest pair
 *   unixsocktest errors <path>
 *   unixsocktest dgram-server <path> <count>
 *   unixsocktest dgram-client <path> <count>
 *   unixsocktest dgram-client-wait <path> <count>
 *   unixsocktest stream-server <path> <count>
 *   unixsocktest stream-client <path> <count>
 *
 * SPDX-License-Identifier: MIT
 */
#include "utools.h"

static int parse_int(const char *s)
{
    int v = 0;
    if (s == NULL)
        return 0;
    while (*s >= '0' && *s <= '9') {
        v = v * 10 + (*s - '0');
        s++;
    }
    return v;
}

static void put_num(const char *label, long v)
{
    char num[24];
    int n = 0;
    if (v < 0) {
        num[n++] = '-';
        v = -v;
    }
    char tmp[24];
    int tn = 0;
    if (v == 0)
        tmp[tn++] = '0';
    while (v > 0) {
        tmp[tn++] = (char)('0' + (v % 10));
        v /= 10;
    }
    while (tn > 0)
        num[n++] = tmp[--tn];
    num[n] = '\0';
    ut_err(label);
    ut_err(num);
    ut_err("\n");
}

static int fail(const char *why, long v)
{
    ut_err("unixsock: FAIL ");
    ut_err(why);
    ut_err(" ");
    put_num("", v);
    return 1;
}

static int has_sub(const char *hay, int n, const char *needle)
{
    int m = 0;
    while (needle[m])
        m++;
    if (m == 0 || n < m)
        return 0;
    for (int i = 0; i + m <= n; i++) {
        int k = 0;
        while (k < m && hay[i + k] == needle[k])
            k++;
        if (k == m)
            return 1;
    }
    return 0;
}

static int make_msg(char *out, int cap, const char *prefix, int i)
{
    int n = 0;
    while (prefix[n] && n < cap - 12) {
        out[n] = prefix[n];
        n++;
    }
    char num[16];
    int tn = 0;
    int v = i;
    if (v == 0)
        num[tn++] = '0';
    while (v > 0) {
        num[tn++] = (char)('0' + (v % 10));
        v /= 10;
    }
    while (tn > 0 && n < cap - 1)
        out[n++] = num[--tn];
    out[n] = '\0';
    return n;
}

static int do_pair(void)
{
    int bad = 0;
    int fds[2];
    struct wc_stat st;
    long r = wc_socketpair(WC_AF_UNIX, WC_SOCK_DGRAM, 0, fds);
    if (r < 0)
        return fail("socketpair dgram", r);
    const char *m = "pair-dgram";
    if (wc_send(fds[0], m, 10, 1000) != 10)
        bad = fail("pair dgram send", -1);
    char buf[64];
    long n = wc_recv(fds[1], buf, sizeof buf, 1000);
    if (n != 10 || !has_sub(buf, 10, m))
        bad = fail("pair dgram recv", n);
    wc_sock_close(fds[0]);
    wc_sock_close(fds[1]);

    r = wc_socketpair(WC_AF_UNIX, WC_SOCK_STREAM, 0, fds);
    if (r < 0)
        return fail("socketpair stream", r);
    for (int i = 0; i < 3; i++) {
        char msg[32];
        int len = make_msg(msg, sizeof msg, "p", i);
        if (wc_send(fds[0], msg, len, 1000) != len)
            bad = fail("pair stream send", i);
        n = wc_recv(fds[1], buf, sizeof buf, 1000);
        if (n != len || !has_sub(buf, (int)n, msg))
            bad = fail("pair stream recv", n);
    }
    if (wc_bind_path(fds[0], "/tmp/should-not-bind.sock") == 0)
        bad = fail("socketpair accepted bind? (should be AF_UNIX unnamed)", 0);
    else if (wc_lstat("/tmp/should-not-bind.sock", &st) == 0)
        bad = fail("socketpair bind left a path", 0);
    wc_sock_close(fds[0]);
    wc_sock_close(fds[1]);
    if (!bad)
        ut_err("unixsock: pair ok\n");
    return bad ? 1 : 0;
}

static int do_errors(const char *path)
{
    int bad = 0;
    struct wc_stat st;
    long s1 = wc_socket(WC_AF_UNIX, WC_SOCK_DGRAM, 0);
    if (s1 < 0)
        return fail("socket dgram", s1);
    long r = wc_bind_path(s1, path);
    if (r < 0)
        return fail("bind path", r);
    if (wc_lstat(path, &st) != 0 || st.type != WC_ENTRY_SOCK ||
        (st.mode & 0170000u) != WC_S_IFSOCK)
        bad = fail("lstat socket type", st.mode);

    long s2 = wc_socket(WC_AF_UNIX, WC_SOCK_DGRAM, 0);
    r = wc_bind_path(s2, path);
    if (r != WC_EADDRINUSE)
        bad = fail("bind EADDRINUSE", r);

    long s3 = wc_socket(WC_AF_UNIX, WC_SOCK_DGRAM, 0);
    r = wc_connect_path(s3, "/tmp/unixsock-none.sock", 0);
    if (r != WC_ECONNREFUSED)
        bad = fail("dgram ECONNREFUSED", r);

    long s4 = wc_socket(WC_AF_UNIX, WC_SOCK_STREAM, 0);
    r = wc_connect_path(s4, path, 0);
    if (r != WC_ECONNREFUSED)
        bad = fail("stream ECONNREFUSED", r);
    r = wc_connect_path(s4, "/tmp/unixsock-none.sock", 0);
    if (r != WC_ECONNREFUSED)
        bad = fail("stream missing ECONNREFUSED", r);

    wc_sock_close(s1);
    if (wc_lstat(path, &st) == 0)
        bad = fail("close kept path", 0);
    wc_sock_close(s2);
    wc_sock_close(s3);
    wc_sock_close(s4);
    if (!bad)
        ut_err("unixsock: errors ok\n");
    return bad ? 1 : 0;
}

static int do_dgram_server(const char *path, int count)
{
    long fd = wc_socket(WC_AF_UNIX, WC_SOCK_DGRAM, 0);
    if (fd < 0)
        return fail("server socket", fd);
    long r = wc_bind_path(fd, path);
    if (r < 0)
        return fail("server bind", r);
    ut_err("unixsock: dgram server ready\n");
    int got = 0;
    char buf[1200];
    for (int i = 0; i < count; i++) {
        long n = wc_recvfrom(fd, buf, sizeof buf - 1, 0, 6000);
        if (n <= 0) {
            wc_sock_close(fd);
            return fail("dgram recv", n);
        }
        buf[n] = '\0';
        got++;
    }
    wc_sock_close(fd);
    put_num("unixsock: dgram server got ", got);
    return got == count ? 0 : 1;
}

static int do_dgram_client(const char *path, int count, int wait_connect)
{
    long fd = wc_socket(WC_AF_UNIX, WC_SOCK_DGRAM, 0);
    if (fd < 0)
        return fail("client socket", fd);
    if (wait_connect) {
        long r = WC_ECONNREFUSED;
        for (int t = 0; t < 150; t++) {
            r = wc_connect_path(fd, path, 0);
            if (r == 0)
                break;
            if (r != WC_ECONNREFUSED) {
                wc_sock_close(fd);
                return fail("late connect", r);
            }
            wc_sleep(50);
        }
        if (r != 0) {
            wc_sock_close(fd);
            return fail("late connect timeout", r);
        }
        for (int i = 0; i < count; i++) {
            char msg[64];
            int len = make_msg(msg, sizeof msg, "late-", i);
            long sr = wc_send(fd, msg, len, 1000);
            if (sr != len) {
                wc_sock_close(fd);
                return fail("late send", sr);
            }
        }
        wc_sock_close(fd);
        put_num("unixsock: late writer sent ", count);
        return 0;
    }
    for (int i = 0; i < count; i++) {
        char msg[64];
        int len = make_msg(msg, sizeof msg, "msg-", i);
        long sr = wc_sendto_path(fd, path, msg, (unsigned long)len);
        if (sr != len) {
            wc_sock_close(fd);
            return fail("sendto_path", sr);
        }
    }
    wc_sock_close(fd);
    put_num("unixsock: dgram client sent ", count);
    return 0;
}

static int do_stream_server(const char *path, int count)
{
    long fd = wc_socket(WC_AF_UNIX, WC_SOCK_STREAM, 0);
    if (fd < 0)
        return fail("stream socket", fd);
    long r = wc_bind_path(fd, path);
    if (r < 0)
        return fail("stream bind", r);
    r = wc_listen(fd, 4);
    if (r < 0)
        return fail("stream listen", r);
    ut_err("unixsock: stream server ready\n");
    long c = wc_accept(fd, 0, 6000);
    if (c < 0) {
        wc_sock_close(fd);
        return fail("stream accept", c);
    }
    int echoed = 0;
    char line[256];
    int ll = 0;
    long deadline_tries = 3000;
    while (echoed < count && deadline_tries > 0) {
        char ch;
        long n = wc_recv(c, &ch, 1, 200);
        if (n > 0) {
            if (ch == '\n') {
                line[ll] = '\0';
                char reply[320];
                int rn = 0;
                const char *pre = "ack:";
                while (*pre && rn < (int)sizeof reply - 2)
                    reply[rn++] = *pre++;
                for (int i = 0; i < ll && rn < (int)sizeof reply - 2; i++)
                    reply[rn++] = line[i];
                reply[rn++] = '\n';
                long sr = wc_send(c, reply, rn, 1000);
                if (sr != rn) {
                    wc_sock_close(c);
                    wc_sock_close(fd);
                    return fail("stream echo send", sr);
                }
                echoed++;
                ll = 0;
            } else if (ll < (int)sizeof line - 1) {
                line[ll++] = ch;
            }
        } else if (n == 0) {
            break;
        } else if (n != WC_EAGAIN) {
            wc_sock_close(c);
            wc_sock_close(fd);
            return fail("stream server recv", n);
        } else {
            deadline_tries--;
        }
    }
    wc_sock_close(c);
    wc_sock_close(fd);
    put_num("unixsock: stream server echoed ", echoed);
    return echoed == count ? 0 : 1;
}

static int do_stream_client(const char *path, int count)
{
    long fd = wc_socket(WC_AF_UNIX, WC_SOCK_STREAM, 0);
    if (fd < 0)
        return fail("stream client socket", fd);
    long r = wc_connect_path(fd, path, 1000);
    if (r < 0) {
        wc_sock_close(fd);
        return fail("stream connect", r);
    }
    for (int i = 0; i < count; i++) {
        char msg[64];
        int len = make_msg(msg, sizeof msg, "stream-", i);
        msg[len++] = '\n';
        long sr = wc_send(fd, msg, len, 1000);
        if (sr != len) {
            wc_sock_close(fd);
            return fail("stream send", sr);
        }
    }
    char got[1024];
    int gn = 0;
    int replies = 0;
    int tries = 3000;
    while (replies < count && tries > 0) {
        char buf[128];
        long n = wc_recv(fd, buf, sizeof buf, 200);
        if (n > 0) {
            for (long i = 0; i < n && gn < (int)sizeof got - 1; i++) {
                if (buf[i] == '\n')
                    replies++;
                got[gn++] = buf[i];
            }
        } else if (n == 0) {
            break;
        } else if (n != WC_EAGAIN) {
            wc_sock_close(fd);
            return fail("stream recv", n);
        } else {
            tries--;
        }
    }
    got[gn] = '\0';
    wc_sock_close(fd);
    if (replies != count)
        return fail("stream replies", replies);
    if (!has_sub(got, gn, "ack:stream-0"))
        return fail("stream ack content", 0);
    put_num("unixsock: stream client got ", replies);
    return 0;
}

void _start(int argc, char **argv)
{
    if (argc < 2) {
        ut_err("usage: unixsocktest pair|errors|dgram-server|dgram-client|"
               "dgram-client-wait|stream-server|stream-client ...\n");
        wc_exit(2);
    }
    const char *mode = argv[1];
    int bad = 2;
    if (wc_streq(mode, "pair")) {
        bad = do_pair();
    } else if (wc_streq(mode, "errors") && argc >= 3) {
        bad = do_errors(argv[2]);
    } else if (wc_streq(mode, "dgram-server") && argc >= 4) {
        bad = do_dgram_server(argv[2], parse_int(argv[3]));
    } else if (wc_streq(mode, "dgram-client") && argc >= 4) {
        bad = do_dgram_client(argv[2], parse_int(argv[3]), 0);
    } else if (wc_streq(mode, "dgram-client-wait") && argc >= 4) {
        bad = do_dgram_client(argv[2], parse_int(argv[3]), 1);
    } else if (wc_streq(mode, "stream-server") && argc >= 4) {
        bad = do_stream_server(argv[2], parse_int(argv[3]));
    } else if (wc_streq(mode, "stream-client") && argc >= 4) {
        bad = do_stream_client(argv[2], parse_int(argv[3]));
    }
    if (bad == 0)
        ut_err("unixsock: step ok\n");
    wc_exit(bad ? 1 : 0);
}
