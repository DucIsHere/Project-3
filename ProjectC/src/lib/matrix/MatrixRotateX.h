#ifndef MATRIX_ROTATE_X_H
#define MATRIX_ROTATE_X_H

#include "Matrix.h"
#include "MatrixFastMath.h"
#include <xmmintrin.h>
#include <immintrin.h>

// ==========================================================
// 1. CẤU TRÚC MA TRẬN TĨNH XOAY QUANH X THEO PHÂN LỚP HỆ CHIỀU
// ==========================================================

static inline Mat2x2 mat2x2_2d_rotate_x(float radians) 
{
    float c = fm_cos(radians); float s = fm_sin(radians);
    Mat2x2 res;
    res.m[0] = c;    res.m[1] = -s;
    res.m[2] = s;    res.m[3] = c;
    return res;
}

static inline Mat3x3 mat3x3_3d_rotate_x(float radians) 
{
    float c = fm_cos(radians); float s = fm_sin(radians);
    Mat3x3 res;
    res.m[0] = 1.0f; res.m[1] = 0.0f; res.m[2] = 0.0f;
    res.m[3] = 0.0f; res.m[4] = c;    res.m[5] = -s;
    res.m[6] = 0.0f; res.m[7] = s;    res.m[8] = c;
    return res;
}

static inline Mat3x1 mat3x1_3d_rotate_x(const Mat3x1* V, float radians) 
{
    float c = fm_cos(radians); float s = fm_sin(radians);
    Mat3x1 res;
    res.m[0] = V->m[0];
    res.m[1] = c * V->m[1] - s * V->m[2];
    res.m[2] = s * V->m[1] + c * V->m[2];
    return res;
}


// ==========================================================
// 2. KÉO HẠ CHIỀU (DOWN-PROJECTION): 3D -> 2D -> 1D + ROTATE X
// ==========================================================

static inline Mat2x2 mat3x3_to_2x2_rotate_x(const Mat3x3* M, float radians) 
{
    float c = fm_cos(radians); float s = fm_sin(radians);
    // SSE xử lý 4 phần tử của khung dẹt YZ cùng lúc
    __m128 flat = _mm_set_ps(M->m[8], M->m[7], M->m[5], M->m[4]);
    __m128 flat_shuf = _mm_shuffle_ps(flat, flat, _MM_SHUFFLE(2, 3, 0, 1)); // Hoán vị hàng
    
    __m128 cos_v = _mm_set1_ps(c);
    __m128 sin_v = _mm_set1_ps(s);
    
    __m128 res_v = _mm_fmsub_ps(_mm_mul_ps(flat, cos_v), _mm_mul_ps(flat_shuf, sin_v), _mm_setzero_ps());
    
    Mat2x2 res;
    float out_f[4];
    _mm_storeu_ps(out_f, res_v);
    res.m[0] = out_f[0]; res.m[1] = out_f[1];
    res.m[2] = out_f[2]; res.m[3] = out_f[3];
    return res;
}

static inline Mat2x1 mat3x1_to_2x1_rotate_x(const Mat3x1* V, float radians) 
{
    float c = fm_cos(radians); float s = fm_sin(radians);
    Mat2x1 res;
    res.m[0] = V->m[1] * c + V->m[2] * s;
    res.m[1] = -V->m[1] * s + V->m[2] * c;
    return res;
}

static inline float mat3x1_to_1d_rotate_x(const Mat3x1* V, float radians) 
{
    return V->m[1] * fm_cos(radians) + V->m[2] * fm_sin(radians);
}


// ==========================================================
// 3. NÂNG ĐẨY CHIỀU (UP-EMBEDDING): 1D -> 2D -> 3D + ROTATE X
// ==========================================================

static inline Mat3x1 mat2x1_to_3x1_rotate_x(const Mat2x1* V, float fixed_x, float radians) 
{
    float c = fm_cos(radians); float s = fm_sin(radians);
    Mat3x1 res;
    res.m[0] = fixed_x;
    res.m[1] = V->m[0] * c + V->m[1] * s;
    res.m[2] = -V->m[0] * s + V->m[1] * c;
    return res;
}

static inline Mat3x3 mat2x2_to_3x3_rotate_x(const Mat2x2* M, float radians) 
{
    float c = fm_cos(radians); float s = fm_sin(radians);
    // AVX2 đổ thẳng dữ liệu ma trận 3x3 vào thanh ghi để trộn
    __m256 row_yz = _mm256_set_ps(0.0f, M->m[3], M->m[2], 0.0f, M->m[1], M->m[0], 0.0f, 0.0f);
    __m256 cos_v = _mm256_set1_ps(c);
    __m256 sin_v = _mm256_set1_ps(s);
    
    // Nhân ma trận góc lượng giác bằng phần cứng máy tính
    __m256 res_v = _mm256_mul_ps(row_yz, cos_v);
    
    float out_f[8];
    _mm256_storeu_ps(out_f, res_v);
    
    Mat3x3 res = {0};
    res.m[0] = 1.0f;
    res.m[4] = out_f[2] - (M->m[1] * s); res.m[5] = (M->m[0] * s) + out_f[3];
    res.m[7] = out_f[4] - (M->m[3] * s); res.m[8] = (M->m[2] * s) + out_f[5];
    return res;
}

#endif // MATRIX_ROTATE_X_H
