/* Host-only checks for the text preparation used before JSON serialization
 * (STT -> panel/LLM) and before TTS. No device, network or provider is
 * involved; this is HOST-UNIT development evidence. */
#include "unity.h"
#include "text_speech.h"

#include <stdlib.h>
#include <string.h>

void setUp(void) {}
void tearDown(void) {}

static void spoken_is(const char *input, const char *expected)
{
    char output[512];
    const bool ok = ykv_text_spoken(input, output, sizeof(output));
    TEST_ASSERT_TRUE_MESSAGE(ok, input);
    TEST_ASSERT_EQUAL_STRING_MESSAGE(expected, output, input);
}

static void safe_is(const char *input, const char *expected)
{
    char output[256];
    const bool ok = ykv_text_json_safe(input, output, sizeof(output));
    TEST_ASSERT_TRUE_MESSAGE(ok, input);
    TEST_ASSERT_EQUAL_STRING_MESSAGE(expected, output, input);
}

static void test_json_safe(void)
{
    safe_is("  iki\nsat\u0131r\t ", "iki sat\u0131r");
    safe_is("a\r\n\r\nb", "a b");
    safe_is("\x01\x02metin\x7f", "metin");
    safe_is("s\u0131f\u0131r\xe2\x80\x8bgeni\u015flik", "s\u0131f\u0131rgeni\u015flik");
    /* Invalid UTF-8 bytes are dropped instead of being sent upstream. */
    safe_is("\xff\xfege\xc3\xa7", "ge\u00e7");
    safe_is("\xc0\x80ge", "ge");
    safe_is("sat\u0131r\u00a0sonu", "sat\u0131r sonu");
    /* VoxCPM2 control syntax never survives: parentheses, brackets and braces
     * would be read as a style instruction or as phonemes. */
    safe_is("(gen\u00e7 kad\u0131n) [test] {x}", "gen\u00e7 kad\u0131n test x");
    safe_is("[M\u00dcZ\u0130K] \u266a", "M\u00dcZ\u0130K");
    /* Pictographs and symbols have no spoken form. */
    safe_is("Harika \xf0\x9f\x8e\x89\xf0\x9f\x91\x8d", "Harika");
    safe_is("a\u2192b", "a b");
    safe_is("C# ve C++", "C ve C");
    /* Documented prose punctuation and prose characters stay. */
    safe_is("50% & 3-5", "50% & 3-5");
    safe_is("a\u2026b", "a\u2026b");
    safe_is("Fiyat 1.234,56 \xe2\x82\xba", "Fiyat 1.234,56");
    char output[8];
    TEST_ASSERT_FALSE(ykv_text_json_safe("", output, sizeof(output)));
    TEST_ASSERT_FALSE(ykv_text_json_safe("   ", output, sizeof(output)));
    TEST_ASSERT_FALSE(ykv_text_json_safe("abcdef", output, 4U));
    TEST_ASSERT_TRUE(ykv_text_json_safe("abc", output, 4U));
    TEST_ASSERT_EQUAL_STRING("abc", output);
}

static void test_numbers(void)
{
    spoken_is("917", "dokuz y\u00fcz on yedi");
    spoken_is("2026", "iki bin yirmi alt\u0131");
    spoken_is("1.000", "bin");
    spoken_is("2.500,75", "iki bin be\u015f y\u00fcz virg\u00fcl yetmi\u015f be\u015f");
    spoken_is("3,5", "\u00fc\u00e7 virg\u00fcl be\u015f");
    spoken_is("3,14", "\u00fc\u00e7 virg\u00fcl on d\u00f6rt");
    spoken_is("3,05", "\u00fc\u00e7 virg\u00fcl s\u0131f\u0131r be\u015f");
    spoken_is("1.000.000", "bir milyon");
    spoken_is("1000000", "bir milyon");
    spoken_is("0", "s\u0131f\u0131r");
    spoken_is("007", "s\u0131f\u0131r s\u0131f\u0131r yedi");
    spoken_is("17.12.2026", "on yedi on iki iki bin yirmi alt\u0131");
    spoken_is("%50", "y\u00fczde elli");
    spoken_is("50%", "y\u00fczde elli");
    spoken_is("fiyat\u0131 300 ms", "fiyat\u0131 \u00fc\u00e7 y\u00fcz ms");
    /* Identifiers and versions keep their digits. */
    spoken_is("VoxCPM2", "VoxCPM2");
    spoken_is("whisper-large-v3", "whisper-large-v3");
}

static void test_markdown(void)
{
    spoken_is("**Kal\u0131n** ve *e\u011fik*", "Kal\u0131n ve e\u011fik");
    spoken_is("- madde\n1. ikinci\n+ \u00fc\u00e7\u00fcnc\u00fc", "madde ikinci \u00fc\u00e7\u00fcnc\u00fc");
    spoken_is("# Ba\u015fl\u0131k", "Ba\u015fl\u0131k");
    spoken_is("> al\u0131nt\u0131", "al\u0131nt\u0131");
    spoken_is("---\nmetin", "metin");
    spoken_is("[etiket](https://example.com/a/1)", "etiket");
    spoken_is("![g\u00f6rsel](dosya.png)", "g\u00f6rsel");
    spoken_is("`kod` ve ~~silik~~", "kod ve silik");
    spoken_is("<b>kal\u0131n</b>", "kal\u0131n");
    spoken_is("HTML\u2192PNG", "HTML PNG");
    spoken_is("a \u2014 b", "a, b");
    spoken_is("Ar&Ge", "Ar ve Ge");
    spoken_is("bir &nbsp; iki", "bir iki");
    spoken_is("**Piyasa ve portf\u00f6y:** fiyat/veri", "Piyasa ve portf\u00f6y: fiyat veri");
}

static void test_voxcpm2_input(void)
{
    /* A parenthesized prefix would be taken as a voice instruction, braces as
     * phonemes; only the words are spoken. */
    spoken_is("(gen\u00e7 kad\u0131n, sakin)Merhaba", "gen\u00e7 kad\u0131n, sakin Merhaba");
    spoken_is("{ni3}{hao3}", "ni3 hao3");
    spoken_is("[M\u00dcZ\u0130K] geliyor", "M\u00dcZ\u0130K geliyor");
    spoken_is("(mesaj, g\u00f6nderi) , sonra", "mesaj, g\u00f6nderi, sonra");
    /* Ellipsis is documented as hesitation; the comma is the short pause. */
    spoken_is("Bekle\u2026 tamam", "Bekle, tamam");
    /* Symbols, pictographs and currency signs are not spoken. */
    spoken_is("Harika \xf0\x9f\x8e\x89\xf0\x9f\x91\x8d", "Harika");
    spoken_is("Fiyat 1.234,56 \xe2\x82\xba", "Fiyat bin iki y\u00fcz otuz d\u00f6rt virg\u00fcl elli alt\u0131");
    spoken_is("C# ve C++", "C ve C");
    char output[32];
    TEST_ASSERT_FALSE(ykv_text_spoken("\xf0\x9f\x8e\x89\xf0\x9f\x91\x8d", output,
                                      sizeof(output)));
    TEST_ASSERT_FALSE(ykv_text_json_safe("**", output, sizeof(output)));
}

static void test_bounds(void)
{
    char output[4];
    TEST_ASSERT_FALSE(ykv_text_spoken("123456", output, sizeof(output)));
    TEST_ASSERT_FALSE(ykv_text_spoken("", output, sizeof(output)));
    TEST_ASSERT_FALSE(ykv_text_spoken(NULL, output, sizeof(output)));
    TEST_ASSERT_FALSE(ykv_text_spoken("metin", NULL, 4U));
    char large[96];
    TEST_ASSERT_TRUE(ykv_text_spoken("**Tam metin** 123", large, sizeof(large)));
    TEST_ASSERT_EQUAL_STRING("Tam metin y\u00fcz yirmi \u00fc\u00e7", large);
    /* Output size is the only bound: a long input is spoken to the end when
     * the buffer fits. */
    const size_t long_length = 4000U;
    char *input = (char *)malloc(long_length + 1U);
    char *spoken = (char *)malloc(long_length + 1U);
    TEST_ASSERT_NOT_NULL(input);
    TEST_ASSERT_NOT_NULL(spoken);
    if (input != NULL && spoken != NULL) {
        memset(input, 'a', long_length);
        input[long_length] = '\0';
        TEST_ASSERT_FALSE(ykv_text_spoken(input, spoken, 100U));
        TEST_ASSERT_TRUE(ykv_text_spoken(input, spoken, long_length + 1U));
        TEST_ASSERT_EQUAL_UINT32((uint32_t)long_length, (uint32_t)strlen(spoken));
        TEST_ASSERT_TRUE(ykv_text_json_safe(input, spoken, long_length + 1U));
        TEST_ASSERT_EQUAL_UINT32((uint32_t)long_length, (uint32_t)strlen(spoken));
    }
    free(spoken);
    free(input);
}

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_json_safe);
    RUN_TEST(test_numbers);
    RUN_TEST(test_markdown);
    RUN_TEST(test_voxcpm2_input);
    RUN_TEST(test_bounds);
    return UNITY_END();
}
