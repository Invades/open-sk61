#include "board.h"

/* Model IDs 656801884 and 656801878 (tables at 0xEE1C, 0xEECC and 0xE674 in stock 1.15) */
static const board_t g_board_sk61 = {
    .cols = {
        { GPIOB, 1UL << 7  }, { GPIOB, 1UL << 5  }, { GPIOC, 1UL << 6  }, { GPIOC, 1UL << 7  },
        { GPIOC, 1UL << 8  }, { GPIOC, 1UL << 9  }, { GPIOA, 1UL << 8  }, { GPIOC, 1UL << 12 },
        { GPIOC, 1UL << 11 }, { GPIOA, 1UL << 13 }, { GPIOB, 1UL << 9  }, { GPIOC, 1UL << 0  },
        { GPIOC, 1UL << 1  }, { GPIOC, 1UL << 2  },
    },
    .row_bit = { 7, 6, 5, 4, 3 },
    .led_rows = {
        { GPIOC, 1UL << 3 }, { GPIOA, 1UL << 1 }, { GPIOA, 1UL << 2 }, { GPIOB, 1UL << 2 }, { GPIOB, 1UL << 10 },
    },
    .keys = {
        { 0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13 },
        { 0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13 },
        { 0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, NO_KEY },
        { 0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, NO_KEY, 12, NO_KEY },
        { 0, 1, 2, NO_KEY, NO_KEY, 5, NO_KEY, NO_KEY, NO_KEY, 9, 10, 11, 12, NO_KEY },
    },
    .led_chip_per_color = false,
};

/* Model ID 655491117 (tables at 0xDF40, 0xDFF0, 0xD698 and 0xD7D4 in stock firmware 0x02104601) */
#define MODEL_ID_K61B 655491117UL
static const board_t g_board_k61b = {
    .cols = {
        { GPIOC, 1UL << 0  }, { GPIOC, 1UL << 1  }, { GPIOC, 1UL << 2  }, { GPIOC, 1UL << 3  },
        { GPIOC, 1UL << 4  }, { GPIOC, 1UL << 5  }, { GPIOC, 1UL << 6  }, { GPIOC, 1UL << 7  },
        { GPIOC, 1UL << 8  }, { GPIOC, 1UL << 9  }, { GPIOA, 1UL << 8  }, { GPIOC, 1UL << 11 },
        { GPIOC, 1UL << 12 }, { GPIOA, 1UL << 9  },
    },
    .row_bit = { 6, 5, 4, 3, 2 },
    .led_rows = {
        { GPIOB, 1UL << 5 }, { GPIOB, 1UL << 7 }, { GPIOB, 1UL << 2 }, { GPIOB, 1UL << 10 }, { GPIOB, 1UL << 11 },
    },
    .keys = {
        { 0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13 },
        { 0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13 },
        { 0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, NO_KEY },
        { 0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 12, NO_KEY, NO_KEY },
        { 0, 1, 2, 5, NO_KEY, NO_KEY, NO_KEY, NO_KEY, 9, 12, 10, 11, NO_KEY, NO_KEY },
    },
    .led_chip_per_color = true,
};

const board_t *g_board = &g_board_sk61;

void board_init(void) {
    if (REG32(MODEL_RECORD_ADDR) == MODEL_ID_K61B) {
        g_board = &g_board_k61b;
    }
}
