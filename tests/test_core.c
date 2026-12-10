#include <stdio.h>
#include <string.h>

#include "../core/irs_compare.h"
#include "../core/irs_demo_remote.h"
#include "../core/irs_format.h"
#include "../core/irs_frame.h"
#include "../core/irs_guess.h"
#include "../core/irs_profiles.h"
#include "../core/irs_signal.h"
#include "../core/irs_tv.h"
#include "../helpers/irs_samples.h"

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

/* ---- Pulse builders for irs_guess ---- */

#define JITTER_PERCENT     25
#define PERCENT            100
#define NEC_REPEAT_GAP_US  40000
#define SIRC_FRAME_GAP_US  20000
#define LCG_MULTIPLIER     1103515245u
#define LCG_INCREMENT      12345u
#define LCG_SHIFT          16
#define JITTER_SEED        2026u
#define TOLERANCE_PERCENT  30

static IrsCapture capture_a;
static IrsGuess guess;

static void push_pulse(IrsCapture* capture, int32_t pulse) {
    if(capture->pulse_count < IRS_PULSE_MAX) {
        capture->pulses[capture->pulse_count++] = pulse;
    } else {
        capture->pulses_truncated = true;
    }
}

/* Writes one frame the way its profile draws it: header, bit cells, stop mark. */
static void push_frame(IrsCapture* capture, const IrsWire* wire, const IrsProfile* profile) {
    if(profile->header_mark_us) {
        push_pulse(capture, profile->header_mark_us);
        push_pulse(capture, -(int32_t)profile->header_space_us);
    }
    for(uint16_t i = 0; i < wire->bit_count; i++) {
        const IrsBitShape* shape = irs_wire_bit(wire, i) ? &profile->one : &profile->zero;
        push_pulse(capture, shape->first_us);
        push_pulse(capture, shape->second_us);
    }
    if(profile->coding == IrsCodingDistance) push_pulse(capture, profile->zero.first_us);
}

static void start_capture(IrsCapture* capture) {
    memset(capture, 0, sizeof(*capture));
    strcpy(capture->protocol, IRS_PROTOCOL_UNRECOGNIZED);
}

/* Stretches or shrinks every pulse by up to 25 percent, the same way each run. */
static void add_jitter(IrsCapture* capture) {
    uint32_t state = JITTER_SEED;
    for(uint16_t i = 0; i < capture->pulse_count; i++) {
        state = state * LCG_MULTIPLIER + LCG_INCREMENT;
        const int32_t percent = (int32_t)((state >> LCG_SHIFT) % (2 * JITTER_PERCENT + 1)) -
                                JITTER_PERCENT;
        capture->pulses[i] += capture->pulses[i] * percent / PERCENT;
    }
}

static bool near(uint32_t value, uint32_t target) {
    return value * PERCENT >= target * (PERCENT - TOLERANCE_PERCENT) &&
           value * PERCENT <= target * (PERCENT + TOLERANCE_PERCENT);
}

static bool same_bits(const IrsWire* a, const IrsWire* b) {
    if(a->bit_count != b->bit_count) return false;
    for(uint16_t i = 0; i < a->bit_count; i++) {
        if(irs_wire_bit(a, i) != irs_wire_bit(b, i)) return false;
    }
    return true;
}

static void build_nec(IrsCapture* capture, IrsWire* wire) {
    start_capture(capture);
    irs_frame_build("NEC", 0x2C, 0x11, wire);
    push_frame(capture, wire, irs_profile_find("NEC"));
}

static void test_guess_empty(void) {
    start_capture(&capture_a);
    memset(&guess, 0xAA, sizeof(guess));
    CHECK(!irs_guess(&capture_a, &guess));
    CHECK(guess.wire.coding == IrsCodingUnknown && guess.wire.bit_count == 0);
    CHECK(guess.frame_count == 0 && !guess.is_cut_short);
    /* Only darkness: still nothing. */
    push_pulse(&capture_a, -5000);
    CHECK(!irs_guess(&capture_a, &guess));
    CHECK(guess.frame_count == 0);
}

static void test_guess_nec_distance(void) {
    IrsWire sent;
    build_nec(&capture_a, &sent);
    CHECK(irs_guess(&capture_a, &guess));
    CHECK(guess.wire.coding == IrsCodingDistance);
    CHECK(guess.wire.header_mark_us == 9000 && guess.wire.header_space_us == 4500);
    CHECK(same_bits(&guess.wire, &sent));
    CHECK(guess.frame_count == 1);
    CHECK(guess.zero.first_us == 560 && guess.zero.second_us == -560);
    CHECK(guess.one.first_us == 560 && guess.one.second_us == -1690);
}

static void test_guess_skips_leading_dark(void) {
    IrsWire sent;
    build_nec(&capture_a, &sent);
    memmove(&capture_a.pulses[1], &capture_a.pulses[0], capture_a.pulse_count * sizeof(int32_t));
    capture_a.pulses[0] = -30000;
    capture_a.pulse_count++;
    CHECK(irs_guess(&capture_a, &guess));
    CHECK(same_bits(&guess.wire, &sent));
}

static void test_guess_nec_jittered(void) {
    IrsWire sent;
    build_nec(&capture_a, &sent);
    add_jitter(&capture_a);
    CHECK(irs_guess(&capture_a, &guess));
    CHECK(guess.wire.coding == IrsCodingDistance);
    CHECK(near(guess.wire.header_mark_us, 9000) && near(guess.wire.header_space_us, 4500));
    CHECK(same_bits(&guess.wire, &sent));
}

static void test_guess_counts_repeat_frames(void) {
    IrsWire sent;
    build_nec(&capture_a, &sent);
    for(int i = 0; i < 3; i++) {
        push_pulse(&capture_a, -NEC_REPEAT_GAP_US);
        push_pulse(&capture_a, 9000);
        push_pulse(&capture_a, -2250);
        push_pulse(&capture_a, 560);
    }
    CHECK(irs_guess(&capture_a, &guess));
    CHECK(guess.frame_count == 4);
    CHECK(same_bits(&guess.wire, &sent));
}

static void test_guess_truncated_frame(void) {
    IrsWire sent;
    build_nec(&capture_a, &sent);
    /* Header, 20 whole bits, then the mark of bit 21 with its space lost. */
    capture_a.pulse_count = 2 + 20 * 2 + 1;
    capture_a.pulses_truncated = true;
    CHECK(irs_guess(&capture_a, &guess));
    CHECK(guess.wire.bit_count == 20);
    CHECK(irs_wire_read(&guess.wire, 0, 20) == irs_wire_read(&sent, 0, 20));
}

static void test_guess_sirc_width(void) {
    IrsWire sent;
    const IrsProfile* sirc = irs_profile_find("SIRC");
    start_capture(&capture_a);
    irs_frame_build("SIRC", 0x0B, 0x25, &sent);
    for(int frame = 0; frame < 3; frame++) {
        push_frame(&capture_a, &sent, sirc);
        /* The last space of a SIRC frame is the gap before the next one. */
        capture_a.pulses[capture_a.pulse_count - 1] = -SIRC_FRAME_GAP_US;
    }
    CHECK(irs_guess(&capture_a, &guess));
    CHECK(guess.wire.coding == IrsCodingWidth);
    CHECK(guess.wire.header_mark_us == 2400 && guess.wire.header_space_us == 600);
    CHECK(same_bits(&guess.wire, &sent));
    CHECK(guess.frame_count == 3);
    CHECK(guess.one.first_us == 1200 && guess.zero.first_us == 600);

    add_jitter(&capture_a);
    CHECK(irs_guess(&capture_a, &guess));
    CHECK(guess.wire.coding == IrsCodingWidth && same_bits(&guess.wire, &sent));
    CHECK(near(guess.wire.header_mark_us, 2400));
}

/* An unknown remote that uses pulse width and has no header. */
static void test_guess_width_without_header(void) {
    const uint8_t pattern[] = {0x1F, 0x00, 0xB6};
    start_capture(&capture_a);
    IrsWire sent = {0};
    for(uint16_t i = 0; i < 24; i++)
        irs_wire_append(&sent, pattern[i / 8] & (0x80 >> (i % 8)));
    for(uint16_t i = 0; i < sent.bit_count; i++) {
        push_pulse(&capture_a, irs_wire_bit(&sent, i) ? 1200 : 400);
        push_pulse(&capture_a, -400);
    }
    add_jitter(&capture_a);
    CHECK(irs_guess(&capture_a, &guess));
    CHECK(guess.wire.coding == IrsCodingWidth);
    CHECK(guess.wire.header_mark_us == 0 && guess.wire.header_space_us == 0);
    CHECK(same_bits(&guess.wire, &sent));
}

/* Marks and spaces spread evenly: neither falls into two clusters. */
static void test_guess_unknown_coding(void) {
    start_capture(&capture_a);
    for(int32_t i = 0; i < 30; i++) {
        push_pulse(&capture_a, 400 + i * 37);
        push_pulse(&capture_a, -(1500 - i * 37));
    }
    CHECK(!irs_guess(&capture_a, &guess));
    CHECK(guess.wire.coding == IrsCodingUnknown && guess.wire.bit_count == 0);
    CHECK(guess.frame_count == 1);
}

static void test_guess_long_frame_is_cut(void) {
    start_capture(&capture_a);
    push_pulse(&capture_a, 6000);
    push_pulse(&capture_a, -3000);
    for(int i = 0; i < 200; i++) {
        push_pulse(&capture_a, 500);
        push_pulse(&capture_a, i % 3 ? -500 : -1500);
    }
    push_pulse(&capture_a, 500);
    CHECK(irs_guess(&capture_a, &guess));
    CHECK(guess.is_cut_short && guess.wire.bit_count == IRS_WIRE_BITS_MAX);
    CHECK(irs_wire_bit(&guess.wire, 0) && !irs_wire_bit(&guess.wire, 1));
}

/* ---- irs_signal ---- */

/* INFRARED_*_REPEAT_COUNT_MIN in the firmware: frames every press sends. */
#define NEC_FRAMES_PER_PRESS     1
#define SIRC_FRAMES_PER_PRESS    3
#define PIONEER_FRAMES_PER_PRESS 2

static void test_signal_frame_gap(void) {
    CHECK(irs_is_frame_gap(-IRS_FRAME_GAP_MIN_US));
    CHECK(irs_is_frame_gap(-NEC_REPEAT_GAP_US));
    CHECK(!irs_is_frame_gap(-4500)); /* the longest header space, Samsung's */
    CHECK(!irs_is_frame_gap(IRS_FRAME_GAP_MIN_US)); /* light is never a gap */
}

static void test_signal_hold_repeats(void) {
    /* A Sony tap is three identical frames: no repeat yet. */
    CHECK(irs_hold_repeats(SIRC_FRAMES_PER_PRESS, 1) == 0);
    CHECK(irs_hold_repeats(SIRC_FRAMES_PER_PRESS, 3) == 0);
    CHECK(irs_hold_repeats(SIRC_FRAMES_PER_PRESS, 4) == 1);
    CHECK(irs_hold_repeats(SIRC_FRAMES_PER_PRESS, 10) == 7);
    /* NEC: every repeat code after the frame is a repeat. */
    CHECK(irs_hold_repeats(NEC_FRAMES_PER_PRESS, 1) == 0);
    CHECK(irs_hold_repeats(NEC_FRAMES_PER_PRESS, 2) == 1);
    CHECK(irs_hold_repeats(PIONEER_FRAMES_PER_PRESS, 2) == 0);
    CHECK(irs_hold_repeats(PIONEER_FRAMES_PER_PRESS, 3) == 1);
    /* An unknown count acts like one frame per press. */
    CHECK(irs_hold_repeats(0, 2) == 1);
    CHECK(irs_hold_repeats(SIRC_FRAMES_PER_PRESS, 0) == 0);
    CHECK(irs_hold_repeats(1, UINT16_MAX) == UINT16_MAX - 1);
}

/* Two NEC frames, the second for another command, 40 ms apart. */
static uint16_t build_two_codes(IrsCapture* capture, IrsWire* second) {
    IrsWire first;
    build_nec(capture, &first);
    push_pulse(capture, -NEC_REPEAT_GAP_US);
    const uint16_t second_start = capture->pulse_count;
    irs_frame_build("NEC", 0x2C, 0x12, second);
    push_frame(capture, second, irs_profile_find("NEC"));
    return second_start;
}

static void test_signal_last_frame_start(void) {
    IrsWire second;
    const uint16_t second_start = build_two_codes(&capture_a, &second);
    CHECK(irs_last_frame_start(capture_a.pulses, capture_a.pulse_count) == second_start);
    /* Decoded on the gap that ends the frame: still the frame before the gap. */
    push_pulse(&capture_a, -NEC_REPEAT_GAP_US);
    CHECK(irs_last_frame_start(capture_a.pulses, capture_a.pulse_count) == second_start);
    /* One frame alone starts at 0. */
    IrsWire sent;
    build_nec(&capture_a, &sent);
    CHECK(irs_last_frame_start(capture_a.pulses, capture_a.pulse_count) == 0);
    CHECK(irs_last_frame_start(capture_a.pulses, 0) == 0);
}

static void test_signal_keep_pulses_from(void) {
    IrsWire second;
    const uint16_t second_start = build_two_codes(&capture_a, &second);
    const uint16_t total = capture_a.pulse_count;
    irs_keep_pulses_from(&capture_a, second_start);
    CHECK(capture_a.pulse_count == total - second_start);
    CHECK(irs_guess(&capture_a, &guess));
    CHECK(same_bits(&guess.wire, &second) && guess.frame_count == 1);
    irs_keep_pulses_from(&capture_a, 0);
    CHECK(capture_a.pulse_count == total - second_start);
    irs_keep_pulses_from(&capture_a, IRS_PULSE_MAX);
    CHECK(capture_a.pulse_count == 0);
}

/* ---- irs_compare ---- */

#define SENTENCE_MAX_LINES 4
#define SENTENCE_MAX_CHARS 26

static IrsCapture capture_b;

static void make_decoded(IrsCapture* capture, const char* protocol, uint32_t address, uint32_t command) {
    memset(capture, 0, sizeof(*capture));
    strcpy(capture->protocol, protocol);
    capture->is_decoded = true;
    capture->address = address;
    capture->command = command;
    irs_frame_build(protocol, address, command, &capture->wire);
}

static void make_unrecognized(IrsCapture* capture, const uint8_t* bytes, uint16_t bit_count) {
    start_capture(capture);
    for(uint16_t i = 0; i < bit_count; i++)
        irs_wire_append(&capture->wire, bytes[i / 8] & (0x80 >> (i % 8)));
    capture->wire.coding = IrsCodingDistance;
}

static void check_sentence(const IrsComparison* comparison, const char* expected) {
    char text[96];
    irs_compare_sentence(comparison, text, sizeof(text));
    CHECK_TEXT(text, expected);
    check_text_fits(text, SENTENCE_MAX_LINES, SENTENCE_MAX_CHARS);
}

static uint16_t group_bit(const char* protocol, const char* label) {
    return 1U << group_named(irs_profile_find(protocol), label);
}

static void test_compare_only_command(void) {
    IrsComparison comparison;
    make_decoded(&capture_a, "NEC", 0x2C, 0x11);
    make_decoded(&capture_b, "NEC", 0x2C, 0x12);
    irs_compare(&capture_a, &capture_b, &comparison);
    CHECK(comparison.same_protocol && comparison.is_decoded);
    CHECK(!comparison.address_changed && comparison.command_changed);
    CHECK(comparison.changed_groups ==
          (group_bit("NEC", "Command") | group_bit("NEC", "Inverted command")));
    check_sentence(&comparison, "Only the command changed.\nSame address, so it is\nthe same device talking.");
}

static void test_compare_other_address(void) {
    IrsComparison comparison;
    make_decoded(&capture_a, "NEC", 0x2C, 0x11);
    make_decoded(&capture_b, "NEC", 0x61, 0x11);
    irs_compare(&capture_a, &capture_b, &comparison);
    CHECK(comparison.address_changed && !comparison.command_changed);
    CHECK(comparison.changed_groups ==
          (group_bit("NEC", "Address") | group_bit("NEC", "Inverted address")));
    check_sentence(&comparison, "Different address:\nanother device or\nanother brand.");
    /* Address and command both changed: the address is what matters. */
    make_decoded(&capture_b, "NEC", 0x61, 0x12);
    irs_compare(&capture_a, &capture_b, &comparison);
    check_sentence(&comparison, "Different address:\nanother device or\nanother brand.");
}

static void test_compare_identical(void) {
    IrsComparison comparison;
    make_decoded(&capture_a, "RC5", 0x0B, 0x25);
    make_decoded(&capture_b, "RC5", 0x0B, 0x25);
    irs_compare(&capture_a, &capture_b, &comparison);
    CHECK(comparison.changed_groups == 0);
    check_sentence(&comparison, "Identical: the same\nbutton again.");
}

static void test_compare_other_protocol(void) {
    IrsComparison comparison;
    make_decoded(&capture_a, "NEC", 0x2C, 0x11);
    make_decoded(&capture_b, "NECext", 0x2C, 0x11);
    irs_compare(&capture_a, &capture_b, &comparison);
    CHECK(!comparison.same_protocol && comparison.changed_groups == 0);
    check_sentence(&comparison, "Another protocol: a\ndifferent remote or brand.");
    make_unrecognized(&capture_b, (const uint8_t[]){0xFF}, 8);
    irs_compare(&capture_a, &capture_b, &comparison);
    CHECK(!comparison.same_protocol);
}

/* Kaseikyo has no wire frame: fields are still compared. */
static void test_compare_without_wire(void) {
    IrsComparison comparison;
    make_decoded(&capture_a, "Kaseikyo", 0x1002020, 0x3D);
    make_decoded(&capture_b, "Kaseikyo", 0x1002020, 0x3E);
    irs_compare(&capture_a, &capture_b, &comparison);
    CHECK(comparison.command_changed && !comparison.address_changed);
    CHECK(comparison.changed_groups == 0);
}

static void test_compare_unrecognized(void) {
    IrsComparison comparison;
    const uint8_t first[] = {0xA0, 0x0F, 0x55};
    const uint8_t second[] = {0xA1, 0x0F, 0x54};
    make_unrecognized(&capture_a, first, 24);
    make_unrecognized(&capture_b, second, 24);
    irs_compare(&capture_a, &capture_b, &comparison);
    CHECK(comparison.same_protocol && !comparison.is_decoded && comparison.same_length);
    CHECK(comparison.changed_bits == 2 && comparison.compared_bits == 24);
    check_sentence(&comparison, "2 of 24 bits differ.");
    make_unrecognized(&capture_b, first, 24);
    irs_compare(&capture_a, &capture_b, &comparison);
    check_sentence(&comparison, "Identical: all 24 bits\nmatch.");
    make_unrecognized(&capture_b, first, 20);
    irs_compare(&capture_a, &capture_b, &comparison);
    CHECK(!comparison.same_length && comparison.changed_bits == 0);
    check_sentence(&comparison, "Different lengths: not\nthe same kind of signal.");
    make_unrecognized(&capture_a, first, 0);
    make_unrecognized(&capture_b, first, 0);
    irs_compare(&capture_a, &capture_b, &comparison);
    check_sentence(&comparison, "No bits to compare.");
}

static void test_compare_sentence_truncates(void) {
    IrsComparison comparison;
    char text[8];
    make_decoded(&capture_a, "NEC", 0x2C, 0x11);
    make_decoded(&capture_b, "NEC", 0x61, 0x11);
    irs_compare(&capture_a, &capture_b, &comparison);
    irs_compare_sentence(&comparison, text, sizeof(text));
    CHECK(strlen(text) == sizeof(text) - 1);
}

/* ---- irs_tv ---- */

#define TV_TITLE_MAX     13
#define TV_TEXT_LINES    3
#define TV_TEXT_CHARS    26
#define TV_ADDRESS       0x2C
#define OTHER_ADDRESS    0x61
#define POWER            0x10
#define VOLUME_UP        0x11
#define VOLUME_DOWN      0x12
#define CHANNEL_UP       0x13
#define CHANNEL_DOWN     0x14
#define UNKNOWN_COMMAND  0x15

static IrsTv tv;

static IrsCode nec_code(uint32_t address, uint32_t command) {
    IrsCode code = {0};
    strcpy(code.protocol, "NEC");
    code.is_decoded = true;
    code.address = address;
    code.command = command;
    code.address_bits = 8;
    code.command_bits = 8;
    return code;
}

static IrsTvVerdict press(uint32_t command) {
    const IrsCode code = nec_code(TV_ADDRESS, command);
    return irs_tv_hear(&tv, &code, false);
}

static IrsTvVerdict hold(uint32_t command) {
    const IrsCode code = nec_code(TV_ADDRESS, command);
    return irs_tv_hear(&tv, &code, true);
}

static void check_message(IrsTvVerdict verdict, const char* title, const char* text) {
    IrsTvMessage message;
    irs_tv_message(&tv, verdict, &message);
    CHECK_TEXT(message.title, title);
    CHECK_TEXT(message.text, text);
}

/* Pairs and teaches every button, leaving the TV on and watching. */
static void set_up_tv(void) {
    irs_tv_reset(&tv);
    press(POWER);
    const uint32_t commands[] = {POWER, VOLUME_UP, VOLUME_DOWN, CHANNEL_UP, CHANNEL_DOWN};
    for(size_t i = 0; i < COUNT_OF(commands); i++)
        press(commands[i]);
}

static void test_tv_pairing(void) {
    irs_tv_reset(&tv);
    CHECK(tv.stage == IrsTvStagePair);
    check_message(IrsTvVerdictNone, "Pair", "Press any button on\nyour remote.");

    static IrsCapture unknown;
    start_capture(&unknown);
    IrsCode code = irs_code_from_capture(&unknown);
    CHECK(irs_tv_hear(&tv, &code, false) == IrsTvVerdictCannotPair);
    check_message(IrsTvVerdictCannotPair, "Can't pair", "I cannot read this\nremote.");
    CHECK(hold(POWER) == IrsTvVerdictNone);
    CHECK(tv.stage == IrsTvStagePair);

    CHECK(press(VOLUME_UP) == IrsTvVerdictPaired);
    CHECK(tv.stage == IrsTvStageTeach && tv.paired.address == TV_ADDRESS);
    check_message(IrsTvVerdictPaired, "Paired", "Address 0x2C.\nNow press Power.");
}

static void test_tv_code_from_capture(void) {
    make_decoded(&capture_a, "NECext", 0x1234, 0xABCD);
    capture_a.address_bits = 16;
    capture_a.command_bits = 16;
    const IrsCode code = irs_code_from_capture(&capture_a);
    CHECK_TEXT(code.protocol, "NECext");
    CHECK(code.is_decoded && code.address == 0x1234 && code.command == 0xABCD);
    CHECK(code.address_bits == 16 && code.command_bits == 16);
}

static void test_tv_teaching(void) {
    irs_tv_reset(&tv);
    press(0x40);
    CHECK(irs_tv_prompt(&tv) == IrsTvButtonPower);
    CHECK(press(POWER) == IrsTvVerdictTaught);
    check_message(IrsTvVerdictTaught, "Learned", "Power is 0x10.\nNow press Volume +.");
    CHECK(hold(POWER) == IrsTvVerdictNone);
    CHECK(irs_tv_prompt(&tv) == IrsTvButtonVolumeUp);

    CHECK(press(POWER) == IrsTvVerdictAlreadyTaught);
    check_message(IrsTvVerdictAlreadyTaught, "Refused", "0x10 is already\nPower.");
    CHECK(irs_tv_prompt(&tv) == IrsTvButtonVolumeUp);

    const IrsCode stranger = nec_code(OTHER_ADDRESS, VOLUME_UP);
    CHECK(irs_tv_hear(&tv, &stranger, false) == IrsTvVerdictNotMyRemote);
    CHECK(irs_tv_prompt(&tv) == IrsTvButtonVolumeUp);

    CHECK(press(VOLUME_UP) == IrsTvVerdictTaught);
    CHECK(irs_tv_skip(&tv) == IrsTvVerdictSkipped);
    check_message(IrsTvVerdictSkipped, "Skipped", "No Volume - button.\nNow press Channel +.");
    CHECK(press(CHANNEL_UP) == IrsTvVerdictTaught);
    CHECK(press(CHANNEL_DOWN) == IrsTvVerdictReady);
    CHECK(tv.stage == IrsTvStageWatch && tv.is_on);
    check_message(IrsTvVerdictReady, "Ready", "All set. Use your\nremote on the TV.");
    CHECK(irs_tv_skip(&tv) == IrsTvVerdictNone);
    /* The skipped button has no job now. */
    CHECK(press(VOLUME_DOWN) == IrsTvVerdictNoJob);
}

static void test_tv_skip_to_the_end(void) {
    irs_tv_reset(&tv);
    CHECK(irs_tv_skip(&tv) == IrsTvVerdictNone);
    press(POWER);
    for(int i = 0; i < IrsTvButtonCount - 1; i++)
        CHECK(irs_tv_skip(&tv) == IrsTvVerdictSkipped);
    CHECK(irs_tv_skip(&tv) == IrsTvVerdictReady);
    CHECK(press(POWER) == IrsTvVerdictNoJob);
}

static void test_tv_strangers(void) {
    set_up_tv();
    const IrsCode other_address = nec_code(OTHER_ADDRESS, POWER);
    CHECK(irs_tv_hear(&tv, &other_address, false) == IrsTvVerdictNotMyRemote);
    check_message(IrsTvVerdictNotMyRemote, "Not mine", "Not my remote:\naddress 0x61\n(mine is 0x2C)");

    IrsCode other_protocol = nec_code(TV_ADDRESS, POWER);
    strcpy(other_protocol.protocol, "Samsung32");
    CHECK(irs_tv_hear(&tv, &other_protocol, false) == IrsTvVerdictNotMyRemote);
    check_message(IrsTvVerdictNotMyRemote, "Not mine", "Not my remote:\nSamsung32\n(mine is NEC)");

    static IrsCapture unknown;
    start_capture(&unknown);
    const IrsCode unreadable = irs_code_from_capture(&unknown);
    CHECK(irs_tv_hear(&tv, &unreadable, false) == IrsTvVerdictNotMyRemote);
    check_message(IrsTvVerdictNotMyRemote, "Not mine", "Not my remote:\nI cannot read it.");

    CHECK(press(UNKNOWN_COMMAND) == IrsTvVerdictNoJob);
    check_message(IrsTvVerdictNoJob, "No job", "Button 0x15: this TV\nhas no job for it.");
    CHECK(tv.is_on && tv.channel == 1);
}

static void test_tv_volume_follows_repeats(void) {
    set_up_tv();
    const uint8_t start = tv.volume;
    CHECK(press(VOLUME_UP) == IrsTvVerdictVolume && tv.volume == start + 1);
    CHECK(hold(VOLUME_UP) == IrsTvVerdictVolume && tv.volume == start + 2);
    CHECK(hold(VOLUME_UP) == IrsTvVerdictVolume && tv.volume == start + 3);
    check_message(IrsTvVerdictVolume, "Volume", "Volume 13 of 20.\nHeld: it keeps going.");
    for(int i = 0; i < 30; i++)
        hold(VOLUME_UP);
    CHECK(tv.volume == IRS_TV_VOLUME_MAX);
    CHECK(press(VOLUME_DOWN) == IrsTvVerdictVolume && tv.volume == IRS_TV_VOLUME_MAX - 1);
    check_message(IrsTvVerdictVolume, "Volume", "Volume 19 of 20.");
    for(int i = 0; i < 30; i++)
        hold(VOLUME_DOWN);
    CHECK(tv.volume == 0);
}

static void test_tv_channel_ignores_repeats(void) {
    set_up_tv();
    CHECK(press(CHANNEL_UP) == IrsTvVerdictChannel && tv.channel == 2);
    check_message(IrsTvVerdictChannel, "Channel", "Channel 2.");
    CHECK(hold(CHANNEL_UP) == IrsTvVerdictHeldOnce && tv.channel == 2);
    check_message(IrsTvVerdictHeldOnce, "Held", "Held: channel changes\nonce.");
    CHECK(hold(CHANNEL_UP) == IrsTvVerdictNone && tv.channel == 2);
    /* A new press is a new hold. */
    CHECK(press(CHANNEL_UP) == IrsTvVerdictChannel && tv.channel == 3);
    CHECK(hold(CHANNEL_UP) == IrsTvVerdictHeldOnce);
}

static void test_tv_channel_wraps(void) {
    set_up_tv();
    CHECK(press(CHANNEL_DOWN) == IrsTvVerdictChannel && tv.channel == IRS_TV_CHANNEL_MAX);
    CHECK(press(CHANNEL_UP) == IrsTvVerdictChannel && tv.channel == IRS_TV_CHANNEL_MIN);
}

static void test_tv_power(void) {
    set_up_tv();
    CHECK(press(POWER) == IrsTvVerdictPowerOff && !tv.is_on);
    check_message(IrsTvVerdictPowerOff, "Off", "Power off. Only Power\nworks now.");
    CHECK(hold(POWER) == IrsTvVerdictHeldOnce && !tv.is_on);
    check_message(IrsTvVerdictHeldOnce, "Held", "Held: power acts once.");
    const uint8_t volume = tv.volume;
    CHECK(press(VOLUME_UP) == IrsTvVerdictOff && tv.volume == volume);
    CHECK(hold(VOLUME_UP) == IrsTvVerdictOff && tv.volume == volume);
    check_message(IrsTvVerdictOff, "Off", "The TV is off. Only\nPower works.");
    CHECK(press(CHANNEL_UP) == IrsTvVerdictOff && tv.channel == 1);
    CHECK(press(UNKNOWN_COMMAND) == IrsTvVerdictNoJob);
    CHECK(press(POWER) == IrsTvVerdictPowerOn && tv.is_on);
    check_message(IrsTvVerdictPowerOn, "On", "Power on.");
}

static void test_tv_unpair(void) {
    set_up_tv();
    irs_tv_reset(&tv);
    CHECK(tv.stage == IrsTvStagePair);
    const IrsCode other = nec_code(OTHER_ADDRESS, POWER);
    CHECK(irs_tv_hear(&tv, &other, false) == IrsTvVerdictPaired);
}

static void check_message_fits(IrsTvVerdict verdict) {
    IrsTvMessage message;
    irs_tv_message(&tv, verdict, &message);
    CHECK(strlen(message.title) > 0 && strlen(message.title) <= TV_TITLE_MAX);
    check_text_fits(message.text, TV_TEXT_LINES, TV_TEXT_CHARS);
}

static void test_tv_messages_fit(void) {
    /* Widest fields: a 26-bit NEC42ext address against a long protocol name. */
    irs_tv_reset(&tv);
    IrsCode wide = nec_code(0x3FFFFFF, 0xFFFF);
    strcpy(wide.protocol, "NEC42ext");
    wide.address_bits = 26;
    wide.command_bits = 16;
    irs_tv_hear(&tv, &wide, false);
    IrsCode stranger = wide;
    strcpy(stranger.protocol, "Samsung32");
    irs_tv_hear(&tv, &stranger, false);
    for(int stage = 0; stage < 3; stage++) {
        for(int verdict = IrsTvVerdictNone; verdict <= IrsTvVerdictOff; verdict++) {
            for(int button = 0; button < IrsTvButtonCount; button++) {
                tv.last_button = button;
                tv.duplicate_of = button;
                tv.teach_index = button;
                check_message_fits(verdict);
            }
        }
        tv.stage = stage + 1 < 3 ? (IrsTvStage)(stage + 1) : tv.stage;
    }
    CHECK_TEXT(irs_tv_button_name(IrsTvButtonChannelDown), "Channel -");
}

/* ---- irs_demo_remote ---- */

static IrsTvVerdict demo_press(IrsDemoRemote remote, IrsTvButton button, bool is_repeat) {
    const IrsCode code = irs_demo_remote_press(remote, button);
    return irs_tv_hear(&tv, &code, is_repeat);
}

static void test_demo_remote_codes(void) {
    CHECK_TEXT(irs_demo_remote_name(IrsDemoRemoteTv), "TV remote");
    CHECK_TEXT(irs_demo_remote_name(IrsDemoRemoteSoundbar), "Soundbar remote");
    for(int remote = 0; remote < IrsDemoRemoteCount; remote++) {
        for(int button = 0; button < IrsTvButtonCount; button++) {
            const IrsCode code = irs_demo_remote_press(remote, button);
            CHECK_TEXT(code.protocol, "NEC");
            CHECK(code.is_decoded && code.address_bits == 8 && code.command_bits == 8);
            CHECK(code.address <= 0xFF && code.command <= 0xFF);
            for(int other = 0; other < button; other++)
                CHECK(irs_demo_remote_press(remote, other).command != code.command);
        }
    }
    const IrsCode tv_power = irs_demo_remote_press(IrsDemoRemoteTv, IrsTvButtonPower);
    const IrsCode bar_power = irs_demo_remote_press(IrsDemoRemoteSoundbar, IrsTvButtonPower);
    CHECK(tv_power.address != bar_power.address);
    /* Same button numbers on purpose: only the address tells the remotes apart. */
    CHECK(tv_power.command == bar_power.command);
}

static void test_demo_remote_drives_the_tv(void) {
    irs_tv_reset(&tv);
    CHECK(demo_press(IrsDemoRemoteTv, IrsTvButtonPower, false) == IrsTvVerdictPaired);
    for(int button = 0; button < IrsTvButtonCount; button++)
        demo_press(IrsDemoRemoteTv, button, false);
    CHECK(tv.stage == IrsTvStageWatch);
    CHECK(demo_press(IrsDemoRemoteSoundbar, IrsTvButtonVolumeUp, false) == IrsTvVerdictNotMyRemote);
    const uint8_t volume = tv.volume;
    demo_press(IrsDemoRemoteTv, IrsTvButtonVolumeUp, false);
    for(int i = 0; i < 3; i++)
        demo_press(IrsDemoRemoteTv, IrsTvButtonVolumeUp, true);
    CHECK(tv.volume == volume + 4);
}

/* Each demo press rebuilds into a NEC frame, like a real capture. */
static void test_demo_remote_frames(void) {
    const IrsCode code = irs_demo_remote_press(IrsDemoRemoteTv, IrsTvButtonVolumeUp);
    IrsWire wire;
    CHECK(irs_frame_build(code.protocol, code.address, code.command, &wire));
    const IrsProfile* nec = irs_profile_find("NEC");
    CHECK(irs_group_value(nec, &wire, 0) == code.address);
    CHECK(irs_group_value(nec, &wire, 2) == code.command);
}

/* ---- helpers/irs_samples ---- */

#define SONY_ADDRESS   0x0B
#define SONY_COMMAND   0x25
#define AC_BITS        112
#define AC_HEADER_MARK 6000
#define AC_HEADER_SPACE 3000
#define LONG_FRAME_BITS 64

static void load_sample(IrsSampleId id, IrsCapture* capture) {
    const IrsSample* sample = irs_sample_get(id);
    start_capture(capture);
    memcpy(capture->pulses, sample->pulses, sample->pulse_count * sizeof(int32_t));
    capture->pulse_count = sample->pulse_count;
}

static void test_samples_fit(void) {
    CHECK(irs_sample_count() == IrsSampleCount);
    CHECK(irs_sample_get(IrsSampleCount) == NULL);
    for(size_t i = 0; i < irs_sample_count(); i++) {
        const IrsSample* sample = irs_sample_get(i);
        CHECK(strlen(sample->title) > 0);
        CHECK(sample->pulse_count >= IRS_MIN_UNKNOWN_PULSES);
        CHECK(sample->pulse_count <= IRS_PULSE_MAX);
        CHECK(sample->pulses[0] > 0);
    }
}

/* The NEC examples must carry exactly the frame irs_frame_build rebuilds for
 * the demo TV remote's buttons, read back from the pulse gaps by irs_guess. */
static void check_nec_sample(IrsSampleId id, IrsTvButton button, uint16_t frames) {
    const IrsCode code = irs_demo_remote_press(IrsDemoRemoteTv, button);
    IrsWire expected;
    irs_frame_build("NEC", code.address, code.command, &expected);
    load_sample(id, &capture_a);
    CHECK(irs_guess(&capture_a, &guess));
    CHECK(guess.wire.coding == IrsCodingDistance);
    CHECK(guess.wire.header_mark_us == 9000 && guess.wire.header_space_us == 4500);
    CHECK(same_bits(&guess.wire, &expected));
    CHECK(guess.frame_count == frames);
}

static void test_samples_nec_match_frames(void) {
    check_nec_sample(IrsSampleTvVolumeUp, IrsTvButtonVolumeUp, 1);
    check_nec_sample(IrsSampleTvPower, IrsTvButtonPower, 1);
    check_nec_sample(IrsSampleHeldButton, IrsTvButtonVolumeUp, 1 + 3);
}

static void test_samples_sony(void) {
    IrsWire expected;
    irs_frame_build("SIRC", SONY_ADDRESS, SONY_COMMAND, &expected);
    load_sample(IrsSampleSonyPress, &capture_a);
    CHECK(irs_guess(&capture_a, &guess));
    CHECK(guess.wire.coding == IrsCodingWidth && same_bits(&guess.wire, &expected));
    CHECK(guess.frame_count == 3);
}

static void test_samples_air_conditioner(void) {
    /* Same made-up state as AC_STATE in tools/make_samples.py. */
    const uint8_t state[] = {
        0xB4, 0x4B, 0x10, 0x18, 0x02, 0x00, 0x30, 0x00, 0x00, 0x81, 0x00, 0x0C, 0x00, 0xE6};
    load_sample(IrsSampleAirConditioner, &capture_a);
    CHECK(irs_guess(&capture_a, &guess));
    CHECK(guess.wire.coding == IrsCodingDistance);
    CHECK(guess.wire.bit_count == AC_BITS && guess.wire.bit_count > LONG_FRAME_BITS);
    CHECK(guess.wire.header_mark_us == AC_HEADER_MARK);
    CHECK(guess.wire.header_space_us == AC_HEADER_SPACE);
    CHECK(memcmp(guess.wire.bits, state, sizeof(state)) == 0);
    CHECK(guess.frame_count == 1 && !guess.is_cut_short);
    char text[16];
    irs_format_wire_bytes(&guess.wire, 0, 3, text, sizeof(text));
    CHECK_TEXT(text, "B4 4B 10");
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
    test_guess_empty();
    test_guess_nec_distance();
    test_guess_skips_leading_dark();
    test_guess_nec_jittered();
    test_guess_counts_repeat_frames();
    test_guess_truncated_frame();
    test_guess_sirc_width();
    test_guess_width_without_header();
    test_guess_unknown_coding();
    test_guess_long_frame_is_cut();
    test_signal_frame_gap();
    test_signal_hold_repeats();
    test_signal_last_frame_start();
    test_signal_keep_pulses_from();
    test_compare_only_command();
    test_compare_other_address();
    test_compare_identical();
    test_compare_other_protocol();
    test_compare_without_wire();
    test_compare_unrecognized();
    test_compare_sentence_truncates();
    test_tv_pairing();
    test_tv_code_from_capture();
    test_tv_teaching();
    test_tv_skip_to_the_end();
    test_tv_strangers();
    test_tv_volume_follows_repeats();
    test_tv_channel_ignores_repeats();
    test_tv_channel_wraps();
    test_tv_power();
    test_tv_unpair();
    test_tv_messages_fit();
    test_demo_remote_codes();
    test_demo_remote_drives_the_tv();
    test_demo_remote_frames();
    test_samples_fit();
    test_samples_nec_match_frames();
    test_samples_sony();
    test_samples_air_conditioner();
    printf("%d checks, %d failed\n", checks_run, checks_failed);
    return checks_failed ? 1 : 0;
}
