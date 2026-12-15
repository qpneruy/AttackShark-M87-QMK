EEPROM_ENABLE = yes
DEFERRED_EXEC_ENABLE = yes
DEBOUNCE_TYPE = asym_eager_defer_pk
RGB_MATRIX_CUSTOM_KB = yes
SPACE_CADET_ENABLE = no
GRAVE_ESC_ENABLE = no
SRC += hfd2201kba.c
SRC += hfd_anim.c
SRC += ch582f.c
SRC += ch582f_uart.c
SRC += m87_sleep.c
SRC += m87_socd.c

# Guard SN32F248BF wear-leveling EEPROM backing store at 0xF7C0..0xFFBF (63,424 B ceiling)
M87_FLASH_CEILING := 63424
check-size: check-m87-flash
.PHONY: check-m87-flash
check-m87-flash: build
	@BYTES=$$($(SIZE) -A -d $(BUILD_DIR)/$(TARGET).elf | awk '/^\.(vectors|text|rodata|ARM\.exidx|data)[[:space:]]/ {s += $$2} END {print s+0}'); \
	echo "M87 Flash payload: $$BYTES / $(M87_FLASH_CEILING) bytes ($$(( $(M87_FLASH_CEILING) - $$BYTES )) bytes free before EEPROM 0xF7C0)"; \
	if [ "$$BYTES" -gt "$(M87_FLASH_CEILING)" ]; then \
		echo "ERROR: Firmware payload ($$BYTES B) exceeds 0xF7C0 ($(M87_FLASH_CEILING) B) and overlaps wear-leveling EEPROM!" >&2; \
		exit 1; \
	fi
