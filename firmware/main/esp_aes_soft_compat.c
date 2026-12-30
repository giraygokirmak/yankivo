/* Product-owned software AES-CTR for ESP-SR model decryption on ESP32-S3.
 *
 * IDF v5.4.1 compiles the mbedTLS AES DMA backend (esp_aes_crypt_ctr) even
 * when CONFIG_MBEDTLS_HARDWARE_AES is off. The ESP-SR WakeNet10 model loader
 * (libdl_lib.a) calls esp_aes_* directly, which enters esp_aes_wait_dma_done()
 * and never completes on this board (the same AES-DMA lockup already avoided
 * for Wi-Fi EAPOL by sdkconfig.defaults.esp32s3). Redirect only the CTR call
 * to the mbedTLS software implementation; init/setkey/free are hardware-free
 * context helpers and remain unchanged. The context layout is the public
 * esp_aes_context ABI from the IDF mbedTLS port header. */

#include <stddef.h>
#include <stdint.h>

#include "mbedtls/aes.h"

typedef struct {
    uint8_t key_bytes;
    volatile uint8_t key_in_hardware;
    uint8_t key[32];
} ykv_esp_aes_context_t;

__attribute__((used, externally_visible, noinline))
int __wrap_esp_aes_crypt_ctr(ykv_esp_aes_context_t *ctx,
                             size_t length,
                             size_t *nc_off,
                             unsigned char nonce_counter[16],
                             unsigned char stream_block[16],
                             const unsigned char *input,
                             unsigned char *output)
{
    if (ctx == NULL || ctx->key_bytes == 0U || ctx->key_bytes > 32U ||
        nc_off == NULL || nonce_counter == NULL || stream_block == NULL ||
        (input == NULL && length > 0U) || (output == NULL && length > 0U)) {
        return -1;
    }
    mbedtls_aes_context aes;
    mbedtls_aes_init(&aes);
    int ret = mbedtls_aes_setkey_enc(&aes, ctx->key, (unsigned)ctx->key_bytes * 8U);
    if (ret == 0) {
        ret = mbedtls_aes_crypt_ctr(&aes, length, nc_off, nonce_counter,
                                    stream_block, input, output);
    }
    mbedtls_aes_free(&aes);
    return ret;
}
