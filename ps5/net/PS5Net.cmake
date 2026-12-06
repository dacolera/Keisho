# libcurl over mbedTLS for the PS5 title, built from source with the rest of
# the project. The console has no libcurl and no CA store a title can read, so
# both come with the executable: the libraries are linked statically and the
# CA bundle (ps5/net/cacert.pem, Mozilla's list as published by curl.se) is
# embedded by src/osd/http.cpp.
#
# Sockets are the kernel's. Name resolution is Keisho's own (osd/dns.cpp, over
# sceNetResolver and plain UDP), because a title's getaddrinfo() resolves
# nothing. Entropy is
# arc4random_buf() (see mbedtls_config.h).
include(FetchContent)

function(sm2_prepare_ps5_net)
    set(FETCHCONTENT_QUIET ON)

    # --- mbedTLS -----------------------------------------------------------
    set(ENABLE_PROGRAMS OFF CACHE BOOL "" FORCE)
    set(ENABLE_TESTING OFF CACHE BOOL "" FORCE)
    set(MBEDTLS_FATAL_WARNINGS OFF CACHE BOOL "" FORCE)
    set(GEN_FILES OFF CACHE BOOL "" FORCE)
    set(DISABLE_PACKAGE_CONFIG_AND_INSTALL ON CACHE BOOL "" FORCE)
    set(USE_STATIC_MBEDTLS_LIBRARY ON CACHE BOOL "" FORCE)
    set(USE_SHARED_MBEDTLS_LIBRARY OFF CACHE BOOL "" FORCE)
    set(MBEDTLS_USER_CONFIG_FILE "${CMAKE_SOURCE_DIR}/ps5/net/mbedtls_config.h"
        CACHE FILEPATH "" FORCE)
    FetchContent_Declare(sm2_mbedtls
        URL https://github.com/Mbed-TLS/mbedtls/releases/download/mbedtls-3.6.4/mbedtls-3.6.4.tar.bz2
        URL_HASH SHA256=ec35b18a6c593cf98c3e30db8b98ff93e8940a8c4e690e66b41dfc011d678110
        DOWNLOAD_EXTRACT_TIMESTAMP FALSE
        EXCLUDE_FROM_ALL)
    FetchContent_MakeAvailable(sm2_mbedtls)
    foreach(target mbedtls mbedx509 mbedcrypto everest p256m)
        if(TARGET ${target})
            target_compile_options(${target} PRIVATE -w)
        endif()
    endforeach()

    # --- libcurl -----------------------------------------------------------
    # curl's own FindMbedTLS takes these as given, so they name the targets
    # above instead of files that do not exist yet.
    set(MBEDTLS_INCLUDE_DIR "${sm2_mbedtls_SOURCE_DIR}/include" CACHE PATH "" FORCE)
    set(MBEDTLS_LIBRARY mbedtls CACHE STRING "" FORCE)
    set(MBEDX509_LIBRARY mbedx509 CACHE STRING "" FORCE)
    set(MBEDCRYPTO_LIBRARY mbedcrypto CACHE STRING "" FORCE)

    set(BUILD_CURL_EXE OFF CACHE BOOL "" FORCE)
    set(BUILD_STATIC_LIBS ON CACHE BOOL "" FORCE)
    set(BUILD_SHARED_LIBS OFF CACHE BOOL "" FORCE)
    set(BUILD_LIBCURL_DOCS OFF CACHE BOOL "" FORCE)
    set(BUILD_MISC_DOCS OFF CACHE BOOL "" FORCE)
    set(BUILD_EXAMPLES OFF CACHE BOOL "" FORCE)
    set(ENABLE_CURL_MANUAL OFF CACHE BOOL "" FORCE)
    set(CURL_DISABLE_INSTALL ON CACHE BOOL "" FORCE)
    set(CURL_ENABLE_EXPORT_TARGET OFF CACHE BOOL "" FORCE)
    set(HTTP_ONLY ON CACHE BOOL "" FORCE)
    set(CURL_ENABLE_SSL ON CACHE BOOL "" FORCE)
    set(CURL_USE_MBEDTLS ON CACHE BOOL "" FORCE)
    set(CURL_USE_OPENSSL OFF CACHE BOOL "" FORCE)
    set(CURL_USE_LIBPSL OFF CACHE BOOL "" FORCE)
    set(CURL_USE_LIBSSH2 OFF CACHE BOOL "" FORCE)
    set(CURL_USE_PKGCONFIG OFF CACHE BOOL "" FORCE)
    set(CURL_ZLIB OFF CACHE STRING "" FORCE)
    set(CURL_BROTLI OFF CACHE STRING "" FORCE)
    set(CURL_ZSTD OFF CACHE STRING "" FORCE)
    set(USE_NGHTTP2 OFF CACHE BOOL "" FORCE)
    set(USE_LIBIDN2 OFF CACHE BOOL "" FORCE)
    set(ENABLE_ARES OFF CACHE BOOL "" FORCE)
    set(ENABLE_THREADED_RESOLVER OFF CACHE BOOL "" FORCE)
    set(ENABLE_IPV6 OFF CACHE BOOL "" FORCE)
    set(ENABLE_UNIX_SOCKETS OFF CACHE BOOL "" FORCE)
    set(CURL_DISABLE_NTLM ON CACHE BOOL "" FORCE)
    set(CURL_DISABLE_COOKIES ON CACHE BOOL "" FORCE)
    set(CURL_DISABLE_NETRC ON CACHE BOOL "" FORCE)
    set(CURL_DISABLE_ALTSVC ON CACHE BOOL "" FORCE)
    set(CURL_DISABLE_HSTS ON CACHE BOOL "" FORCE)
    set(CURL_DISABLE_PROGRESS_METER ON CACHE BOOL "" FORCE)
    # The wakeup channel of curl_multi_poll, which nothing here uses, wants
    # pipe2(): the SDK declares it and the console does not have it.
    set(CURL_DISABLE_SOCKETPAIR ON CACHE BOOL "" FORCE)
    set(HAVE_PIPE2 0 CACHE INTERNAL "" FORCE)
    set(CURL_CA_BUNDLE none CACHE STRING "" FORCE)
    set(CURL_CA_PATH none CACHE STRING "" FORCE)
    set(CURL_CA_FALLBACK OFF CACHE BOOL "" FORCE)
    FetchContent_Declare(sm2_curl
        URL https://curl.se/download/curl-8.14.1.tar.xz
        URL_HASH SHA256=f4619a1e2474c4bbfedc88a7c2191209c8334b48fa1f4e53fd584cc12e9120dd
        DOWNLOAD_EXTRACT_TIMESTAMP FALSE
        EXCLUDE_FROM_ALL)
    FetchContent_MakeAvailable(sm2_curl)
    target_compile_options(libcurl_static PRIVATE -w)
    # Two libc calls do not work in a title, and libcurl is compiled to call
    # Keisho's stand-ins (src/osd/http.cpp) in their place: getaddrinfo() is a
    # stub that fails (PS5_Vulkan's platform layer binds it so), and fcntl()
    # refuses sockets.
    target_compile_definitions(libcurl_static PRIVATE
        getaddrinfo=sm2_ps5_getaddrinfo freeaddrinfo=sm2_ps5_freeaddrinfo
        fcntl=sm2_ps5_fcntl)
endfunction()
