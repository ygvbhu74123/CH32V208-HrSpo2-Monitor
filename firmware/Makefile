# CH32V208 心率血氧终端固件 Makefile（命令行编译，等价于 MounRiver IDE 的 Build）
# 编译前把工具链加入 PATH：
#   export PATH="/d/M/MounRiver_Studio/toolchain/RISC-V Embedded GCC/bin:$PATH"
PREFIX    = riscv-none-embed-
CC        = $(PREFIX)gcc
OBJCOPY   = $(PREFIX)objcopy
OBJDUMP   = $(PREFIX)objdump

TARGET    = ch32v208_hrspo2
BUILD     = obj

# 设备宏：CH32V208 = CH32V20x_D8W
DEFS      = -DCH32V20x_D8W
INCLUDES  = -IUser -ICore -IDebug -IApp/inc -IPeripheral/inc
CFLAGS    = -march=rv32imac -mabi=ilp32 -mcmodel=medlow -Os -ffunction-sections -fdata-sections \
            -fno-exceptions -fno-unwind-tables $(DEFS) $(INCLUDES)
AFLAGS    = -march=rv32imac -mabi=ilp32 -mcmodel=medlow $(DEFS)
LDFLAGS   = -march=rv32imac -mabi=ilp32 -mcmodel=medlow -T Ld/Link.ld \
            --specs=nano.specs -nostartfiles -Wl,--gc-sections -Wl,-Map=$(BUILD)/$(TARGET).map

SRCS_C = User/main.c User/system_ch32v20x.c User/ch32v20x_it.c \
         Core/core_riscv.c Debug/debug.c \
         $(wildcard App/src/*.c) \
         $(wildcard Peripheral/src/*.c)
SRCS_S = Startup/startup_ch32v20x_D8W.S

OBJS = $(patsubst %.c,$(BUILD)/%.o,$(SRCS_C)) $(patsubst %.S,$(BUILD)/%.o,$(SRCS_S))

.PHONY: all clean info
all: $(BUILD)/$(TARGET).elf $(BUILD)/$(TARGET).hex $(BUILD)/$(TARGET).bin info

$(BUILD)/%.o: %.c
	@mkdir -p $(dir $@)
	$(CC) $(CFLAGS) -c $< -o $@

$(BUILD)/%.o: %.S
	@mkdir -p $(dir $@)
	$(CC) $(AFLAGS) -c $< -o $@

$(BUILD)/$(TARGET).elf: $(OBJS)
	$(CC) $(LDFLAGS) $(OBJS) -o $@

$(BUILD)/$(TARGET).hex: $(BUILD)/$(TARGET).elf
	$(OBJCOPY) -O ihex $< $@

$(BUILD)/$(TARGET).bin: $(BUILD)/$(TARGET).elf
	$(OBJCOPY) -O binary $< $@

info:
	@echo "--- 固件大小 ---"
	@$(OBJDUMP) -h $(BUILD)/$(TARGET).elf | grep -E "\.text|\.data|\.bss"

clean:
	rm -rf $(BUILD)
