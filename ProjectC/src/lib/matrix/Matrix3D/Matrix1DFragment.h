#ifndef MATRIX_1D_FRAGMENT_H
#define MATRIX_1D_FRAGMENT_H

#include <stdint.h>
#include <immintrin.h>

#include "Matrix.h"

#if defined(__STDC_VERSION__) && __STDC_VERSION__ >= 201112L
    #include <stdalign.h>
    #define ALIGN32 alignas(32)
#elif defined(_MSC_VER)
    #define ALIGN32 __declspec(align(32))
#else
    #define ALIGN32 __attribute__((aligned(32)))
#endif

typedef struct
{
     __m128 vec;
     uint8_t y, z;
     uint8_t bitmasks;
} FragX3;

typedef struct
{
     __m128 vec;
     uint8_t x, z;
     uint8_t bitmasks;
} FragX2;

static inline uint32_t frag_calc_bitmask(uint8_t y, uint8_t z, uint8_t max_y) 
{
    uint8_t fiber_index = (z * max_y) + y;
    return (1U << fiber_index);
}

static inline FragX3 mat3x3x3_get_frag_x(const Mat3x3x3* m, uint8_t y, uint8_t z)
{
     FragX3 frag;
     frag.y = y;
     frag.z = z;
     frag.bitmasks = frag_calc_bitmask(y, z, 3);
     uint8_t idx = mat3x3x3_index(0, y, z);
     frag.vec = _mm_loadu_ps(&m->data[idx]);
     return frag;
}

static inline FragX3 mat3x2x3_get_frag_x(const Mat3x2x3* m, uint8_t y, uint8_t z)
{
     FragX3 frag;
     frag.y = y;
     frag.z = z;
     frag.bitmasks = frag_calc_bitmask(y, z, 2);
     uint8_t idx = mat3x2x3_index(0, y, z);
     frag.vec = _mm_loadu_ps(&m->data[idx]);
     return frag;
}

static inline FragX2 mat2x2x2_get_frag_x(const Mat2x2x2* m, uint8_t y, uint8_t z)
{
     FragX2 frag;
     frag.z = z;
     frag.y = y;
     frag.bitmasks = frag_calc_bitmask(y, z, 2);
     uint8_t idx = mat2x2x2_index(0, y, z);
     frag.vec = _mm_setzero_ps();
     frag.vec = _mm_loadl_pi(frag.vec, (const __m64*)&m->data[idx]);
     return frag;
}

static inline FragX2 mat2x3x2_get_frag_x(const Mat2x3x2* m, uint8_t y, uint8_t z)
{
     FragX2 frag;
     frag.y = y;
     frag.z = z;
     frag.bitmasks = frag_calc_bitmask(y, z, 3);
     uint8_t idx = mat2x3x2_index(0, y, z);
     frag.vec = _mm_setzero_ps();
     frag.vec = _mm_loadl_pi(frag.vec, (const __m64*)&m->data[idx]);
     return frag;
}

static inline void mat3x3x3_set_frag_x(Mat3x3x3* m, const FragX3* frag)
{
     uint8_t idx = mat3x3x3_index(0, frag->y, frag->z);
     float out[4];
     _mm_storeu_ps(out, frag->vec);
     m->data[idx]     = out[0];
     m->data[idx + 1] = out[1];
     m->data[idx + 2] = out[2];
}

typedef void (*FragX3_Callback)(FragX3* frag, void* user_data);

static inline void mat3x3x3_process_all_x_simd(Mat3x3x3* m, FragX3_Callback callback, void* user_data, uint32_t* out_mask) 
{
    uint32_t mask = 0;
    
    // Tự động quét toàn bộ không gian YZ
    for (uint8_t z = 0; z < 3; z++) {
        for (uint8_t y = 0; y < 3; y++) 
        {
            // 1. Trích xuất mảnh X3 thẳng vào thanh ghi SIMD
            FragX3 frag = mat3x3x3_get_frag_x(m, y, z);
            
            // 2. Thực thi hàm tính toán SIMD
            if (callback) 
            {
                callback(&frag, user_data);
            }
            
            // 3. Ghi kết quả từ thanh ghi SIMD ngược lại RAM
            mat3x3x3_set_frag_x(m, &frag);
            
            // 4. Tích lũy Bitmask
            mask |= frag.bitmasks;
        }
    }
    
    if (out_mask) *out_mask = mask; // Trả về 0x1FF (Đủ 9 sợi 1D)
}

#endif
