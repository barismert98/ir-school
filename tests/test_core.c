#include <stdio.h>
#include <string.h>

#include "../core/irs_format.h"
#include "../core/irs_frame.h"
#include "../core/irs_profiles.h"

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
#define COUNT_OF(array)              (sizeof(array) / sizeof((array)[0]))

/* Signal School's Why pages: FontSecondary on 128x64. */
#define WHY_MAX_LINES      5
#define WHY_MAX_CHARS      26
#define WHY_PAGES_MIN      2
#define WHY_PAGES_MAX      4

static const char* const lesson_protocols[] = {
    "NEC",
    "NECext",
    "NEC42",
    "NEC42ext",
    "Samsung32",
    "SIRC",
    "SIRC15",
    "SIRC20",
    "RCA",
    "Pioneer",
    "RC5",
    "RC5X",
    "RC6",
};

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

static bool wire_bytes_are(const IrsWire* wire, const uint8_t* expected, uint8_t count) {
    return memcmp(wire->bits, expected, count) == 0;
}

static void test_wire_bits(void) {
    IrsWire wire = {0};
    CHECK(irs_wire_append(&wire, true));
    CHECK(irs_wire_append(&wire, false));
    CHECK(irs_wire_append(&wire, true));
    CHECK(wire.bit_count == 3 && wire.bits[0] == 0xA0);
    CHECK(irs_wire_bit(&wire, 0) && !irs_wire_bit(&wire, 1) && irs_wire_bit(&wire, 2));
    CHECK(!irs_wire_bit(&wire, 3));
    CHECK(irs_wire_read(&wire, 0, 3) == 0x5);
    CHECK(irs_wire_read(&wire, 1, 2) == 0x1);
    CHECK(irs_wire_read(&wire, 2, 2) == 0); /* runs past the end */
    CHECK(irs_reverse_bits(0x1, 13) == 0x1000);
    CHECK(irs_reverse_bits(0x80000000u, 32) == 0x1);
    CHECK(irs_reverse_bits(0xFF, 0) == 0);
}

static void test_wire_full(void) {
    IrsWire wire = {0};
    for(int i = 0; i < IRS_WIRE_BITS_MAX; i++)
        CHECK(irs_wire_append(&wire, true));
    CHECK(!irs_wire_append(&wire, true));
    CHECK(wire.bit_count == IRS_WIRE_BITS_MAX);
    CHECK(irs_wire_read(&wire, IRS_WIRE_BITS_MAX - 32, 32) == 0xFFFFFFFFu);
}

static void test_frame_nec(void) {
    IrsWire wire;
    const uint8_t expected[] = {0x20, 0xDF, 0x10, 0xEF};
    CHECK(irs_frame_build("NEC", 0x04, 0x08, &wire));
    CHECK(wire.bit_count == 32 && wire_bytes_are(&wire, expected, sizeof(expected)));
    CHECK(wire.coding == IrsCodingDistance);
    CHECK(wire.header_mark_us == 9000 && wire.header_space_us == 4500);
    /* Bits above the field width are not sent. */
    CHECK(irs_frame_build("NEC", 0x104, 0x308, &wire));
    CHECK(wire_bytes_are(&wire, expected, sizeof(expected)));
}

static void test_frame_necext(void) {
    IrsWire wire;
    const uint8_t expected[] = {0x2C, 0x48, 0xB3, 0xD5};
    CHECK(irs_frame_build("NECext", 0x1234, 0xABCD, &wire));
    CHECK(wire.bit_count == 32 && wire_bytes_are(&wire, expected, sizeof(expected)));
    CHECK(wire.header_mark_us == 9000);
}

static void test_frame_nec42(void) {
    IrsWire wire;
    CHECK(irs_frame_build("NEC42", 0x0123, 0x45, &wire));
    CHECK(wire.bit_count == 42 && wire.coding == IrsCodingDistance);
    CHECK(irs_wire_read(&wire, 0, 13) == irs_reverse_bits(0x0123, 13));
    CHECK(irs_wire_read(&wire, 13, 13) == irs_reverse_bits(~0x0123u & 0x1FFF, 13));
    CHECK(irs_wire_read(&wire, 26, 8) == irs_reverse_bits(0x45, 8));
    CHECK(irs_wire_read(&wire, 34, 8) == irs_reverse_bits(0xBA, 8));
}

static void test_frame_nec42ext(void) {
    IrsWire wire;
    CHECK(irs_frame_build("NEC42ext", 0x2ABCDEF, 0xBEEF, &wire));
    CHECK(wire.bit_count == 42);
    CHECK(irs_wire_read(&wire, 0, 26) == irs_reverse_bits(0x2ABCDEF, 26));
    CHECK(irs_wire_read(&wire, 26, 16) == irs_reverse_bits(0xBEEF, 16));
}

static void test_frame_samsung(void) {
    IrsWire wire;
    const uint8_t expected[] = {0xDC, 0xDC, 0x7A, 0x85};
    CHECK(irs_frame_build("Samsung32", 0x3B, 0x5E, &wire));
    CHECK(wire.bit_count == 32 && wire_bytes_are(&wire, expected, sizeof(expected)));
    CHECK(wire.header_mark_us == 4500 && wire.header_space_us == 4500);
}

static void test_frame_sirc(void) {
    IrsWire wire;
    const uint8_t expected[] = {0xA5, 0xA0};
    CHECK(irs_frame_build("SIRC", 0x0B, 0x25, &wire));
    CHECK(wire.bit_count == 12 && wire_bytes_are(&wire, expected, sizeof(expected)));
    CHECK(wire.coding == IrsCodingWidth);
    CHECK(wire.header_mark_us == 2400 && wire.header_space_us == 600);
    CHECK(irs_frame_build("SIRC15", 0xC4, 0x25, &wire));
    CHECK(wire.bit_count == 15 && irs_wire_read(&wire, 7, 8) == irs_reverse_bits(0xC4, 8));
    CHECK(irs_frame_build("SIRC20", 0x1ABC, 0x25, &wire));
    CHECK(wire.bit_count == 20 && irs_wire_read(&wire, 7, 13) == irs_reverse_bits(0x1ABC, 13));
    CHECK(irs_wire_read(&wire, 0, 7) == irs_reverse_bits(0x25, 7));
}

static void test_frame_rc5(void) {
    IrsWire wire;
    const uint8_t expected[] = {0xCB, 0x94};
    CHECK(irs_frame_build("RC5", 0x0B, 0x25, &wire));
    CHECK(wire.bit_count == 14 && wire_bytes_are(&wire, expected, sizeof(expected)));
    CHECK(wire.coding == IrsCodingManchester);
    CHECK(wire.header_mark_us == 0 && wire.header_space_us == 0);
    /* RC5X clears the second start bit; the firmware reports 6 command bits. */
    const uint8_t expected_x[] = {0x8B, 0x94};
    CHECK(irs_frame_build("RC5X", 0x0B, 0x25, &wire));
    CHECK(wire.bit_count == 14 && wire_bytes_are(&wire, expected_x, sizeof(expected_x)));
}

static void test_frame_rc6(void) {
    IrsWire wire;
    const uint8_t expected[] = {0x80, 0x59, 0x28};
    CHECK(irs_frame_build("RC6", 0x0B, 0x25, &wire));
    CHECK(wire.bit_count == 21 && wire_bytes_are(&wire, expected, sizeof(expected)));
    CHECK(wire.coding == IrsCodingManchester);
    CHECK(wire.header_mark_us == 2666 && wire.header_space_us == 889);
}

static void test_frame_rca(void) {
    IrsWire wire;
    const uint8_t expected[] = {0xA3, 0xC5, 0xC3};
    CHECK(irs_frame_build("RCA", 0x5, 0x3C, &wire));
    CHECK(wire.bit_count == 24 && wire_bytes_are(&wire, expected, sizeof(expected)));
    CHECK(wire.header_mark_us == 4000 && wire.header_space_us == 4000);
}

static void test_frame_pioneer(void) {
    IrsWire wire;
    const uint8_t expected[] = {0xDC, 0x23, 0x7A, 0x85, 0x00};
    CHECK(irs_frame_build("Pioneer", 0x3B, 0x5E, &wire));
    CHECK(wire.bit_count == 33 && wire_bytes_are(&wire, expected, sizeof(expected)));
    CHECK(wire.header_mark_us == 8500 && wire.header_space_us == 4225);
}

static void test_frame_unknown_protocols(void) {
    IrsWire wire;
    memset(&wire, 0xAA, sizeof(wire));
    CHECK(!irs_frame_build("Kaseikyo", 0x1234, 0x56, &wire));
    CHECK(wire.bit_count == 0 && wire.coding == IrsCodingUnknown && wire.bits[0] == 0);
    CHECK(!irs_frame_build("", 0, 0, &wire));
    CHECK(!irs_frame_build(IRS_PROTOCOL_UNRECOGNIZED, 0, 0, &wire));
}

static void check_text_fits(const char* text, int max_lines, int max_chars) {
    int lines = 1;
    int chars = 0;
    for(const char* c = text; *c; c++) {
        chars = (*c == '\n') ? 0 : chars + 1;
        if(*c == '\n') lines++;
        CHECK(chars <= max_chars);
    }
    CHECK(lines <= max_lines);
}

static void test_profile_lookup(void) {
    const IrsProfile* generic = irs_profile_find("Kaseikyo");
    CHECK(generic != NULL && generic == irs_profile_find("SomethingNew"));
    CHECK(irs_profile_find("") == generic);
    CHECK(irs_profile_find("A protocol name much longer than any buffer we keep") == generic);
    for(size_t i = 0; i < COUNT_OF(lesson_protocols); i++) {
        const IrsProfile* profile = irs_profile_find(lesson_protocols[i]);
        CHECK(profile != generic && strcmp(profile->protocol, lesson_protocols[i]) == 0);
        CHECK(profile->group_count > 0 && profile->coding != IrsCodingUnknown);
    }
    const IrsProfile* unrecognized = irs_profile_find(IRS_PROTOCOL_UNRECOGNIZED);
    CHECK(unrecognized != generic && unrecognized->group_count == 0);
}

static void test_why_pages_fit_the_screen(void) {
    for(size_t i = 0; i < COUNT_OF(lesson_protocols); i++) {
        const IrsProfile* profile = irs_profile_find(lesson_protocols[i]);
        CHECK(profile->why_count >= WHY_PAGES_MIN && profile->why_count <= WHY_PAGES_MAX);
        for(uint8_t page = 0; page < profile->why_count; page++)
            check_text_fits(profile->why_pages[page], WHY_MAX_LINES, WHY_MAX_CHARS);
    }
    const char* others[] = {"Kaseikyo", IRS_PROTOCOL_UNRECOGNIZED};
    for(size_t i = 0; i < COUNT_OF(others); i++) {
        const IrsProfile* profile = irs_profile_find(others[i]);
        CHECK(profile->why_count > 0);
        for(uint8_t page = 0; page < profile->why_count; page++)
            check_text_fits(profile->why_pages[page], WHY_MAX_LINES, WHY_MAX_CHARS);
    }
}

/* Every lesson's groups tile its frame exactly, in order, with no gaps. */
static void test_groups_cover_each_frame(void) {
    for(size_t i = 0; i < COUNT_OF(lesson_protocols); i++) {
        const IrsProfile* profile = irs_profile_find(lesson_protocols[i]);
        IrsWire wire;
        CHECK(irs_frame_build(profile->protocol, 0x1, 0x2, &wire));
        uint16_t next_bit = 0;
        for(uint8_t group = 0; group < profile->group_count; group++) {
            CHECK(profile->groups[group].first_bit == next_bit);
            CHECK(irs_group_fits(profile, &wire, group));
            next_bit += irs_group_length(&profile->groups[group], &wire);
        }
        CHECK(next_bit == wire.bit_count);
    }
}

static void test_profile_timings_match_frames(void) {
    const IrsProfile* nec = irs_profile_find("NEC");
    CHECK(nec->zero.first_us == 560 && nec->zero.second_us == -560);
    CHECK(nec->one.first_us == 560 && nec->one.second_us == -1690);
    CHECK(nec->fields_lsb_first);
    const IrsProfile* sirc = irs_profile_find("SIRC");
    CHECK(sirc->coding == IrsCodingWidth);
    CHECK(sirc->one.first_us == 1200 && sirc->zero.first_us == 600);
    /* RC5: a 1 is light off then on; RC6 is the other way around. */
    const IrsProfile* rc5 = irs_profile_find("RC5");
    CHECK(rc5->one.first_us == -888 && rc5->one.second_us == 888);
    CHECK(!rc5->fields_lsb_first);
    const IrsProfile* rc6 = irs_profile_find("RC6");
    CHECK(rc6->one.first_us == 444 && rc6->one.second_us == -444);
}

static uint8_t group_named(const IrsProfile* profile, const char* label) {
    for(uint8_t i = 0; i < profile->group_count; i++) {
        if(strcmp(profile->groups[i].label, label) == 0) return i;
    }
    return UINT8_MAX;
}

static void test_group_values_match_fields(void) {
    IrsWire wire;
    const IrsProfile* nec = irs_profile_find("NEC");
    irs_frame_build("NEC", 0x04, 0x08, &wire);
    CHECK(irs_group_value(nec, &wire, group_named(nec, "Address")) == 0x04);
    CHECK(irs_group_value(nec, &wire, group_named(nec, "Inverted address")) == 0xFB);
    CHECK(irs_group_value(nec, &wire, group_named(nec, "Command")) == 0x08);
    CHECK(irs_group_value(nec, &wire, group_named(nec, "Inverted command")) == 0xF7);

    const IrsProfile* necext = irs_profile_find("NECext");
    irs_frame_build("NECext", 0x1234, 0xABCD, &wire);
    CHECK(irs_group_value(necext, &wire, group_named(necext, "Address")) == 0x1234);
    CHECK(irs_group_value(necext, &wire, group_named(necext, "Command")) == 0xABCD);

    const IrsProfile* nec42ext = irs_profile_find("NEC42ext");
    irs_frame_build("NEC42ext", 0x2ABCDEF, 0xBEEF, &wire);
    CHECK(irs_group_value(nec42ext, &wire, group_named(nec42ext, "Address")) == 0x2ABCDEF);

    const IrsProfile* sirc = irs_profile_find("SIRC20");
    irs_frame_build("SIRC20", 0x1ABC, 0x25, &wire);
    CHECK(irs_group_value(sirc, &wire, 0) == 0x25);
    CHECK(irs_group_value(sirc, &wire, group_named(sirc, "Address")) == 0x1ABC);

    const IrsProfile* rc5 = irs_profile_find("RC5");
    irs_frame_build("RC5", 0x0B, 0x25, &wire);
    CHECK(irs_group_value(rc5, &wire, group_named(rc5, "Address")) == 0x0B);
    CHECK(irs_group_value(rc5, &wire, group_named(rc5, "Command")) == 0x25);
    CHECK(rc5->groups[group_named(rc5, "Toggle")].is_unknown);

    const IrsProfile* rc6 = irs_profile_find("RC6");
    irs_frame_build("RC6", 0x0B, 0x25, &wire);
    CHECK(irs_group_value(rc6, &wire, group_named(rc6, "Command")) == 0x25);
    CHECK(rc6->groups[group_named(rc6, "Toggle")].is_unknown);

    const IrsProfile* rca = irs_profile_find("RCA");
    irs_frame_build("RCA", 0x5, 0x3C, &wire);
    CHECK(irs_group_value(rca, &wire, group_named(rca, "Inverted address")) == 0xA);
}

static void test_groups_on_short_wires(void) {
    const IrsProfile* nec = irs_profile_find("NEC");
    IrsWire wire = {.bits = {0xFF}, .bit_count = 8};
    CHECK(irs_group_fits(nec, &wire, 0));
    CHECK(!irs_group_fits(nec, &wire, 1));
    CHECK(irs_group_value(nec, &wire, 1) == 0);
    /* The generic group spans the frame but cannot be read past 32 bits. */
    const IrsProfile* generic = irs_profile_find("Kaseikyo");
    CHECK(irs_group_length(&generic->groups[0], &wire) == 8);
    CHECK(irs_group_value(generic, &wire, 0) == 0xFF);
    wire.bit_count = 48;
    CHECK(!irs_group_fits(generic, &wire, 0));
    wire.bit_count = 0;
    CHECK(!irs_group_fits(generic, &wire, 0));
}

int main(void) {
    test_format_hex();
    test_format_duration();
    test_format_wire_bytes();
    test_wire_bits();
    test_wire_full();
    test_frame_nec();
    test_frame_necext();
    test_frame_nec42();
    test_frame_nec42ext();
    test_frame_samsung();
    test_frame_sirc();
    test_frame_rc5();
    test_frame_rc6();
    test_frame_rca();
    test_frame_pioneer();
    test_frame_unknown_protocols();
    test_profile_lookup();
    test_why_pages_fit_the_screen();
    test_groups_cover_each_frame();
    test_profile_timings_match_frames();
    test_group_values_match_fields();
    test_groups_on_short_wires();
    printf("%d checks, %d failed\n", checks_run, checks_failed);
    return checks_failed ? 1 : 0;
}
