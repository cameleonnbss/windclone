/* Real-time range streaming for separate DASH video + audio streams.
 * Included by vidplay_embed.c after the shared playback helpers. Media is
 * fetched on demand in HTTP Range chunks. Compressed video samples live in a
 * small circular ring (vb_ring, 512 KiB) and decoded AAC samples in a PCM ring
 * (inside vb_hdr, ~5.9 s at 44.1 kHz). The pending box buffers also live inside
 * the existing vb_hdr array, so no large BSS is added. */
#define SP_CHUNK       262144UL
#define SP_VPEND_OFF   0UL
#define SP_APEND_OFF   524288UL
#define SP_APCM_OFF    1048576UL
#define SP_PEND_CAP    524288UL
#define SP_APCM_CAP    524288UL      /* int16 samples ~11.9 s at 44100 Hz */
#define SP_VS_CAP      (1UL << 19)   /* 512 KiB compressed video ring */
#define SP_VS_DESC     256
#define SP_FEED_BLOCK  11025U        /* 0.5 s at 22050 Hz output */
#define SP_LAG_MS      300UL
#define SP_AHEAD_MS    4000UL

struct sp_stream {
    const char *url;
    uint64_t next_off;
    unsigned long long fetched;
    unsigned long pend_len;
    unsigned char *pend;
    unsigned long pend_cap;
    int eof, err, fragments, http_code, chunks;
};

struct sp_vdesc {
    uint32_t pos;
    uint32_t size;
    uint32_t pts_ms;
};

static struct sp_stream sp_v, sp_a;
static unsigned char *sp_vpend, *sp_apend;
static int16_t *sp_apcm;
static struct sp_vdesc sp_vd[SP_VS_DESC];
static int sp_vs_head, sp_vs_tail, sp_vs_count;
static uint32_t sp_vs_w, sp_vs_used;
static uint64_t sp_v_pts_tick;
static uint32_t sp_v_timescale = 1;
static uint32_t sp_aw, sp_ar, sp_alen;
static uint64_t sp_a_next;
static uint64_t sp_a_decoded_total, sp_a_skipped, sp_a_frames;
static uint64_t sp_a_skipped_until;
static uint64_t sp_a_queued_out;
static unsigned sp_a_rate = 44100;
static unsigned sp_a_out_rate = 22050;
static int sp_a_step = 2;
static aac_decoder_t sp_aac;
static uint64_t sp_images_decoded, sp_images_shown;
static int sp_audio_absent;

static unsigned sp_put_u64(char *out, unsigned n, unsigned long long v, unsigned cap)
{
    char d[24]; unsigned k = 0;
    if (v == 0) d[k++] = '0';
    while (v > 0 && k < sizeof d) { d[k++] = (char)('0' + (v % 10)); v /= 10; }
    while (k > 0 && n + 1 < cap) out[n++] = d[--k];
    return n;
}

static void sp_log_range(const char *what, int code, uint64_t start,
                         unsigned long got, unsigned long long total)
{
    unsigned n = app_str(logline, 0, "vidplay: range ", sizeof logline);
    n = app_str(logline, n, what, sizeof logline);
    n = app_str(logline, n, " http=", sizeof logline);
    n = sp_put_u64(logline, n, (unsigned long long)(code < 0 ? 0 : code), sizeof logline);
    n = app_str(logline, n, " start=", sizeof logline);
    n = sp_put_u64(logline, n, start, sizeof logline);
    n = app_str(logline, n, " bytes=", sizeof logline);
    n = sp_put_u64(logline, n, got, sizeof logline);
    n = app_str(logline, n, " total=", sizeof logline);
    n = sp_put_u64(logline, n, total, sizeof logline);
    logline_emit(n);
}

static void sp_pend_drop(struct sp_stream *s, unsigned long n)
{
    if (n > s->pend_len) n = s->pend_len;
    if (n < s->pend_len) {
        unsigned long i;
        for (i = 0; i + n < s->pend_len; i++)
            s->pend[i] = s->pend[i + n];
    }
    s->pend_len -= n;
}

/* Ring-3 time spent per phase, in 100 Hz ticks. Diagnostic only: the stats
 * line prints them so a slow stream shows where the CPU budget goes. */
static uint64_t sp_prof_decode, sp_prof_emit, sp_prof_audio, sp_prof_fetch, sp_prof_proc;

/* Kernel read() copies need present pages: touch each chunk of the
 * demand-paged mmap buffer before reading (same rule as read_big in the
 * browser). Without this a fresh player process reads 0 bytes. */
static long sp_read_big(long fd, unsigned char *buf, unsigned long cap)
{
    unsigned long n = 0;
    while (n < cap) {
        unsigned long chunk = 4096UL - (n & 4095UL);
        if (chunk > cap - n) chunk = cap - n;
        buf[n] = 0;
        long got = wc_read(fd, buf + n, (long)chunk);
        if (got <= 0) break;
        n += (unsigned long)got;
    }
    return (long)n;
}

static int sp_wait_idle(void)
{
    /* Sleep between polls instead of spinning in ring 3: the kernel pumps
     * the transfer from its idle loop (net_visit), while a busy yield loop
     * was charged the per-process CPU budget and got long videos killed. */
    uint64_t t0 = wc_ticks();
    while (wc_net_busy()) {
        if (wc_ticks() - t0 > 9000ULL) return -1;
        wc_sleep(1);
    }
    return 0;
}

static int sp_fetch_chunk(struct sp_stream *s, const char *what)
{
    unsigned long room = s->pend_cap - s->pend_len;
    if (room < 4096) return 0;
    unsigned long want = SP_CHUNK;
    if (want > room) want = room;
    uint64_t start = s->next_off;
    uint64_t end = start + (uint64_t)want - 1;
    if (sp_wait_idle() != 0) return -1;
    long r = wc_fetch_range(s->url, is_https_url(s->url) ? 1 : 0, start, end);
    if (r < 0) { s->err = (int)r; s->eof = 1; return -1; }
    if (sp_wait_idle() != 0) return -1;
    struct wc_net_status st;
    int code = 0;
    if (wc_net_status(&st) == 0) code = st.http_code;
    long fd = wc_open(NET_FETCHED);
    long got = 0;
    if (fd >= 0) {
        unsigned long room2 = s->pend_cap - s->pend_len;
        if (want > room2) want = room2;
        got = sp_read_big(fd, s->pend + s->pend_len, want);
        wc_close(fd);
    }
    if (got <= 0 || code == 416 || code >= 400 || (code != 200 && code != 206)) {
        sp_log_range(what, code, start, got > 0 ? (unsigned long)got : 0, s->fetched);
        s->eof = 1;
        if (code >= 400 && code != 416) s->err = code;
        return 0;
    }
    if (code == 200 && start > 0) {
        log_str("vidplay: range ignored by server (HTTP 200)", "");
        s->err = 200;
        s->eof = 1;
        return -1;
    }
    s->http_code = code;
    s->pend_len += (unsigned long)got;
    s->next_off += (uint64_t)got;
    s->fetched += (unsigned long long)got;
    s->chunks++;
    sp_log_range(what, code, start, (unsigned long)got, s->fetched);
    if ((unsigned long)got < want) s->eof = 1;
    return (int)got;
}

static long sp_read_initial_vb(const char *u, int *code_out, const char *what)
{
    if (sp_wait_idle() != 0) return -1;
    long r = wc_fetch_range(u, is_https_url(u) ? 1 : 0, 0, SP_CHUNK - 1);
    if (r < 0) return -1;
    if (sp_wait_idle() != 0) return -1;
    struct wc_net_status st;
    int code = 0;
    if (wc_net_status(&st) == 0) code = st.http_code;
    if (code_out) *code_out = code;
    long fd = wc_open(NET_FETCHED);
    long got = 0;
    if (fd >= 0) {
        got = sp_read_big(fd, (unsigned char *)vb_hdr, SP_CHUNK);
        wc_close(fd);
    }
    if (got <= 0 || code >= 400 || (code != 200 && code != 206)) {
        sp_log_range(what, code, 0, got > 0 ? (unsigned long)got : 0, 0);
        return -1;
    }
    vb_hdr_len = (unsigned long)got;
    vb_total = (unsigned long)got;
    vb_ring_base = 0; vb_ring_len = 0; vb_drop = 0;
    return got;
}

/* --- streaming video ring --- */
static int sp_vs_push(const unsigned char *data, uint32_t sz, uint32_t dur)
{
    if (sz == 0 || sz > SP_VS_CAP) return 0;
    if (SP_VS_CAP - sp_vs_used < sz || sp_vs_count >= SP_VS_DESC) return 0;
    /* Copy the NAL in at most two memcpy runs (ring wrap) instead of one
     * modulo per byte: the copy runs for every frame of the video. */
    {
        uint32_t first = sz;
        if (first > (uint32_t)(SP_VS_CAP - sp_vs_w)) first = (uint32_t)(SP_VS_CAP - sp_vs_w);
        memcpy(vb_ring + sp_vs_w, data, first);
        if (first < sz) memcpy(vb_ring, data + first, sz - first);
    }
    sp_vs_w = (sp_vs_w + sz) % SP_VS_CAP;
    sp_vs_used += sz;
    uint32_t pts = sp_v_timescale ? (uint32_t)(sp_v_pts_tick * 1000ULL / sp_v_timescale) : 0;
    sp_vd[sp_vs_tail].pos = (sp_vs_w + SP_VS_CAP - sz) % SP_VS_CAP;
    sp_vd[sp_vs_tail].size = sz;
    sp_vd[sp_vs_tail].pts_ms = pts;
    sp_vs_tail = (sp_vs_tail + 1) % SP_VS_DESC;
    sp_vs_count++;
    if (dur == 0) {
        dur = sp_v_timescale / (v_fps > 0 ? (unsigned)v_fps : 24u);
        if (dur == 0) dur = 1;
    }
    sp_v_pts_tick += dur;
    return 1;
}

/* --- streaming audio PCM ring --- */
static int sp_audio_push_pcm(const int16_t *pcm, int n)
{
    if (n <= 0) return 0;
    if (SP_APCM_CAP - sp_alen < (uint32_t)n) return 0;
    {
        uint32_t first = (uint32_t)n;
        if (first > (uint32_t)(SP_APCM_CAP - sp_aw)) first = (uint32_t)(SP_APCM_CAP - sp_aw);
        memcpy(sp_apcm + sp_aw, pcm, first * sizeof(int16_t));
        if (first < (uint32_t)n)
            memcpy(sp_apcm, pcm + first, ((uint32_t)n - first) * sizeof(int16_t));
        sp_aw = (sp_aw + (uint32_t)n) % (uint32_t)SP_APCM_CAP;
    }
    sp_alen += (uint32_t)n;
    sp_a_decoded_total += (unsigned long long)n;
    return 1;
}

static int sp_audio_decode_sample(const unsigned char *data, int abytes)
{
    static int16_t pcm_out[4096];
    static unsigned char adts_buf[4096];
    if (abytes <= 0 || abytes > 4089) return 0;
    int frame_len = 7 + abytes;
    int sr_idx = 4;
    if (sp_a_rate >= 96000) sr_idx = 0;
    else if (sp_a_rate >= 88200) sr_idx = 1;
    else if (sp_a_rate >= 64000) sr_idx = 2;
    else if (sp_a_rate >= 48000) sr_idx = 3;
    else if (sp_a_rate >= 44100) sr_idx = 4;
    else if (sp_a_rate >= 32000) sr_idx = 5;
    else if (sp_a_rate >= 24000) sr_idx = 6;
    else if (sp_a_rate >= 22050) sr_idx = 7;
    else if (sp_a_rate >= 16000) sr_idx = 8;
    else if (sp_a_rate >= 12000) sr_idx = 9;
    else if (sp_a_rate >= 11025) sr_idx = 10;
    else sr_idx = 11;
    adts_buf[0] = 0xFF;
    adts_buf[1] = 0xF1;
    adts_buf[2] = (unsigned char)((1 << 6) | (sr_idx << 2) | (1 >> 2));
    adts_buf[3] = (unsigned char)(((1 & 3) << 6) | ((frame_len >> 11) & 0x03));
    adts_buf[4] = (unsigned char)((frame_len >> 3) & 0xFF);
    adts_buf[5] = (unsigned char)(((frame_len & 7) << 5) | 0x1F);
    adts_buf[6] = 0xFC;
    for (int i = 0; i < abytes; i++) adts_buf[7 + i] = data[i];
    int n = aac_decode_frame(&sp_aac, adts_buf, 7 + abytes, pcm_out, 4096);
    if (n > 0) {
        sp_a_frames++;
        if (!sp_audio_push_pcm(pcm_out, n)) return 0;
    }
    return 1;
}

/* Parse tfhd/trun boxes of a moof. With emit=0 only sum sizes/count and first
 * duration; with emit=1 push each sample (video ring or AAC decoder). */
static void sp_scan_moof(const unsigned char *base, unsigned long moff,
                         unsigned long moff_len, int want_video, int emit,
                         unsigned long *tot_sz, unsigned long *tot_cnt,
                         uint32_t *dur_out)
{
    unsigned long end = moff + moff_len;
    unsigned long q = moff + 8;      /* descend into moof children */
    uint32_t typ;
    unsigned long pay, plen;
    while (box_next(base, &q, end, &typ, &pay, &plen)) {
        if (!fourcc_is(typ, "traf")) continue;
        unsigned long r = pay, rend = pay + plen;
        uint32_t def_dur = 0, def_sz = 0;
        unsigned long data_base = moff;
        unsigned long tpay, tlen;
        uint32_t ttyp;
        while (box_next(base, &r, rend, &ttyp, &tpay, &tlen)) {
            if (fourcc_is(ttyp, "tfhd") && tlen >= 8) {
                uint32_t fl = (uint32_t)be32(base + tpay) & 0xFFFFFFU;
                unsigned long s = tpay + 8;
                if (fl & 0x000001U) {
                    if (s + 8 <= tpay + tlen) s += 8;
                }
                if (fl & 0x000002U) s += 4;
                if (fl & 0x000008U) {
                    if (s + 4 <= tpay + tlen) def_dur = (uint32_t)be32(base + s);
                    s += 4;
                }
                if (fl & 0x000010U) {
                    if (s + 4 <= tpay + tlen) def_sz = (uint32_t)be32(base + s);
                    s += 4;
                }
                if (fl & 0x000020U) s += 4;
            } else if (fourcc_is(ttyp, "trun") && tlen >= 8) {
                uint32_t fl = (uint32_t)be32(base + tpay) & 0xFFFFFFU;
                unsigned long s = tpay + 4;
                uint32_t cnt = (uint32_t)be32(base + s); s += 4;
                long doff = 0;
                if (fl & 0x000001U) {
                    if (s + 4 > tpay + tlen) break;
                    doff = (long)(int32_t)(uint32_t)be32(base + s); s += 4;
                }
                if (fl & 0x000004U) s += 4;
                unsigned long off = doff ? (unsigned long)((long)moff + doff) : data_base;
                for (uint32_t i = 0; i < cnt; i++) {
                    uint32_t dur = def_dur, sz = def_sz;
                    if (fl & 0x000100U) {
                        if (s + 4 > tpay + tlen) break;
                        dur = (uint32_t)be32(base + s); s += 4;
                    }
                    if (fl & 0x000200U) {
                        if (s + 4 > tpay + tlen) break;
                        sz = (uint32_t)be32(base + s); s += 4;
                    }
                    if (fl & 0x000400U) s += 4;
                    if (fl & 0x000800U) s += 4;
                    if (tot_cnt) (*tot_cnt)++;
                    if (tot_sz) *tot_sz += sz;
                    if (dur_out && *dur_out == 0 && dur > 0) *dur_out = dur;
                    if (emit) {
                        unsigned long lim = want_video ? sp_v.pend_len : sp_a.pend_len;
                        if (off + sz <= lim && off + sz > off) {
                            if (want_video)
                                (void)sp_vs_push(base + off, sz, dur);
                            else
                                (void)sp_audio_decode_sample(base + off, (int)sz);
                        }
                    }
                    off += sz;
                }
            }
        }
    }
}

static void sp_process_video(void)
{
    while (sp_v.pend_len >= 8) {
        const unsigned char *b = sp_v.pend;
        uint64_t sz = be32(b);
        uint32_t typ = (uint32_t)be32(b + 4);
        if (sz == 1) {
            if (sp_v.pend_len < 16) break;
            sz = ((uint64_t)be32(b + 8) << 32) | be32(b + 12);
        }
        if (sz < 8 || sz > sp_v.pend_cap) {
            log_str("vidplay: stream bad video box", "");
            sp_v.err = 1; sp_v.eof = 1; break;
        }
        if (sp_v.pend_len < sz) break;
        if (fourcc_is(typ, "moof")) {
            if (sp_v.pend_len < sz + 8) break;
            uint64_t msz = be32(b + sz);
            uint32_t mt = (uint32_t)be32(b + sz + 4);
            if (!fourcc_is(mt, "mdat")) { sp_pend_drop(&sp_v, (unsigned long)sz); continue; }
            if (msz < 8 || sz + msz > sp_v.pend_cap) {
                log_str("vidplay: stream bad video mdat", "");
                sp_v.err = 1; sp_v.eof = 1; break;
            }
            if (sp_v.pend_len < sz + msz) break;
            unsigned long tsz = 0, tcnt = 0; uint32_t dur = 0;
            sp_scan_moof(b, 0, (unsigned long)sz, 1, 0, &tsz, &tcnt, &dur);
            if (SP_VS_CAP - sp_vs_used < tsz || SP_VS_DESC - sp_vs_count <= (int)tcnt)
                break;
            sp_scan_moof(b, 0, (unsigned long)sz, 1, 1, 0, 0, 0);
            if (v_fps <= 0 && dur > 0 && sp_v_timescale > 0) {
                v_fps = (int)((sp_v_timescale + dur / 2) / dur);
                if (v_fps < 1) v_fps = 1;
                if (v_fps > 60) v_fps = 60;
            }
            sp_pend_drop(&sp_v, (unsigned long)(sz + msz));
            sp_v.fragments++;
        } else {
            sp_pend_drop(&sp_v, (unsigned long)sz);
        }
    }
}

static void sp_process_audio(void)
{
    while (sp_a.pend_len >= 8) {
        const unsigned char *b = sp_a.pend;
        uint64_t sz = be32(b);
        uint32_t typ = (uint32_t)be32(b + 4);
        if (sz == 1) {
            if (sp_a.pend_len < 16) break;
            sz = ((uint64_t)be32(b + 8) << 32) | be32(b + 12);
        }
        if (sz < 8 || sz > sp_a.pend_cap) {
            log_str("vidplay: stream bad audio box", "");
            sp_a.err = 1; sp_a.eof = 1; break;
        }
        if (sp_a.pend_len < sz) break;
        if (fourcc_is(typ, "moof")) {
            if (sp_a.pend_len < sz + 8) break;
            uint64_t msz = be32(b + sz);
            uint32_t mt = (uint32_t)be32(b + sz + 4);
            if (!fourcc_is(mt, "mdat")) { sp_pend_drop(&sp_a, (unsigned long)sz); continue; }
            if (msz < 8 || sz + msz > sp_a.pend_cap) {
                log_str("vidplay: stream bad audio mdat", "");
                sp_a.err = 1; sp_a.eof = 1; break;
            }
            if (sp_a.pend_len < sz + msz) break;
            unsigned long tsz = 0, tcnt = 0; uint32_t dur = 0;
            sp_scan_moof(b, 0, (unsigned long)sz, 0, 0, &tsz, &tcnt, &dur);
            if (SP_APCM_CAP - sp_alen < tcnt * 1024UL + 64UL) break;
            sp_scan_moof(b, 0, (unsigned long)sz, 0, 1, 0, 0, 0);
            sp_pend_drop(&sp_a, (unsigned long)(sz + msz));
            sp_a.fragments++;
        } else {
            sp_pend_drop(&sp_a, (unsigned long)sz);
        }
    }
}

static int sp_video_decode_front(int *pts_out)
{
    static unsigned char sbuf[65536];
    while (sp_vs_count > 0) {
        struct sp_vdesc *d = &sp_vd[sp_vs_head];
        if (d->size == 0 || d->size > 65536) return -1;
        {
            uint32_t pos = d->pos % (uint32_t)SP_VS_CAP;
            uint32_t first = d->size;
            if (first > (uint32_t)SP_VS_CAP - pos) first = (uint32_t)SP_VS_CAP - pos;
            memcpy(sbuf, vb_ring + pos, first);
            if (first < d->size) memcpy(sbuf + first, vb_ring, d->size - first);
        }
        /* YouTube H.264 samples may be metadata only (SEI type 6, AUD type 9):
         * skip them until a sample carries a VCL slice (types 1 or 5). */
        int has_vcl = 0, has_idr = 0;
        unsigned types_mask = 0;
        {
            unsigned p = 0;
            int nls = h264_nal_len;
            int seen = 0;
            while (p + (unsigned)nls <= d->size) {
                unsigned nl = 0;
                for (int q = 0; q < nls; q++) nl = (nl << 8) | sbuf[p + q];
                p += (unsigned)nls;
                if (nl == 0 || p + nl > d->size) break;
                int t = sbuf[p] & 0x1f;
                if (seen < 16) types_mask |= 1U << t;
                seen++;
                if (t == 1 || t == 5) has_vcl = 1;
                if (t == 5) has_idr = 1;
                p += nl;
            }
        }
        if (!has_vcl || (sp_images_decoded == 0 && !has_idr)) {
            if (types_mask) { /* keep trying later samples */ }
            sp_vs_head = (sp_vs_head + 1) % SP_VS_DESC;
            sp_vs_count--;
            sp_vs_used -= d->size;
            continue;
        }
        int w = 0, h = 0;
        int r = h264_decode_frame(sbuf, (int)d->size, h264_nal_len, rgb,
                                  (int)VP_RGB_BYTES, JPEG_MAX_W, JPEG_MAX_H, &w, &h);
        if (r != JPEG_OK) {
            unsigned n = app_str(logline, 0, "vidplay: stream decode failed code ", sizeof logline);
            n = sp_put_u64(logline, n, (unsigned long long)(r < 0 ? -r : r), sizeof logline);
            n = app_str(logline, n, " size=", sizeof logline);
            n = sp_put_u64(logline, n, d->size, sizeof logline);
            n = app_str(logline, n, " nal=", sizeof logline);
            n = sp_put_u64(logline, n, (unsigned long long)(h264_nal_len >= 4 ? ((sbuf[0] << 24) | (sbuf[1] << 16) | (sbuf[2] << 8) | sbuf[3]) : sbuf[0]), sizeof logline);
            n = app_str(logline, n, " type=", sizeof logline);
            n = sp_put_u64(logline, n, (unsigned long long)(sbuf[h264_nal_len] & 0x1f), sizeof logline);
            n = app_str(logline, n, " count=", sizeof logline);
            n = sp_put_u64(logline, n, (unsigned long long)sp_vs_count, sizeof logline);
            n = app_str(logline, n, " sps=", sizeof logline);
            n = sp_put_u64(logline, n, (unsigned long long)sps_pps_nal_cnt, sizeof logline);
            n = app_str(logline, n, " types=", sizeof logline);
            n = sp_put_u64(logline, n, (unsigned long long)types_mask, sizeof logline);
            logline_emit(n);
            return -1;
        }
        if (v_w == 0) { v_w = w; v_h = h; }
        if (pts_out) *pts_out = (int)d->pts_ms;
        sp_vs_head = (sp_vs_head + 1) % SP_VS_DESC;
        sp_vs_count--;
        sp_vs_used -= d->size;
        return 0;
    }
    return -1;
}

static void sp_audio_consume(uint32_t n)
{
    if (n > sp_alen) n = sp_alen;
    sp_ar = (sp_ar + n) % SP_APCM_CAP;
    sp_alen -= n;
    sp_a_next += n;
}

static void sp_audio_pump(uint64_t play_ms)
{
    if (sp_audio_absent || sp_a_rate == 0) return;
    uint64_t target = play_ms * (uint64_t)sp_a_rate / 1000ULL;
    /* If decoded audio has fallen behind the video clock, drop samples to
     * catch up instead of waiting. */
    if (target > sp_a_next + (uint64_t)SP_LAG_MS * sp_a_rate / 1000ULL) {
        if (target > sp_a_skipped_until) sp_a_skipped_until = target;
    }
    if (sp_a_skipped_until > sp_a_next && sp_alen > 0) {
        uint64_t want = sp_a_skipped_until - sp_a_next;
        uint32_t drop = want > sp_alen ? sp_alen : (uint32_t)want;
        sp_audio_consume(drop);
        sp_a_skipped += drop;
    }
    int kp = (int)wc_audio_pcm16_pos();
    uint64_t played_out = kp > 0 ? (uint64_t)kp : 0;
    uint64_t ahead_out = sp_a_queued_out > played_out ? sp_a_queued_out - played_out : 0;
    uint64_t ahead_limit = (uint64_t)sp_a_out_rate * 5ULL; /* 5 s queued in kernel */
    while (sp_alen > 0 && ahead_out < ahead_limit) {
        uint32_t out_len = SP_FEED_BLOCK;
        uint64_t max_out = ahead_limit - ahead_out;
        if (out_len > max_out) out_len = (uint32_t)max_out;
        if (out_len == 0) break;
        uint32_t in_block = out_len * (uint32_t)sp_a_step;
        if (in_block > sp_alen) {
            out_len = sp_alen / (uint32_t)sp_a_step;
            in_block = out_len * (uint32_t)sp_a_step;
        }
        if (out_len == 0) break;
        static int16_t fbuf[SP_FEED_BLOCK];
        int gain = vp_gain();
        for (uint32_t j = 0; j < out_len; j++) {
            long v = (long)sp_apcm[(sp_ar + (uint32_t)j * (uint32_t)sp_a_step) % SP_APCM_CAP] * gain / 100;
            if (v > 32767) v = 32767;
            if (v < -32768) v = -32768;
            fbuf[j] = (int16_t)v;
        }
        long ar = wc_audio_pcm16_append(fbuf, out_len, sp_a_out_rate);
        if (ar < 0) {
            sp_audio_absent = 1;
            log_str("vidplay: stream audio queue unavailable", "");
            break;
        }
        sp_audio_consume(in_block);
        sp_a_queued_out += out_len;
        ahead_out += out_len;
    }
}

static void sp_log_stats(const char *tag, uint64_t play_ms, uint64_t start_tick)
{
    int kp = (int)wc_audio_pcm16_pos();
    uint64_t played_out = kp > 0 ? (uint64_t)kp : 0;
    uint64_t audio_samples = played_out * (uint64_t)sp_a_step;
    unsigned vbuf = v_fps > 0 ? (unsigned)((unsigned long)sp_vs_count * 1000UL / (unsigned long)v_fps) : 0;
    unsigned abuf = sp_a_rate ? (unsigned)((uint64_t)sp_alen * 1000ULL / sp_a_rate) : 0;
    unsigned n = app_str(logline, 0, "vidplay: stream ", sizeof logline);
    n = app_str(logline, n, tag, sizeof logline);
    n = app_str(logline, n, " pos_ms=", sizeof logline);
    n = sp_put_u64(logline, n, play_ms, sizeof logline);
    n = app_str(logline, n, " images=", sizeof logline);
    n = sp_put_u64(logline, n, sp_images_shown, sizeof logline);
    n = app_str(logline, n, " decoded=", sizeof logline);
    n = sp_put_u64(logline, n, sp_images_decoded, sizeof logline);
    n = app_str(logline, n, " audio_samples=", sizeof logline);
    n = sp_put_u64(logline, n, audio_samples, sizeof logline);
    n = app_str(logline, n, " audio_skipped=", sizeof logline);
    n = sp_put_u64(logline, n, sp_a_skipped, sizeof logline);
    n = app_str(logline, n, " audio_decoded=", sizeof logline);
    n = sp_put_u64(logline, n, sp_a_decoded_total, sizeof logline);
    n = app_str(logline, n, " vbuf_ms=", sizeof logline);
    n = sp_put_u64(logline, n, vbuf, sizeof logline);
    n = app_str(logline, n, " abuf_ms=", sizeof logline);
    n = sp_put_u64(logline, n, abuf, sizeof logline);
    n = app_str(logline, n, " bytes_v=", sizeof logline);
    n = sp_put_u64(logline, n, sp_v.fetched, sizeof logline);
    n = app_str(logline, n, " bytes_a=", sizeof logline);
    n = sp_put_u64(logline, n, sp_a.fetched, sizeof logline);
    n = app_str(logline, n, " elapsed_ms=", sizeof logline);
    n = sp_put_u64(logline, n, (unsigned long long)(wc_ticks() - start_tick) * 10ULL, sizeof logline);
    n = app_str(logline, n, " prof_decode=", sizeof logline);
    n = sp_put_u64(logline, n, sp_prof_decode, sizeof logline);
    n = app_str(logline, n, " prof_emit=", sizeof logline);
    n = sp_put_u64(logline, n, sp_prof_emit, sizeof logline);
    n = app_str(logline, n, " prof_audio=", sizeof logline);
    n = sp_put_u64(logline, n, sp_prof_audio, sizeof logline);
    n = app_str(logline, n, " prof_proc=", sizeof logline);
    n = sp_put_u64(logline, n, sp_prof_proc, sizeof logline);
    n = app_str(logline, n, " prof_fetch=", sizeof logline);
    n = sp_put_u64(logline, n, sp_prof_fetch, sizeof logline);
    /* CPU ticks charged to this task (limit 6000): shows how much of the
     * per-process budget a stream has spent, whichever program plays it. */
    {
        struct wc_proc_info pinfo;
        if (wc_proc_info(0, &pinfo) == 0) {
            n = app_str(logline, n, " cpu_ticks=", sizeof logline);
            n = sp_put_u64(logline, n, pinfo.cpu_ticks, sizeof logline);
        }
    }
    logline_emit(n);
}

static int vp_stream_play(const char *vurl, const char *aurl)
{
    /* Allocate the shared header/ring buffers on first use: a fresh player
     * process that plays a split stream directly has not called vb_init()
     * yet (the range reader writes into vb_hdr). */
    if (!vb_hdr || !vb_ring) vb_init();
    if (!vb_ok) {
        log_str("vidplay: stream buffer allocation failed", "");
        return -1;
    }
    sp_vpend = (unsigned char *)vb_hdr + SP_VPEND_OFF;
    sp_apend = (unsigned char *)vb_hdr + SP_APEND_OFF;
    sp_apcm = (int16_t *)(void *)((unsigned char *)vb_hdr + SP_APCM_OFF);
    for (unsigned q = 0; q < sizeof sp_v; q++) ((unsigned char *)&sp_v)[q] = 0;
    for (unsigned q = 0; q < sizeof sp_a; q++) ((unsigned char *)&sp_a)[q] = 0;
    sp_v.pend = sp_vpend; sp_v.pend_cap = SP_PEND_CAP; sp_v.url = vurl;
    sp_a.pend = sp_apend; sp_a.pend_cap = SP_PEND_CAP; sp_a.url = aurl;
    sp_vs_head = sp_vs_tail = sp_vs_count = 0;
    sp_vs_w = 0; sp_vs_used = 0; sp_v_pts_tick = 0;
    sp_aw = sp_ar = sp_alen = 0; sp_a_next = 0; sp_a_decoded_total = 0;
    sp_a_skipped = 0; sp_a_frames = 0; sp_a_skipped_until = 0;
    sp_a_queued_out = 0; sp_audio_absent = 0;
    sp_images_decoded = 0; sp_images_shown = 0;

    log_str("vidplay: stream on-demand range mode", "");

    /* 1. Audio init segment + first fragment: parse moov metadata only. */
    int acode = 0;
    long alen0 = sp_read_initial_vb(aurl, &acode, "audio");
    if (alen0 <= 0) {
        log_str("vidplay: stream audio init failed", "");
        return -1;
    }
    sp_log_range("audio", acode, 0, (unsigned long)alen0, (unsigned long long)alen0);
    mp4_skip_fragments = 1;
    int ameta = parse_mp4();
    mp4_skip_fragments = 0;
    if (ameta != 0 || atrk.timescale == 0) {
        log_str("vidplay: stream audio metadata missing", "");
        return -1;
    }
    sp_a_rate = atrk.timescale;
    if (sp_a_rate < 8000 || sp_a_rate > 48000) sp_a_rate = 44100;
    sp_a_step = 1;
    while (sp_a_rate / (unsigned)sp_a_step > 22050u && sp_a_step < 8) sp_a_step++;
    sp_a_out_rate = sp_a_rate / (unsigned)sp_a_step;
    if (aac_init(&sp_aac, (int)sp_a_rate, 1) != 0) {
        log_str("vidplay: stream AAC-LC decoder init failed", "");
        return -1;
    }
    memmove(sp_apend, vb_hdr, (size_t)alen0);
    sp_a.pend_len = (unsigned long)alen0;
    sp_a.next_off = (uint64_t)alen0;
    sp_a.fetched = (unsigned long long)alen0;
    sp_a.http_code = acode;
    sp_a.chunks = 1;
    sp_a.eof = ((unsigned long)alen0 < SP_CHUNK);

    /* 2. Video init segment + first fragment: parse moov metadata only. */
    int vcode = 0;
    long vlen0 = sp_read_initial_vb(vurl, &vcode, "video");
    if (vlen0 <= 0) {
        log_str("vidplay: stream video init failed", "");
        return -1;
    }
    sp_log_range("video", vcode, 0, (unsigned long)vlen0, (unsigned long long)vlen0);
    mp4_skip_fragments = 1;
    int vmeta = parse_mp4();
    mp4_skip_fragments = 0;
    if (vmeta != 0) {
        log_str("vidplay: stream video metadata missing", "");
        return -1;
    }
    v_h264 = (mtrk.codec[0] == 'a' && mtrk.codec[1] == 'v' && mtrk.codec[2] == 'c');
    if (!v_h264 || sps_pps_nal_cnt == 0) {
        log_str("vidplay: stream video codec unsupported", "");
        return -1;
    }
    v_kind = "mp4";
    v_fps = 0;
    sp_v_timescale = mtrk.timescale > 0 ? mtrk.timescale : 90000;
    sp_v_pts_tick = 0;
    sp_v.pend_len = (unsigned long)vlen0;
    sp_v.next_off = (uint64_t)vlen0;
    sp_v.fetched = (unsigned long long)vlen0;
    sp_v.http_code = vcode;
    sp_v.chunks = 1;
    sp_v.eof = ((unsigned long)vlen0 < SP_CHUNK);
    log_str("vidplay: http 206", "");

    /* Decode metadata fragments from both pending buffers. */
    sp_process_audio();
    sp_process_video();
    while (sp_vs_count == 0 && !sp_v.eof) {
        int got = sp_fetch_chunk(&sp_v, "video");
        if (got <= 0) break;
        sp_process_video();
    }
    if (sp_vs_count == 0) {
        log_str("vidplay: stream no video frame", "");
        return -1;
    }
    int first_pts = 0;
    if (sp_video_decode_front(&first_pts) != 0) {
        log_str("vidplay: first frame decode failed", "");
        return -1;
    }
    sp_images_decoded = 1;
    sp_images_shown = 1;
    {
        unsigned n = app_str(logline, 0, "vidplay: container mp4 stream size ", sizeof logline);
        n = vp_app_dec(logline, n, (unsigned long)v_w, sizeof logline);
        logline[n++] = 'x';
        n = vp_app_dec(logline, n, (unsigned long)v_h, sizeof logline);
        n = app_str(logline, n, " fps ", sizeof logline);
        n = vp_app_dec(logline, n, (unsigned long)v_fps, sizeof logline);
        logline_emit(n);
    }
    log_str("vidplay: codec h264 baseline iframe", "");
    {
        unsigned long d = fnv1a(rgb, (unsigned long)v_w * (unsigned long)v_h * 3UL);
        unsigned n = app_str(logline, 0, "vidplay: first frame digest 0x", sizeof logline);
        for (int sh = 28; sh >= 0; sh -= 4)
            logline[n++] = vp_hexdig((unsigned)(d >> sh));
        logline_emit(n);
    }
    log_str("vidplay: stream first frame ready", "");

    /* Window and control state. */
    vp_cur_frame = 0;
    vp_play_ms = 0;
    vp_force_redraw = 1;
    vp_controls_shown = 1;
    vp_player_paused = 0;
    vp_key_esc = 0; vp_key_esc_num = 0;
    int running = 1;
    int have_geom = 0;
    struct wc_pointer_info pi;
    pi.x = pi.y = pi.click_x = pi.click_y = 0;
    pi.width = vp_cw; pi.height = vp_ch;
    pi.left = pi.clicked = pi.fullscreen = pi.reserved = 0;
    uint64_t start_tick = 0;
    uint64_t last_tick = 0;
    uint64_t play_ms = 0;
    uint64_t next_stats = 1000;
    uint64_t next_bar = 0;
    int paused = 0;
    int step_req = 0;
    int esc_state = 0;
    uint64_t esc_tick = 0;
    if (vp_embedded) {
        if (wc_wm_pointer(&pi) == 0) {
            vp_cw = pi.width; vp_ch = pi.height;
            vp_prev_mx = pi.x; vp_prev_my = pi.y;
            vp_player_fullscreen = pi.fullscreen;
            have_geom = 1;
        }
        vp_emit_bar_text();
    }
    vp_emit_raster(v_w, v_h);
    start_tick = wc_ticks();
    last_tick = start_tick;
    log_str("vidplay: stream loop enter", "");

    while (running) {
        uint64_t now = wc_ticks();
        if (vp_embedded && wc_wm_pointer(&pi) == 0) {
            if (!have_geom) { vp_cw = pi.width; vp_ch = pi.height; have_geom = 1; }
            if (pi.width != vp_cw || pi.height != vp_ch) {
                vp_cw = pi.width; vp_ch = pi.height;
            }
            if (pi.fullscreen != vp_player_fullscreen)
                vp_player_fullscreen = pi.fullscreen;
            if (pi.clicked && pi.click_y < vp_ch) {
                paused = !paused;
                vp_player_paused = paused;
                log_str(paused ? "vidplay: stream paused" : "vidplay: stream resumed", "");
            }
        }
        unsigned char kb[32];
        long got = wc_read_nb(0, kb, sizeof kb);
        if (got > 0) {
            for (long i = 0; i < got; i++) {
                unsigned char c = kb[i];
                if (esc_state == 1) {
                    if (c == '[') { esc_state = 2; continue; }
                    esc_state = 0;
                } else if (esc_state == 2) {
                    esc_state = 0;
                    if (c == 'C') step_req++;
                    else if (c == 'D') { if (step_req > 0) step_req--; }
                    else if (c == 'A') vp_do_volume(10);
                    else if (c == 'B') vp_do_volume(-10);
                    continue;
                }
                if (c == 27) { esc_state = 1; esc_tick = now; continue; }
                if (c == 3 || c == 'q' || c == 'Q') running = 0;
                else if (c == 'f' || c == 'F') vp_do_fullscreen();
                else if (c == ' ' || c == 'p' || c == 'P') {
                    paused = !paused; vp_player_paused = paused;
                    log_str(paused ? "video: pause" : "video: play", "");
                    log_str(paused ? "vidplay: stream paused" : "vidplay: stream resumed", "");
                } else if (c == 'n' || c == 'N') step_req++;
                else if (c == 'm' || c == 'M') vp_do_mute();
                else if (c == '+' || c == '=') vp_do_volume(10);
                else if (c == '-') vp_do_volume(-10);
            }
        }
        /* Escape alone (no '[' behind it): back to the page, as the control
         * bar says ("ESC RETOUR"). 5 ticks = 50 ms. */
        if (esc_state == 1 && now - esc_tick >= 5) {
            esc_state = 0;
            running = 0;
        }
        if (!running) break;

        {
            uint64_t pp0 = wc_ticks();
            sp_process_video();
            sp_process_audio();
            sp_prof_proc += wc_ticks() - pp0;
        }

        if (!paused) {
            uint64_t dt = now - last_tick;
            play_ms += dt * 10ULL;
            /* Display every decoded frame whose timestamp is due. */
            int emitted = 0;
            while (sp_vs_count > 0 &&
                   (uint64_t)sp_vd[sp_vs_head].pts_ms <= play_ms + 5ULL) {
                uint64_t pd0 = wc_ticks();
                int pdr = sp_video_decode_front(0);
                sp_prof_decode += wc_ticks() - pd0;
                if (pdr != 0) {
                    log_str("vidplay: stream stopping on decode error", "");
                    running = 0;
                    break;
                }
                sp_images_decoded++;
                sp_images_shown++;
                emitted = 1;
                vp_cur_frame = (int)sp_images_shown;
                vp_play_ms = (unsigned long)play_ms;
            }
            if (emitted) {
                uint64_t pe0 = wc_ticks();
                vp_emit_raster(v_w, v_h);
                sp_prof_emit += wc_ticks() - pe0;
            }
            {
                uint64_t pa0 = wc_ticks();
                sp_audio_pump(play_ms);
                sp_prof_audio += wc_ticks() - pa0;
            }
            if (play_ms >= next_stats) {
                sp_log_stats("stats", play_ms, start_tick);
                next_stats += 1000;
            }
            if (vp_embedded && now >= next_bar) {
                vp_emit_bar_text();
                next_bar = now + 20;
            }
            /* Finished when both streams hit EOF and all buffers drained. */
            if (sp_v.eof && sp_v.pend_len < 8 && sp_vs_count == 0 &&
                sp_a.eof && sp_a.pend_len < 8 && sp_alen == 0 && !sp_audio_absent) {
                int kp = (int)wc_audio_pcm16_pos();
                if (kp >= 0 && sp_a_queued_out <= (uint64_t)kp) break;
            }
        } else {
            if (step_req > 0) {
                while (step_req > 0 && sp_vs_count > 0) {
                    if (sp_video_decode_front(0) != 0) break;
                    sp_images_decoded++; sp_images_shown++;
                    step_req--;
                    vp_cur_frame = (int)sp_images_shown;
                    log_num("vidplay: stream step frame ", (unsigned long)sp_images_shown, "");
                    vp_emit_raster(v_w, v_h);
                }
                if (sp_vs_count == 0) step_req = 0;
            }
            if (vp_embedded) vp_emit_bar_text();
        }

        /* On-demand range fetch: one chunk per loop, whichever stream is lower. */
        unsigned vbuf = v_fps > 0 ? (unsigned)((unsigned long)sp_vs_count * 1000UL / (unsigned long)v_fps) : 0;
        unsigned abuf = sp_a_rate ? (unsigned)((uint64_t)sp_alen * 1000ULL / sp_a_rate) : 0;
        int v_need = !sp_v.eof && !sp_v.err && vbuf < 3000;
        int a_need = !sp_a.eof && !sp_a.err && abuf < 3000;
        if (v_need && sp_v.pend_cap - sp_v.pend_len < 4096) v_need = 0;
        if (a_need && sp_a.pend_cap - sp_a.pend_len < 4096) a_need = 0;
        int pick_v;
        if (v_need && !a_need) pick_v = 1;
        else if (a_need && !v_need) pick_v = 0;
        else if (v_need && a_need) {
            if (sp_vs_count <= 1) pick_v = 1;
            else if (sp_alen == 0) pick_v = 0;
            else pick_v = vbuf <= abuf;
        } else pick_v = -1;
        uint64_t fetch_t0 = wc_ticks();
        if (pick_v == 1) {
            if (sp_fetch_chunk(&sp_v, "video") > 0) sp_process_video();
            if (sp_v.err) { log_str("vidplay: stream video fetch error", ""); }
        } else if (pick_v == 0) {
            if (sp_fetch_chunk(&sp_a, "audio") > 0) sp_process_audio();
            if (sp_a.err) { log_str("vidplay: stream audio fetch error", ""); }
        }
        /* Do not count network wait in the playback clock; decoding and
         * painting time does count, so video and audio stay on the same clock. */
        last_tick = now + (wc_ticks() - fetch_t0);
        sp_prof_fetch += wc_ticks() - fetch_t0;
        /* Sleep until the next frame is due (at most 4 ms) rather than
         * spinning: an idle ring-3 loop burns the per-process CPU budget. */
        {
            uint64_t wait_ms = 4;
            if (!paused && sp_vs_count > 0 && v_fps > 0) {
                uint64_t due = (uint64_t)sp_vd[sp_vs_head].pts_ms;
                if (due > play_ms + 5ULL) {
                    uint64_t d = due - (play_ms + 5ULL);
                    if (d < wait_ms) wait_ms = d;
                } else {
                    wait_ms = 1;
                }
            }
            if (wait_ms < 1) wait_ms = 1;
            wc_sleep((unsigned long)wait_ms);
        }
    }
    sp_log_stats("final", play_ms, start_tick);
    if (vp_embedded) {
        if (vp_player_fullscreen) (void)wc_wm_fullscreen();
        log_str("video: closed", "");
    }
    return 0;
}
