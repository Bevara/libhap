cmake_minimum_required(VERSION 3.7)
project(Filters)

include(filters.cmake)

add_definitions(-fpic)

SET(LIBHAP_SRC
        ${CMAKE_CURRENT_SOURCE_DIR}/dec_hap.c
        ${CMAKE_CURRENT_SOURCE_DIR}/hap_decode.c
)

# libhap.a is Vidvox's hap.c; libsnappy.a is Google's Snappy, which hap.c
# calls through snappy-c.h for the second-stage decompression.
SET(LIBHAP_LIBS
        ${CMAKE_CURRENT_SOURCE_DIR}/lib/libhap.a
        ${CMAKE_CURRENT_SOURCE_DIR}/lib/libsnappy.a
)

SET(LIBHAP_INC
        ${CMAKE_CURRENT_SOURCE_DIR}/include
        ${CMAKE_CURRENT_SOURCE_DIR}/include/hap
)

add_filter(libhap
        "${LIBHAP_SRC}"
        "${LIBHAP_LIBS}"
        []
        ""
        "${LIBHAP_INC}"
        ""
        "1")
