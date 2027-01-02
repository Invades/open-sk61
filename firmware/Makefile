CROSS_COMPILE ?= nds32le-elf-
ifdef TOOLCHAIN_BIN
  PREFIX := $(TOOLCHAIN_BIN)/$(CROSS_COMPILE)
else
  PREFIX := $(CROSS_COMPILE)
endif

CC      := $(PREFIX)gcc
OBJCOPY := $(PREFIX)objcopy
SIZE    := $(PREFIX)size

BUILD   := build
TARGET  := $(BUILD)/sk61_via

CFLAGS  := -march=v2 -mreduced-regs -mno-ext-perf -mno-ext-perf2 -mno-ext-string \
           -mlittle-endian -O2 -g \
           -ffreestanding -fno-builtin -fno-exceptions \
           -ffunction-sections -fdata-sections -Wall -Wextra -Werror
ASFLAGS := -march=v2 -mreduced-regs -mlittle-endian -g
LDFLAGS := -T wt59f164.ld -nostdlib -nostartfiles -Wl,--gc-sections

ASM_SRCS := src/start.S
C_SRCS   := src/main.c src/board.c src/clock_timer.c src/matrix.c src/usb_desc.c src/usb.c \
            src/keymap.c src/macro.c src/via.c src/spi_flash.c src/storage.c src/rgb.c

OBJS := $(patsubst src/%.S,$(BUILD)/%.o,$(ASM_SRCS)) \
        $(patsubst src/%.c,$(BUILD)/%.o,$(C_SRCS))

.PHONY: all clean

all: $(TARGET).bin
	@$(SIZE) $(TARGET).elf

$(BUILD):
	@mkdir -p $(BUILD)

$(BUILD)/%.o: src/%.S | $(BUILD)
	$(CC) $(ASFLAGS) -c $< -o $@

$(BUILD)/%.o: src/%.c src/wt59f164.h | $(BUILD)
	$(CC) $(CFLAGS) -c $< -o $@

$(TARGET).elf: $(OBJS) wt59f164.ld
	$(CC) $(CFLAGS) $(OBJS) $(LDFLAGS) -Wl,-Map=$(TARGET).map -o $@

%.bin: %.elf
	$(OBJCOPY) -O binary $< $@

clean:
	rm -rf $(BUILD)
