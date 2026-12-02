cmake_minimum_required(VERSION 3.25)
project(ProjectC C)

# Yêu cầu chuẩn C23 và tắt các extension của trình biên dịch
set(CMAKE_C_STANDARD 23)
set(CMAKE_C_STANDARD_REQUIRED ON)
set(CMAKE_C_EXTENSIONS OFF)

add_definitions(-D_WIN32_WINNT=0x0A00)

find_package(Threads REQUIRED)

# Thêm tất cả các thư mục chứa header (.h) vào đường dẫn include của dự án
include_directories(
        ProjectC/src
        ProjectC/src/include
        ProjectC/src/concurrent/pool
        ProjectC/src/landform
        ProjectC/src/lib/matrix
)

# Tạo thư viện động (Shared Library) để Java FFM có thể load trực tiếp
add_library(GlacialLT SHARED
        ProjectC/src/concurrent/pool/ThreadPool.c
        ProjectC/src/concurrent/pool/ThreadPool.h
        ProjectC/src/landform/GlacialLT.c
        ProjectC/src/landform/GlacialLT.h
        ProjectC/src/include/math/NoiseUtil.h
        ProjectC/src/include/math/Interpolation.h
        ProjectC/src/Cell.c
        ProjectC/src/Cell.h
        ProjectC/src/TerrainPos.c
        ProjectC/src/lib/matrix/Matrix3D/Matrix1DFragment.h
        ProjectC/src/lib/matrix/MatrixPlus.h
        ProjectC/src/lib/matrix/MatrixRotateX.h
        ProjectC/src/lib/matrix/MatrixRotateY.h
        ProjectC/src/landform/GlacialHV.c
        ProjectC/src/landform/GlacialHV.h
        ProjectC/src/lib/matrix/MatrixRotateZ.h
)

target_link_libraries(GlacialLT PRIVATE Threads::Threads)
if(WIN32)
    target_link_libraries(GlacialLT PRIVATE synchronization)
endif()
