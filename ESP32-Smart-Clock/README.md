# ESP32 Wi-Fi Smart Clock with Web Dashboard

A clock built on the ESP32 that gets the time from the internet (NTP), shows it on a 4-digit 7-segment display, and is controlled from any phone or laptop on the same Wi-Fi network. It includes an alarm, a countdown timer, a stopwatch and automatic display brightness.

## Demo

[![Smart clock demo](Images/Demo.gif)](Images/Demo.mp4)

*Preview at 2× speed. [Watch the full video](Images/Demo.mp4).*

## Hardware

![Breadboard prototype](Images/Breadboard.jpeg)

## Web Dashboard

<img src="Images/WebPage.jpeg" alt="Web dashboard on a phone" width="320">

## Features

- **Internet time:** NTP synchronization with the Lebanon time zone and automatic daylight saving time
- **Web dashboard:** served by the ESP32 itself from LittleFS
- **Alarm:** saved in flash memory (NVS), so it survives a reboot
- **Timer and stopwatch:** displayed as MM.SS
- **Auto brightness:** an LDR adjusts the display through PWM
- **Stop button:** silences the buzzer without opening the dashboard
- **Smooth display:** multiplexing runs in its own FreeRTOS task on Core 0
- **Lower power and heat:** 80 MHz CPU, Wi-Fi modem sleep and reduced transmit power

## Components

- ESP32 development board (ESP32-WROOM)
- 4-digit common-cathode 7-segment display
- 74HC595 shift register
- NPN transistors for digit switching
- Buzzer (5 V) with a 2N2222 transistor and a diode
- LDR (light sensor)
- Push button
- Resistors, breadboard and jumper wires

## Pin Connections

| Function | ESP32 GPIO |
|---|---|
| Digit 1 / 2 / 3 / 4 | 13 / 12 / 14 / 27 |
| 74HC595 DS (data) | 21 |
| 74HC595 SHCP (shift clock) | 18 |
| 74HC595 STCP (latch) | 19 |
| 74HC595 OE (brightness, PWM) | 26 |
| LDR (analog input) | 33 |
| Buzzer (transistor base) | 25 |
| Stop button (active low, internal pull-up) | 32 |

## Project Structure

```
ESP32-Smart-Clock/
├── data/
│   └── index.html          # Web dashboard
├── include/
│   └── secrets.example.h   # Wi-Fi credentials template
├── Images/                 # Photos and demo
├── src/
│   └── main.cpp            # Firmware
├── .gitignore
├── platformio.ini
└── README.md
```

## Getting Started

You need [VS Code](https://code.visualstudio.com/) with the [PlatformIO](https://platformio.org/) extension.

1. Clone the repository and open the folder in VS Code.
2. Copy `include/secrets.example.h` to `include/secrets.h`, then enter your Wi-Fi name and password.
3. Upload the web page to LittleFS:
   ```
   pio run --target uploadfs
   ```
4. Upload the firmware:
   ```
   pio run --target upload
   ```
5. Open the Serial Monitor at 115200 baud and reset the board to see its IP address.
6. Enter that IP address in a browser on the same network.

Libraries (ESPAsyncWebServer and AsyncTCP) are installed automatically by PlatformIO. The code uses the Arduino-ESP32 Core 2.x PWM functions.

## API

| Request | Action |
|---|---|
| `/api/alarm?time=HH:MM` | Set the alarm |
| `/api/alarm` | Turn the alarm off |
| `/api/stop` | Silence the buzzer |
| `/api/timer?sec=N` | Start a timer of N seconds |
| `/api/timer` | Cancel the timer |
| `/api/sw?action=start\|stop\|reset` | Control the stopwatch |

> The dashboard has no password, so use it only on a trusted local network.

## Author

**Ali Moussa**, Electrical Engineering student, Lebanese University
