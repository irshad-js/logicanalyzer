#ifndef __LOGICANALYZER_BOARD_SETTINGS__
#define __LOGICANALYZER_BOARD_SETTINGS__

#include "pico/stdlib.h"

// Hardware profile: Raspberry Pi Pico 2 (RP2350), non-turbo.

#if !defined(BUILD_PICO_2)
#error "This firmware only builds with BUILD_PICO_2 defined (see CMakeLists.txt)."
#endif

#define BOARD_NAME "PICO_2"
#define SUPPORTS_COMPLEX_TRIGGER
#define INPUT_PIN_BASE 2
#define COMPLEX_TRIGGER_OUT_PIN 0
#define COMPLEX_TRIGGER_IN_PIN 1
#define GPIO_LED
#define LED_IO 25

#define MAX_FREQ 100000000
#define MAX_BLAST_FREQ 200000000
#define CAPTURE_BUFFER_SIZE (128 * 3 * 1024)
#define MAX_CHANNELS 24

#endif
