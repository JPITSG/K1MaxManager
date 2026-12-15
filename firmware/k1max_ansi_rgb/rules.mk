# Only STM32F401 / K1 Max ANSI RGB is supported by this application.
VIA_ENABLE = yes
# Reproduce the 0.0.5 setup release alongside the first 0.0.6 update.
ifeq ($(K1_BUILD_SETUP),yes)
    OPT_DEFS += -DDEVICE_VER=0x0005 -DK1_BUILD_SETUP
endif
LTO_ENABLE = yes
USE_PROCESS_STACKSIZE = 0x1800
OPT = s
EXTRALDFLAGS += -Wl,-Map=.build/$(TARGET).map,--cref
OPT_DEFS += -DLK_WIRELESS_ENABLE -DNO_USB_STARTUP_CHECK
OPT_DEFS += -DCORTEX_ENABLE_WFI_IDLE=TRUE -DWIRELESS_NKRO_ENABLE
OPT_DEFS += -DFACTORY_TEST_ENABLE -DAPDAPTIVE_NKRO_ENABLE
OPT_DEFS += -DK1MAX_CPU_IDLE
# The idle guard reads this backend's in-flight debounce state.
DEBOUNCE_TYPE = sym_defer_g
CUSTOM_MATRIX = lite
SRC += led_map.c app/stage.c app/ota.c app/radio_install.c runtime/stage_flash.c
SRC += app/solar.c runtime/solar_store.c
SRC += app/lighting.c app/remote_rgb.c app/hints.c app/power.c app/pairing.c app/packet.c
SRC += app/battery_animation.c app/diagnostics.c app/log_store.c
SRC += app/idle.c
SRC += app/scan_wait.c runtime/matrix.c
SRC += runtime/keychron_common.c runtime/keychron_task.c runtime/factory_test.c
SRC += runtime/wireless.c runtime/report_buffer.c runtime/lkbt51.c
SRC += runtime/indicator.c runtime/wireless_main.c runtime/transport.c
SRC += runtime/lpm.c runtime/lpm_stm32f401.c runtime/battery.c runtime/rtc_timer.c
VPATH += $(KEYBOARD_PATH_1)/app $(KEYBOARD_PATH_1)/runtime
