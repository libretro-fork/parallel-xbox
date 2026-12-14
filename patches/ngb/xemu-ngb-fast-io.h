/* SPDX-License-Identifier: GPL-2.0-or-later */
#ifndef XEMU_NGB_FAST_IO_H
#define XEMU_NGB_FAST_IO_H
#include <stdbool.h>
#include <stdint.h>
#include <stddef.h>
#include <string.h>
#define NGB_FAST_IO_ENTRY UINT32_C(0x32b385)
#define NGB_FAST_IO_PATH UINT32_C(0x414460)
enum { NGB_FAST_IO_SITES = 14, NGB_FAST_IO_BYTES = 16 };
typedef bool (*NgbFastIoRead)(void *, uint32_t, void *, unsigned);
typedef struct { uint32_t address; unsigned size; uint8_t bytes[NGB_FAST_IO_BYTES]; } NgbFastIoIntent;
typedef struct { unsigned count; NgbFastIoIntent writes[NGB_FAST_IO_SITES]; } NgbFastIoPlan;
static inline uint32_t ngb_io_u32(const uint8_t *p)
{
    return (uint32_t)p[0] | (uint32_t)p[1] << 8 |
           (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24;
}
static inline uint64_t ngb_io_hash(uint64_t h, const uint8_t *p, unsigned n)
{
    for (unsigned i = 0; i < n; i++) h = (h ^ p[i]) * UINT64_C(1099511628211);
    return h;
}
/* Certificate version 5, USA disc executable. The loaded entry may be decoded
 * by the kernel. Full consumed code/path guards follow at title entry. */
static inline bool ngb_fast_io_probe(const uint8_t *h, unsigned hn,
                                     const uint8_t *c, unsigned cn)
{
    if (hn < 0x178 || cn < 0x1dc) return false;
    uint32_t entry = ngb_io_u32(h + 0x128);
    return !memcmp(h, "XBEH", 4) && ngb_io_u32(h + 0x104) == 0x10000 &&
           ngb_io_u32(h + 0x108) == 0xaf8 && ngb_io_u32(h + 0x10c) == 0xdb6bc0 &&
           ngb_io_u32(h + 0x118) == 0x10184 && ngb_io_u32(h + 0x11c) == 16 &&
           ngb_io_u32(h + 0x120) == 0x10370 &&
           (entry == NGB_FAST_IO_ENTRY || (entry ^ 0xa8fc57ab) == NGB_FAST_IO_ENTRY) &&
           ngb_io_u32(c) == 0x1ec && ngb_io_u32(c + 4) == 0x43175c14 &&
           ngb_io_u32(c + 8) == 0x5443000d && ngb_io_u32(c + 0xa0) == 1 &&
           ngb_io_u32(c + 0xac) == 5;
}
static const struct { uint32_t address; unsigned size; uint8_t original[NGB_FAST_IO_BYTES], owned[NGB_FAST_IO_BYTES]; }
/* Stock DVD registration and three installation decisions retain native
 * HDD query/deletion strings. Movie sites extend native Start-event paths:
 * common eligibility, gallery mask and a scripted post-yield event wrapper.
 * Helper thunks are published before their CALL; no decoder status is forged. */
ngb_fast_io_sites[] = {
    {0x31fb05, 10, {0xcc,0xcc,0xcc,0xcc,0xcc,0xcc,0xcc,0xcc,0xcc,0xcc}, {0x7a,0x3a,0x5c,0x25,0x73,0x2e,0x61,0x66,0x73,0x00}},
    {0x31d453, 4, {0x60,0x44,0x41,0x00}, {0x05,0xfb,0x31,0x00}},
    {0x31ca59, 4, {0x60,0x44,0x41,0x00}, {0x05,0xfb,0x31,0x00}},
    {0x302b2d, 3, {0xa1,0x98,0x60}, {0x33,0xc0,0xc3}},
    {0x303430, 3, {0x83,0xec,0x24}, {0x33,0xc0,0xc3}},
    {0x303590, 3, {0x83,0xec,0x24}, {0x33,0xc0,0xc3}},
    {0x414460, 1, {0x7a}, {0x64}},
    {0x334772, 14, {0xcc,0xcc,0xcc,0xcc,0xcc,0xcc,0xcc,0xcc,0xcc,0xcc,0xcc,0xcc,0xcc,0xcc}, {0x0f,0xb6,0x15,0x2e,0x93,0xdb,0x00,0x83,0xfa,0x03,0x77,0x3d,0xeb,0x12}},
    {0x334792, 14, {0xcc,0xcc,0xcc,0xcc,0xcc,0xcc,0xcc,0xcc,0xcc,0xcc,0xcc,0xcc,0xcc,0xcc}, {0x6b,0xd2,0x78,0xf6,0x82,0xa8,0x19,0xd2,0x00,0x10,0x74,0x1d,0xeb,0x15}},
    {0x3347b5, 11, {0xcc,0xcc,0xcc,0xcc,0xcc,0xcc,0xcc,0xcc,0xcc,0xcc,0xcc}, {0xb8,0x07,0x00,0x00,0x00,0xc3,0xe9,0x20,0x86,0xe4,0xff}},
    {0x16b013, 1, {0x25}, {0x0f}},
    {0x17b3ff, 1, {0x20}, {0x30}},
    {0x188397, 5, {0xe8,0x44,0x4a,0xff,0xff}, {0xe8,0xd6,0xc3,0x1a,0x00}},
    /* Native boot warning starts inactive (ESI=0), preserving all resource
     * setup and the original completion path. Options uses a separate page. */
    {0x16b58b, 1, {0x1d}, {0x35}},
};
static const struct { uint32_t address; unsigned size; uint64_t hash; }
ngb_fast_io_sources[] = {
    /* Complete boot initializer/waiter and inactive warning return. */
    {0x16b4c0, 128, UINT64_C(0xa59425fcc8a62399)},
    {0x16b540, 128, UINT64_C(0x231174d6b386be5c)},
    {0x16b5c0, 71, UINT64_C(0x75b7fbf6089b443d)},
    {0x1680e0, 128, UINT64_C(0x4430386ee05fd41a)},
    {0x168160, 128, UINT64_C(0xd5b0498a917244d0)},
    {0x1681e0, 92, UINT64_C(0xf67fa3f5e80beb9d)},
    {0x1f60c0, 40, UINT64_C(0xb4634f92c41af971)},
    {0x302a00, 128, UINT64_C(0xeb1885bf640b001f)},
    {0x302a80, 128, UINT64_C(0xf8e0308f29c5b16e)},
    {0x302b00, 128, UINT64_C(0x64a394c4991aa924)},
    {0x302b80, 128, UINT64_C(0xb6cdbafaab75775b)},
    {0x302c00, 128, UINT64_C(0x9584095df3e0e2c4)},
    {0x302c80, 128, UINT64_C(0xbe41be9a8d98c492)},
    {0x302d00, 128, UINT64_C(0x5cfc3d528c64b41a)},
    {0x302d80, 128, UINT64_C(0x515611d8a79f6296)},
    {0x302e00, 128, UINT64_C(0xe7d4d8a360e7acac)},
    {0x302e80, 128, UINT64_C(0xa7fe9ada948e54e4)},
    {0x302f00, 128, UINT64_C(0x2771dffb9b5a14c5)},
    {0x302f80, 128, UINT64_C(0x346274bb459f6e02)},
    {0x303000, 128, UINT64_C(0x2081eafef546cac3)},
    {0x303080, 128, UINT64_C(0x6543198c4caf5506)},
    {0x303100, 128, UINT64_C(0x8d318ff062fd88d2)},
    {0x303180, 128, UINT64_C(0x2ac63e02064732fd)},
    {0x303200, 128, UINT64_C(0x62ef2074a58ceec3)},
    {0x303280, 128, UINT64_C(0x1a83456010a9a5e5)},
    {0x303300, 128, UINT64_C(0x4d663cc8e60ea0c2)},
    {0x303380, 128, UINT64_C(0x5c1b180a4d7fe3ef)},
    {0x303400, 128, UINT64_C(0x2b297ca23c9d587c)},
    {0x303480, 128, UINT64_C(0xd77b23e87fc49dd4)},
    {0x303500, 128, UINT64_C(0x7ead2d1919d62fa8)},
    {0x303580, 128, UINT64_C(0xe14ab42186a7d8f3)},
    {0x303600, 128, UINT64_C(0x7945357cb2fb8c3d)},
    {0x303680, 128, UINT64_C(0x845b4226e5103840)},
    {0x303700, 128, UINT64_C(0xe24b7426f71acd6d)},
    {0x303780, 128, UINT64_C(0x9a90ca017e963820)},
    {0x303800, 64, UINT64_C(0x0597399c9d5f2b3c)},
    {0x31c5a0, 128, UINT64_C(0x07a2e69ac2cdf6d0)},
    {0x31c620, 128, UINT64_C(0xf9a6a8e3ec65447e)},
    {0x31c6a0, 128, UINT64_C(0xd98aa250465e1679)},
    {0x31c720, 128, UINT64_C(0x56d98cbe88c5ccbb)},
    {0x31c7a0, 128, UINT64_C(0x3422cb96b2ff89ef)},
    {0x31c820, 128, UINT64_C(0x8788f47da21735d3)},
    {0x31c8a0, 128, UINT64_C(0x97abf5455a85d6b5)},
    {0x31c920, 128, UINT64_C(0xd1bbc7e1cc85b93d)},
    {0x31c9a0, 128, UINT64_C(0x1246847a9c35ef78)},
    {0x31ca20, 128, UINT64_C(0xcf25fe23192523f0)},
    {0x31caa0, 128, UINT64_C(0xaf9293a49fcc06b8)},
    {0x31cb20, 128, UINT64_C(0x49b29093a3779ae6)},
    {0x31cba0, 128, UINT64_C(0x8b97b1b62f168546)},
    {0x31cc20, 128, UINT64_C(0x1bdd198ce89cec75)},
    {0x31cca0, 96, UINT64_C(0x47ac8e9aad45f059)},
    {0x31d010, 128, UINT64_C(0x331239dfbd2ff162)},
    {0x31d090, 128, UINT64_C(0x1cb05e9484ef9b74)},
    {0x31d110, 128, UINT64_C(0x3a7e962425304cb3)},
    {0x31d190, 128, UINT64_C(0x28a3ab7a7979903d)},
    {0x31d210, 128, UINT64_C(0xfb6ce74c5fd5b2e0)},
    {0x31d290, 128, UINT64_C(0x61f36426a80c093a)},
    {0x31d310, 128, UINT64_C(0x3111062e2f2e2f80)},
    {0x31d390, 128, UINT64_C(0x4b2d7b6f348e1d0a)},
    {0x31d410, 128, UINT64_C(0x2d6ab55b8a9fb1c3)},
    {0x31d490, 10, UINT64_C(0xcc587a6c25b111f2)},
    {0x31f980, 128, UINT64_C(0xa47794a3d0d0d5eb)},
    {0x31fa00, 128, UINT64_C(0xe17e1333143d7b75)},
    {0x31fa80, 128, UINT64_C(0x2b1e6174e313f886)},
    {0x31fb00, 128, UINT64_C(0x423e7cbaef7367d6)},
    {0x31fb80, 128, UINT64_C(0x560e7b78c70d7d3c)},
    {0x31fc00, 128, UINT64_C(0x4306167139fc4886)},
    {0x31fc80, 128, UINT64_C(0xae59d6bf5ab900e5)},
    {0x31fd00, 128, UINT64_C(0xc8dce7b69492e1d7)},
    {0x31fd80, 28, UINT64_C(0x1e77ad6d27f6bb6d)},
    {0x31e1d0, 128, UINT64_C(0xc5089ca9d5dd425f)},
    {0x31e250, 128, UINT64_C(0x026e4533006a4db8)},
    {0x31e2d0, 128, UINT64_C(0x83217b44dfa7ffe5)},
    {0x31e350, 109, UINT64_C(0x4db152ef285894ff)},
    {0x327cf0, 75, UINT64_C(0xa10baa17414c5dbc)},
    {0x30e0c0, 12, UINT64_C(0x2a5f94d63a476a67)},
    {0x404358, 4, UINT64_C(0x61c461683e7a5bef)},
    {0x414460, 11, UINT64_C(0x016195d393eaaabd)},
    {0x414838, 92, UINT64_C(0x51c96944f2da1d93)},
    {0x31c432, 14, UINT64_C(0x36748befcc967bda)},
    {0x31c493, 13, UINT64_C(0xf04f7ca5ebdf6372)},
    {0x31c594, 12, UINT64_C(0xe6363f63d6c2210a)},
    {0x31fb04, 12, UINT64_C(0xe6363f63d6c2210a)},
    {0x165550, 64, UINT64_C(0x005c2017b3b1ea74)},
    {0x168670, 80, UINT64_C(0xffda06e38e9f09df)},
    {0x1648c0, 128, UINT64_C(0xbaacd9956dbc4ec2)},
    {0x164940, 128, UINT64_C(0x1d898c482c5f5b3c)},
    {0x1649c0, 10, UINT64_C(0x664cd462e7f6e932)},
    {0x164db0, 59, UINT64_C(0x14adc4014bfbb367)},
    {0x31cd00, 128, UINT64_C(0xabd3083f1d898e32)},
    {0x31cd80, 128, UINT64_C(0x3fc4e54cdb7036e6)},
    {0x31ce00, 128, UINT64_C(0xe4b77b1ffa6d4dde)},
    {0x31ce80, 128, UINT64_C(0x3b8a09515d320123)},
    {0x31cf00, 16, UINT64_C(0x0cc57194b1960555)},
    {0x31e520, 112, UINT64_C(0x5decfa5550c92f13)},
    {0x167980, 128, UINT64_C(0xbeb606c7f65ab40f)},
    {0x167a00, 28, UINT64_C(0xcc3d0d002fd5faf2)},
    {0x16ad40, 128, UINT64_C(0x8738a30fb2de4090)},
    {0x16adc0, 128, UINT64_C(0x284022d3c74a81c6)},
    {0x16ae40, 128, UINT64_C(0x5ab46c9845dff196)},
    {0x16aec0, 128, UINT64_C(0x7a0495c24d34ae4d)},
    {0x16af40, 128, UINT64_C(0x1fc7e7375c886785)},
    {0x16afc0, 128, UINT64_C(0xe2dc4a8356ae7adc)},
    {0x16b040, 128, UINT64_C(0x38e716ca2eae7ce3)},
    {0x16b0c0, 128, UINT64_C(0x754c9c18321734ab)},
    {0x16b140, 128, UINT64_C(0x0306379330a951fa)},
    {0x16b1c0, 128, UINT64_C(0xa5a521e4861cc0b2)},
    {0x16b240, 128, UINT64_C(0x724269a822b74edd)},
    {0x16b2c0, 128, UINT64_C(0x199c25ef0acff87a)},
    {0x16b340, 128, UINT64_C(0x452ffce66c57572a)},
    {0x16b3c0, 64, UINT64_C(0x4c40744076e754e6)},
    {0x17b3e0, 128, UINT64_C(0x12166432e80bd6f1)},
    {0x17b460, 128, UINT64_C(0x8778e15ec44b0b82)},
    {0x17b4e0, 48, UINT64_C(0x847b815b37416d6b)},
    {0x188300, 128, UINT64_C(0x71e60f8dd5b4d384)},
    {0x188380, 112, UINT64_C(0xc9b73979212b9286)},
    {0x17cde0, 128, UINT64_C(0xd519798b88960391)},
    {0x17ce60, 128, UINT64_C(0x34165e1060c30762)},
    {0x17cee0, 128, UINT64_C(0xe093db0c5e14d00b)},
    {0x17cf60, 128, UINT64_C(0xebd7314951195918)},
    {0x17cfe0, 128, UINT64_C(0x9784667b4862ba28)},
    {0x17d060, 128, UINT64_C(0xe52280b1e0c825f7)},
    {0x17d0e0, 128, UINT64_C(0xf348a3e79d86c1a1)},
    {0x17d160, 128, UINT64_C(0x525c4d79c60a65f0)},
    {0x17d1e0, 128, UINT64_C(0x63dfc95266370cb1)},
    {0x17d260, 128, UINT64_C(0x771c8aa1fe55962e)},
    {0x17d2e0, 128, UINT64_C(0x02d389944263fd6c)},
    {0x17d360, 128, UINT64_C(0xb14dae4ed82ede72)},
    {0x17d3e0, 128, UINT64_C(0x8d8c79868c05522a)},
    {0x17d460, 128, UINT64_C(0x129703412ffdbb0f)},
    {0x17d4e0, 128, UINT64_C(0xede5ed7c05902a97)},
    {0x17d560, 128, UINT64_C(0xe0bab44c93c2b001)},
    {0x17d5e0, 128, UINT64_C(0xfa181fa9e67ae466)},
    {0x17d660, 128, UINT64_C(0x867b974456b503cc)},
    {0x17d6e0, 128, UINT64_C(0x2aa12a6f1466500a)},
    {0x17d760, 4, UINT64_C(0x804e2f23c9787d2d)},
    {0x19a5b0, 128, UINT64_C(0x0d1131d59afede12)},
    {0x19a630, 128, UINT64_C(0x3f2827877d584d46)},
    {0x19a6b0, 128, UINT64_C(0xf7f7cbaf3eed0426)},
    {0x19a730, 128, UINT64_C(0x65785a2bf87768ae)},
    {0x19a7b0, 128, UINT64_C(0x007f285259d523fd)},
    {0x19a830, 128, UINT64_C(0xb815d629110d34c5)},
    {0x19a8b0, 128, UINT64_C(0xabfeb1125d793bd5)},
    {0x19a930, 24, UINT64_C(0x2b54a45831ccee59)},
    {0x31d570, 128, UINT64_C(0xd4b1b7541d268fdf)},
    {0x31d5f0, 128, UINT64_C(0x9666776edd457dc7)},
    {0x31d670, 128, UINT64_C(0x6c3cf29b2471ecc3)},
    {0x31d6f0, 128, UINT64_C(0x96511dc65721c716)},
    {0x31d770, 128, UINT64_C(0xd2f3a4d8ba8a594b)},
    {0x31d7f0, 128, UINT64_C(0xf6666a9854369500)},
    {0x31d870, 128, UINT64_C(0x52afc4c888d14840)},
    {0x31d8f0, 128, UINT64_C(0x572f1b164a09315f)},
    {0x31d970, 128, UINT64_C(0xf51eae9a064dc7da)},
    {0x31d9f0, 128, UINT64_C(0x9ea9538a6ebc1609)},
    {0x31da70, 128, UINT64_C(0x7261b23089921e35)},
    {0x31daf0, 128, UINT64_C(0x36898fb8ceea3913)},
    {0x31db70, 128, UINT64_C(0xa258dd1df505cfe2)},
    {0x31dbf0, 128, UINT64_C(0x1f1e63bea2f8cf7b)},
    {0x31dc70, 128, UINT64_C(0x7ab8d05ab1601fa5)},
    {0x31dcf0, 128, UINT64_C(0xa78e2777d07a76d1)},
    {0x31dd70, 128, UINT64_C(0x7d8128e430bf56fe)},
    {0x31ddf0, 128, UINT64_C(0x4fb38818c4e24f2f)},
    {0x31de70, 128, UINT64_C(0x8a6f6604dcfa56f7)},
    {0x31def0, 128, UINT64_C(0x028700df29cac67d)},
    {0x31df70, 128, UINT64_C(0xcdf135d513777c6b)},
    {0x31dff0, 128, UINT64_C(0x9f56df37a6ec9747)},
    {0x31e070, 128, UINT64_C(0xf59541d8dcea77f8)},
    {0x31e0f0, 128, UINT64_C(0x33dd903986ba77d9)},
    {0x31e170, 112, UINT64_C(0x590e55dad8c9cc27)},
    {0x30dd60, 64, UINT64_C(0xccdef67c75882c82)},
    {0x44b878, 64, UINT64_C(0x00672f6fc382ba95)},
    {0x42a354, 128, UINT64_C(0x976ab3acff8e85dc)},
    {0x42a3d4, 128, UINT64_C(0x9209155521574998)},
    {0x42a454, 128, UINT64_C(0x4fccd498efbed351)},
    {0x42a4d4, 128, UINT64_C(0x48a7178fd486a6cf)},
    {0x42a554, 84, UINT64_C(0xbccea85e19c96f32)},
    {0x42ab80, 128, UINT64_C(0xe3a0df8b24fc9120)},
    {0x42ac00, 128, UINT64_C(0x69c98e6f6b4a8b03)},
    {0x42ac80, 128, UINT64_C(0xa332c745ea2d9451)},
    {0x42ad00, 128, UINT64_C(0xd8350c3098a09968)},
    {0x42ad80, 128, UINT64_C(0xe03a2bdae7259acc)},
    {0x42ae00, 128, UINT64_C(0x03b32a0208a43c55)},
    {0x42ae80, 32, UINT64_C(0xd0b381e7b4637b3d)},
    {0x334760, 96, UINT64_C(0x51a38dfd9f25be65)},
    {0x343fe0, 128, UINT64_C(0x7490a88d9fd54382)},
    {0x344060, 128, UINT64_C(0xa8a40f9e11e5a1f3)},
    {0x3440e0, 128, UINT64_C(0x6b37923c33fc20d3)},
    {0x344160, 128, UINT64_C(0x901da27fd0c61074)},
    {0x3441e0, 128, UINT64_C(0x29aca597a9bce1f5)},
    {0x344260, 128, UINT64_C(0x0212a8fa67a989b6)},
    {0x3442e0, 101, UINT64_C(0xc6cf0ea65a105205)},
    {0x345c30, 128, UINT64_C(0x0c5bbf3f8dd37971)},
    {0x345cb0, 128, UINT64_C(0xe9e2214e39452eb3)},
    {0x345d30, 8, UINT64_C(0x61c24cc0234008f9)},
};
/* Only before title entry with the sole vCPU stopped. No pointers survive.
 * OFF never rewrites a suspended continuation: restart loads a native XBE.
 * Caller validates mappings, then publishes helper/data owners before consumers. */
static inline bool ngb_fast_io_plan(NgbFastIoRead read, void *opaque,
                                    bool enable, NgbFastIoPlan *plan)
{
    uint8_t state[20];
    bool original = true, owned = true;
    plan->count = 0;
    if (!enable) return true;
    if (!read || !read(opaque, 0xc0608c, state, sizeof(state))) return false;
    for (unsigned i = 0; i < sizeof(state); i++) if (state[i]) return false;
    for (unsigned i = 0; i < NGB_FAST_IO_SITES; i++) {
        uint8_t bytes[NGB_FAST_IO_BYTES]; unsigned n = ngb_fast_io_sites[i].size;
        if (!read(opaque, ngb_fast_io_sites[i].address, bytes, n)) return false;
        original &= !memcmp(bytes, ngb_fast_io_sites[i].original, n);
        owned &= !memcmp(bytes, ngb_fast_io_sites[i].owned, n);
    }
    if (!original && !owned) return false;
    for (unsigned i = 0; i < sizeof(ngb_fast_io_sources) / sizeof(ngb_fast_io_sources[0]); i++) {
        uint8_t bytes[128];
        uint32_t a = ngb_fast_io_sources[i].address;
        unsigned n = ngb_fast_io_sources[i].size;
        if (!read(opaque, a, bytes, n)) return false;
        for (unsigned s = 0; s < NGB_FAST_IO_SITES; s++) for (unsigned j = 0; j < ngb_fast_io_sites[s].size; j++) {
            uint32_t p = ngb_fast_io_sites[s].address + j;
            if (p >= a && p - a < n) bytes[p - a] = ngb_fast_io_sites[s].original[j];
        }
        if (ngb_io_hash(UINT64_C(14695981039346656037), bytes, n) !=
            ngb_fast_io_sources[i].hash) return false;
    }
    if (owned) return true;
    for (unsigned i = 0; i < NGB_FAST_IO_SITES; i++) {
        NgbFastIoIntent *p = &plan->writes[plan->count++];
        p->address = ngb_fast_io_sites[i].address;
        p->size = ngb_fast_io_sites[i].size;
        memcpy(p->bytes, ngb_fast_io_sites[i].owned, p->size);
    }
    return true;
}
#endif
