/* SPDX-License-Identifier: GPL-2.0-or-later */
#ifndef XEMU_NGB_FAST_IO_DISC_H
#define XEMU_NGB_FAST_IO_DISC_H
#include "xemu-ngb-fast-io.h"
typedef bool (*NgbIoDiscRead)(void *, uint64_t, void *, unsigned);
typedef struct {
    NgbIoDiscRead read;
    void *opaque;
    uint64_t bytes, root;
    uint32_t root_bytes;
} NgbIoDisc;
static const struct { const char *name; uint32_t bytes, entries; }
ngb_io_archives[] = {
    {"bgm.afs", UINT32_C(445419520), 95},
    {"boff_01.afs", UINT32_C(8675328), 2},
    {"boff_02.afs", UINT32_C(7497728), 1},
    {"boff_03.afs", UINT32_C(4820992), 1},
    {"boff_04.afs", UINT32_C(962560), 1},
    {"boff_05.afs", UINT32_C(6043648), 5},
    {"boff_cmn.afs", UINT32_C(8658944), 76},
    {"cave_01.afs", UINT32_C(1970176), 1},
    {"cave_02.afs", UINT32_C(5535744), 1},
    {"cave_03.afs", UINT32_C(5453824), 1},
    {"cave_04.afs", UINT32_C(1427456), 1},
    {"cave_05.afs", UINT32_C(3078144), 1},
    {"cave_06.afs", UINT32_C(657408), 1},
    {"cave_cmn.afs", UINT32_C(9107456), 86},
    {"chr_army.afs", UINT32_C(5130240), 29},
    {"chr_arub.afs", UINT32_C(3686400), 10},
    {"chr_aruma.afs", UINT32_C(3764224), 10},
    {"chr_ayane.afs", UINT32_C(3354624), 3},
    {"chr_bat.afs", UINT32_C(272384), 5},
    {"chr_cat.afs", UINT32_C(1980416), 6},
    {"chr_crow.afs", UINT32_C(204800), 3},
    {"chr_daina.afs", UINT32_C(3442688), 6},
    {"chr_dino.afs", UINT32_C(2328576), 7},
    {"chr_doku.afs", UINT32_C(3721216), 12},
    {"chr_dragn.afs", UINT32_C(6144), 1},
    {"chr_e_ryu.afs", UINT32_C(11302912), 36},
    {"chr_fish.afs", UINT32_C(1011712), 5},
    {"chr_furau.afs", UINT32_C(3520512), 6},
    {"chr_gamof.afs", UINT32_C(1325056), 3},
    {"chr_garra.afs", UINT32_C(3590144), 7},
    {"chr_genin.afs", UINT32_C(1902592), 12},
    {"chr_guuru.afs", UINT32_C(2637824), 17},
    {"chr_haiki.afs", UINT32_C(847872), 4},
    {"chr_hamu.afs", UINT32_C(714752), 5},
    {"chr_hanin.afs", UINT32_C(1081344), 5},
    {"chr_heri.afs", UINT32_C(2418688), 9},
    {"chr_horse.afs", UINT32_C(1957888), 5},
    {"chr_hyudo.afs", UINT32_C(5234688), 11},
    {"chr_jonin.afs", UINT32_C(845824), 7},
    {"chr_kage.afs", UINT32_C(2674688), 11},
    {"chr_kasek.afs", UINT32_C(9811968), 11},
    {"chr_kotei.afs", UINT32_C(6215680), 8},
    {"chr_m_arm.afs", UINT32_C(1556480), 12},
    {"chr_marub.afs", UINT32_C(5076992), 8},
    {"chr_masa.afs", UINT32_C(858112), 3},
    {"chr_mist.afs", UINT32_C(585728), 5},
    {"chr_murai.afs", UINT32_C(3817472), 11},
    {"chr_rat.afs", UINT32_C(100352), 4},
    {"chr_rei.afs", UINT32_C(3311616), 6},
    {"chr_rider.afs", UINT32_C(2443264), 18},
    {"chr_ryu.afs", UINT32_C(2306048), 2},
    {"chr_ryua.afs", UINT32_C(1822720), 2},
    {"chr_ryub.afs", UINT32_C(1806336), 2},
    {"chr_ryuc.afs", UINT32_C(2095104), 2},
    {"chr_ryud.afs", UINT32_C(1816576), 2},
    {"chr_ryue.afs", UINT32_C(1427456), 2},
    {"chr_ryuf.afs", UINT32_C(2060288), 2},
    {"chr_ryug.afs", UINT32_C(2064384), 2},
    {"chr_s_aru.afs", UINT32_C(6086656), 17},
    {"chr_s_dok.afs", UINT32_C(4487168), 18},
    {"chr_s_hor.afs", UINT32_C(2766848), 8},
    {"chr_s_kag.afs", UINT32_C(980992), 4},
    {"chr_s_kot.afs", UINT32_C(4841472), 15},
    {"chr_s_mur.afs", UINT32_C(5918720), 14},
    {"chr_sohei.afs", UINT32_C(1693696), 5},
    {"chr_sumau.afs", UINT32_C(8800256), 10},
    {"chr_swat.afs", UINT32_C(4554752), 36},
    {"chr_taike.afs", UINT32_C(929792), 3},
    {"chr_tank.afs", UINT32_C(4343808), 15},
    {"chr_titan.afs", UINT32_C(2621440), 8},
    {"chr_truck.afs", UINT32_C(1542144), 11},
    {"chr_ufo.afs", UINT32_C(659456), 5},
    {"chr_unagi.afs", UINT32_C(3063808), 9},
    {"chr_whip.afs", UINT32_C(5556224), 11},
    {"chr_yoku.afs", UINT32_C(4638720), 8},
    {"chr_yonin.afs", UINT32_C(1277952), 11},
    {"chrch_01.afs", UINT32_C(6930432), 1},
    {"chrch_02.afs", UINT32_C(7727104), 1},
    {"chrch_03.afs", UINT32_C(7944192), 1},
    {"chrch_04.afs", UINT32_C(8609792), 1},
    {"chrch_05.afs", UINT32_C(7835648), 1},
    {"chrch_06.afs", UINT32_C(8224768), 1},
    {"chrch_cmn.afs", UINT32_C(8040448), 74},
    {"cmn.afs", UINT32_C(50266112), 353},
    {"debug.afs", UINT32_C(1277952), 39},
    {"demo.afs", UINT32_C(10481664), 50},
    {"hell_cmn.afs", UINT32_C(12025856), 81},
    {"hori_01.afs", UINT32_C(3893248), 1},
    {"hori_02.afs", UINT32_C(7213056), 1},
    {"hori_03.afs", UINT32_C(4712448), 1},
    {"hori_04.afs", UINT32_C(4966400), 1},
    {"hori_cmn.afs", UINT32_C(5593088), 39},
    {"live00.afs", UINT32_C(423936), 17},
    {"makai_01.afs", UINT32_C(3727360), 1},
    {"makai_11.afs", UINT32_C(3753984), 1},
    {"makai_21.afs", UINT32_C(5136384), 2},
    {"makai_cmn.afs", UINT32_C(3954688), 53},
    {"pyrmd_cmn.afs", UINT32_C(8847360), 35},
    {"rail_11.afs", UINT32_C(4704256), 1},
    {"rail_12.afs", UINT32_C(4878336), 1},
    {"rail_13.afs", UINT32_C(7522304), 1},
    {"rail_14.afs", UINT32_C(2527232), 1},
    {"rail_cmn.afs", UINT32_C(9080832), 67},
    {"rtm_cave.afs", UINT32_C(1484800), 14},
    {"rtm_chrch.afs", UINT32_C(3958784), 18},
    {"rtm_hell.afs", UINT32_C(2263040), 14},
    {"rtm_makai.afs", UINT32_C(7122944), 48},
    {"rtm_rail.afs", UINT32_C(2648064), 21},
    {"rtm_ssato.afs", UINT32_C(7000064), 33},
    {"rtm_suiro.afs", UINT32_C(13479936), 37},
    {"rtm_tlna.afs", UINT32_C(19132416), 55},
    {"rtm_tlnb.afs", UINT32_C(14831616), 39},
    {"rtm_tomb.afs", UINT32_C(3993600), 19},
    {"rtm_yasik.afs", UINT32_C(11819008), 42},
    {"rtm_zppln.afs", UINT32_C(1214464), 13},
    {"spr.afs", UINT32_C(155459584), 676},
    {"ssato_01.afs", UINT32_C(5552128), 1},
    {"ssato_02.afs", UINT32_C(7268352), 1},
    {"ssato_03.afs", UINT32_C(5396480), 1},
    {"ssato_04.afs", UINT32_C(4116480), 1},
    {"ssato_05.afs", UINT32_C(8884224), 1},
    {"ssato_12.afs", UINT32_C(5937152), 1},
    {"ssato_13.afs", UINT32_C(5396480), 1},
    {"ssato_14.afs", UINT32_C(4124672), 1},
    {"ssato_98.afs", UINT32_C(3110912), 1},
    {"ssato_99.afs", UINT32_C(2420736), 1},
    {"ssato_cmn.afs", UINT32_C(3766272), 47},
    {"sse.afs", UINT32_C(58411008), 317},
    {"stdim_cmn.afs", UINT32_C(16711680), 49},
    {"suiro_00.afs", UINT32_C(5230592), 1},
    {"suiro_01.afs", UINT32_C(7495680), 1},
    {"suiro_02.afs", UINT32_C(6852608), 1},
    {"suiro_03.afs", UINT32_C(6428672), 1},
    {"suiro_04.afs", UINT32_C(6326272), 1},
    {"suiro_05.afs", UINT32_C(540672), 1},
    {"suiro_10.afs", UINT32_C(7223296), 1},
    {"suiro_21.afs", UINT32_C(7002112), 1},
    {"suiro_22.afs", UINT32_C(3653632), 1},
    {"suiro_cmn.afs", UINT32_C(10426368), 109},
    {"tln_a_01.afs", UINT32_C(6612992), 1},
    {"tln_a_02.afs", UINT32_C(4421632), 1},
    {"tln_a_03.afs", UINT32_C(5765120), 1},
    {"tln_a_04.afs", UINT32_C(3794944), 1},
    {"tln_a_05.afs", UINT32_C(4972544), 1},
    {"tln_a_06.afs", UINT32_C(6117376), 1},
    {"tln_a_07.afs", UINT32_C(5230592), 1},
    {"tln_a_08.afs", UINT32_C(3231744), 1},
    {"tln_a_11.afs", UINT32_C(6510592), 1},
    {"tln_a_12.afs", UINT32_C(4362240), 1},
    {"tln_a_13.afs", UINT32_C(5597184), 1},
    {"tln_a_14.afs", UINT32_C(3829760), 1},
    {"tln_a_15.afs", UINT32_C(4976640), 1},
    {"tln_a_16.afs", UINT32_C(5980160), 1},
    {"tln_a_17.afs", UINT32_C(5234688), 1},
    {"tln_a_18.afs", UINT32_C(3051520), 1},
    {"tln_a_98.afs", UINT32_C(1017856), 1},
    {"tln_a_99.afs", UINT32_C(489472), 1},
    {"tln_a_cmn.afs", UINT32_C(19073024), 131},
    {"tln_b_01.afs", UINT32_C(4982784), 1},
    {"tln_b_02.afs", UINT32_C(6735872), 1},
    {"tln_b_03.afs", UINT32_C(6096896), 1},
    {"tln_b_04.afs", UINT32_C(5111808), 1},
    {"tln_b_05.afs", UINT32_C(5111808), 1},
    {"tln_b_11.afs", UINT32_C(4888576), 1},
    {"tln_b_12.afs", UINT32_C(5246976), 1},
    {"tln_b_13.afs", UINT32_C(5982208), 1},
    {"tln_b_14.afs", UINT32_C(5386240), 1},
    {"tln_b_97.afs", UINT32_C(747520), 1},
    {"tln_b_98.afs", UINT32_C(1374208), 1},
    {"tln_b_99.afs", UINT32_C(722944), 1},
    {"tln_b_cmn.afs", UINT32_C(4974592), 49},
    {"tomb_01.afs", UINT32_C(2965504), 1},
    {"tomb_02.afs", UINT32_C(6371328), 1},
    {"tomb_03.afs", UINT32_C(6184960), 1},
    {"tomb_04.afs", UINT32_C(2965504), 1},
    {"tomb_05.afs", UINT32_C(6371328), 1},
    {"tomb_06.afs", UINT32_C(6184960), 1},
    {"tomb_11.afs", UINT32_C(6146048), 1},
    {"tomb_12.afs", UINT32_C(6682624), 1},
    {"tomb_13.afs", UINT32_C(5576704), 1},
    {"tomb_14.afs", UINT32_C(2791424), 1},
    {"tomb_cmn.afs", UINT32_C(11780096), 143},
    {"tower_01.afs", UINT32_C(6322176), 1},
    {"tower_02.afs", UINT32_C(2803712), 1},
    {"tower_03.afs", UINT32_C(2977792), 1},
    {"tower_04.afs", UINT32_C(2758656), 1},
    {"tower_05.afs", UINT32_C(2648064), 1},
    {"tower_06.afs", UINT32_C(1652736), 1},
    {"tower_cmn.afs", UINT32_C(1001472), 15},
    {"yasik_00.afs", UINT32_C(7368704), 2},
    {"yasik_01.afs", UINT32_C(8077312), 1},
    {"yasik_02.afs", UINT32_C(5457920), 1},
    {"yasik_03.afs", UINT32_C(4388864), 1},
    {"yasik_04.afs", UINT32_C(8343552), 1},
    {"yasik_05.afs", UINT32_C(6555648), 1},
    {"yasik_06.afs", UINT32_C(4562944), 1},
    {"yasik_cmn.afs", UINT32_C(7587840), 63},
    {"zppln_01.afs", UINT32_C(4999168), 1},
    {"zppln_02.afs", UINT32_C(8208384), 1},
    {"zppln_03.afs", UINT32_C(5789696), 1},
    {"zppln_04.afs", UINT32_C(6389760), 1},
    {"zppln_05.afs", UINT32_C(3147776), 1},
    {"zppln_06.afs", UINT32_C(1802240), 1},
    {"zppln_07.afs", UINT32_C(4825088), 1},
    {"zppln_08.afs", UINT32_C(1048576), 1},
    {"zppln_cmn.afs", UINT32_C(13117440), 81},
};
static inline bool ngb_io_disc_read(NgbIoDisc *d, uint64_t a, void *p, unsigned n)
{
    return a <= d->bytes && n <= d->bytes - a && d->read(d->opaque, a, p, n);
}
static inline int ngb_io_name_compare(const char *wanted, const uint8_t *name, unsigned n)
{
    size_t wn = strlen(wanted);
    for (unsigned i = 0; i < n && i < wn; i++) {
        /* XDVDFS orders case-insensitively as uppercase bytes: underscore
         * sorts after letters, unlike a lowercase strcmp. */
        unsigned c = name[i], w = (unsigned char)wanted[i];
        if (c >= 'a' && c <= 'z') c -= 'a' - 'A';
        if (w >= 'a' && w <= 'z') w -= 'a' - 'A';
        if (w != c) return w < c ? -1 : 1;
    }
    return wn == n ? 0 : wn < n ? -1 : 1;
}
/* Bounded tree lookup, not a full directory scan. The mounted image remains
 * the block backend's owner; only node metadata is read into scratch storage. */
static inline bool ngb_io_disc_file(NgbIoDisc *d, const char *wanted,
                                   uint64_t *offset, uint32_t *bytes)
{
    if (d->root_bytes < 14) return false;
    uint32_t at = 0, visited[64];
    for (unsigned step = 0; step < 64; step++) {
        uint8_t node[14], name[255];
        for (unsigned j = 0; j < step; j++) if (visited[j] == at) return false;
        visited[step] = at;
        if (at > d->root_bytes - 14 ||
            !ngb_io_disc_read(d, d->root + at, node, sizeof(node)) ||
            !node[13] || node[13] > d->root_bytes - at - 14 ||
            !ngb_io_disc_read(d, d->root + at + 14, name, node[13])) return false;
        int cmp = ngb_io_name_compare(wanted, name, node[13]);
        if (!cmp) {
            *offset = (uint64_t)ngb_io_u32(node + 4) * 2048;
            *bytes = ngb_io_u32(node + 8);
            return !(node[12] & 16) && *offset <= d->bytes && *bytes <= d->bytes - *offset;
        }
        unsigned k = cmp < 0 ? 0 : 2;
        unsigned child = node[k] | (unsigned)node[k + 1] << 8;
        if (!child) return false;
        at = child * 4;
    }
    return false;
}
/* All 206 descriptor names/counts and root AFS extents must match. load_img is
 * the game's archive metadata, hashed in 512-byte chunks without retaining it.
 * No archive payload is read, duplicated, cached, or made host-owned here. */
static inline bool ngb_fast_io_disc_eligible(NgbIoDiscRead read, void *opaque, uint64_t bytes)
{
    NgbIoDisc d = {.read = read, .opaque = opaque, .bytes = bytes};
    uint8_t b[2048]; uint64_t file; uint32_t size;
    if (!read || !ngb_io_disc_read(&d, 65536, b, sizeof(b)) ||
        memcmp(b, "MICROSOFT*XBOX*MEDIA", 20) ||
        memcmp(b + 2028, "MICROSOFT*XBOX*MEDIA", 20)) return false;
    d.root = (uint64_t)ngb_io_u32(b + 20) * 2048;
    d.root_bytes = ngb_io_u32(b + 24);
    if (d.root_bytes < 14 || d.root_bytes > 8u * 1024u * 1024u ||
        d.root > bytes || d.root_bytes > bytes - d.root ||
        !ngb_io_disc_file(&d, "load_img.bin", &file, &size) || size != 37596) return false;
    uint64_t hash = UINT64_C(14695981039346656037);
    for (unsigned at = 0; at < size;) {
        unsigned n = size - at < 512 ? size - at : 512;
        if (!ngb_io_disc_read(&d, file + at, b, n)) return false;
        hash = ngb_io_hash(hash, b, n); at += n;
    }
    if (hash != UINT64_C(0x74cdd83f90cc9683)) return false;
    for (unsigned i = 0; i < sizeof(ngb_io_archives) / sizeof(ngb_io_archives[0]); i++) {
        if (!ngb_io_disc_file(&d, ngb_io_archives[i].name, &file, &size) ||
            size != ngb_io_archives[i].bytes ||
            !ngb_io_disc_read(&d, file, b, 8) || memcmp(b, "AFS\0", 4) ||
            ngb_io_u32(b + 4) != ngb_io_archives[i].entries) return false;
    }
    return true;
}
#endif
