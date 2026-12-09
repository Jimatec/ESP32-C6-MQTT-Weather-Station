
# ESP32-C6 MQTT Weather Station

## From a failed 433 MHz weather station to MQTT

This project started with an old DKW / MISOL weather station whose original **433 MHz wireless communication had stopped working**.

Instead of discarding the entire station, I reused its outdoor sensors and mechanical mounting hardware and replaced the original electronics with an **ESP32-C6 SuperMini controller**.

The upgraded station communicates over Wi-Fi using MQTT, with automatic sensor discovery in Home Assistant.

The project demonstrates how existing weather station hardware can be repaired, reused and modernized without replacing the complete sensor assembly.

<img src="images/weather-station.jpg" width="420" alt="Outdoor weather station installation">

## Features

- Wind speed measurement
- 10-minute average wind speed
- 3-second wind gust
- Maximum wind gust over 10 minutes
- Wind direction across 16 compass sectors
- Cumulative rainfall with persistent storage
- DHT22 temperature and humidity
- Automatic DHT22 power cycling after repeated failures
- Wi-Fi and MQTT configuration through a local web portal
- DHCP or static IP configuration
- Home Assistant MQTT Discovery
- Local French-language web dashboard
- JSON API and MQTT diagnostics
- Arduino OTA and browser-based firmware updates

## Hardware

The original mechanical sensors are connected to a custom prototype board.

Sensor cables are approximately 3 metres long. Power is supplied by a standard 5 V USB power supply.

<img src="images/esp32-c6-controller.jpg" width="420" alt="ESP32-C6 controller">

See the [hardware documentation](hardware/README.md) for connections and component values.

### Electronic Schematic

<img src="hardware/wiring.svg" width="850" alt="Complete electronic schematic">

[View full electronic schematic](hardware/wiring.svg)

## Sensor References and Sourcing

If you do not have an old weather station to reuse, the following commercial references are useful starting points for sourcing replacement sensors.

| Sensor | Reference | Amazon | AliExpress |
|---|---|---|---|
| Cup anemometer | MISOL WH-SP-WS01 | [Search](https://www.amazon.fr/s?k=WH-SP-WS01) | [Search](https://www.aliexpress.com/wholesale?SearchText=WH-SP-WS01) |
| Wind vane | MISOL WH-SP-WD / MS-WH-SP-WD | [Search](https://www.amazon.fr/s?k=WH-SP-WD) | [Search](https://www.aliexpress.com/wholesale?SearchText=WH-SP-WD) |
| Tipping bucket rain gauge | MISOL WH-SP-RG | [Search](https://www.amazon.fr/s?k=WH-SP-RG) | [Search](https://www.aliexpress.com/wholesale?SearchText=WH-SP-RG) |
| Temperature and humidity | DHT22 / AM2302 (3-pin module) | [Search](https://www.amazon.fr/s?k=DHT22+module) | [Search](https://www.aliexpress.com/wholesale?SearchText=DHT22+module) |
| Complete passive weather sensor kit | MISOL MS-WH-SP-WS02 | [Search](https://www.amazon.fr/s?k=MS-WH-SP-WS02) | [Search](https://www.aliexpress.com/wholesale?SearchText=MS-WH-SP-WS02) |

These are sourcing references, not a guarantee of compatibility or availability.

Check connector pinout, passive reed-switch outputs, wind vane resistance values and calibration before purchase.

The V7 firmware counts both stable rain gauge transitions for the modified original gauge. A standard momentary-contact replacement may require a different counting mode to avoid double counting.

Verify that the DHT22 module includes a data pull-up or provide one if required.

## Firmware Installation

1. Install Arduino IDE and the ESP32 Arduino board package with ESP32-C6 support.
2. Install PubSubClient, Adafruit DHT sensor library and Adafruit Unified Sensor.
3. Open [Meteo_C6_V7.ino](firmware/Meteo_C6_V7/Meteo_C6_V7.ino).
4. Select the appropriate ESP32-C6 board and upload over USB.
5. Connect to the initial access point `Meteo-C6-Setup` (default password: `Meteo-C6-Setup`).
6. Open `http://192.168.4.1/` if the portal does not appear.
7. Configure Wi-Fi and MQTT settings.
8. Access the device at its assigned local IP address.

The original V7 firmware is preserved. Its introductory wiring comments differ from the documented physical build. Follow the hardware documentation for external components.

## Sensor Processing

### Wind Speed

The wind conversion factor is 2.4 km/h per pulse per second.

### Wind Direction

The resistive wind vane uses a 10 kΩ voltage divider and 16 nominal resistance values.

### Rainfall

Rainfall is configured at 0.3 mm per stable bucket transition.

Both contact edges are counted on this particular modified rain gauge. Other gauges may require different edge handling and calibration.

The rainfall counter is saved every five minutes.

## Web Dashboard

The ESP32-C6 hosts a local French-language web dashboard providing:

- Live weather measurements
- Station status
- Wi-Fi and MQTT configuration
- JSON data
- MQTT diagnostics
- Browser-based OTA firmware updates

<img src="images/web-dashboard.png" width="750" alt="ESP32-C6 local weather dashboard">

*Illustrative retouched view of the local interface, with the device IP address masked.*

## Home Assistant Integration

The weather station supports **MQTT Discovery**, allowing Home Assistant to automatically create sensor entities.

Enable the MQTT integration and configure the device to use the same broker.

See the [MQTT integration documentation](home-assistant/README.md) for topics and discovered measurements.

### Home Assistant Dashboard

The following dashboard shows an example of a real Home Assistant installation, including:

- Outdoor temperature and humidity
- Wind speed and gust history
- Wind direction
- Wind rose
- Daily rainfall
- Historical rainfall charts

<img src="images/home-assistant-dashboard.png" width="750" alt="Home Assistant weather dashboard">

Weather forecasts, atmospheric pressure, river water level and additional temperature and humidity readings are provided by separate sensors or integrations, not by the ESP32-C6 weather station.

## Security

Use only on a trusted local network.

The current web configuration and OTA mechanisms are not authenticated.

**Do not expose the device directly to the Internet.**

Change the default setup password before deployment where appropriate.

## Documentation

- [Hardware and wiring](hardware/README.md)
- [Electronic schematic](hardware/wiring.svg)
- [Firmware source code](firmware/Meteo_C6_V7/Meteo_C6_V7.ino)
- [MQTT and Home Assistant](home-assistant/README.md)
- [Sensor reference notes](docs/README.md)

## Project Status

**Firmware version: V7**

This project is based on a real outdoor weather station installation. This repository documents the existing build.

## Development and AI Assistance

This project is based on my own hardware design, practical
experimentation and real-world implementation.

OpenAI ChatGPT was used as an AI assistant during software
development, technical documentation and repository preparation.

Engineering decisions, hardware implementation and real-world
testing were carried out by the author.

## License

This project is released under the [MIT License](LICENSE).

## Support

If you find this project useful, consider giving it a star on GitHub.

Feedback, suggestions and contributions are welcome.
