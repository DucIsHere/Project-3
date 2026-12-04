#ifndef MATRIX_2D_FRAGMENT_H
#define MATRIX_2D_FRAGMENT_H

#include <stdint.h>
#include <string.h>
#include <immintrin.h>
#include <stdalign.h>

#include "Matrix.h"

// Alignment 32-Byte bắt buộc cho AVX/AVX2
#if defined(__STDC_VERSION__) && __STDC_VERSION__ >= 201112L
    #include <stdalign.h>
#elif defined(_MSC_VER)
    #define __declspec(align(32))
#else
    #define __attribute__((aligned(32)))
#endif

// ==========================================================
// 1. CẤU TRÚC MẢNH 2D XZ DẸT DÙNG BỘ ĐỆM SIMD/AVX
// ==========================================================

// Mảnh 2D 3x3 (Cho Mat3x3x3 hoặc Mat3x2x3)
// 9 float + 3 float pad = 12 float (48 bytes) -> Vừa tròn 3 thanh ghi SSE __m128 hoặc 1.5 AVX2
typedef struct {
    float xz[12];      // Mảng phẳng dẹt chứa trọn vẹn mặt phẳng XZ tại tầng Y
    uint8_t y;         // Tọa độ tầng Y (Topology Tag)
    uint32_t bit_mask; // Bitmask đại diện tầng: (1U << y)
} FragXZ_3x3_SIMD;

// Mảnh 2D 2x2 (Cho Mat2x2x2 hoặc Mat2x3x2)
// 4 float = 16 bytes -> Vừa tròn 1 thanh ghi SSE __m128
typedef struct {
    float xz[4];       // Mảng phẳng dẹt chứa trọn vẹn mặt phẳng XZ 2x2
    uint8_t y;         // Tọa độ tầng Y
    uint32_t bit_mask; // Bitmask đại diện tầng: (1U << y)
} FragXZ_2x2_SIMD;

typedef struct {
    float*   xz;        // Mảng phẳng dẹt kích thước dim_x * dim_z (đã pad & align 32-byte)
    uint32_t dim_x;
    uint32_t dim_z;
    size_t   count;     // dim_x * dim_z
    size_t   capacity;  // Đã pad bội số của 8 cho AVX2
    uint32_t y;         // Tọa độ tầng Y
    uint64_t bit_mask;  // Bitmask đại diện tầng Y (nếu Y < 64)
} FMat3_FragXZ;

static inline FMat3_FragXZ fmat3_frag_xz_alloc(uint32_t dim_x, uint32_t dim_z) {
    FMat3_FragXZ frag = {0};
    frag.dim_x    = dim_x;
    frag.dim_z    = dim_z;
    frag.count    = (size_t)dim_x * (size_t)dim_z;
    frag.capacity = fmat3_pad_to_avx2(frag.count);
    frag.xz       = fmat3_alloc_aligned32(frag.capacity);
    if (frag.xz) {
        memset(frag.xz, 0, frag.capacity * sizeof(float));
    }
    return frag;
}

static inline void fmat3_frag_xz_free(FMat3_FragXZ* frag) {
    if (!frag) return;
    fmat3_free_aligned32(frag->xz);
    memset(frag, 0, sizeof(FMat3_FragXZ));
}

// Hút mặt phẳng 2D XZ tại tầng Y vào bộ đệm frag đã cấp phát sẵn
static inline void fmat3_get_frag_xz(const FloatMatrix3* m, uint32_t y, FMat3_FragXZ* out_frag) {
    out_frag->y        = y;
    out_frag->bit_mask = (y < 64) ? (1ULL << y) : 0ULL;

    size_t row_bytes = (size_t)m->dim_x * sizeof(float);
    for (uint32_t z = 0; z < m->dim_z; z++) {
        const float* src = &m->data[fmat3_index(m, 0, y, z)];
        memcpy(&out_frag->xz[(size_t)z * m->dim_x], src, row_bytes);
    }
}

// Đổ ngược mặt phẳng 2D XZ đã xử lý trở lại ma trận 3D
static inline void fmat3_set_frag_xz(FloatMatrix3* m, const FMat3_FragXZ* frag) {
    size_t row_bytes = (size_t)m->dim_x * sizeof(float);
    for (uint32_t z = 0; z < m->dim_z; z++) {
        float* dst = &m->data[fmat3_index(m, 0, frag->y, z)];
        memcpy(dst, &frag->xz[(size_t)z * m->dim_x], row_bytes);
    }
}

// Auto-iterator duyệt qua toàn bộ các tầng Y
typedef void (*FMat3_FragXZ_Callback)(FMat3_FragXZ* frag, void* user_data);

static inline void fmat3_process_all_xz_simd(FloatMatrix3* m, FMat3_FragXZ_Callback callback, void* user_data, uint64_t* out_mask) {
    uint64_t mask = 0;
    FMat3_FragXZ scratch = fmat3_frag_xz_alloc(m->dim_x, m->dim_z);
    if (!scratch.xz) return;

    for (uint32_t y = 0; y < m->dim_y; y++) {
        fmat3_get_frag_xz(m, y, &scratch);
        if (callback) {
            callback(&scratch, user_data);
        }
        fmat3_set_frag_xz(m, &scratch);
        mask |= scratch.bit_mask;
    }

    fmat3_frag_xz_free(&scratch);
    if (out_mask) *out_mask = mask;
}


// ==========================================================
// 2. HELPER: BITMASK TẦNG Y
// ==========================================================
static inline uint32_t frag_xz_calc_bitmask(uint8_t y) {
    return (1U << y);
}


// ==========================================================
// 3. TRÍCH XUẤT MẢNH 2D XZ BẰNG SIMD (HÚT CẠN TẦNG Y)
// ==========================================================

// --- Mat3x3x3 ---
static inline FragXZ_3x3_SIMD mat3x3x3_get_frag_xz_simd(const Mat3x3x3* m, uint8_t y) {
    FragXZ_3x3_SIMD frag;
    frag.y = y;
    frag.bit_mask = frag_xz_calc_bitmask(y);

    // Hút cạn 3 dải Z của tầng Y bằng SIMD Load
    for (uint8_t z = 0; z < 3; z++) {
        uint8_t idx = mat3x3x3_index(0, y, z);
        __m128 v = _mm_loadu_ps(&m->data[idx]);
        _mm_store_ps(&frag.xz[z * 3], v); // Lưu thẳng vào mảng dẹt đã align 32-byte
    }

    // Clear padding cho sạch thanh ghi SIMD
    frag.xz[9] = frag.xz[10] = frag.xz[11] = 0.0f;
    return frag;
}

// --- Mat2x3x2 ---
static inline FragXZ_2x2_SIMD mat2x3x2_get_frag_xz_simd(const Mat2x3x2* m, uint8_t y) {
    FragXZ_2x2_SIMD frag;
    frag.y = y;
    frag.bit_mask = frag_xz_calc_bitmask(y);

    uint8_t idx0 = mat2x3x2_index(0, y, 0);
    uint8_t idx1 = mat2x3x2_index(0, y, 1);

    // Gom 4 phần tử (Z=0: X0,X1 và Z=1: X0,X1) dồn dẹt vào 1 thanh ghi SSE
    frag.xz[0] = m->data[idx0];
    frag.xz[1] = m->data[idx0 + 1];
    frag.xz[2] = m->data[idx1];
    frag.xz[3] = m->data[idx1 + 1];

    return frag;
}


// ==========================================================
// 4. RECONSTRUCTION: ĐỔ MẢNH 2D ĐÃ XỬ LÝ TRỞ LẠI MA TRẬN 3D
// ==========================================================

static inline void mat3x3x3_set_frag_xz_simd(Mat3x3x3* m, const FragXZ_3x3_SIMD* frag) {
    for (uint8_t z = 0; z < 3; z++) {
        uint8_t idx = mat3x3x3_index(0, frag->y, z);
        // Ghi lại RAM 3D theo đúng vị trí hình học ban đầu
        m->data[idx]     = frag->xz[z * 3 + 0];
        m->data[idx + 1] = frag->xz[z * 3 + 1];
        m->data[idx + 2] = frag->xz[z * 3 + 2];
    }
}

static inline void mat2x3x2_set_frag_xz_simd(Mat2x3x2* m, const FragXZ_2x2_SIMD* frag) {
    uint8_t idx0 = mat2x3x2_index(0, frag->y, 0);
    uint8_t idx1 = mat2x3x2_index(0, frag->y, 1);

    m->data[idx0]     = frag->xz[0];
    m->data[idx0 + 1] = frag->xz[1];
    m->data[idx1]     = frag->xz[2];
    m->data[idx1 + 1] = frag->xz[3];
}


// ==========================================================
// 5. AUTO-ITERATOR: TỰ DỊCH Y TỪ 0..2 & TÁI CẤU TRÚC THỜI GIAN THỰC
// ==========================================================

typedef void (*FragXZ_3x3_SIMD_Callback)(FragXZ_3x3_SIMD* frag, void* user_data);

static inline void mat3x3x3_process_all_xz_simd(Mat3x3x3* m, FragXZ_3x3_SIMD_Callback callback, void* user_data, uint32_t* out_mask) {
    uint32_t mask = 0;

    // Tự động dịch qua 3 tầng Y (Y=0, Y=1, Y=2)
    for (uint8_t y = 0; y < 3; y++) {
        // 1. Extract 2D Slice
        FragXZ_3x3_SIMD frag = mat3x3x3_get_frag_xz_simd(m, y);

        // 2. Parallel Processing (Thao tác SIMD trên mảnh frag.xz)
        if (callback) {
            callback(&frag, user_data);
        }

        // 3. Topology Reconstruction
        mat3x3x3_set_frag_xz_simd(m, &frag);

        // 4. Update Bitmask Status (0x1 -> 0x3 -> 0x7)
        mask |= frag.bit_mask;
    }

    if (out_mask) *out_mask = mask; // Đạt 0x7 là hoàn thành 100% tái cấu trúc 3D
}

#endif // MATRIX_2D_FRAGMENT_H