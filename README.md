# ESP32 Chargen Server

[![License: GPL v3](https://img.shields.io/badge/License-GPLv3-blue.svg)](https://www.gnu.org/licenses/gpl-3.0)

> A simple, educational implementation of the Character Generator Protocol (CHARGEN, RFC 864) for the ESP32 microcontroller using `AsyncTCP`.

This project turns an ESP32 into a TCP CHARGEN server listening on port `19`. When a client connects, the server streams rotating 72-character lines of printable ASCII characters terminated by `\r\n`, making it useful both for basic network testing and as a practical example of how to use [`ESP32Async/AsyncTCP`](https://github.com/ESP32Async/AsyncTCP/) on ESP32.

## Table of Contents

- [Features](#features)
- [Hardware & Software](#hardware--software)
- [Installation & Configuration](#installation--configuration)
- [Usage](#usage)
- [How It Works](#how-it-works)
- [Contributing](#contributing)
- [License](#license)
- [Contact](#contact)

## Features

- **RFC 864 Compliant**: Streams rotating 72-character lines across the 95 printable ASCII characters (`0x20`–`0x7E`) terminated with `\r\n` on TCP port `19`.
- **Asynchronous & Multi-Client**: Built with [`ESP32Async/AsyncTCP`](https://github.com/ESP32Async/AsyncTCP/) to serve up to `5` concurrent clients (`MAX_CLIENTS`) without blocking `loop()`.
- **Full `AsyncClient` Lifecycle Example**: Demonstrates `onAck`, `onPoll`, `onTimeout`, `onError`, and `onDisconnect` callbacks, including ACK-timeout cleanup for half-open connections.
- **Thread-Safe Status Monitoring**: Shows how to safely share client state between the `AsyncTCP` FreeRTOS task and Arduino's `loop()` using a `portMUX_TYPE` spinlock and value snapshots.
- **Build-Flag Configuration**: Configure Wi-Fi credentials directly in `platformio.ini` without modifying `src/main.cpp`.

## Hardware & Software

### Required Hardware

- An ESP32 development board (e.g., ESP32-DevKitC, NodeMCU-32S).

### Project Dependencies

- [PlatformIO](https://platformio.org/)
- Arduino Framework for ESP32 (`espressif32`)
- [`ESP32Async/AsyncTCP`](https://github.com/ESP32Async/AsyncTCP/)

*PlatformIO automatically installs these dependencies from `platformio.ini` when you build the project.*

## Installation & Configuration

1. **Clone the repository:**
   ```sh
   git clone https://github.com/jnovonj/ESP32-Chargen-Server.git
   cd ESP32-Chargen-Server
   ```

2. **Configure Wi-Fi credentials in `platformio.ini`:**
   Update the `build_flags` section in `platformio.ini` with your network details (and adjust `board` if needed):
   ```ini
   build_flags =
     -D WIFI_SSID=\"YourSSID\"
     -D WIFI_PASSWORD=\"YourPassword\"
   ```
   > **Tip:** To avoid accidentally committing real credentials to Git, you can load them from environment variables (for example `-D WIFI_SSID=\"${sysenv.WIFI_SSID}\"`) or place overrides in a git-ignored `secrets.ini` referenced via `extra_configs`. Fallback defaults are also defined with `#ifndef` in `src/main.cpp`.

3. **Build and upload:**
   Use the PlatformIO extension in VS Code, or run from the terminal:
   ```sh
   pio run -t upload
   ```

## Usage

1. **Power On & Open the Serial Monitor (`115200` baud):**
   ```sh
   pio device monitor -b 115200
   ```
   Once connected to Wi-Fi, the ESP32 prints its IP address and logs active client slots every 5 seconds:
   ```text
   Connecting to WiFi.....
   Connected!
   IP of the ESP32: 192.168.1.123
   CHARGEN server started on port 19
   --- Chargen Connection Status (Port 19) ---
     Slot 0: ACTIVE. IP: 192.168.1.50, Rotation Index: 42
     Slot 1: Free
     Slot 2: Free
     Slot 3: Free
     Slot 4: Free
   Total Active Clients: 1/5
   -------------------------------------------------
   ```

2. **Connect to the Server:**
   From another device on the same network, connect to the ESP32's IP address on port `19` using `telnet` or `netcat`:
   ```sh
   telnet 192.168.1.123 19
   ```
   Or with `netcat`:
   ```sh
   nc 192.168.1.123 19
   ```
   Expected output:
   ```text
    !"#$%&'()*+,-./0123456789:;<=>?@ABCDEFGHIJKLMNOPQRSTUVWXYZ[\]^_`abcdefg
   !"#$%&'()*+,-./0123456789:;<=>?@ABCDEFGHIJKLMNOPQRSTUVWXYZ[\]^_`abcdefgh
   "#$%&'()*+,-./0123456789:;<=>?@ABCDEFGHIJKLMNOPQRSTUVWXYZ[\]^_`abcdefghi
   #$%&'()*+,-./0123456789:;<=>?@ABCDEFGHIJKLMNOPQRSTUVWXYZ[\]^_`abcdefghij
   ```
   To disconnect, press `Ctrl+]` then type `quit` in `telnet`, or press `Ctrl+C` in `nc`.

## How It Works

This sketch is structured as a minimal reference for `AsyncTCP` on ESP32:

- **Callback-driven streaming**: `handleNewClient` sends the first line, and `onAck` / `onPoll` drive subsequent lines only when `client->connected()`, `client->canSend()`, and `client->space() >= 74` are satisfied. The rotation index advances only after `client->write()` queues the full line.
- **Graceful cleanup**: `onTimeout` (default 5 s ACK timeout) and `onError` call `client->close()`, centralizing slot release and `delete client` inside `onDisconnect`.
- **Cross-task safety**: `AsyncTCP` callbacks run in the `async_tcp` FreeRTOS task while `loop()` runs in `loopTask`. Shared slot metadata (including a by-value copy of `IPAddress`) is synchronized with `portENTER_CRITICAL(&clientsMux)` so `loop()` never dereferences an `AsyncClient*` pointer.

## Contributing

Contributions are what make the open-source community such an amazing place to learn, inspire, and create. Any contributions you make are **greatly appreciated**.

Please read `CONTRIBUTING.md` for details on our code of conduct and the process for submitting pull requests.

## License

This project is licensed under the GNU General Public License v3.0 (GPL-3.0). See the `LICENSE` file for full terms.

## Contact

jnovonj

Project Link: https://github.com/jnovonj/ESP32-Chargen-Server