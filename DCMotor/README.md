# DCMotor

This is a DC motor PWM control practice project for [NuMaker-M031SE](https://www.nuvoton.com/board/numaker-m031se/?index=0) using an **L9110S** H-bridge driver and an interactive **UART0** serial console.

## Demo

[![DCMotor PWM Control Demo](https://img.youtube.com/vi/xyrMpHBHDg8/hqdefault.jpg)](https://www.youtube.com/watch?v=xyrMpHBHDg8)

* Watch on YouTube: https://www.youtube.com/watch?v=xyrMpHBHDg8

## PWM Configuration

* **PWM Clock**: 48 MHz (`PCLK0` from HIRC, compatible with all M031 revisions)
* **Hardware-Native 12-bit PWM**: `CLKPSC = 5` (48 MHz / 6 = 8 MHz counter clock), `CNR = 4095` (4096 ticks/period) → **1953.125 Hz**
* **Direct CMR Control**: Up-count PWM (`ZPCTL = HIGH`, `CMPUCTL = LOW`, hardware priority `CMPU > ZP`) writes `|speed|` directly to `CMPDAT` (`0` = 0%, `2048` = 50.0%, `4096` = 100.0%) with zero scaling math and no runtime `WGCTL` switching.
* **Why ~2 kHz for L9110S**: The L9110S uses bipolar push-pull output transistors; **1 kHz – 5 kHz** balances smooth motor operation against switching heat dissipation.

## Wiring

Verified against official **NuMaker-M031SE V1.1 Schematic** (Sheet 2 & Sheet 3):

| NuMaker-M031SE Connector (Female Header) | Pin # | Silkscreen / Label | M031SE3AE Pin | L9110S 2CH (6-Pin Header) | Notes |
| :--- | :---: | :---: | :---: | :--- | :--- |
| **`NU2`** (`HEADER 2.54 6X1 female`) | **Pin 3** | `A2` | **PB.5** (`PWM0_CH0`, MCU P2) | Pin 5: `A-1A` | Forward PWM channel (Channel A) |
| **`NU2`** (`HEADER 2.54 6X1 female`) | **Pin 4** | `A3` | **PB.4** (`PWM0_CH1`, MCU P3) | Pin 6: `A-1B` | Reverse PWM channel (Channel A) |
| **`NU1`** (`HEADER 2.54 8X1 female`) | **Pin 6 or 7** | `VSS` (`GND`) | `GND` | Pin 3: `GND` | Must share common ground with 5V motor power supply (`NU4` Pin 7 is also `GND`) |
| — | — | — | — | Pin 4: `VCC` | External **5V** motor power supply (**do not** power motor from M031 3.3V) |
| — | — | — | — | Pin 1/2: `B-1A` / `B-1B` | Unused (Channel B) |
| — | — | — | — | `MOTOR A` terminal | Connect to DC motor leads |

### NuMaker-M031SE V1.1 Female Header Quick Reference

* **`NU2` (6-pin black female header, on the same side as the `NU1` power header)**:
  1. Pin 1 (`A0`) = `PB.7`
  2. Pin 2 (`A1`) = `PB.6`
  3. **Pin 3 (`A2`) = `PB.5` (`PWM0_CH0`) → connect to L9110S `A-1A`**
  4. **Pin 4 (`A3`) = `PB.4` (`PWM0_CH1`) → connect to L9110S `A-1B`**
  5. Pin 5 (`A4/SDA`) = `PB.0`
  6. Pin 6 (`A5/SCL`) = `PB.1`
* **`NU1` (8-pin black female header, power section)**:
  1. Pin 1 = `NC`
  2. Pin 2 = `VDD`
  3. Pin 3 = `MCU_RESET`
  4. Pin 4 = `3VCC`
  5. Pin 5 = `5VCC`
  6. **Pin 6 = `VSS` (`GND`) → connect to L9110S `GND` (common ground)**
  7. **Pin 7 = `VSS` (`GND`) → connect to L9110S `GND` (common ground)**
  8. Pin 8 = `VIN`
* **Note (`JP3` dual-row extension header)**: `PB.5` and `PB.4` are also routed to `JP3` (`HEADER 2.54 16X2`, unpopulated by default) at Pins 3/4 (`P2`) and Pins 5/6 (`P3`). Using the populated **`NU2` female header Pins 3 (`A2`) and 4 (`A3`)** is the most convenient option.

> **Note**: UART0 (`PB.12` RXD / `PB.13` TXD) is connected to the onboard Nu-Link2-Me Virtual COM port at **115200 8N1**.

## Schematic

A KiCad 10 schematic project is included under `schematic/`:

* `schematic/dcmotor.kicad_pro` — KiCad project file
* `schematic/dcmotor.kicad_sch` — Full wiring schematic (NuMaker-M031SE, L9110S 2CH 6-pin module, DC motor, external 5V power input, decoupling & EMI capacitors; passes KiCad ERC with 0 errors / 0 warnings)
* `schematic/dcmotor.kicad_sym` & `schematic/sym-lib-table` — Self-contained project symbol library

Open with Flatpak KiCad:
```shell
flatpak run org.kicad.KiCad schematic/dcmotor.kicad_pro
```

## Build & Flash

```shell
make
make flash
```

## Serial Console Usage

Connect to the Nu-Link2-Me VCOM port (typically `/dev/ttyACM0`) at **115200 8-N-1** using built-in Linux commands:

1. Configure the serial port:
   ```shell
   stty -F /dev/ttyACM0 115200 cs8 -cstopb -parenb raw -echo clocal -crtscts -hupcl
   ```
2. Monitor output in one terminal:
   ```shell
   cat /dev/ttyACM0
   ```
3. Send speed commands (`-4096` to `4096`) from another terminal:
   ```shell
   printf '2048\r' > /dev/ttyACM0     # Forward (50.0% duty)
   printf '4096\r' > /dev/ttyACM0     # Forward (100.0% duty)
   printf -- '-2048\r' > /dev/ttyACM0 # Reverse (50.0% duty; use '--' before negative values)
   printf '0\r' > /dev/ttyACM0        # Stop (coast)
   ```

* **Forward (`> 0`)**: `1`~`4096` (optional `+` prefix also accepted)
* **Reverse (`< 0`)**: `-1`~`-4096`
* **Stop (`0`)**: `0` (both `A-1A` and `A-1B` set to 0% LOW / coast)

When switching directly between forward (`+`) and reverse (`-`), the firmware automatically inserts a **50 ms** coast dead-time before energizing the opposite direction.
