#pragma once

#include <stdint.h>
#include <string.h>

// ==========================================================
// MACRO HỖ TRỢ ALIGNMENT CHO AVX2 / SSE (C11 standard stdalign.h)
// ==========================================================
#if defined(__STDC_VERSION__) && __STDC_VERSION__ >= 201112L
    #include <stdalign.h>
    #define ALIGN32 alignas(32)
#elif defined(_MSC_VER)
    #define ALIGN32 __declspec(align(32))
#else
    #define ALIGN32 __attribute__((aligned(32)))
#endif

// ==========================================================
// 1. MA TRẬN 2x2x2 (8 elements)
// ==========================================================
typedef struct Mat2x2x2 {
    union {
        float data[8];
        struct {
            // Z = 0
            float x0y0z0, x1y0z0;
            float x0y1z0, x1y1z0;
            // Z = 1
            float x0y0z1, x1y0z1;
            float x0y1z1, x1y1z1;
        };
    };
};

static inline uint8_t mat2x2x2_index(uint8_t x, uint8_t y, uint8_t z) {
    return (z * 4) + (y * 2) + x;
}
static inline struct Mat2x2x2 mat2x2x2_zero(void) { struct Mat2x2x2 m = {0}; return m; }
static inline struct Mat2x2x2 mat2x2x2_from_array(const float* arr) {
    struct Mat2x2x2 m; memcpy(m.data, arr, 8 * sizeof(float)); return m;
}
static inline void mat2x2x2_set(struct Mat2x2x2* m, uint8_t x, uint8_t y, uint8_t z, float val) {
    m->data[mat2x2x2_index(x, y, z)] = val;
}
static inline float mat2x2x2_get(const struct Mat2x2x2* m, uint8_t x, uint8_t y, uint8_t z) {
    return m->data[mat2x2x2_index(x, y, z)];
}

// ==========================================================
// 2. MA TRẬN 2x3x2 (12 elements -> Padded 16)
// ==========================================================
typedef struct Mat2x3x2 {
    union {
        float data[16];
        struct {
            // Z = 0
            float x0y0z0, x1y0z0;
            float x0y1z0, x1y1z0;
            float x0y2z0, x1y2z0;
            // Z = 1
            float x0y0z1, x1y0z1;
            float x0y1z1, x1y1z1;
            float x0y2z1, x1y2z1;

            float _pad[4];
        };
    };
};

static inline uint8_t mat2x3x2_index(uint8_t x, uint8_t y, uint8_t z) {
    return (z * 6) + (y * 2) + x;
}
static inline struct Mat2x3x2 mat2x3x2_zero(void) { struct Mat2x3x2 m = {0}; return m; }
static inline struct Mat2x3x2 mat2x3x2_from_array(const float* arr) {
    struct Mat2x3x2 m = {0}; memcpy(m.data, arr, 12 * sizeof(float)); return m;
}
static inline void mat2x3x2_set(struct Mat2x3x2* m, uint8_t x, uint8_t y, uint8_t z, float val) {
    m->data[mat2x3x2_index(x, y, z)] = val;
}
static inline float mat2x3x2_get(const struct Mat2x3x2* m, uint8_t x, uint8_t y, uint8_t z) {
    return m->data[mat2x3x2_index(x, y, z)];
}

// ==========================================================
// 3. MA TRẬN 2x2x3 (12 elements -> Padded 16)
// ==========================================================
typedef struct Mat2x2x3 {
    union {
        float data[16];
        struct {
            // Z = 0
            float x0y0z0, x1y0z0;
            float x0y1z0, x1y1z0;
            // Z = 1
            float x0y0z1, x1y0z1;
            float x0y1z1, x1y1z1;
            // Z = 2
            float x0y0z2, x1y0z2;
            float x0y1z2, x1y1z2;

            float _pad[4];
        };
    };
};

static inline uint8_t mat2x2x3_index(uint8_t x, uint8_t y, uint8_t z) {
    return (z * 4) + (y * 2) + x;
}
static inline struct Mat2x2x3 mat2x2x3_zero(void) { struct Mat2x2x3 m = {0}; return m; }
static inline struct Mat2x2x3 mat2x2x3_from_array(const float* arr) {
    struct Mat2x2x3 m = {0}; memcpy(m.data, arr, 12 * sizeof(float)); return m;
}
static inline void mat2x2x3_set(struct Mat2x2x3* m, uint8_t x, uint8_t y, uint8_t z, float val) {
    m->data[mat2x2x3_index(x, y, z)] = val;
}
static inline float mat2x2x3_get(const struct Mat2x2x3* m, uint8_t x, uint8_t y, uint8_t z) {
    return m->data[mat2x2x3_index(x, y, z)];
}

// ==========================================================
// 4. MA TRẬN 2x2x1 (4 elements -> Padded 8)
// ==========================================================
typedef struct Mat2x2x1 {
    union {
        float data[8];
        struct {
            // Z = 0
            float x0y0z0, x1y0z0;
            float x0y1z0, x1y1z0;

            float _pad[4];
        };
    };
};

static inline uint8_t mat2x2x1_index(uint8_t x, uint8_t y, uint8_t z) {
    (void)z;
    return (y * 2) + x;
}
static inline struct Mat2x2x1 mat2x2x1_zero(void) { struct Mat2x2x1 m = {0}; return m; }
static inline struct Mat2x2x1 mat2x2x1_from_array(const float* arr) {
    struct Mat2x2x1 m = {0}; memcpy(m.data, arr, 4 * sizeof(float)); return m;
}
static inline void mat2x2x1_set(struct Mat2x2x1* m, uint8_t x, uint8_t y, uint8_t z, float val) {
    m->data[mat2x2x1_index(x, y, z)] = val;
}
static inline float mat2x2x1_get(const struct Mat2x2x1* m, uint8_t x, uint8_t y, uint8_t z) {
    return m->data[mat2x2x1_index(x, y, z)];
}

// ==========================================================
// 5. MA TRẬN 2x1x2 (4 elements -> Padded 8)
// ==========================================================
typedef struct Mat2x1x2 {
    union {
        float data[8];
        struct {
            // Z = 0
            float x0y0z0, x1y0z0;
            // Z = 1
            float x0y0z1, x1y0z1;

            float _pad[4];
        };
    };
};

static inline uint8_t mat2x1x2_index(uint8_t x, uint8_t y, uint8_t z) {
    (void)y;
    return (z * 2) + x;
}
static inline struct Mat2x1x2 mat2x1x2_zero(void) { struct Mat2x1x2 m = {0}; return m; }
static inline struct Mat2x1x2 mat2x1x2_from_array(const float* arr) {
    struct Mat2x1x2 m = {0}; memcpy(m.data, arr, 4 * sizeof(float)); return m;
}
static inline void mat2x1x2_set(struct Mat2x1x2* m, uint8_t x, uint8_t y, uint8_t z, float val) {
    m->data[mat2x1x2_index(x, y, z)] = val;
}
static inline float mat2x1x2_get(const struct Mat2x1x2* m, uint8_t x, uint8_t y, uint8_t z) {
    return m->data[mat2x1x2_index(x, y, z)];
}

// ==========================================================
// 6. MA TRẬN 3x1x3 (9 elements -> Padded 16)
// ==========================================================
typedef struct Mat3x1x3 {
    union {
        float data[16];
        struct {
            // Z = 0
            float x0y0z0, x1y0z0, x2y0z0;
            // Z = 1
            float x0y0z1, x1y0z1, x2y0z1;
            // Z = 2
            float x0y0z2, x1y0z2, x2y0z2;

            float _pad[7];
        };
    };
} Mat3x1x3;

static inline uint8_t mat3x1x3_index(uint8_t x, uint8_t y, uint8_t z) {
    (void)y;
    return (z * 3) + x;
}
static inline Mat3x1x3 mat3x1x3_zero(void) { Mat3x1x3 m = {0}; return m; }
static inline Mat3x1x3 mat3x1x3_from_array(const float* arr) {
    Mat3x1x3 m = {0}; memcpy(m.data, arr, 9 * sizeof(float)); return m;
}
static inline void mat3x1x3_set(Mat3x1x3* m, uint8_t x, uint8_t y, uint8_t z, float val) {
    m->data[mat3x1x3_index(x, y, z)] = val;
}
static inline float mat3x1x3_get(const Mat3x1x3* m, uint8_t x, uint8_t y, uint8_t z) {
    return m->data[mat3x1x3_index(x, y, z)];
}

// ==========================================================
// 7. MA TRẬN 3x2x3 (18 elements -> Padded 32)
// ==========================================================
typedef struct Mat3x2x3 {
    union {
        float data[32];
        struct {
            // Z = 0
            float x0y0z0, x1y0z0, x2y0z0;
            float x0y1z0, x1y1z0, x2y1z0;
            // Z = 1
            float x0y0z1, x1y0z1, x2y0z1;
            float x0y1z1, x1y1z1, x2y1z1;
            // Z = 2
            float x0y0z2, x1y0z2, x2y0z2;
            float x0y1z2, x1y1z2, x2y1z2;

            float _pad[14];
        };
    };
};

static inline uint8_t mat3x2x3_index(uint8_t x, uint8_t y, uint8_t z) {
    return (z * 6) + (y * 3) + x;
}
static inline struct Mat3x2x3 mat3x2x3_zero(void) { struct Mat3x2x3 m = {0}; return m; }
static inline struct Mat3x2x3 mat3x2x3_from_array(const float* arr) {
    struct Mat3x2x3 m = {0}; memcpy(m.data, arr, 18 * sizeof(float)); return m;
}
static inline void mat3x2x3_set(struct Mat3x2x3* m, uint8_t x, uint8_t y, uint8_t z, float val) {
    m->data[mat3x2x3_index(x, y, z)] = val;
}
static inline float mat3x2x3_get(const struct Mat3x2x3* m, uint8_t x, uint8_t y, uint8_t z) {
    return m->data[mat3x2x3_index(x, y, z)];
}

// ==========================================================
// 8. MA TRẬN 3x3x3 (27 elements -> Padded 32)
// ==========================================================
typedef struct Mat3x3x3 {
    union {
        float data[32];
        struct {
            // Z = 0
            float x0y0z0, x1y0z0, x2y0z0;
            float x0y1z0, x1y1z0, x2y1z0;
            float x0y2z0, x1y2z0, x2y2z0;
            // Z = 1
            float x0y0z1, x1y0z1, x2y0z1;
            float x0y1z1, x1y1z1, x2y1z1;
            float x0y2z1, x1y2z1, x2y2z1;
            // Z = 2
            float x0y0z2, x1y0z2, x2y0z2;
            float x0y1z2, x1y1z2, x2y1z2;
            float x0y2z2, x1y2z2, x2y2z2;

            float _pad[5];
        };
    };
} Mat3x3x3;

static inline uint8_t mat3x3x3_index(uint8_t x, uint8_t y, uint8_t z) {
    return (z * 9) + (y * 3) + x;
}
static inline Mat3x3x3 mat3x3x3_zero(void) { Mat3x3x3 m = {0}; return m; }
static inline Mat3x3x3 mat3x3x3_from_array(const float* arr) {
    Mat3x3x3 m = {0}; memcpy(m.data, arr, 27 * sizeof(float)); return m;
}
static inline void mat3x3x3_set(Mat3x3x3* m, uint8_t x, uint8_t y, uint8_t z, float val) {
    m->data[mat3x3x3_index(x, y, z)] = val;
}
static inline float mat3x3x3_get(const Mat3x3x3* m, uint8_t x, uint8_t y, uint8_t z) {
    return m->data[mat3x3x3_index(x, y, z)];
}

// ==========================================================
// 9. MA TRẬN 3x3x1 (9 elements -> Padded 16)
// ==========================================================
typedef struct Mat3x3x1 {
    union {
        float data[16];
        struct {
            // Z = 0
            float x0y0z0, x1y0z0, x2y0z0;
            float x0y1z0, x1y1z0, x2y1z0;
            float x0y2z0, x1y2z0, x2y2z0;

            float _pad[7];
        };
    };
} Mat3x3x1;

static inline uint8_t mat3x3x1_index(uint8_t x, uint8_t y, uint8_t z) {
    (void)z;
    return (y * 3) + x;
}
static inline Mat3x3x1 mat3x3x1_zero(void) { Mat3x3x1 m = {0}; return m; }
static inline Mat3x3x1 mat3x3x1_from_array(const float* arr) {
    Mat3x3x1 m = {0}; memcpy(m.data, arr, 9 * sizeof(float)); return m;
}
static inline void mat3x3x1_set(Mat3x3x1* m, uint8_t x, uint8_t y, uint8_t z, float val) {
    m->data[mat3x3x1_index(x, y, z)] = val;
}
static inline float mat3x3x1_get(const Mat3x3x1* m, uint8_t x, uint8_t y, uint8_t z) {
    return m->data[mat3x3x1_index(x, y, z)];
}

// ==========================================================
// 10. MA TRẬN 3x3x2 (18 elements -> Padded 32)
// ==========================================================
typedef struct Mat3x3x2 {
    union {
        float data[32];
        struct {
            // Z = 0
            float x0y0z0, x1y0z0, x2y0z0;
            float x0y1z0, x1y1z0, x2y1z0;
            float x0y2z0, x1y2z0, x2y2z0;
            // Z = 1
            float x0y0z1, x1y0z1, x2y0z1;
            float x0y1z1, x1y1z1, x2y1z1;
            float x0y2z1, x1y2z1, x2y2z1;

            float _pad[14];
        };
    };
} Mat3x3x2;

static inline uint8_t mat3x3x2_index(uint8_t x, uint8_t y, uint8_t z) {
    return (z * 9) + (y * 3) + x;
}
static inline Mat3x3x2 mat3x3x2_zero(void) { Mat3x3x2 m = {0}; return m; }
static inline Mat3x3x2 mat3x3x2_from_array(const float* arr) {
    Mat3x3x2 m = {0}; memcpy(m.data, arr, 18 * sizeof(float)); return m;
}
static inline void mat3x3x2_set(Mat3x3x2* m, uint8_t x, uint8_t y, uint8_t z, float val) {
    m->data[mat3x3x2_index(x, y, z)] = val;
}
static inline float mat3x3x2_get(const Mat3x3x2* m, uint8_t x, uint8_t y, uint8_t z) {
    return m->data[mat3x3x2_index(x, y, z)];
}


typedef struct FloatMatrix3 {
    float*   data;          // Con trỏ vùng nhớ đã align 32-byte
    uint32_t dim_x;         // Kích thước trục X (liên tục trong bộ nhớ)
    uint32_t dim_y;         // Kích thước trục Y
    uint32_t dim_z;         // Kích thước trục Z
    size_t   stride_y;      // Bước nhảy 1 hàng Y (= dim_x)
    size_t   stride_z;      // Bước nhảy 1 mặt phẳng Z (= dim_x * dim_y)
    size_t   element_count; // Tổng số phần tử thực tế (dim_x * dim_y * dim_z)
    size_t   capacity;      // Tổng số float đã cấp phát (đã pad bội số của 8 cho AVX2)
} FloatMatrix3;

// ==========================================================
// 1. HELPER CẤP PHÁT & GIẢI PHÓNG BỘ NHỚ ALIGN 32-BYTE
// ==========================================================
static inline float* fmat3_alloc_aligned32(size_t float_count) {
    size_t bytes = float_count * sizeof(float);
#if defined(_MSC_VER)
    return (float*)_aligned_malloc(bytes, 32);
#elif defined(__STDC_VERSION__) && __STDC_VERSION__ >= 201112L
    return (float*)aligned_alloc(32, bytes);
#else
    void* ptr = NULL;
    if (posix_memalign(&ptr, 32, bytes) != 0) return NULL;
    return (float*)ptr;
#endif
}

static inline void fmat3_free_aligned32(float* ptr) {
    if (!ptr) return;
#if defined(_MSC_VER)
    _aligned_free(ptr);
#else
    free(ptr);
#endif
}

// Làm tròn lên bội số của 8 float (32 bytes) để an toàn khi load/store AVX2
static inline size_t fmat3_pad_to_avx2(size_t count) {
    return (count + 7) & ~(size_t)7;
}

// ==========================================================
// 2. KHỞI TẠO & HỦY MA TRẬN
// ==========================================================
static inline FloatMatrix3 fmat3_create(uint32_t dim_x, uint32_t dim_y, uint32_t dim_z) {
    FloatMatrix3 m = {0};
    if (dim_x == 0 || dim_y == 0 || dim_z == 0) return m;

    m.dim_x         = dim_x;
    m.dim_y         = dim_y;
    m.dim_z         = dim_z;
    m.stride_y      = (size_t)dim_x;
    m.stride_z      = (size_t)dim_x * (size_t)dim_y;
    m.element_count = m.stride_z * (size_t)dim_z;
    m.capacity      = fmat3_pad_to_avx2(m.element_count);

    m.data = fmat3_alloc_aligned32(m.capacity);
    if (m.data) {
        memset(m.data, 0, m.capacity * sizeof(float));
    }
    return m;
}

static inline FloatMatrix3 fmat3_from_array(uint32_t dim_x, uint32_t dim_y, uint32_t dim_z, const float* arr) {
    FloatMatrix3 m = fmat3_create(dim_x, dim_y, dim_z);
    if (m.data && arr) {
        memcpy(m.data, arr, m.element_count * sizeof(float));
    }
    return m;
}

static inline void fmat3_destroy(FloatMatrix3* m) {
    if (!m) return;
    fmat3_free_aligned32(m->data);
    memset(m, 0, sizeof(FloatMatrix3));
}

// ==========================================================
// 3. TRUY XUẤT PHẦN TỬ CƠ BẢN
// ==========================================================
static inline size_t fmat3_index(const FloatMatrix3* m, uint32_t x, uint32_t y, uint32_t z) {
    return ((size_t)z * m->stride_z) + ((size_t)y * m->stride_y) + (size_t)x;
}

static inline void fmat3_set(FloatMatrix3* m, uint32_t x, uint32_t y, uint32_t z, float val) {
    m->data[fmat3_index(m, x, y, z)] = val;
}

static inline float fmat3_get(const FloatMatrix3* m, uint32_t x, uint32_t y, uint32_t z) {
    return m->data[fmat3_index(m, x, y, z)];
}