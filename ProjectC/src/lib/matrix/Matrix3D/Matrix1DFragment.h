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

typedef struct {
    float*   ptr;      // Con trỏ trực tiếp tới phần tử (x=0, y, z) trong RAM
    uint32_t length;   // Độ dài sợi (= dim_x)
    uint32_t y;        // Tọa độ Y
    uint32_t z;        // Tọa độ Z
    uint64_t bitmask;  // Bitmask định danh sợi (nếu tổng số sợi <= 64)
} FMat3_FragX;

static inline uint64_t fmat3_frag_x_bitmask(uint32_t y, uint32_t z, uint32_t dim_y) {
    uint32_t fiber_idx = (z * dim_y) + y;
    return (fiber_idx < 64) ? (1ULL << fiber_idx) : 0ULL;
}

static inline FMat3_FragX fmat3_get_frag_x(FloatMatrix3* m, uint32_t y, uint32_t z) {
    FMat3_FragX frag;
    frag.ptr     = &m->data[fmat3_index(m, 0, y, z)];
    frag.length  = m->dim_x;
    frag.y       = y;
    frag.z       = z;
    frag.bitmask = fmat3_frag_x_bitmask(y, z, m->dim_y);
    return frag;
}

// Xử lý SIMD AVX2 trên 1 sợi X-Fiber bất kỳ độ dài
typedef __m256 (*FMat3_FragX_AVX2_Op)(__m256 vec, void* user_data);

static inline void fmat3_frag_x_apply_avx2(FMat3_FragX* frag, FMat3_FragX_AVX2_Op op, void* user_data) {
    uint32_t x = 0;
    for (; x + 8 <= frag->length; x += 8) {
        __m256 v = _mm256_loadu_ps(&frag->ptr[x]);
        v = op(v, user_data);
        _mm256_storeu_ps(&frag->ptr[x], v);
    }
    if (x < frag->length) {
        ALIGN32 float buf[8] = {0};
        uint32_t rem = frag->length - x;
        memcpy(buf, &frag->ptr[x], rem * sizeof(float));

        __m256 v = _mm256_load_ps(buf);
        v = op(v, user_data);
        _mm256_store_ps(buf, v);

        memcpy(&frag->ptr[x], buf, rem * sizeof(float));
    }
}

// Auto-iterator quét toàn bộ không gian YZ
typedef void (*FMat3_FragX_Callback)(FMat3_FragX* frag, void* user_data);

static inline void fmat3_process_all_x_simd(FloatMatrix3* m, FMat3_FragX_Callback callback, void* user_data, uint64_t* out_mask) {
    uint64_t mask = 0;
    for (uint32_t z = 0; z < m->dim_z; z++) {
        for (uint32_t y = 0; y < m->dim_y; y++) {
            FMat3_FragX frag = fmat3_get_frag_x(m, y, z);
            if (callback) {
                callback(&frag, user_data);
            }
            mask |= frag.bitmask;
        }
    }
    if (out_mask) *out_mask = mask;
}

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
