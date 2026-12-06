/* mbedTLS on the PS5 title: appended to the library's default configuration
 * (MBEDTLS_USER_CONFIG_FILE). */

/* A title's sandbox is not promised /dev/urandom. Entropy comes from the
 * kernel through arc4random_buf(): mbedtls_hardware_poll in src/osd/http.cpp. */
#define MBEDTLS_NO_PLATFORM_ENTROPY
#define MBEDTLS_ENTROPY_HARDWARE_ALT

/* libcurl owns the sockets and the CA bundle is handed over from memory, so
 * the library needs neither its socket layer nor the file system. */
#undef MBEDTLS_NET_C
#undef MBEDTLS_FS_IO
#undef MBEDTLS_PSA_ITS_FILE_C
#undef MBEDTLS_PSA_CRYPTO_STORAGE_C

/* More than one thread may be in a transfer (artwork, updates, library). */
#define MBEDTLS_THREADING_C
#define MBEDTLS_THREADING_PTHREAD
