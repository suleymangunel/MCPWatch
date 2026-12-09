// Crash report: a short, shareable summary of the crash dump that ESP-IDF keeps in the coredump partition
// (the crashed task, the panic reason, the backtrace addresses, which firmware). No memory contents and no
// registers: safe to paste into a bug report. The addresses are turned into functions and lines with the
// firmware's .elf (attached to each Release): xtensa-esp32s3-elf-addr2line -pfiaC -e mcpwatch.elf <addresses>
#pragma once

#include <stdbool.h>

#include "cJSON.h"

// at start-up, once the clock is set. After a crash restart it notes when and on which version the crash
// happened (the dump itself has no time); with log_summary it also writes the summary to the serial log
// (USB / the install page's Logs) while a dump is kept
void crash_report_boot(bool log_summary);

// watch://crash: {"crash": false} or the summary
cJSON *crash_report_json(void);
