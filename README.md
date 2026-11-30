# Xwave USB receiver

Firmware for a Logitech C-U0007 with the Nordic nRF24LU1+ rev. A. It connects the Xwave wireless mini keyboard and touchpad to a USB HID host. A PC or TV sees a boot keyboard, a relative mouse and Consumer Control for buttons such as volume, playback, Search and Home. Keyboard layout and language switching use the host's input settings.

The default image uses **2449 MHz, 0 dBm** and the fixed radio address `AD 8E 11 69 59`. Compatibility with keyboards using other addresses is unverified. The receiver works standalone. A separate GNU Radio flow can display and record the radio packets with a LimeSDR.

## Build

Run commands from the repository root. Install GNU Make, Python 3 and SDCC with the MCS-51 backend. The bundled executable was built with SDCC 4.6.0, build 16555. Set `SDCC=/path/to/sdcc` as a Make argument to select that compiler.

```sh
tools/build
```

The build writes `build/2449/receiver.bin` with the release settings of 2449 MHz and 0 dBm.

## Back up the original receiver

Before the first flash, connect one C-U0007 running Logitech `RQR12.10_B0032` to the Mac. The USB tools support the Nordic nRF24LU1+ rev. A with bootloader `BOT01.02_B0015`. From the repository root, install HIDAPI and save the stock application.

```sh
python3 -m venv .venv
.venv/bin/python -m pip install hidapi==0.15.0
.venv/bin/python tools/backup.py
.venv/bin/python tools/recover.py
```

The backup command enters the bootloader, reads the 26,624-byte application twice, checks the release SHA-256 and CRC, saves `backups/RQR12.10_B0032.bin`, and requests a reboot into stock firmware. It preserves any existing backup. The final command verifies the saved file offline. Keep a copy outside the checkout. Git ignores the default backup directory.

If the receiver already runs Xwave firmware, use a stock backup saved before installation. All three USB tools accept `--backup-file /path/to/stock.bin` for a different location.

## Flash

The installer defaults to the bundled [0x5828 receiver image](tools/images/xwave-2449MHz-0dBm.bin). The first command verifies the Xwave image offline. The second verifies the local stock backup before accessing USB, then installs the Xwave firmware.

```sh
.venv/bin/python tools/flash.py
.venv/bin/python tools/flash.py --write
```

To install the image you just built, append `--image build/2449/receiver.bin`. The installer verifies the release executable digest, profile and CRC. A different compiler or a change to the executable requires a new release digest in `tools/flash.py`.

The tool requests update mode through the running application's USB management interface. It can also attach directly to the bootloader (`046d:aaaa`). It checks the bootloader, chip and flash bounds, verifies the application body, writes the first reset-vector byte last, then checks the entire image before reboot. The Xwave application enumerates as `1915:0102`.

## Restore Logitech firmware

Connect the same receiver and run the recovery script. The first command checks your local stock backup offline. The second restores it on the device.

```sh
.venv/bin/python tools/recover.py
.venv/bin/python tools/recover.py --write
```

Recovery writes the 26,624-byte application region from your verified backup. Its SHA-256 is `aeda60a060898692cf41a11577461f80a78ed993545ad4ef744e2f7a6cd9d5ae`. After reboot, stock USB identity is `046d:c52b`. If a write is interrupted and the bootloader is still visible, rerun recovery. USB recovery requires either a responsive management interface or an accessible bootloader. The image contains the Logitech application only. The bootloader and pairing storage lie outside its address range.

## Radio protocol

The keyboard sends HS6200 frames at 2 Mbit/s. An active receiver acknowledges each valid supported request with `NO_ACK=0`, including retries. Its empty ACK echoes the PID and sets `NO_ACK=1`. A repeated input report produces a single USB event. Sixteen-byte reports carry keyboard usages, relative pointer deltas, mouse buttons and a Consumer usage. After two minutes of inactivity with controls released, the receiver withholds ACKs to let the keyboard sleep. [Wire format, input fields and wake behavior](docs/protocol.md)

## GNU Radio bench

Use GNU Radio 3.10 with Qt GUI (PyQt5), NumPy, gr-soapy, SoapySDR and the LimeSuite Soapy driver. Connect the LimeSDR, then run one of these commands.

```sh
gnu_radio_bench/run.command          # Start the flow
gnu_radio_bench/run.command --edit   # Open the graph in GNU Radio Companion
```

Select the keyboard's channel (default 2449 MHz). The packet table shows received frames, CRC, event type and decoded details. **Hide repeated events** filters the table. Enable **Log received packets** or **Log Data packets** to save JSONL under `gnu_radio_bench/captures/xwave/`. The generated-ACK table shows replies produced by the Lime. Leave **Enable ACK** off to observe a standalone dongle. Turn it on to use the Lime as the responder.

## Tests

```sh
make check        # Firmware, USB, image validation and offline flash/recovery. Requires a host C compiler.
make check-8051   # Retry and CRC routines on the s51 simulator supplied with SDCC
make check-radio  # Generated flow with synthetic IQ, including ACK encoding and HID decoding
```

Set `RADIO_PYTHON` to the Python interpreter containing GNU Radio and PyQt5 if they are installed separately from the default Python. The source license is in [LICENSE](LICENSE).
