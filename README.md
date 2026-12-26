**[🇷🇺 Читать на русском (README_RU.md)](README_RU.md)**

# CAnnY doctor bY Slon 2026 (`v1.1`)
### Alternative Bare-Metal C Firmware for the KCX-017 USB Tester

A compact, high-speed, register-level firmware written in pure integer C (no `float`, no `math.h`, no `StdPeriph_Lib`) for the popular **KCX-017** USB voltage/current/capacity tester based on **STM8S903F3 / STM8S003F3** and **HT1621B** LCD controller.

> **Disclaimer:** This project is provided **"AS IS"**, without warranty or technical support of any kind. You are expected to know how to use an ST-LINK V2 programmer and basic soldering tools.

---

## Key Improvements Over Stock Firmware

* **Compact Footprint (`v1.1`):** `6 285 B` code + `216 B` const (`~6.5 KB` Flash total), `410 B` RAM — over `1.6 KB` of Flash remains free even on 8 KB variants.
* **4 Hz Live Refresh & ×64 Oversampling:** Samples VBUS and Current 64 times every 64 ms on a 4.000 ms system tick (`TIM6`), delivering smooth, flicker-free updates 4 times per second instead of 1 Hz.
* **Full Voltmeter Resolution:** Displays `X.XX V` up to `9.99 V` and `XX.X V` from `10.0 V` (instead of truncating tens of volts).
* **Dynamic Voltage Trend Arrows (`UP` / `DN`):** Evaluates voltage stability every 2 seconds with a `±20 mV` hysteresis window. Clean power supplies keep both arrows off; ripple/sawtooth noise or cable voltage drops are immediately visible.
* **LM358 Zero-Offset Calibration & 7 mA Deadband:** Eliminates bottom-rail op-amp offset drift at idle.
* 🆕 **[v1.1] Live Load Resistance (`r` mode):** Calculates real-time `R = U / I` (`0.01 Ω` resolution up to `199.99 Ω` as `1XX.XX`, `0.1 Ω` resolution up to `1999.9 Ω` as `1XXX.X`; displays `----` at idle or `≥ 2.0 kΩ`).
* 🆕 **[v1.1] Cable Delta-Resistance Tester (`C` mode):** Accessible from **any screen via triple-click** (`3` presses within `600 ms`). Freezes `Wh` / `mAh` / `Time` integration during testing, captures a reference load (`0.00 Ω`) on the 1st short click, and displays live `ΔR = R_now − R_ref` (`0.01 Ω` resolution) when the cable under test is inserted in series (requires a regulated PSU and constant resistive/CC load).
* **Integer-Only NTC 10k Thermometer (`Beta` Engine):** Computes temperature via binary lead-bit logarithm interpolation without floating-point math, with `Shrt` (short) and `OPen` (open circuit) diagnostics.
* **Wear-Leveled 38-Slot EEPROM Ring Buffer:** Saves `mWh`, `mAh`, and active load time every 10 seconds **only when counters change** (zero EEPROM wear at idle).
* 🆕 **[v1.1] Power-Down Mode Auto-Save:** Automatically saves the active display mode to EEPROM (`0x4012`) once it stays unchanged for `> 10–20 s` and restores it on the next power-up (can be toggled `0n` / `0FF` in the service menu).
* **3-Stage Hardware PWM Backlight (`TIM5_CH3`):** Automatically dims and sleeps during inactivity and wakes instantly on button click or load change.
* **Warm-Up Intro Marquee:** Scrolls `"CAnnY doctor bY Slon 2026"` on power-up while the analog front-end (`ME6209A30M3G` + `LM358`) stabilizes (can be skipped with a short click or disabled in EEPROM).

---

## Hardware Pinout (`STM8S903F3 / STM8S003F3`)

| Pin | Port | Function |
| :--- | :--- | :--- |
| **19** | `PD2 (AIN3)` | Current sense input (`LM358` output, 25 mΩ shunt, `Ku = 21`) |
| **20** | `PD3 (AIN4)` | VBUS voltage divider (`100 kΩ / 15 kΩ`, ratio `7.6667`) |
| **2** | `PD5 (AIN5)` | Optional `10 kΩ` NTC thermistor (`10 kΩ` pull-up to `3.0 V` VDDA) |
| **10** | `PA3 (TIM5_CH3)` | LCD backlight PWM (`1.000 kHz`) |
| **11** | `PB5` | Tactile button (active LOW, external pull-up) |
| **14..17** | `PC4..PC7` | `HT1621B` LCD interface (`CS`, `RD`, `WR`, `DATA`) |

---

## Display Layout & Controls

### Top Row
* **Left (`VBUS`):** Voltage (`X.XX V` / `XX.X V`) + `UP` / `DN` trend arrows.
* **Right (`CURR`):** Current (`X.XX A`). When `NTC_SUPPORT = 1` and the bottom row is not in `°` mode, alternates every 10 seconds (8 s current / 2 s integer `°C` or `Err`).

### Bottom Row (Modes + Mode Indicator `M1`)
* **Short Click:** Cycles modes `E → A → t → P → r` (and `→ °` if `NTC_SUPPORT = 1`). Wakes backlight if dimmed.
* **Triple Click (`3` presses within `600 ms`) 🆕:** Enters **Cable Delta-Resistance Mode (`C`)** from any screen (freezes `Wh` / `mAh` / `Time` accumulators). Inside `C` mode: **1st short click** zeroes the reference load (`0.00 Ω`); **2nd short click** exits back to the previous mode.
* **Long Press (`1.0 s`):** Resets `Wh`, `mAh`, and active time counters to zero and immediately commits a zero record to EEPROM.

| Mode (`M1`) | Parameter | Display Format |
| :---: | :--- | :--- |
| **`E`** | Energy (`Wh`) | `XX.XX` / `1XX.XX` (`0.00..199.99 Wh`) → auto-scales to `1XXX.X` (`200.0..1999.9 Wh`) |
| **`A`** | Charge (`mAh` / `Ah`) | `0..19999 mAh` with `mAh` icon → `20.00..199.99 Ah` → `200.0..1999.9 Ah` (`mAh` icon off) |
| **`t`** | Active Load Time | `MM.SS` (`00.00..59.59`) → auto-scales to `HH.MM` (`01.00..199.59`) with 1 Hz blinking dot (pauses when `CURR = 0`) |
| **`P`** | Instant Power (`W`) | Fixed `XX.XX W` (`0.00..60.00 W`) |
| **`r`** 🆕 | Load Resistance (`Ω`) | `1XX.XX` (`0.00..199.99 Ω`) → auto-scales to `1XXX.X` (`200.0..1999.9 Ω`), `----` at idle or `≥ 2.0 kΩ` |
| **`°`** 🆕 | NTC Temperature | `XX.X°` (`0.1 °C` resolution) or `Shrt` / `OPen` (visible only when `NTC_SUPPORT = 1`) |
| **`C`** 🆕 | Cable Delta-`R` (`Ω`) | `ΔR = R_now − R_ref` (`0.01 Ω` resolution, triple-click entry, accumulators frozen) |

---

## Service & Calibration Menu (Power-On)

Hold the button while applying USB power to enter the three-stage service menu:

1. **Stage 1 — Zero-Current Calibration:**
   * Displays **`CAL`** + blinking **`bSy`** for `3.5 s` while the regulator and op-amp stabilize.
   * Samples 64 zero-load ADC readings, writes `cal_i_offset64` to EEPROM, and displays steady **`rdy`**. Release the button to proceed.
2. **Stage 2 — NTC Sensor Option:**
   * Displays **`t°C`** + **`0n`** / **`0FF`**.
   * **Short click** toggles NTC support; **Long press (`1.0 s`)** saves `NTC_SUPPORT` to EEPROM and immediately advances to Stage 3.
3. **Stage 3 — Power-On Mode Auto-Save (`PAr` / `SAvE`) 🆕:**
   * Upper row displays **`PAr`** + **`0n`** / **`0FF`**, lower row displays **`SAvE`**.
   * **Short click** toggles automatic saving of the active screen mode (`0n` by default); **Long press (`1.0 s`)** saves `SAVE_MODE_EN` to EEPROM and immediately switches to live telemetry.

---

## EEPROM Memory Map (`0x4000..0x427F`)

All user parameters are stored in EEPROM (`DATA MEMORY`) and can be edited directly in **ST Visual Programmer (STVP)** without recompiling (note: STM8 is **Big-Endian** for 16-bit values):

| Address | Size | Variable | Default | Description |
| :--- | :--- | :--- | :--- | :--- |
| `0x4000` | 1 B | `NTC_SUPPORT` | `0` (`0x00`) | `0` = NTC disabled, `1` = NTC enabled |
| `0x4001` | 2 B | `NTC_BETA` | `3950` (`0x0F6E`) | NTC thermistor Beta constant (e.g. `3435`, `3950`) |
| `0x4003` | 2 B | `cal_v_mul16` | `11606` (`0x2D56`) | Voltage calibration multiplier (`new = old * V_actual / V_shown`) |
| `0x4005` | 2 B | `cal_i_mul16` | `2709` (`0x0A95`) | Current calibration multiplier (`new = old * I_actual / I_shown`) |
| `0x4007` | 2 B | `cal_i_offset64` | `46` (`0x002E`) | Calibrated zero-current ADC offset (×64) |
| `0x4009` | 1 B | `BL_PWM_HIGH` | `250` (`0xFA`) | Active backlight brightness (`0..250`) |
| `0x400A` | 1 B | `BL_PWM_MED` | `100` (`0x64`) | Dimmed backlight brightness (`0..250`) |
| `0x400B` | 1 B | `BL_PWM_LOW` | `25` (`0x19`) | Sleep backlight brightness (`0..250`) |
| `0x400C` | 2 B | `BL_DIM_SEC` | `60` (`0x003C`) | Idle timeout from High to Med (seconds) |
| `0x400E` | 2 B | `BL_SLEEP_SEC` | `660` (`0x0294`) | Idle timeout from Med to Low (seconds) |
| `0x4010` | 1 B | `INTRO_STEP_4MS` | `40` (`0x28`) | Marquee scroll step in `4 ms` ticks (`40` = `160 ms`, `0` = disabled) |
| `0x4011` 🆕 | 1 B | `SAVE_MODE_EN` | `1` (`0x01`) | Auto-save active display mode (`1` = `0n`, `0` = `0FF`) |
| `0x4012` 🆕 | 1 B | `SAVED_MODE` | `0` (`0x00`) | Last active display mode (`0` = `MODE_E`, saved after `> 10–20 s` without change) |
| `0x4020..0x427F` | 608 B | `Ring Buffer` | — | 38 slots × 16 B (`seq`, `mWh`, `mAh`, `sec`), saved every `10 s` on change |

> **Note on Pulsed Loads:** To maximize EEPROM endurance, counter snapshots are committed on a fixed `10 s` timer rather than on every load drop. Up to `9 s` of accumulation may not be saved if power is disconnected immediately after removing a load.

---

## Flashing & Building

* **Pre-compiled Firmware (`firmware/`):**
  The single `.hex` file in `firmware/` contains **both** Program Memory (`0x8000`) and Data Memory / EEPROM (`0x4000`) address spaces. When flashing via **ST Visual Programmer (STVP)** and **ST-LINK V2**:
  1. Disable Read-Out Protection (`OPTION BYTE` → `ROP = OFF`) and program option bytes first if unlocking a stock chip.
  2. Open the **`PROGRAM MEMORY`** tab, load the `.hex` file (STVP automatically filters Flash addresses), and program it.
  3. Switch to the **`DATA MEMORY`** tab, load **the exact same `.hex` file** (STVP automatically extracts EEPROM addresses `0x4000..0x4012`), and program it.
* **Building from Source (`inc/` + `src/`):** Open `KCX-017.eww` in the repository root using IAR Embedded Workbench for STM8 and press `F7`.

### Case Programming Holes Pinout

The tester enclosure provides **5 factory programming holes** for a pogo-pin header, though the pin order differs from the standard ST-LINK V2 connector (inherited from older PCB revisions). Counting **from the input USB cable side**:

| Hole # | Signal | Notes |
| :---: | :--- | :--- |
| **1** | **`NRST`** | Hardware reset (`pin 4` STM8) |
| **2** | **`3.3V`** | `3.3 V` supply (`pin 9` STM8) |
| **3** | **`GND`** | Ground (`pin 7` STM8) |
| **4** | **`SWIM`** | Single-wire debug/programming line (`pin 18` STM8) |
| **5** | **`NC`** *(unconnected)* | Spare pad — ideal for routing the **`NTC`** line (`pin 2` / `PD5` via `10 kΩ` divider) to connect an external temperature probe through the factory case hole |
