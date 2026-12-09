#include <stdio.h>
#include <string.h>

#include "../core/irs_format.h"

static int checks_run = 0;
static int checks_failed = 0;

#define CHECK(condition)                                               \
    do {                                                               \
        checks_run++;                                                  \
        if(!(condition)) {                                             \
            checks_failed++;                                           \
            printf("FAIL %s:%d %s\n", __func__, __LINE__, #condition); \
        }                                                              \
    } while(0)

#define CHECK_TEXT(actual, expected) CHECK(strcmp((actual), (expected)) == 0)

static void test_format_hex(void) {
    char text[16];
    irs_format_hex(0x5A, 8, text, sizeof(text));
    CHECK_TEXT(text, "5A");
    irs_format_hex(0x7, 13, text, sizeof(text));
    CHECK_TEXT(text, "0007");
    irs_format_hex(0xFFFFFFFF, 32, text, sizeof(text));
    CHECK_TEXT(text, "FFFFFFFF");
    irs_format_hex(0x3, 0, text, sizeof(text));
    CHECK_TEXT(text, "3");
    irs_format_hex(0xABCD, 16, text, 3);
    CHECK_TEXT(text, "AB");
}

static void test_format_duration(void) {
    char text[16];
    irs_format_duration(560, text, sizeof(text));
    CHECK_TEXT(text, "560 us");
    irs_format_duration(4500, text, sizeof(text));
    CHECK_TEXT(text, "4.5 ms");
    irs_format_duration(9000, text, sizeof(text));
    CHECK_TEXT(text, "9.0 ms");
    irs_format_duration(110000, text, sizeof(text));
    CHECK_TEXT(text, "110 ms");
    irs_format_duration(0, text, sizeof(text));
    CHECK_TEXT(text, "0 us");
}

static void test_format_wire_bytes(void) {
    IrsWire wire = {.bits = {0xA1, 0x02, 0xFF}, .bit_count = 20};
    char text[32];
    irs_format_wire_bytes(&wire, 0, 4, text, sizeof(text));
    CHECK_TEXT(text, "A1 02 F0");
    irs_format_wire_bytes(&wire, 1, 1, text, sizeof(text));
    CHECK_TEXT(text, "02");
    irs_format_wire_bytes(&wire, 5, 2, text, sizeof(text));
    CHECK_TEXT(text, "");
    irs_format_wire_bytes(&wire, 0, 3, text, 6);
    CHECK_TEXT(text, "A1 02");
}

int main(void) {
    test_format_hex();
    test_format_duration();
    test_format_wire_bytes();
    printf("%d checks, %d failed\n", checks_run, checks_failed);
    return checks_failed ? 1 : 0;
}
