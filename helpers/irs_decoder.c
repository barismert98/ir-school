#include "irs_decoder.h"

#include <furi.h>
#include <infrared.h>

#include "../core/irs_frame.h"
#include "../core/irs_guess.h"

#define PULSE_DURATION_MAX ((uint32_t)INT32_MAX)

struct IrsDecoder {
    InfraredDecoderHandler* firmware;
    IrsCapture capture; /* the signal in progress: too big for any thread's stack */
    IrsGuess guess;
    bool is_published; /* a decoded capture of this signal went out already */
    bool is_abandoned; /* pulses were lost: wait for the end of the signal */
    IrsDecoderCallback callback;
    void* context;
};

static void publish(IrsDecoder* decoder, IrsDecoderEvent event) {
    decoder->callback(&decoder->capture, event, decoder->context);
}

static void clear_signal(IrsDecoder* decoder) {
    IrsCapture* capture = &decoder->capture;
    capture->pulse_count = 0;
    capture->pulses_truncated = false;
    decoder->is_published = false;
    decoder->is_abandoned = false;
    infrared_reset_decoder(decoder->firmware);
}

/* Signed like the capture: + is light on, - is light off. */
static void store_pulse(IrsCapture* capture, bool level, uint32_t duration_us) {
    /* Darkness before the first flash is only the wait for a button. */
    if(capture->pulse_count == 0 && !level) return;
    if(capture->pulse_count >= IRS_PULSE_MAX) {
        capture->pulses_truncated = true;
        return;
    }
    const int32_t duration = (int32_t)MIN(duration_us, PULSE_DURATION_MAX);
    capture->pulses[capture->pulse_count++] = level ? duration : -duration;
}

static bool is_same_code(const IrsCapture* capture, const InfraredMessage* message) {
    return strcmp(capture->protocol, infrared_get_protocol_name(message->protocol)) == 0 &&
           capture->address == message->address && capture->command == message->command;
}

static void start_decoded_capture(IrsDecoder* decoder, const InfraredMessage* message) {
    IrsCapture* capture = &decoder->capture;
    strlcpy(
        capture->protocol, infrared_get_protocol_name(message->protocol), sizeof(capture->protocol));
    capture->is_decoded = true;
    capture->address = message->address;
    capture->command = message->command;
    capture->address_bits = infrared_get_protocol_address_length(message->protocol);
    capture->command_bits = infrared_get_protocol_command_length(message->protocol);
    capture->repeat_count = 0;
    irs_frame_build(capture->protocol, capture->address, capture->command, &capture->wire);
    decoder->is_published = true;
    publish(decoder, IrsDecoderEventPress);
}

/* Protocols without a repeat code (Sony, RC5) resend the whole frame while a
 * button is held, so an identical frame in the same signal counts as a repeat. */
static void handle_message(IrsDecoder* decoder, const InfraredMessage* message) {
    const bool is_held = message->repeat || is_same_code(&decoder->capture, message);
    if(decoder->is_published && is_held) {
        decoder->capture.repeat_count++;
        publish(decoder, IrsDecoderEventRepeat);
    } else if(!message->repeat) {
        start_decoded_capture(decoder, message);
    }
    /* A repeat code with no frame before it: listening began mid-hold. */
}

static void publish_unrecognized(IrsDecoder* decoder) {
    IrsCapture* capture = &decoder->capture;
    strlcpy(capture->protocol, IRS_PROTOCOL_UNRECOGNIZED, sizeof(capture->protocol));
    capture->is_decoded = false;
    capture->address = 0;
    capture->command = 0;
    capture->address_bits = 0;
    capture->command_bits = 0;
    capture->repeat_count = 0;
    irs_guess(capture, &decoder->guess);
    capture->wire = decoder->guess.wire;
    publish(decoder, IrsDecoderEventPress);
}

IrsDecoder* irs_decoder_alloc(IrsDecoderCallback callback, void* context) {
    IrsDecoder* decoder = malloc(sizeof(IrsDecoder));
    memset(decoder, 0, sizeof(IrsDecoder));
    decoder->callback = callback;
    decoder->context = context;
    decoder->firmware = infrared_alloc_decoder();
    return decoder;
}

void irs_decoder_free(IrsDecoder* decoder) {
    infrared_free_decoder(decoder->firmware);
    free(decoder);
}

void irs_decoder_reset(IrsDecoder* decoder) {
    clear_signal(decoder);
}

void irs_decoder_feed(IrsDecoder* decoder, bool level, uint32_t duration_us) {
    if(decoder->is_abandoned) return;
    store_pulse(&decoder->capture, level, duration_us);
    const InfraredMessage* message = infrared_decode(decoder->firmware, level, duration_us);
    if(message) handle_message(decoder, message);
}

void irs_decoder_end_signal(IrsDecoder* decoder) {
    if(!decoder->is_abandoned) {
        /* Sony frames vary in length, so the firmware only knows one ended now. */
        const InfraredMessage* message = infrared_check_decoder_ready(decoder->firmware);
        if(message) handle_message(decoder, message);
        if(decoder->is_published) {
            publish(decoder, IrsDecoderEventRefresh);
        } else if(decoder->capture.pulse_count >= IRS_MIN_UNKNOWN_PULSES) {
            publish_unrecognized(decoder);
        }
    }
    clear_signal(decoder);
}

void irs_decoder_abandon_signal(IrsDecoder* decoder) {
    decoder->is_abandoned = true;
}

void irs_decoder_feed_sample(IrsDecoder* decoder, const IrsSample* sample) {
    irs_decoder_reset(decoder);
    for(uint16_t i = 0; i < sample->pulse_count; i++) {
        const int32_t pulse = sample->pulses[i];
        irs_decoder_feed(decoder, pulse > 0, pulse > 0 ? (uint32_t)pulse : (uint32_t)-pulse);
    }
    irs_decoder_end_signal(decoder);
}
