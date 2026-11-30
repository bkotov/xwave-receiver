SDCC ?= sdcc
CHANNEL_MHZ ?= 2449
TX_POWER_DBM ?= 0

# Validate both values before using them in a file name or compiler command.
valid_choice = $(and $(filter 1,$(words $(1))),$(filter $(2),$(1)))
ifeq ($(call valid_choice,$(CHANNEL_MHZ),$(shell seq 2400 2525)),)
$(error CHANNEL_MHZ must be an integer from 2400 through 2525)
endif
ifeq ($(call valid_choice,$(TX_POWER_DBM),-18 -12 -6 0),)
$(error TX_POWER_DBM must be -18, -12, -6 or 0)
endif

OUT := build/$(CHANNEL_MHZ)
ifneq ($(TX_POWER_DBM),0)
OUT := $(OUT)/$(TX_POWER_DBM)dBm
endif
PYTHON ?= python3
SDCCFLAGS := -mmcs51 --model-small --std-sdcc11 --xram-loc 0x8000 --xram-size 2048 --code-size 26620

.PHONY: all check check-8051 check-radio
all: $(OUT)/receiver.bin

OBJECTS := $(addprefix build/,main.rel radio.rel usb.rel standby.rel)

build/receiver.ihx: $(OBJECTS)
	$(SDCC) $(SDCCFLAGS) -o $@ $^

build/%.rel: firmware/%.c $(wildcard firmware/*.h) Makefile
	mkdir -p build
	$(SDCC) $(SDCCFLAGS) -Ifirmware -c -o $@ $<

$(OUT)/receiver.bin: build/receiver.ihx tools/package_image.py tools/application.py
	mkdir -p $(OUT)
	$(PYTHON) tools/package_image.py $< $@ --channel-mhz $(CHANNEL_MHZ) --tx-power-dbm $(TX_POWER_DBM)

check: all
	$(CC) -std=c99 -Wall -Werror -Ifirmware -D__xdata= test/test_queues.c firmware/standby.c -o $(OUT)/test-queues
	$(OUT)/test-queues
	$(PYTHON) test/test_protocol.py
	$(PYTHON) test/check_irq_vector.py $(OUT)/receiver.bin build/receiver.map
	$(PYTHON) test/test_profiles.py
	$(PYTHON) test/test_deployment.py
	$(PYTHON) tools/flash.py --image $(OUT)/receiver.bin
	$(PYTHON) tools/recover.py

check-8051:
	$(PYTHON) test/test_retry_8051.py $(SDCC)

RADIO_PYTHON ?= python3
check-radio:
	gnu_radio_bench/run.command --compile
	PYTHONPATH="gnu_radio_bench:build/gnu_radio" QT_QPA_PLATFORM=offscreen $(RADIO_PYTHON) -m unittest discover -s test -p test_xwave_receiver.py
