# Kestrel RTOS build
#
#   make test-host     unit + scenario tests on the POSIX simulator
#   make test-qemu     the same scenarios (and target-only ones) under QEMU
#   make demo          build the priority-inversion demo for QEMU
#   make run-demo      build and run it
#   make size          code size of the kernel on Cortex-M3
#   make clean

BUILD   ?= build
HOSTCC  ?= gcc
CROSS   ?= arm-none-eabi-
CC_ARM  := $(CROSS)gcc
SIZE    := $(CROSS)size
QEMU    ?= qemu-system-arm

KERNEL_SRC := kernel/sched.c kernel/sem.c kernel/mutex.c kernel/queue.c
WARN       := -Wall -Wextra -Werror -Wshadow -Wstrict-prototypes
INC        := -Iinclude -Ilib -Itests

# ---------------------------------------------------------------- host
SANITIZE    ?= -fsanitize=undefined -fno-sanitize-recover=undefined
HOST_CFLAGS := -std=c11 -O1 -g $(WARN) $(INC) -Iports/posix -DKTEST_HOST $(SANITIZE)
HOST_SRC := $(KERNEL_SRC) ports/posix/port.c lib/kprintf.c tests/ktest.c \
            tests/scenarios/core.c tests/host/host_scenarios.c tests/host/test_list.c \
            tests/host/main.c
HOST_HDRS := $(wildcard include/kestrel/*.h kernel/*.h ports/posix/*.h tests/*.h tests/scenarios/*.h)

$(BUILD)/host/kestrel_tests: $(HOST_SRC) $(HOST_HDRS)
	@mkdir -p $(dir $@)
	$(HOSTCC) $(HOST_CFLAGS) $(HOST_SRC) -o $@

.PHONY: test-host
test-host: $(BUILD)/host/kestrel_tests
	$<

# ---------------------------------------------------------------- target
ARM_CFLAGS := -mcpu=cortex-m3 -mthumb -std=c11 -Os -g $(WARN) $(INC) \
              -Iports/cortex-m3 -Ibsp/lm3s6965 -ffreestanding -ffunction-sections \
              -fdata-sections -fno-builtin
ARM_LDFLAGS := -nostdlib -Tbsp/lm3s6965/link.ld -Wl,--gc-sections -lgcc
ARM_COMMON := $(KERNEL_SRC) ports/cortex-m3/port.c ports/cortex-m3/port_asm.S \
              bsp/lm3s6965/startup.c bsp/lm3s6965/bsp.c lib/kprintf.c
ARM_DEPS := $(ARM_COMMON) $(wildcard include/kestrel/*.h kernel/*.h ports/cortex-m3/*.h bsp/lm3s6965/*)

PORTABLE_TESTS := $(shell sed -n 's/^ *X(\([a-z_]*\)).*/\1/p' tests/scenarios/list.h)
TARGET_TESTS   := timeslice_preemption tick_preempts_spinner isr_gives_semaphore stack_watermark
ALL_TARGET     := $(PORTABLE_TESTS) $(TARGET_TESTS)
TARGET_ELFS    := $(ALL_TARGET:%=$(BUILD)/qemu/%.elf)

TEST_ARM_SRC := tests/ktest.c tests/scenarios/core.c tests/target/target_scenarios.c \
                tests/target/main.c

$(BUILD)/qemu/%.elf: $(ARM_DEPS) $(TEST_ARM_SRC) tests/ktest.h
	@mkdir -p $(dir $@)
	$(CC_ARM) $(ARM_CFLAGS) -DKTEST_ONLY=ktest_$* $(ARM_COMMON) $(TEST_ARM_SRC) $(ARM_LDFLAGS) -o $@

.PHONY: test-qemu
test-qemu: $(TARGET_ELFS)
	@scripts/run_qemu_tests.sh $(TARGET_ELFS)

$(BUILD)/qemu/pathfinder.elf: $(ARM_DEPS) examples/pathfinder/main.c
	@mkdir -p $(dir $@)
	$(CC_ARM) $(ARM_CFLAGS) $(ARM_COMMON) examples/pathfinder/main.c $(ARM_LDFLAGS) -o $@

.PHONY: demo run-demo
demo: $(BUILD)/qemu/pathfinder.elf
run-demo: demo
	scripts/qemu.sh $(BUILD)/qemu/pathfinder.elf

# Kernel footprint: the portable kernel plus the Cortex-M3 port only.
.PHONY: size
size:
	@mkdir -p $(BUILD)/size
	@for f in $(KERNEL_SRC) ports/cortex-m3/port.c; do \
	  $(CC_ARM) $(ARM_CFLAGS) -c $$f -o $(BUILD)/size/$$(basename $$f .c).o || exit 1; done
	@$(CC_ARM) -mcpu=cortex-m3 -mthumb -c ports/cortex-m3/port_asm.S -o $(BUILD)/size/port_asm.o
	@$(SIZE) -t $(BUILD)/size/*.o

.PHONY: all clean
all: test-host test-qemu demo
clean:
	rm -rf ./build
