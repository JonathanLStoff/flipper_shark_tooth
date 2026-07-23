#include "marauder_uart.h"
#include "bt_spy.h"

#include <furi.h>
#include <furi_hal.h>
#include <furi_hal_serial.h>
#include <furi_hal_serial_control.h>
#include <string.h>
#include <stdio.h>
#include <stdlib.h>

#define MARAUDER_BAUD     115200
#define MARAUDER_SERIAL   FuriHalSerialIdUsart
// SharkOS's "ble.scan.start" bridge reports up to 20 devices per JSON batch
// on a single line (~2KB worst case) — both buffers need headroom for that,
// not just the short sniffbt/status lines the old sizes were tuned for.
#define RX_BUF_SIZE       4096
#define LINE_BUF_SIZE     2048
#define WORKER_STACK_SIZE 2048

struct MarauderUart {
    FuriHalSerialHandle*  serial;
    FuriStreamBuffer*     rx_stream;
    FuriThread*           worker;
    volatile bool         running;
    volatile bool         scanning;
    MarauderDeviceFoundCb device_cb;
    MarauderLineRxCb      line_rx_cb;
    void*                 callback_ctx;
    char                  line[LINE_BUF_SIZE];
    size_t                line_len;
};

// ─── Helpers ─────────────────────────────────────────────────────────────────

// Find the first integer in `s` (possibly preceded by non-digit, non-minus chars).
// Writes result to *out_rssi and returns pointer just past the number, or NULL.
static const char* find_rssi(const char* s, int* out_rssi) {
    while(*s) {
        if(*s == '-' || (*s >= '0' && *s <= '9')) {
            char* end;
            long v = strtol(s, &end, 10);
            if(end != s) {
                *out_rssi = (int)v;
                return end;
            }
        }
        s++;
    }
    return NULL;
}

// Parse one line from the Marauder sniffbt stream.
// Handles multiple output formats:
//   "<rssi> Device: <name_or_mac>"       — BT_SCAN_ALL
//   "[prefix] <rssi> Device: <value>"    — prefixed variant
//   "<rssi> <mac>"                       — airtag / unnamed-only format
static void parse_line(MarauderUart* uart, const char* line) {
    if(!uart->scanning) return;

    BtSpyDevice dev = {0};
    dev.last_seen_ms = furi_get_tick();
    dev.connectable  = true;

    // ── Strategy 1: find "Device: " anywhere in the line ─────────────────
    const char* dev_tag = strstr(line, "Device: ");
    if(dev_tag) {
        // Extract RSSI — search for a number before "Device:"
        int rssi = 0;
        find_rssi(line, &rssi);
        dev.rssi = (int8_t)(rssi < -128 ? -128 : rssi > 127 ? 127 : rssi);

        // Value follows "Device: "
        const char* val = dev_tag + 8; // strlen("Device: ") == 8
        char value[LINE_BUF_SIZE];
        size_t vlen = strlen(val);
        if(vlen == 0) return;
        if(vlen >= LINE_BUF_SIZE) vlen = LINE_BUF_SIZE - 1;
        memcpy(value, val, vlen);
        value[vlen] = '\0';

        if(bt_spy_parse_mac_str(value, dev.mac)) {
            dev.addr_type = 1;
        } else {
            strncpy(dev.name, value, BT_SPY_MAX_SCAN_NAME);
            dev.name[BT_SPY_MAX_SCAN_NAME] = '\0';
        }
        uart->device_cb(&dev, uart->callback_ctx);
        return;
    }

    // ── Strategy 2: "<rssi> <mac>" with no "Device:" prefix ─────────────
    // (airtag/flipper-specific mode outputs just RSSI then MAC)
    int rssi = 0;
    const char* after_rssi = find_rssi(line, &rssi);
    if(!after_rssi) return;
    // skip whitespace
    while(*after_rssi == ' ' || *after_rssi == '\t') after_rssi++;
    if(bt_spy_parse_mac_str(after_rssi, dev.mac)) {
        dev.rssi      = (int8_t)(rssi < -128 ? -128 : rssi > 127 ? 127 : rssi);
        dev.addr_type = 1;
        uart->device_cb(&dev, uart->callback_ctx);
    }
}

// ─── Worker thread ────────────────────────────────────────────────────────────

static int32_t marauder_uart_worker(void* ctx) {
    MarauderUart* uart = ctx;

    while(uart->running) {
        uint8_t byte;
        size_t  got = furi_stream_buffer_receive(uart->rx_stream, &byte, 1, 50);
        if(got == 0) continue;

        if(byte == '\n') {
            uart->line[uart->line_len] = '\0';
            if(uart->line_len > 0) {
                FURI_LOG_D("MarauderUart", "RX line: %s", uart->line);
                if(uart->line_rx_cb) uart->line_rx_cb(uart->line, uart->callback_ctx);
                parse_line(uart, uart->line);
            }
            uart->line_len = 0;
        } else if(byte != '\r' && uart->line_len < LINE_BUF_SIZE - 1) {
            uart->line[uart->line_len++] = (char)byte;
        }
    }
    return 0;
}

// ─── IRQ callback (runs in ISR / DPC context) ────────────────────────────────

static void marauder_uart_irq_cb(
    FuriHalSerialHandle* handle,
    FuriHalSerialRxEvent event,
    void* ctx) {
    MarauderUart* uart = ctx;

    if(event & FuriHalSerialRxEventData) {
        while(furi_hal_serial_async_rx_available(handle)) {
            uint8_t byte = furi_hal_serial_async_rx(handle);
            furi_stream_buffer_send(uart->rx_stream, &byte, 1, 0);
        }
    }
}

// ─── Public API ───────────────────────────────────────────────────────────────

MarauderUart* marauder_uart_alloc(
    MarauderDeviceFoundCb device_cb,
    MarauderLineRxCb      line_rx_cb,
    void*                 context) {
    MarauderUart* uart = malloc(sizeof(MarauderUart));
    memset(uart, 0, sizeof(MarauderUart));

    uart->device_cb    = device_cb;
    uart->line_rx_cb   = line_rx_cb;
    uart->callback_ctx = context;
    uart->rx_stream    = furi_stream_buffer_alloc(RX_BUF_SIZE, 1);

    uart->serial = furi_hal_serial_control_acquire(MARAUDER_SERIAL);
    if(!uart->serial) {
        FURI_LOG_E("MarauderUart", "USART acquire failed — port in use");
        furi_stream_buffer_free(uart->rx_stream);
        free(uart);
        return NULL;
    }
    FURI_LOG_I("MarauderUart", "USART acquired at %u baud", MARAUDER_BAUD);

    furi_hal_serial_init(uart->serial, MARAUDER_BAUD);
    furi_hal_serial_async_rx_start(uart->serial, marauder_uart_irq_cb, uart, false);

    uart->running = true;
    uart->worker  = furi_thread_alloc_ex("MarauderUartWorker", WORKER_STACK_SIZE,
                                          marauder_uart_worker, uart);
    furi_thread_start(uart->worker);

    return uart;
}

void marauder_uart_free(MarauderUart* uart) {
    // Stop scanning if still running
    if(uart->scanning) marauder_uart_scan_stop(uart);

    // Signal worker to exit and wait
    uart->running = false;
    furi_thread_join(uart->worker);
    furi_thread_free(uart->worker);

    // Tear down serial
    furi_hal_serial_async_rx_stop(uart->serial);
    furi_hal_serial_deinit(uart->serial);
    furi_hal_serial_control_release(uart->serial);

    furi_stream_buffer_free(uart->rx_stream);
    free(uart);
}

void marauder_uart_scan_start(MarauderUart* uart) {
    uart->scanning = true;
    // Drain any stale bytes before starting
    furi_stream_buffer_reset(uart->rx_stream);
    uart->line_len = 0;

    const char cmd[] = "sniffbt\n";
    FURI_LOG_I("MarauderUart", "TX: sniffbt");
    furi_hal_serial_tx(uart->serial, (const uint8_t*)cmd, sizeof(cmd) - 1);
}

void marauder_uart_scan_stop(MarauderUart* uart) {
    const char cmd[] = "stopscan\n";
    furi_hal_serial_tx(uart->serial, (const uint8_t*)cmd, sizeof(cmd) - 1);
    uart->scanning = false;
}

void marauder_uart_send_line(MarauderUart* uart, const char* line) {
    if(!uart || !line) return;
    size_t len = strlen(line);
    if(len > 0) {
        furi_hal_serial_tx(uart->serial, (const uint8_t*)line, len);
    }
    const char nl = '\n';
    furi_hal_serial_tx(uart->serial, (const uint8_t*)&nl, 1);
    FURI_LOG_I("MarauderUart", "TX: %s", line);
}
