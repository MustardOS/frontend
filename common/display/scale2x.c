#include <stddef.h>
#include <stdint.h>
#include "scale2x.h"

#define SCALE2_X_IMPL(NAME, TYPE)                                                                                      \
    static inline void NAME##_px(                                                                                      \
        const TYPE b, const TYPE d, const TYPE e, const TYPE f, const TYPE h, TYPE *out0, TYPE *out1                   \
    ) {                                                                                                                \
        TYPE e0 = e, e1 = e, e2 = e, e3 = e;                                                                           \
        if (b != h && d != f) {                                                                                        \
            e0 = (d == b) ? d : e;                                                                                     \
            e1 = (b == f) ? f : e;                                                                                     \
            e2 = (d == h) ? d : e;                                                                                     \
            e3 = (h == f) ? f : e;                                                                                     \
        }                                                                                                              \
                                                                                                                       \
        out0[0] = e0;                                                                                                  \
        out0[1] = e1;                                                                                                  \
        out1[0] = e2;                                                                                                  \
        out1[1] = e3;                                                                                                  \
    }                                                                                                                  \
                                                                                                                       \
    static inline TYPE NAME##_mask(const int c) {                                                                      \
        return (TYPE) - (TYPE) c;                                                                                      \
    }                                                                                                                  \
                                                                                                                       \
    static inline TYPE NAME##_pick(const TYPE m, const TYPE a, const TYPE e) {                                         \
        return (TYPE) ((a & m) | (e & (TYPE) ~m));                                                                     \
    }                                                                                                                  \
                                                                                                                       \
    static void NAME##_inner(                                                                                          \
        const TYPE *restrict up, const TYPE *restrict row, const TYPE *restrict down, TYPE *restrict out0,             \
        TYPE *restrict out1, const int width                                                                           \
    ) {                                                                                                                \
        int x = 1;                                                                                                     \
        for (; x + 8 < width; x += 8) {                                                                                \
            TYPE e0[8], e1[8], e2[8], e3[8];                                                                           \
            for (int k = 0; k < 8; k++) {                                                                              \
                const TYPE b = up[x + k], d = row[x + k - 1], e = row[x + k], f = row[x + k + 1], h = down[x + k];     \
                const TYPE m = NAME##_mask((b != h) & (d != f));                                                       \
                e0[k] = NAME##_pick(m & NAME##_mask(d == b), d, e);                                                    \
                e1[k] = NAME##_pick(m & NAME##_mask(b == f), f, e);                                                    \
                e2[k] = NAME##_pick(m & NAME##_mask(d == h), d, e);                                                    \
                e3[k] = NAME##_pick(m & NAME##_mask(h == f), f, e);                                                    \
            }                                                                                                          \
            for (int k = 0; k < 8; k++) {                                                                              \
                out0[(x + k) * 2] = e0[k];                                                                             \
                out0[(x + k) * 2 + 1] = e1[k];                                                                         \
                out1[(x + k) * 2] = e2[k];                                                                             \
                out1[(x + k) * 2 + 1] = e3[k];                                                                         \
            }                                                                                                          \
        }                                                                                                              \
        for (; x + 1 < width; x++)                                                                                     \
            NAME##_px(up[x], row[x - 1], row[x], row[x + 1], down[x], out0 + x * 2, out1 + x * 2);                     \
    }                                                                                                                  \
                                                                                                                       \
    void NAME(                                                                                                         \
        const TYPE *src, TYPE *dst, const int width, const int height, const int src_pitch_px, const int dst_pitch_px  \
    ) {                                                                                                                \
        for (int y = 0; y < height; y++) {                                                                             \
            const TYPE *row = src + (size_t) y * src_pitch_px;                                                         \
            const TYPE *row_up = src + (size_t) (y > 0 ? y - 1 : y) * src_pitch_px;                                    \
            const TYPE *row_down = src + (size_t) (y < height - 1 ? y + 1 : y) * src_pitch_px;                         \
            TYPE *out0 = dst + (size_t) (y * 2) * dst_pitch_px;                                                        \
            TYPE *out1 = dst + (size_t) (y * 2 + 1) * dst_pitch_px;                                                    \
                                                                                                                       \
            NAME##_px(row_up[0], row[0], row[0], row[width > 1 ? 1 : 0], row_down[0], out0, out1);                     \
                                                                                                                       \
            NAME##_inner(row_up, row, row_down, out0, out1, width);                                                    \
                                                                                                                       \
            if (width > 1) {                                                                                           \
                const int x = width - 1;                                                                               \
                NAME##_px(row_up[x], row[x - 1], row[x], row[x], row_down[x], out0 + x * 2, out1 + x * 2);             \
            }                                                                                                          \
        }                                                                                                              \
    }

SCALE2_X_IMPL(scale2_x_16, uint16_t)
SCALE2_X_IMPL(scale2_x_32, uint32_t)

#define SCALE3_X_IMPL(NAME, TYPE)                                                                                      \
    static inline void NAME##_px(                                                                                      \
        const TYPE a, const TYPE b, const TYPE c, const TYPE d, const TYPE e, const TYPE f, const TYPE g,              \
        const TYPE h, const TYPE ii, TYPE *out0, TYPE *out1, TYPE *out2                                                \
    ) {                                                                                                                \
        TYPE e0 = e, e1 = e, e2 = e, e3 = e, e5 = e, e6 = e, e7 = e, e8 = e;                                           \
        if (b != h && d != f) {                                                                                        \
            e0 = (d == b) ? d : e;                                                                                     \
            e1 = ((d == b && e != c) || (b == f && e != a)) ? b : e;                                                   \
            e2 = (b == f) ? f : e;                                                                                     \
            e3 = ((d == b && e != g) || (d == h && e != a)) ? d : e;                                                   \
            e5 = ((b == f && e != ii) || (h == f && e != c)) ? f : e;                                                  \
            e6 = (d == h) ? d : e;                                                                                     \
            e7 = ((d == h && e != ii) || (h == f && e != g)) ? h : e;                                                  \
            e8 = (h == f) ? f : e;                                                                                     \
        }                                                                                                              \
                                                                                                                       \
        out0[0] = e0;                                                                                                  \
        out0[1] = e1;                                                                                                  \
        out0[2] = e2;                                                                                                  \
        out1[0] = e3;                                                                                                  \
        out1[1] = e;                                                                                                   \
        out1[2] = e5;                                                                                                  \
        out2[0] = e6;                                                                                                  \
        out2[1] = e7;                                                                                                  \
        out2[2] = e8;                                                                                                  \
    }                                                                                                                  \
                                                                                                                       \
    static inline TYPE NAME##_mask(const int c) {                                                                      \
        return (TYPE) - (TYPE) c;                                                                                      \
    }                                                                                                                  \
                                                                                                                       \
    static inline TYPE NAME##_pick(const TYPE m, const TYPE a, const TYPE e) {                                         \
        return (TYPE) ((a & m) | (e & (TYPE) ~m));                                                                     \
    }                                                                                                                  \
                                                                                                                       \
    static void NAME##_inner(                                                                                          \
        const TYPE *restrict up, const TYPE *restrict row, const TYPE *restrict down, TYPE *restrict out0,             \
        TYPE *restrict out1, TYPE *restrict out2, const int width                                                      \
    ) {                                                                                                                \
        int x = 1;                                                                                                     \
        for (; x + 8 < width; x += 8) {                                                                                \
            TYPE e0[8], e1[8], e2[8], e3[8], e4[8], e5[8], e6[8], e7[8], e8[8];                                        \
            for (int k = 0; k < 8; k++) {                                                                              \
                const TYPE a = up[x + k - 1], b = up[x + k], c = up[x + k + 1];                                        \
                const TYPE d = row[x + k - 1], e = row[x + k], f = row[x + k + 1];                                     \
                const TYPE g = down[x + k - 1], h = down[x + k], ii = down[x + k + 1];                                 \
                const TYPE m = NAME##_mask((b != h) & (d != f));                                                       \
                e0[k] = NAME##_pick(m & NAME##_mask(d == b), d, e);                                                    \
                e1[k] = NAME##_pick(m & NAME##_mask(((d == b) & (e != c)) | ((b == f) & (e != a))), b, e);             \
                e2[k] = NAME##_pick(m & NAME##_mask(b == f), f, e);                                                    \
                e3[k] = NAME##_pick(m & NAME##_mask(((d == b) & (e != g)) | ((d == h) & (e != a))), d, e);             \
                e4[k] = e;                                                                                             \
                e5[k] = NAME##_pick(m & NAME##_mask(((b == f) & (e != ii)) | ((h == f) & (e != c))), f, e);            \
                e6[k] = NAME##_pick(m & NAME##_mask(d == h), d, e);                                                    \
                e7[k] = NAME##_pick(m & NAME##_mask(((d == h) & (e != ii)) | ((h == f) & (e != g))), h, e);            \
                e8[k] = NAME##_pick(m & NAME##_mask(h == f), f, e);                                                    \
            }                                                                                                          \
            for (int k = 0; k < 8; k++) {                                                                              \
                out0[(x + k) * 3] = e0[k];                                                                             \
                out0[(x + k) * 3 + 1] = e1[k];                                                                         \
                out0[(x + k) * 3 + 2] = e2[k];                                                                         \
                out1[(x + k) * 3] = e3[k];                                                                             \
                out1[(x + k) * 3 + 1] = e4[k];                                                                         \
                out1[(x + k) * 3 + 2] = e5[k];                                                                         \
                out2[(x + k) * 3] = e6[k];                                                                             \
                out2[(x + k) * 3 + 1] = e7[k];                                                                         \
                out2[(x + k) * 3 + 2] = e8[k];                                                                         \
            }                                                                                                          \
        }                                                                                                              \
        for (; x + 1 < width; x++)                                                                                     \
            NAME##_px(                                                                                                 \
                up[x - 1], up[x], up[x + 1], row[x - 1], row[x], row[x + 1], down[x - 1], down[x], down[x + 1],        \
                out0 + x * 3, out1 + x * 3, out2 + x * 3                                                               \
            );                                                                                                         \
    }                                                                                                                  \
                                                                                                                       \
    void NAME(                                                                                                         \
        const TYPE *src, TYPE *dst, const int width, const int height, const int src_pitch_px, const int dst_pitch_px  \
    ) {                                                                                                                \
        for (int y = 0; y < height; y++) {                                                                             \
            const TYPE *row = src + (size_t) y * src_pitch_px;                                                         \
            const TYPE *row_up = src + (size_t) (y > 0 ? y - 1 : y) * src_pitch_px;                                    \
            const TYPE *row_down = src + (size_t) (y < height - 1 ? y + 1 : y) * src_pitch_px;                         \
            TYPE *out0 = dst + (size_t) (y * 3) * dst_pitch_px;                                                        \
            TYPE *out1 = dst + (size_t) (y * 3 + 1) * dst_pitch_px;                                                    \
            TYPE *out2 = dst + (size_t) (y * 3 + 2) * dst_pitch_px;                                                    \
                                                                                                                       \
            {                                                                                                          \
                const int xr = width > 1 ? 1 : 0;                                                                      \
                NAME##_px(                                                                                             \
                    row_up[0], row_up[0], row_up[xr], row[0], row[0], row[xr], row_down[0], row_down[0], row_down[xr], \
                    out0, out1, out2                                                                                   \
                );                                                                                                     \
            }                                                                                                          \
                                                                                                                       \
            NAME##_inner(row_up, row, row_down, out0, out1, out2, width);                                              \
                                                                                                                       \
            if (width > 1) {                                                                                           \
                const int x = width - 1;                                                                               \
                NAME##_px(                                                                                             \
                    row_up[x - 1], row_up[x], row_up[x], row[x - 1], row[x], row[x], row_down[x - 1], row_down[x],     \
                    row_down[x], out0 + x * 3, out1 + x * 3, out2 + x * 3                                              \
                );                                                                                                     \
            }                                                                                                          \
        }                                                                                                              \
    }

SCALE3_X_IMPL(scale3_x_16, uint16_t)
SCALE3_X_IMPL(scale3_x_32, uint32_t)
