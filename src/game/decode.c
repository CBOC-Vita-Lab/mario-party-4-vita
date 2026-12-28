#include "game/data.h"
#include "dolphin/os.h"
#ifdef TARGET_PC
#include <string.h>
#endif

typedef struct Decode_s
{
    u8 *src;
    u8 *dst;
    u32 size;
} DECODE;

#ifndef TARGET_PC
static u8 textBuffer[1024];
#endif

#ifdef TARGET_PC
static void HuDecodeNone(DECODE *decode)
{
    if (decode->size) {
        memcpy(decode->dst, decode->src, decode->size);
        decode->src += decode->size;
        decode->dst += decode->size;
        decode->size = 0;
    }
}

/* the bytes of one match, d back from dst (d >= 1), left = room up to the end of the output.  Most matches are 3 to 18 bytes long: where the output has
 * room behind it and the source is far enough back, fixed 16-byte moves replace a call with a variable length (they may write past len: overwritten next) */
static inline void DecodeCopyMatch(u8 *dst, u32 d, u32 len, u32 left)
{
    const u8 *src = dst - d;
    if (d >= 16 && left >= len + 16) {
        do {
            memcpy(dst, src, 16);
            dst += 16;
            src += 16;
        } while (len > 16 && (len -= 16));
        return;
    }
    if (d == 1) {
        memset(dst, dst[-1], len);
        return;
    }
    do {
        *dst++ = *src++;
    } while (--len);
}

/* The console keeps the last 1024 bytes in a ring that starts as zeros, written from place 958 on; a match names its place in the ring.  The same bytes
 * lie in the output already, (place written next - place named) back, 1024 for 0: no ring, nothing written twice, no static buffer. */
static void HuDecodeLz(DECODE *decode)
{
    const u8 *src = decode->src;
    u8 *const start = decode->dst;
    u8 *const end = start + decode->size;
    u8 *dst = start;
    u32 flag = 0;

    while (dst < end) {
        flag >>= 1;
        if (!(flag & 0x100)) {
            flag = (*src++) | 0xFF00;
            if (flag == 0xFFFF && end - dst >= 8) { /* eight plain bytes */
                memcpy(dst, src, 8);
                dst += 8;
                src += 8;
                flag = 0;
                continue;
            }
        }
        if (flag & 0x1) {
            *dst++ = *src++;
        } else {
            const u32 at = src[0] | ((src[1] & 0xC0u) << 2);
            u32 len = (src[1] & 0x3Fu) + 3;
            u32 done = (u32)(dst - start);
            u32 d = (958 + done - at) & 0x3FF;
            src += 2;
            if (d == 0) {
                d = 1024;
            }
            if (len > (u32)(end - dst)) {
                len = (u32)(end - dst);
            }
            if (d > done) { /* from before the first byte: zeros */
                u32 zero = d - done;
                if (zero > len) {
                    zero = len;
                }
                memset(dst, 0, zero);
                dst += zero;
                len -= zero;
            }
            if (len) {
                DecodeCopyMatch(dst, d, len, (u32)(end - dst));
                dst += len;
            }
        }
    }
    decode->src = (u8 *)src;
    decode->dst = dst;
    decode->size = 0;
}

#ifdef BYTESWAPPING
#define SlideReadUintPtr(p, dest) do { \
    u32 _v; \
    memcpy(&_v, (p), 4); \
    *(dest) = __builtin_bswap32(_v); \
    (p) += 4; \
} while (0)
#else
#define SlideReadUintPtr(p, dest) do { \
    u32 _v; \
    memcpy(&_v, (p), 4); \
    *(dest) = _v; \
    (p) += 4; \
} while (0)
#endif

static void HuDecodeSlide(DECODE *decode)
{
    const u8 *in = decode->src;
    u8 *dst = decode->dst;
    u8 *dstPOrig = dst;
    u32 size = decode->size;
    u32 flagLen = 0;
    u32 flag = 0;
    u32 hdrSize;

    SlideReadUintPtr(in, &hdrSize);
    (void)hdrSize;
    while (size) {
        if (flagLen == 0) {
            SlideReadUintPtr(in, &flag);
            flagLen = 32;
        }
        if (flag >> 31) {
            *dst++ = *in++;
            size--;
        } else {
            u32 dist = ((u32)in[0] << 8) | in[1];
            u32 len = (dist >> 12) & 0xF;
            in += 2;
            dist &= 0xFFF;
            if (len == 0) {
                len = (*in++) + 18;
            } else {
                len += 2;
            }
            size -= len;
            if (dist == 0) {
                u8 fill = (dst == dstPOrig) ? 0 : dst[-1];
                memset(dst, fill, len);
                dst += len;
            } else {
                u32 d = dist + 1;
                size_t pos = (size_t)(dst - dstPOrig);
                if (pos < d) {
                    u32 zeroLen = (u32)(d - pos);
                    if (zeroLen > len) {
                        zeroLen = len;
                    }
                    memset(dst, 0, zeroLen);
                    dst += zeroLen;
                    len -= zeroLen;
                }
                if (len) {
                    DecodeCopyMatch(dst, d, len, size + len);
                    dst += len;
                }
            }
        }
        flag <<= 1;
        flagLen--;
    }
    decode->src = (u8 *)in;
    decode->dst = dst;
    decode->size = size;
}

static void HuDecodeFslide(DECODE *decode)
{
    const u8 *in = decode->src;
    u8 *dst = decode->dst;
    u32 size = decode->size;
    u32 flagLen = 0;
    u32 flag = 0;
    u32 hdrSize;

    SlideReadUintPtr(in, &hdrSize);
    (void)hdrSize;
    while (size) {
        if (flagLen == 0) {
            SlideReadUintPtr(in, &flag);
            flagLen = 32;
        }
        if (flag >> 31) {
            *dst++ = *in++;
            size--;
        } else {
            u32 dist = ((u32)in[0] << 8) | in[1];
            u32 len = (dist >> 12) & 0xF;
            in += 2;
            dist &= 0xFFF;
            if (len == 0) {
                len = (*in++) + 18;
            } else {
                len += 2;
            }
            size -= len;
            if (dist == 0) {
                memset(dst, dst[-1], len);
                dst += len;
            } else {
                u32 d = dist + 1;
                DecodeCopyMatch(dst, d, len, size + len);
                dst += len;
            }
        }
        flag <<= 1;
        flagLen--;
    }
    decode->src = (u8 *)in;
    decode->dst = dst;
    decode->size = size;
}

static void HuDecodeRle(DECODE *decode)
{
    const u8 *src = decode->src;
    u8 *dst = decode->dst;
    u32 rem = decode->size;
    while (rem) {
        s32 size = *src++;
        if (size < 128) {
            u8 fill = *src++;
            memset(dst, fill, (size_t)size);
            dst += size;
        } else {
            size -= 128;
            memcpy(dst, src, (size_t)size);
            src += size;
            dst += size;
        }
        rem -= (u32)size;
    }
    decode->src = (u8 *)src;
    decode->dst = dst;
    decode->size = rem;
}
#else
static void HuDecodeNone(DECODE *decode)
{
    while(decode->size) {
        *decode->dst++ = *decode->src++;
        decode->size--;
    }
}

static void HuDecodeLz(DECODE *decode)
{
    u16 flag, pos;
    s32 i, j, copyLen;
    flag = 0;
    pos = 958;

    for(i=0; i<1024; i++) {
        textBuffer[i] = 0;
    }
    while(decode->size) {
        flag >>= 1;
        if(!(flag & 0x100)) {
            flag = (*decode->src++)|0xFF00;
        }
        if(flag & 0x1) {
            textBuffer[pos++] = *decode->dst++ = *decode->src++;
            pos = pos & 0x3FF;
            decode->size--;
        } else {
            i = *decode->src++;
            copyLen = *decode->src++;
            i |= ((copyLen & ~0x3F) << 2);
            copyLen = (copyLen & 0x3F)+3;
            for(j=0; j<copyLen; j++) {
                textBuffer[pos++] = *decode->dst++ = textBuffer[(i+j) & 0x3FF];
                pos &= 0x3FF;
            }
            decode->size -= j;
        }
    }
}

static inline void SlideReadHeader(DECODE *decode)
{
    s32 size;
    size = (*decode->src++) << 24;
    size += (*decode->src++) << 16;
    size += (*decode->src++) << 8;
    size += *decode->src++;
}

static void HuDecodeSlide(DECODE *decode)
{
    u8 *dstPOrig;
    u32 flagLen, flag;
    SlideReadHeader(decode);
    flagLen = 0;
    flag = 0;
    dstPOrig = decode->dst;
    while(decode->size) {
        if(flagLen == 0) {
#if defined(__MWERKS__) || defined(BYTESWAPPING)
            flag = (*decode->src++) << 24;
            flag += (*decode->src++) << 16;
            flag += (*decode->src++) << 8;
            flag += *decode->src++;
#else
            flag = *decode->src++;
            flag += (*decode->src++) << 8;
            flag += (*decode->src++) << 16;
            flag += (*decode->src++) << 24;
#endif
            flagLen = 32;
        }
        if(flag >> 31) {
            *decode->dst++ = (s32)*decode->src++;
            decode->size--;
        } else {
            u8 *src;
            u32 dist, len;
            dist = *decode->src++ << 8;
            dist += *decode->src++;
            len = (dist >> 12) & 0xF;
            dist &= 0xFFF;
            src = decode->dst-dist;
            if(len == 0) {
                len = (*decode->src++)+18;
            } else {
                len += 2;
            }
            decode->size -= len;
            while(len) {
                if(src-1 < dstPOrig) {
                    *decode->dst++ = 0;
                } else {
                    *decode->dst++ = src[-1];
                }
                len--;
                src++;
            }
        }

        flag <<= 1;
        flagLen--;
    }
}

static void HuDecodeFslide(DECODE *decode)
{
    u32 flagLen, flag;
    SlideReadHeader(decode);
    flagLen = 0;
    flag = 0;
    while(decode->size) {
        if(flagLen == 0) {
#if defined(__MWERKS__) || defined(BYTESWAPPING)
            flag = (*decode->src++) << 24;
            flag += (*decode->src++) << 16;
            flag += (*decode->src++) << 8;
            flag += *decode->src++;
#else
            flag = *decode->src++;
            flag += (*decode->src++) << 8;
            flag += (*decode->src++) << 16;
            flag += (*decode->src++) << 24;
#endif
            flagLen = 32;
        }
        if(flag >> 31) {
            *decode->dst++ = (s32)*decode->src++;
            decode->size--;
        } else {
            u8 *src;
            u32 dist, len;
            dist = *decode->src++ << 8;
            dist += *decode->src++;
            len = (dist >> 12) & 0xF;
            dist &= 0xFFF;
            src = decode->dst-dist;
            if(len == 0) {
                len = (*decode->src++)+18;
            } else {
                len += 2;
            }
            decode->size -= len;
            while(len) {
                *decode->dst++ = src[-1];
                len--;
                src++;
            }
        }

        flag <<= 1;
        flagLen--;
    }
}

static void HuDecodeRle(DECODE *decode)
{
    s32 i;
    while(decode->size) {
        s32 size = *decode->src++;
        if(size < 128) {
            s32 fill = *decode->src++;
            for(i=0; i<size; i++) {
                *decode->dst++ = fill;
            }
        } else {
            size -= 128;
            for(i=0; i<size; i++) {
                *decode->dst++ = *decode->src++;
            }
        }
        decode->size -= size;
    }
}
#endif

#ifdef TARGET_PC
/* the decoders alone: no cache maintenance, any thread (port/runtime/load_plan.c unpacks the next scene's files on the disc thread) */
static void DecodeRun(void *src, void *dst, u32 size, s32 decodeType);
void HuDecodeRaw(void *src, void *dst, u32 size, s32 decodeType)
{
    DecodeRun(src, dst, size, decodeType);
}

void HuDecodeData(void *src, void *dst, u32 size, s32 decodeType)
{
    DecodeRun(src, dst, size, decodeType);
    DCFlushRange(dst, size);
}

static void DecodeRun(void *src, void *dst, u32 size, s32 decodeType)
#else
void HuDecodeData(void *src, void *dst, u32 size, s32 decodeType)
#endif
{
    struct Decode_s decode;
    struct Decode_s *decodeP = &decode;
    decodeP->src = src;
    decodeP->dst = dst;
    decodeP->size = size;
    switch(decodeType) {
        case DATA_DECODE_NONE:
            HuDecodeNone(decodeP);
            break;

        case DATA_DECODE_LZ:
            HuDecodeLz(decodeP);
            break;

        case DATA_DECODE_SLIDE:
            HuDecodeSlide(decodeP);
            break;

        case DATA_DECODE_FSLIDE_ALT:
            HuDecodeFslide(decodeP);
            break;

        case DATA_DECODE_FSLIDE:
            HuDecodeFslide(decodeP);
            break;

        case DATA_DECODE_RLE:
            HuDecodeRle(decodeP);
            break;
            
        default:
            OSReport("decode tyep unknown.(%x)\n", decodeType);
            break;
    }
#ifndef TARGET_PC
    DCFlushRange(dst, size);
#endif
}
