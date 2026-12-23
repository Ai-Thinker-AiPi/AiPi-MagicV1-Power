<p align="left">
  <a href="README.zh.md"><img src="https://img.shields.io/badge/lang-%E4%B8%AD%E6%96%87-d73a4a?style=flat-square" alt="Chinese"></a>
</p>

<p align="center">
  <img src="https://github.com/Ai-Thinker-AiPi/.github/raw/main/profile/assets/logo-aipi-dark.png" alt="Ai-Thinker AiPi" width="420">
</p>

<h1 align="center">AiPi-MagicV1-Power</h1>

<p align="center"><em>Power board program code for AiPi-MagicV1 (Magic Box Gen 1)</em></p>

---

**Power board, open firmware.** This repository is the MIT-licensed CH32V203G6U6 firmware for the
AiPi-MagicV1 Power board. It switches six 5 V load outputs, measures their current through INA180A3
high-side sense amplifiers, gates an external ADC input, reports load events to the main controller
over DDCP, and provides a host-testable measurement core. Hardware pinout and netlist details live in
[docs/gpio-allocation.md](docs/gpio-allocation.md); the complete tool guide is in
[docs/tools.md](docs/tools.md).

## 1. Overview

- **Six load switches:** U2–U7 SY6280AAC, active-high EN on PB7/PB4/PB3/PA10/PA15/PA12;
  controlled by `axk_power_ch_set/set_mask`.
- **Six current-sense channels:** R22/R26/R28/R30/R32/R34 = **10 mΩ ±1%** (RE1206F1R010),
  U23–U28 = **INA180A3IDBVR** (fixed gain **100 V/V**, V+ tied to +5 V); outputs pass through
  1 kΩ/100 nF to ADC pins PA0/PB1/PA7/PA6/PA5/PA4.
- **External ADC:** PA1 through the 1:1 R40/R41 divider; PB0 active-high gate Q3/Q2. Firmware
  waits at least one RTOS tick (5 ms at 200 Hz, meeting the 2 ms requirement).
- **USB input U13:** PB5 is self-enabled by the VBUS divider; firmware reads PB5 as a high-impedance
  input to report **VBUS presence** and does not drive EN. PB6 reads U13 FLG (active low), which is
  interpreted as a fault only while VBUS is present. **The six SY6280 load switches have no fault
  feedback pins.**
- **Current measurement (`User/axk_power_math.c`):** 12-bit ADC1, nominal VDDA 3300 mV, ADCCLK
  7.5 MHz, sample time **239.5 cycles**. The WCH-recommended sequence is used: internal-buffer
  calibration off, `Get_CalibrationValue` offset compensation, then internal buffer on. The first
  sample after a channel change is discarded. In v0.2.16 a normal read uses the scheme introduced in v0.2.5: **64 rounds × 6 channels
  interleaved, 512 valid samples per channel over about 116 ms** (one discarded sample plus eight
  valid samples per visit), followed by ordinary arithmetic averaging and Q16 conversion. It also
  provides a **12-snapshot / 3 s moving average** (DDCP read indices 12–17) and the **maximum (18–23)
  and minimum (24–29) of the same 3 s window**. Per-board four-point bench calibration coefficients
  (`s_axk_cur_cal[]`) are compiled **only when `AXK_POWER_BENCH_CALIBRATION=ON`**; the default release
  uses the nominal datasheet conversion only. Startup zero calibration and the external ADC still use
  the original 256-sample batch read.
  `Vout = ADC code × VREF / 4096`, `I = (Vout − Vzero) / (Rshunt × Gain)`.
  With nominal 10 mΩ × 100 = 1 V/A, 1 µV at the amplifier output is 1 µA; firmware computes in µA and
  rounds to mA. **An integer mV reading is no longer treated directly as mA.**
- **Over-range:** positive ADC full scale (code 4095, output about ≥3.30 V) is reported separately in
  `overrange_mask` and is not treated as valid current; the host gets `-32005` when reading a
  saturated current channel or external ADC.
- **Debug/communications:** USART1/PA9/115200 transmit-only log. USART2/PA2-PA3/115200 8N1 is the
  DDCP bus: RXNE interrupt receive plus a 768 B TX ring buffer / TXE interrupt transmit. Release
  builds keep the ASCII bench console and trace disabled, so the bus carries JSON only.

## 2. Pinout and power topology

The complete table, checked against the current netlist, is in
**[docs/gpio-allocation.md](docs/gpio-allocation.md)**. Summary:

| Function | Pin |
|---|---|
| CH1–CH6 load enable | PB7, PB4, PB3, PA10, PA15, PA12 |
| CH1–CH6 current sense | PA0, PB1, PA7, PA6, PA5, PA4 (ADC_IN0/9/7/6/5/4) |
| External ADC / enable | PA1 (`EXP_ADC`), PB0 (`EXP_ADC_EN`, active high) |
| DDCP USART2 | PA2 = TX → EXT_TXD, PA3 = RX → EXT_RXD |
| Log USART1 | PA9 = LOG_TXD, transmit-only |
| USB input switch | PB5 = VBUS_EN (self-enabled divider and VBUS-present input), PB6 = U13 FLG |
| Debug / clock | PA13 SWDIO, PA14 SWCLK; PD0/PD1 8 MHz X1 |

+5 V is the merge of USB (U13) and battery (U11 SY8205 → D3 SS56); LDO1 ME6211C33 supplies MCU_3V3
and VDDA. Pin usage is 100%: no free GPIO remains apart from the fixed pull-down BOOT0/PB8.

## 3. Source layout

```
CMakeLists.txt               CMake entry (release defaults; opt-in bench switches)
User/main.c                  tasks, fixed-period scheduling, watchdog, boot-failure handling
User/axk_board.h             board constants (pins, Rshunt/Gain, VREF)
User/axk_clock.c/.h          120 MHz / HSE preferred + HSI fallback + actual clock source
User/axk_power_ch.c/.h       six-channel command state, calibration lock, VBUS/FLG, input pins
User/axk_power_adc.c/.h      highest-accuracy ADC setup / hardware calibration / oversampling / ext gate
User/axk_power_math.c/.h     integer-only Q16 V→I math and tick round-up (host-testable)
User/axk_power_current.c/.h  zero calibration, current conversion, atomic telemetry, health state
User/axk_ddcp_line.c/.h      USART2 line framing, RX double buffer, TX interrupt ring buffer
User/axk_power_ddcp.c/.h     DDCP 8 capabilities, extended read-only state, load-presence events
User/axk_console.c/.h        optional bench ASCII console (disabled by default)
User/FreeRTOSConfig.h        FreeRTOS: 4608 B heap, 200 Hz tick, stack-overflow checks, etc.
docs/                        firmware / build / DDCP / GPIO / tool documentation
tools/host_tests/            host-side math assertions (no board required)
tools/ddcp_selftest/         DDCP v1.6.3+local-fixes metadata/pagination response assertions (host side)
third_party/ddcp/            AiPi-Magic-DDCP submodule v1.6.3+local-fixes
tools/toolchain/             WCH RISC-V GCC toolchain submodule
```

## 4. Build

In WSL2 Ubuntu 20.04 (x86_64):

```bash
git clone --recurse-submodules git@github.com:Ai-Thinker-AiPi/AiPi-MagicV1-Power.git
cd AiPi-MagicV1-Power
git submodule update --init --recursive
cmake -B build -G "Unix Makefiles"
cmake --build build -j
```

The default configuration is used for release/general builds. Bench options may be enabled on
demand, but **do not ship a debug configuration**:

```bash
cmake -B build-bench -G "Unix Makefiles" -DAXK_POWER_BENCH_CONSOLE=ON    # bench only: ASCII on USART2
cmake -B build-trace -G "Unix Makefiles" -DAXK_POWER_DEBUG_TRACE=ON     # extra 32 B bus trace only
cmake -B build-booton -G "Unix Makefiles" -DAXK_POWER_BOOT_ON_MASK=63 -DAXK_POWER_BENCH_CALIBRATION=ON
# ^ calibration bench only: auto-enable all six channels + this-board bench coefficients
```

A release build has `AXK_POWER_BENCH_CALIBRATION=OFF`: the per-board coefficients are **not**
compiled in. Only a build for that specific board should enable them.

Default size (v0.2.16 with LTO, built 2026-12-23): `.bin 30788 B / 32768 B = 94.0%`; RAM
`.data 156 + .bss 9772 (GNU size includes .stack) = 9928 B / 10240 B = 97.0%` (312 B free).
With `readelf`, `.bss` 8236 + `.stack` 1536 + `.data` 156 = 9928 B. Console-only leaves 164 B,
32 B-trace-only leaves 152 B, both together still link with only 4 B free; these debug builds are
for short diagnostic sessions only. In v0.2.16 plug insert/remove edges are inferred from current
delta against a tracked per-channel baseline (>=+3 mA for 2 snapshots, or <=-3 mA plus return to
the <=2 mA idle band), replacing the old 7/5 mA absolute thresholds; see `docs/firmware.md` §1.3. DDCP v1.6.3+local-fixes adds tool metadata, pagination and `working_current` (v1.6.3 manifest/get is compiled out on Power because its code+static manifest exceed the 32 KB flash budget; generic host display remains): `serverInfo.name="power"`, display names `power.ch1`…`power.ch6`, `power.read`, `power.mask`; every Power capability declares `working_current=20` mA from measured operating-current test data. Rich metadata spans 3 `tools/list` pages (496/496/345 B). Old v1.5 clients do not follow `nextCursor` and see only the first 3 tools. DDCP plugin page scratch is capped at 3 tools on Power, reducing the LTO handler frame from 1008 B to 512 B; measured `[STK]` bus headroom recovered from 100 to 224 words (43.8%). See **[docs/build.md](docs/build.md)** for details.

## 5. Verification and flashing

```bash
bash tools/host_tests/run.sh          # V→I / oversampling / tick assertions (gcc)
bash tools/ddcp_selftest/run.sh       # DDCP v1.6.3+local-fixes metadata, pagination and error codes
tools/flash.sh                        # WCH-LinkE + custom OpenOCD; programs and verifies build/...elf
tools/monitor.sh                      # SWD once-a-second mask / current / external ADC / over-range
```

Host tests are not board validation: ADC accuracy, INL/gain/temperature drift and short-circuit current
limiting still require board measurements against the checklist in **[docs/firmware.md](docs/firmware.md)**.
See **[docs/tools.md](docs/tools.md)** for every build/test/flash option and its safety notes.

## 6. Known hardware limits (firmware alone cannot remove them)

- **C48 and other 100 nF capacitors sit from INA180 outputs to ground (amplifier side of R25).** The
  TI INA180 datasheet specifies a maximum stable capacitive load of 1 nF. A direct 100 nF load may make
  the INA180 oscillate; the RC must be moved after R25 or its capacitance reduced, then measured.
  Oversampling cannot repair oscillation.
- Whether PB5/PB6 are 5 V-tolerant still needs the original pin table and bench measurement; the actual
  PB6 level/FLG meaning with battery-only (VBUS=0) also needs measurement.
- `docs/gpio-allocation.md` still records a hardware doubt about the six 5 V load-side nets (PH2.0 pin 1
  connected to VIN rather than 5V_CHn+); this remains to be confirmed.
- Six-channel current limiting is implemented by the SY6280 hardware (RSET 3.9 kΩ, datasheet formula
  Ilim≈6800/3900=1.744 A; actual protection point must be measured). Firmware's ~250 ms periodic task
  only monitors current/over-range and does not perform fast short-circuit shutoff. If the product
  requires firmware over-current cut-off, its threshold, response and recovery must be defined first.
- **Absolute accuracy:** sense resistors and INA gain are each about ±1%, VREF is a nominal LDO value
  with temperature drift, and zero calibration happens at all-off common mode which does not fully
  represent loaded common mode. The current test board was calibrated with 14/40/200/1500 mA constant
  current points; those optional bench coefficients are board-specific and not valid for other boards
  or over temperature. The dynamic breathing-lamp case has not yet been revalidated after the v0.2.5
  scan change, so it is not a claimed accuracy result.

Protocol, log and task parameters: **[docs/ddcp-integration.md](docs/ddcp-integration.md)** and
**[docs/firmware.md](docs/firmware.md)**.

Licence: [MIT](LICENSE). WCH/FreeRTOS upstream files retain their respective copyright notices.
