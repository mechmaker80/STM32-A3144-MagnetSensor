PROJECT := hall_sensor
BUILD_DIR := build

CUBE_DIR := deps/STM32CubeF1
CMSIS_DEVICE_DIR := $(CUBE_DIR)/Drivers/CMSIS/Device/ST/STM32F1xx
CMSIS_CORE_DIR := $(CUBE_DIR)/Drivers/CMSIS/Core/Include
HAL_DIR := $(CUBE_DIR)/Drivers/STM32F1xx_HAL_Driver
USB_DEVICE_DIR := $(CUBE_DIR)/Middlewares/ST/STM32_USB_Device_Library

CC := arm-none-eabi-gcc
AS := arm-none-eabi-gcc
OBJCOPY := arm-none-eabi-objcopy
SIZE := arm-none-eabi-size

CPUFLAGS := -mcpu=cortex-m3 -mthumb
DEFS := -DUSE_HAL_DRIVER -DSTM32F103xB
OPT := -Og

CFLAGS := $(CPUFLAGS) $(DEFS) $(OPT) -g3 -Wall -Wextra -Wshadow -ffunction-sections -fdata-sections
ASFLAGS := $(CPUFLAGS) $(DEFS) -x assembler-with-cpp -g3
LDFLAGS := $(CPUFLAGS) -TSTM32F103C8TX_FLASH.ld --specs=nano.specs --specs=nosys.specs -Wl,-Map=$(BUILD_DIR)/$(PROJECT).map,--gc-sections

INCLUDES := \
	-I. \
	-I$(CMSIS_CORE_DIR) \
	-I$(CMSIS_DEVICE_DIR)/Include \
	-I$(HAL_DIR)/Inc \
	-I$(HAL_DIR)/Inc/Legacy \
	-I$(USB_DEVICE_DIR)/Core/Inc \
	-I$(USB_DEVICE_DIR)/Class/CDC/Inc

APP_SRCS := \
	main.c \
	stm32f1xx_it.c \
	usbd_conf.c \
	usbd_desc.c \
	usbd_cdc_interface.c \
	$(CMSIS_DEVICE_DIR)/Source/Templates/system_stm32f1xx.c

HAL_SRCS := \
	$(HAL_DIR)/Src/stm32f1xx_hal.c \
	$(HAL_DIR)/Src/stm32f1xx_hal_cortex.c \
	$(HAL_DIR)/Src/stm32f1xx_hal_dma.c \
	$(HAL_DIR)/Src/stm32f1xx_hal_flash.c \
	$(HAL_DIR)/Src/stm32f1xx_hal_flash_ex.c \
	$(HAL_DIR)/Src/stm32f1xx_hal_gpio.c \
	$(HAL_DIR)/Src/stm32f1xx_hal_pcd.c \
	$(HAL_DIR)/Src/stm32f1xx_hal_pcd_ex.c \
	$(HAL_DIR)/Src/stm32f1xx_hal_rcc.c \
	$(HAL_DIR)/Src/stm32f1xx_hal_rcc_ex.c \
	$(HAL_DIR)/Src/stm32f1xx_ll_usb.c \
	$(HAL_DIR)/Src/stm32f1xx_hal_uart.c

USB_SRCS := \
	$(USB_DEVICE_DIR)/Core/Src/usbd_core.c \
	$(USB_DEVICE_DIR)/Core/Src/usbd_ctlreq.c \
	$(USB_DEVICE_DIR)/Core/Src/usbd_ioreq.c \
	$(USB_DEVICE_DIR)/Class/CDC/Src/usbd_cdc.c

ASM_SRCS := \
	$(CMSIS_DEVICE_DIR)/Source/Templates/gcc/startup_stm32f103xb.s

SRCS := $(APP_SRCS) $(HAL_SRCS) $(USB_SRCS)
OBJS := $(patsubst %.c,$(BUILD_DIR)/%.o,$(SRCS)) \
        $(patsubst %.s,$(BUILD_DIR)/%.o,$(ASM_SRCS))

.PHONY: all clean flash probe
.PHONY: deps

all: deps $(BUILD_DIR)/$(PROJECT).elf $(BUILD_DIR)/$(PROJECT).bin

deps:
	@if [ ! -d "$(CUBE_DIR)" ]; then \
		mkdir -p deps; \
		git clone --depth 1 https://github.com/STMicroelectronics/STM32CubeF1.git $(CUBE_DIR); \
	fi
	@if [ ! -f "$(CMSIS_DEVICE_DIR)/Include/stm32f1xx.h" ] || \
	    [ ! -f "$(HAL_DIR)/Src/stm32f1xx_hal.c" ] || \
	    [ ! -f "$(USB_DEVICE_DIR)/Core/Src/usbd_core.c" ]; then \
		git -C $(CUBE_DIR) submodule update --init --depth 1 \
			Drivers/CMSIS/Device/ST/STM32F1xx \
			Drivers/STM32F1xx_HAL_Driver \
			Middlewares/ST/STM32_USB_Device_Library; \
	fi

$(BUILD_DIR)/$(PROJECT).elf: $(OBJS) STM32F103C8TX_FLASH.ld
	@mkdir -p $(dir $@)
	$(CC) $(OBJS) $(LDFLAGS) -o $@
	$(SIZE) $@

$(BUILD_DIR)/$(PROJECT).bin: $(BUILD_DIR)/$(PROJECT).elf
	$(OBJCOPY) -O binary $< $@

$(BUILD_DIR)/%.o: %.c
	@mkdir -p $(dir $@)
	$(CC) $(CFLAGS) $(INCLUDES) -c $< -o $@

$(BUILD_DIR)/%.o: %.s
	@mkdir -p $(dir $@)
	$(AS) $(ASFLAGS) $(INCLUDES) -c $< -o $@

flash: $(BUILD_DIR)/$(PROJECT).bin
	st-flash --connect-under-reset --reset --flash=64k write $(BUILD_DIR)/$(PROJECT).bin 0x08000000

probe:
	st-info --probe

clean:
	rm -rf $(BUILD_DIR)
