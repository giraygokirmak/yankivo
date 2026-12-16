/* Host transport mock of the production bounded reader. No network/provider/TLS. */
#include "unity.h"
#include "llm_client.h"
#include "esp_http_client.h"
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#define MAX_BODY 64U
esp_err_t test_read_response(esp_http_client_handle_t client, uint8_t *buffer,
                             size_t maximum, size_t *length);
struct esp_http_client {
    size_t body_length;
    size_t position;
    size_t read_calls;
    bool declared_length;
    bool complete;
    int status;
};
void setUp(void) {}
void tearDown(void) {}
int esp_http_client_get_status_code(esp_http_client_handle_t client) { return client->status; }
int64_t esp_http_client_get_content_length(esp_http_client_handle_t client)
{ return client->declared_length ? (int64_t)client->body_length : -1; }
int esp_http_client_read(esp_http_client_handle_t client, char *buffer, int length)
{
    ++client->read_calls;
    const size_t remaining = client->body_length - client->position;
    const size_t count = remaining < (size_t)length ? remaining : (size_t)length;
    if (count != 0U) memset(buffer, 'x', count);
    client->position += count;
    return (int)count;
}
bool esp_http_client_is_complete_data_received(esp_http_client_handle_t client)
{ return client->complete; }

static void check_body_bounds(bool declared_length)
{
    for (size_t length = MAX_BODY - 1U; length <= MAX_BODY + 1U; ++length) {
        uint8_t *response = malloc(MAX_BODY + 1U);
        TEST_ASSERT_NOT_NULL(response);
        uint8_t excess = 0xa5U;
        memset(response, 0x5a, MAX_BODY + 1U);
        struct esp_http_client client = {length, 0U, 0U, declared_length, true, 200};
        size_t response_length = 0U;
        const esp_err_t result = test_read_response(&client, response, MAX_BODY, &response_length);
        TEST_ASSERT_EQUAL_INT(length <= MAX_BODY ? ESP_OK : ESP_ERR_INVALID_SIZE, result);
        TEST_ASSERT_EQUAL_UINT8(0xa5U, excess);
        TEST_ASSERT_LESS_OR_EQUAL_UINT(MAX_BODY, response_length);
        if (result == ESP_OK) {
            TEST_ASSERT_EQUAL_UINT(length, response_length);
            TEST_ASSERT_EQUAL(0U, response[length]);
        } else {
            TEST_ASSERT_EQUAL_UINT8(0x5aU, response[MAX_BODY]);
        }
        free(response);
    }
}
static void test_declared_body_bounds(void) { check_body_bounds(true); }
static void test_chunked_body_bounds(void) { check_body_bounds(false); }
static void test_empty_and_incomplete_are_rejected(void)
{
    uint8_t response[MAX_BODY + 1U] = {0};
    struct esp_http_client client = {0U, 0U, 0U, false, true, 200};
    size_t response_length = 0U;
    TEST_ASSERT_EQUAL_INT(ESP_FAIL, test_read_response(&client, response, MAX_BODY, &response_length));
    client.body_length = 10U;
    client.complete = false;
    TEST_ASSERT_EQUAL_INT(ESP_FAIL, test_read_response(&client, response, MAX_BODY, &response_length));
    client.status = 400;
    TEST_ASSERT_NOT_EQUAL(ESP_OK, test_read_response(&client, response, MAX_BODY, &response_length));
}
int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_declared_body_bounds);
    RUN_TEST(test_chunked_body_bounds);
    RUN_TEST(test_empty_and_incomplete_are_rejected);
    return UNITY_END();
}
