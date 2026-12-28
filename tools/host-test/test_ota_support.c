/* Host-unit tests for pure OTA upload/status helpers. Not flash, bootloader
 * or device OTA acceptance evidence. */
#include "ota_support.h"
#include "unity.h"

#include <stdio.h>
#include <string.h>

void setUp(void) {}
void tearDown(void) {}

static void test_content_type_and_size_validation(void)
{
    TEST_ASSERT_TRUE(ykv_ota_content_type_valid("application/octet-stream"));
    TEST_ASSERT_TRUE(ykv_ota_content_type_valid("application/octet-stream; charset=binary"));
    TEST_ASSERT_TRUE(ykv_ota_content_type_valid("application/octet-stream "));
    TEST_ASSERT_FALSE(ykv_ota_content_type_valid(NULL));
    TEST_ASSERT_FALSE(ykv_ota_content_type_valid(""));
    TEST_ASSERT_FALSE(ykv_ota_content_type_valid("application/json"));
    TEST_ASSERT_FALSE(ykv_ota_content_type_valid("application/octet-stream-x"));
    TEST_ASSERT_FALSE(ykv_ota_content_type_valid("application/octet-streamx"));

    TEST_ASSERT_TRUE(ykv_ota_image_size_valid(1U, 0x1E0000U));
    TEST_ASSERT_TRUE(ykv_ota_image_size_valid(0x1E0000U, 0x1E0000U));
    TEST_ASSERT_FALSE(ykv_ota_image_size_valid(0U, 0x1E0000U));
    TEST_ASSERT_FALSE(ykv_ota_image_size_valid(0x1E0001U, 0x1E0000U));
    TEST_ASSERT_FALSE(ykv_ota_image_size_valid(100U, 0U));
}

static void test_state_names_and_status_json(void)
{
    TEST_ASSERT_EQUAL_STRING("new", ykv_ota_state_name(0U));
    TEST_ASSERT_EQUAL_STRING("pending_verify", ykv_ota_state_name(1U));
    TEST_ASSERT_EQUAL_STRING("valid", ykv_ota_state_name(2U));
    TEST_ASSERT_EQUAL_STRING("invalid", ykv_ota_state_name(3U));
    TEST_ASSERT_EQUAL_STRING("aborted", ykv_ota_state_name(4U));
    TEST_ASSERT_EQUAL_STRING("undefined", ykv_ota_state_name(99U));

    char json[384];
    TEST_ASSERT_TRUE(ykv_ota_status_json(
        json, sizeof(json), "ota_1", "4mb-ota-1", "ota_0", 0x1E0000U,
        "pending_verify", true, true, "ota_1"));
    TEST_ASSERT_NOT_NULL(strstr(json, "\"slot\":\"ota_1\""));
    TEST_ASSERT_NOT_NULL(strstr(json, "\"version\":\"4mb-ota-1\""));
    TEST_ASSERT_NOT_NULL(strstr(json, "\"next_slot\":\"ota_0\""));
    TEST_ASSERT_NOT_NULL(strstr(json, "\"slot_size\":1966080"));
    TEST_ASSERT_NOT_NULL(strstr(json, "\"state\":\"pending_verify\""));
    TEST_ASSERT_NOT_NULL(strstr(json, "\"pending_verify\":true"));
    TEST_ASSERT_NOT_NULL(strstr(json, "\"rollback_possible\":true"));
    TEST_ASSERT_NOT_NULL(strstr(json, "\"last_invalid\":\"ota_1\""));

    TEST_ASSERT_TRUE(ykv_ota_status_json(
        json, sizeof(json), NULL, NULL, NULL, 0U, NULL, false, false, NULL));
    TEST_ASSERT_NOT_NULL(strstr(json, "\"slot\":\"none\""));
    TEST_ASSERT_NOT_NULL(strstr(json, "\"next_slot\":\"none\""));
    TEST_ASSERT_NOT_NULL(strstr(json, "\"state\":\"undefined\""));
    TEST_ASSERT_NOT_NULL(strstr(json, "\"last_invalid\":null"));
    TEST_ASSERT_FALSE(ykv_ota_status_json(NULL, 0U, "ota_0", "", "", 0U,
                                          "valid", false, false, NULL));
    TEST_ASSERT_FALSE(ykv_ota_status_json(json, 8U, "ota_0", "v", "ota_1",
                                          10U, "valid", false, false, NULL));
}

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_content_type_and_size_validation);
    RUN_TEST(test_state_names_and_status_json);
    puts("HOST-UNIT OTA helpers only: no flash/bootloader acceptance claim");
    return UNITY_END();
}
