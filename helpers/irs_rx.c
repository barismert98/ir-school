#include "irs_rx.h"

#include <furi.h>
#include <furi_hal_infrared.h>
#include <infrared.h>
#include <stdatomic.h>

/* The firmware's own worker ends a signal after this much darkness. It is longer
 * than the 110 ms between NEC repeat codes, so a held button stays one signal. */
#define SIGNAL_END_TIMEOUT_US INFRARED_RAW_RX_TIMING_DELAY_US

#define THREAD_STACK_BYTES 2048
#define STREAM_ITEMS       512 /* about 0.3 s of the densest signal, should the thread lag */
#define RECEIVE_WAIT_MS    50 /* how long stopping may wait for the thread to notice */

/* One stream item: bit 31 is the level, the rest the duration. Durations are
 * never 0, so 0 marks the end of a signal. */
typedef uint32_t RxItem;
#define ITEM_LEVEL_BIT    0x80000000UL
#define ITEM_DURATION_MAX 0x7FFFFFFFUL
#define ITEM_END_OF_SIGNAL 0UL

struct IrsRx {
    IrsDecoder* decoder;
    FuriStreamBuffer* stream; /* written by the ISR, read by the thread */
    FuriThread* thread;
    atomic_bool is_thread_running;
    atomic_bool is_overrun; /* the ISR dropped an item: the signal has holes */
    bool is_running; /* UI thread only */
};

/* Writes whole items or nothing: a partial item would shift every later one. */
static void push_from_isr(IrsRx* rx, RxItem item) {
    if(furi_stream_buffer_spaces_available(rx->stream) < sizeof(item)) {
        atomic_store(&rx->is_overrun, true);
        return;
    }
    furi_stream_buffer_send(rx->stream, &item, sizeof(item), 0);
}

static void on_capture_isr(void* context, bool level, uint32_t duration_us) {
    const uint32_t duration = CLAMP(duration_us, ITEM_DURATION_MAX, 1UL);
    push_from_isr(context, duration | (level ? ITEM_LEVEL_BIT : 0));
}

static void on_timeout_isr(void* context) {
    push_from_isr(context, ITEM_END_OF_SIGNAL);
}

static void process_item(IrsRx* rx, RxItem item) {
    if(atomic_exchange(&rx->is_overrun, false)) irs_decoder_abandon_signal(rx->decoder);
    if(item == ITEM_END_OF_SIGNAL) {
        irs_decoder_end_signal(rx->decoder);
    } else {
        irs_decoder_feed(rx->decoder, item & ITEM_LEVEL_BIT, item & ITEM_DURATION_MAX);
    }
}

static int32_t rx_thread(void* context) {
    IrsRx* rx = context;
    RxItem item;
    while(atomic_load(&rx->is_thread_running)) {
        const size_t received = furi_stream_buffer_receive(
            rx->stream, &item, sizeof(item), furi_ms_to_ticks(RECEIVE_WAIT_MS));
        if(received == sizeof(item)) process_item(rx, item);
    }
    return 0;
}

IrsRx* irs_rx_alloc(IrsDecoder* decoder) {
    IrsRx* rx = malloc(sizeof(IrsRx));
    memset(rx, 0, sizeof(IrsRx));
    rx->decoder = decoder;
    rx->stream = furi_stream_buffer_alloc(STREAM_ITEMS * sizeof(RxItem), sizeof(RxItem));
    rx->thread = furi_thread_alloc_ex("IrsRx", THREAD_STACK_BYTES, rx_thread, rx);
    return rx;
}

void irs_rx_free(IrsRx* rx) {
    irs_rx_stop(rx);
    furi_thread_free(rx->thread);
    furi_stream_buffer_free(rx->stream);
    free(rx);
}

bool irs_rx_start(IrsRx* rx) {
    if(rx->is_running) return true;
    if(furi_hal_infrared_is_busy()) return false;

    /* Nothing feeds the decoder yet, so it may be reset here. */
    irs_decoder_reset(rx->decoder);
    furi_stream_buffer_reset(rx->stream);
    atomic_store(&rx->is_overrun, false);
    atomic_store(&rx->is_thread_running, true);
    furi_thread_start(rx->thread);

    /* Callbacks before the hardware, so no interrupt finds them half set. */
    furi_hal_infrared_async_rx_set_capture_isr_callback(on_capture_isr, rx);
    furi_hal_infrared_async_rx_set_timeout_isr_callback(on_timeout_isr, rx);
    furi_hal_infrared_async_rx_start();
    furi_hal_infrared_async_rx_set_timeout(SIGNAL_END_TIMEOUT_US);
    rx->is_running = true;
    return true;
}

void irs_rx_stop(IrsRx* rx) {
    if(!rx->is_running) return;
    /* Silence the interrupts first: after this nothing writes to the stream. */
    furi_hal_infrared_async_rx_set_timeout_isr_callback(NULL, NULL);
    furi_hal_infrared_async_rx_set_capture_isr_callback(NULL, NULL);
    furi_hal_infrared_async_rx_stop();

    atomic_store(&rx->is_thread_running, false);
    furi_thread_join(rx->thread);
    furi_stream_buffer_reset(rx->stream);
    rx->is_running = false;
}

bool irs_rx_is_running(const IrsRx* rx) {
    return rx->is_running;
}
