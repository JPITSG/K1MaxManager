"""Execute the production C logic on the host, with optional ASan/UBSan."""
import os
from pathlib import Path
import subprocess
import tempfile
import shutil
import json
import unittest

ROOT = Path(__file__).resolve().parents[1]
APP = ROOT / "firmware/k1max_ansi_rgb/app"


class FirmwareTests(unittest.TestCase):
    def compile_run(self, sources, includes, extra=(), scenarios=((),)):
        with tempfile.TemporaryDirectory(prefix="k1max-test-") as folder:
            binary = Path(folder) / "test"
            flags = ["-std=gnu11", "-Wall", "-Wextra", "-Werror", "-O1", "-g"]
            if os.environ.get("SANITIZE") == "1":
                flags += ["-fsanitize=address,undefined", "-fno-omit-frame-pointer"]
            command = [os.environ.get("CC", "cc"), *flags, *extra]
            command += ["-I" + str(path) for path in includes]
            command += [str(path) for path in sources] + ["-o", str(binary)]
            subprocess.run(command, check=True)
            for arguments in scenarios:
                subprocess.run([str(binary), *arguments], check=True)

    def test_core_regressions(self):
        self.compile_run([ROOT / "tests/core.c", APP / "log_store.c", APP / "packet.c"], [APP])

    def test_application_regressions(self):
        modules = ["lighting", "hints", "power", "pairing", "battery_animation", "diagnostics", "log_store"]
        self.compile_run([ROOT / "tests/application.c", *[APP / (name + ".c") for name in modules]],
                         [ROOT / "tests/support", APP],
                         scenarios=((), ("boot",), ("boot-usb",), ("boot-p24",), ("boundary",), ("late",)))

    def test_indicator_regressions(self):
        runtime = APP.parent / "runtime"
        quantum = ROOT / ".deps/qmk/quantum"
        if not (quantum / "keycodes.h").exists():
            self.skipTest("Run setup for the pinned QMK keycode definitions")
        self.compile_run([ROOT / "tests/indicators.c", runtime / "indicator.c", runtime / "keychron_task.c",
                          APP / "lighting.c", APP / "hints.c", APP / "battery_animation.c"],
                         [ROOT / "tests/indicator_support", runtime, APP, APP.parent, quantum],
                         ["-DRGB_MATRIX_ENABLE", "-DLK_WIRELESS_ENABLE", "-DFACTORY_TEST_ENABLE",
                          "-Wno-unused-parameter", "-Wno-missing-field-initializers", "-Wno-comment"])

    def test_led_driver_regressions(self):
        drivers = ROOT / ".deps/qmk/drivers/led"
        if not (drivers / "snled27351-spi.c").exists():
            self.skipTest("Run setup and build to test the patched pinned LED driver")
        self.compile_run([ROOT / "tests/driver.c", drivers / "snled27351-spi.c"],
                         [ROOT / "tests/support", drivers], ["-include", str(ROOT / "tests/driver_config.h")])

    def vendor_test(self, test, modules, extra=(), scenarios=((),)):
        qmk = ROOT / ".deps/qmk"
        if not (qmk / "quantum/keycodes.h").exists():
            self.skipTest("Run setup for the pinned QMK protocol definitions")
        runtime = APP.parent / "runtime"
        stage = [APP / "solar.c", APP / "stage.c", APP / "ota.c", APP / "radio_install.c", ROOT / "tests/indicator_support/stage_boundary.c"] if "lkbt51" in modules else []
        self.compile_run([ROOT / "tests" / test, *stage, *[runtime / (name + ".c") for name in modules]],
                         [ROOT / "tests/indicator_support", runtime, APP, APP.parent, qmk / "quantum",
                          qmk / "tmk_core/protocol", qmk / "tmk_core/common"],
                         ["-DK1_VENDOR_TEST", "-DMCU_STM32", "-DLK_WIRELESS_ENABLE", "-DRGB_MATRIX_ENABLE",
                          "-DNKRO_ENABLE", "-DWIRELESS_NKRO_ENABLE", "-DRAW_ENABLE",
                          "-ffunction-sections", "-fdata-sections", "-Wl,--gc-sections",
                          "-Wno-unused-parameter", "-Wno-missing-field-initializers", "-Wno-comment", *extra], scenarios)

    def test_solar_storage(self):
        qmk = ROOT / ".deps/qmk"
        if not (qmk / "quantum/eeconfig.h").exists():
            self.skipTest("Run setup for the pinned QMK wear-leveling code")
        wl = qmk / "quantum/wear_leveling"
        core = ROOT / "updater/core"
        fnv = qmk / "lib/fnv"
        with tempfile.TemporaryDirectory() as tmp:
            # Compile the actual EEPROM layout without pulling in the
            # keyboard matrix/RTOS headers needed only by the other APIs.
            header = (qmk / "quantum/eeconfig.h").read_text()
            header = header.replace('#include "action_layer.h"', 'typedef uint32_t layer_state_t;')
            header = header.replace('#include "util.h"', '#define PACKED __attribute__((packed))')
            (Path(tmp)/"eeconfig.h").write_text(header)
            self.compile_run([ROOT/"tests/solar.c", APP/"solar.c", APP.parent/"runtime/solar_store.c",
                              core/"k1_solar.c", core/"k1_timeouts.c", wl/"wear_leveling.c", fnv/"hash_64a.c"],
                             [Path(tmp), core, APP, wl, fnv, qmk/"platforms"],
                             ["-DEEPROM_WEAR_LEVELING","-DBACKING_STORE_WRITE_SIZE=4", "-DWEAR_LEVELING_BACKING_SIZE=4096",
                              "-DWEAR_LEVELING_LOGICAL_SIZE=2048"], scenarios=((), ("failure",)))

    def test_staging(self):
        import sys
        sys.path.insert(0, str(ROOT / "scripts"))
        import patch_radio
        image = ROOT / "dist" / patch_radio.OUTPUT_NAME
        if not image.exists():
            self.skipTest("Build the radio to exercise the signed staging transfer")
        core = ROOT / "updater/core"
        self.compile_run([ROOT / "tests/stage.c", APP / "stage.c", core / "k1_stage.c", core / "k1_image.c"],
                         [core, APP], scenarios=((str(image),),))

    def test_wireless_regressions(self):
        self.vendor_test("wireless.c", ["wireless", "report_buffer"])

    def test_report_queue_capacity(self):
        for capacity in (256, 128, 64):
            flags = [] if capacity == 256 else [f"-DREPORT_BUFFER_QUEUE_SIZE={capacity}"]
            self.vendor_test("wireless.c", ["wireless", "report_buffer"], flags,
                             scenarios=((str(capacity),),))

    def test_radio_regressions(self):
        for endpoint_flags in ([], ["-DMOUSE_SHARED_EP", "-DKEYBOARD_SHARED_EP"]):
            self.vendor_test("radio.c", ["lkbt51", "factory_test", "../app/packet", "../app/power", "../app/remote_rgb"],
                             ["-DDEVICE_VER=0x1234", *endpoint_flags])

    def test_radio_report_delivery(self):
        for endpoint_flags in ([], ["-DMOUSE_SHARED_EP", "-DKEYBOARD_SHARED_EP"]):
            self.vendor_test("radio_reports.c", ["wireless", "report_buffer", "lkbt51", "factory_test", "../app/packet"],
                             endpoint_flags)

    def test_radio_reconnect_recovery(self):
        self.vendor_test("radio_reconnect.c",
                         ["wireless", "report_buffer", "lkbt51", "factory_test", "rtc_timer", "../app/packet", "../app/pairing"],
                         ["-DHAL_USE_RTC=1", '-DPRODUCT="Keychron K1 Max"', "-DPRODUCT_ID=0x0A10"],
                         scenarios=tuple((case,) for case in
                                         ("normal", "silent", "sleep", "boot", "day", "slow", "duplicate", "fast-clock", "startup", "calendar")))

    def test_radio_boot_sequence(self):
        self.vendor_test("radio_boot.c",
                         ["wireless", "report_buffer", "lkbt51", "factory_test", "rtc_timer", "transport",
                          "../app/packet", "../app/pairing"],
                         ["-DHAL_USE_RTC=1", "-DPROTOCOL_CHIBIOS", '-DPRODUCT="Keychron K1 Max"', "-DPRODUCT_ID=0x0A10"],
                         scenarios=(("bt",), ("p24",), ("usb",)))

    def test_transport_regressions(self):
        self.vendor_test("transport.c", ["transport"], ["-DPROTOCOL_CHIBIOS", "-DMOUSE_SHARED_EP", "-DKEYBOARD_SHARED_EP"],
                         scenarios=(("0",), ("1",), ("2",)))

    def test_battery_regressions(self):
        self.vendor_test("battery.c", ["battery"],
                         ["-DHAL_USE_RTC=1"],
                         scenarios=(("empty",), ("fresh",), ("critical",), ("trim",), ("missing",), ("startup",), ("pacing",), ("resume",)))

    def test_rgb_renderer_regressions(self):
        rgb = ROOT / ".deps/qmk/quantum/rgb_matrix"
        if not (rgb / "rgb_matrix.c").exists():
            self.skipTest("Run setup/build for the patched renderer")
        with tempfile.TemporaryDirectory(prefix="k1max-renderer-") as folder:
            copied = Path(folder)
            # Compile the complete, unchanged patched renderer and public types.
            # A temporary copy lets quoted includes resolve to host boundary doubles.
            for name in ("rgb_matrix.c", "rgb_matrix.h", "rgb_matrix_types.h", "rgb_matrix_drivers.h"):
                shutil.copy2(rgb / name, copied / name)
            for name in ("transport.h", "indicator.h", "lpm.h", "bat_level_animation.h", "factory_test.h",
                         "report_buffer.h", "battery.h", "progmem.h", "keychron_common.h"):
                shutil.copy2(ROOT / "tests/support" / name, copied / name)
            shutil.copy2(rgb / "animations/solid_color_anim.h", copied / "solid_color_anim.h")
            self.compile_run([ROOT / "tests/renderer.c", copied / "rgb_matrix.c", APP / "power.c", APP / "lighting.c", APP / "remote_rgb.c"],
                             [copied, ROOT / "tests/renderer_support", APP, rgb.parent],
                             ["-DK1MAX_RGB_RUNTIME", "-DRGB_MATRIX_SLEEP", "-DRGB_MATRIX_TIMEOUT=60000",
                              "-DRGB_MATRIX_DRIVER_SHUTDOWN_ENABLE", "-DMATRIX_ROWS=1", "-DMATRIX_COLS=6",
                              "-DRGB_MATRIX_LED_COUNT=6", "-DRGB_MATRIX_LED_PROCESS_LIMIT=2",
                              "-DRGB_MATRIX_BRIGHTNESS_TURN_OFF_VAL=48",
                              "-DRGB_MATRIX_DEFAULT_MODE=RGB_MATRIX_TEST_A", "-Wno-unused-parameter",
                              "-Wno-unused-variable", "-Wno-type-limits"])

    def test_stop_regressions(self):
        self.vendor_test("stop.c", ["lpm", "lpm_stm32f401"],
                         ["-DHAL_USE_SPI=0", "-DHAL_USE_USB=0", "-DSTM32_HSE_ENABLED=0", "-DPROTOCOL_CHIBIOS"])

    def test_background_wake(self):
        self.vendor_test("background_wake.c", ["lpm", "lpm_stm32f401"],
                         ["-DHAL_USE_SPI=0", "-DHAL_USE_USB=0", "-DSTM32_HSE_ENABLED=0", "-DPROTOCOL_CHIBIOS",
                          "-DDIP_SWITCH_PINS={B14}"],
                         scenarios=tuple((case,) for case in ("radio", "radio-mac", "early-radio", "key", "pulse", "early-pulse",
                                                              "usb", "mode", "dip", "early-switch", "unknown", "p24", "disconnected")))

    def write_board_header(self, copied):
        board = json.loads((APP.parent / "keyboard.json").read_text())
        defs = [f"#define {port}{pad} {n*16+pad}" for n, port in enumerate("ABCD") for pad in range(16)]
        for axis in ("rows", "cols"):
            pins = board["matrix_pins"][axis]
            defs += [f"#define MATRIX_{axis.upper()} {len(pins)}",
                     f"#define MATRIX_{axis[:-1].upper()}_PINS {{ {', '.join(pins)} }}"]
        defs += ["#define DIP_SWITCH_PINS { " + ", ".join(board["dip_switch"]["pins"]) + " }"]
        (copied / "idle_board.h").write_text("\n".join(defs) + "\n")

    def test_cpu_idle_regressions(self):
        qmk = ROOT / ".deps/qmk"
        if not (qmk / "platforms/chibios/timer.c").exists():
            self.skipTest("Run setup/build for the patched QMK timer/debounce")
        with tempfile.TemporaryDirectory(prefix="k1max-idle-") as folder:
            copied = Path(folder)
            # Relocate unchanged production sources so only the OS boundary
            # and headers resolve to host doubles. Board pins come from JSON.
            sources = [qmk / "platforms/chibios/timer.c", qmk / "quantum/debounce/sym_defer_g.c"]
            for source in sources:
                shutil.copy2(source, copied / source.name)
            self.write_board_header(copied)
            self.compile_run([ROOT / "tests/idle.c", APP / "idle.c", *[copied / p.name for p in sources]],
                             [copied, ROOT / "tests/idle_support", APP, APP.parent],
                             ["-DK1MAX_CPU_IDLE", "-Wno-unused-parameter"])
    def test_matrix_scanner_regressions(self):
        reference = ROOT / ".deps/qmk/quantum/matrix.c"
        if not reference.exists():
            self.skipTest("Run setup/build for the pinned QMK scanner")
        with tempfile.TemporaryDirectory(prefix="k1max-scanner-") as folder:
            copied = Path(folder)
            self.write_board_header(copied)
            shutil.copy2(reference, copied / "qmk_reference_matrix.c")
            self.compile_run([ROOT / "tests/scanner.c", ROOT / "tests/scanner_reference.c",
                              APP / "scan_wait.c", APP.parent / "runtime/matrix.c"],
                             [copied, ROOT / "tests/scanner_support", ROOT / "tests/idle_support", APP, APP.parent],
                             ["-Wno-unused-parameter"])


if __name__ == "__main__":
    unittest.main()
