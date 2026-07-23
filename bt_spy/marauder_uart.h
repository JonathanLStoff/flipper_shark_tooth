#pragma once

#include <stdint.h>
#include <stdbool.h>

// Forward-declared here; bt_spy.h defines the full struct
typedef struct BtSpyDevice BtSpyDevice;
typedef struct MarauderUart MarauderUart;

// Called from the worker thread each time a complete BLE device line is parsed.
// Implementations must be thread-safe (use mutexes before touching shared state).
typedef void (*MarauderDeviceFoundCb)(BtSpyDevice* device, void* context);

// Called from the worker thread for every non-empty line received, before parsing.
// `line` is the raw null-terminated line (valid only during callback).
typedef void (*MarauderLineRxCb)(const char* line, void* context);

// Allocate UART driver and acquire the serial port (115200 8N1 on USART1).
// Does not start scanning.  line_rx_cb fires for every non-empty line received
// (may be NULL); device_cb fires only on successfully parsed device lines.
MarauderUart* marauder_uart_alloc(
    MarauderDeviceFoundCb device_cb,
    MarauderLineRxCb      line_rx_cb,
    void*                 context);

// Stop scanning (if running), release serial port, and free all resources.
void marauder_uart_free(MarauderUart* uart);

// Send "sniffbt\n" and start routing received lines to the callback.
void marauder_uart_scan_start(MarauderUart* uart);

// Send "stopscan\n" and stop routing data to the callback.
void marauder_uart_scan_stop(MarauderUart* uart);

// Send an arbitrary command line to the attached board. A trailing '\n' is
// appended automatically. Used to drive the Marauder "sharktooth" bridge and
// to forward SharkOS command strings (e.g. "ble.scan.start") over WiFi.
void marauder_uart_send_line(MarauderUart* uart, const char* line);
