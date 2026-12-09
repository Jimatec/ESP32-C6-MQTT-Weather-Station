# ESP32-C6 MQTT Weather Station

## From a failed 433 MHz weather station to MQTT

This project started with an old DKW / MISOL weather station whose original 433 MHz wireless communication had stopped working. Instead of discarding the entire station, I reused its outdoor sensors and mechanical mounting hardware and replaced the original electronics with an ESP32-C6 SuperMini controller.

The upgraded station communicates over Wi-Fi using MQTT, with automatic sensor discovery in Home Assistant. The project demonstrates how existing weather station hardware can be repaired, reused and modernized without replacing the complete sensor assembly.

<img src="images/weather-station.jpg" width="420" alt="Outdoor weather station installation">

## Features

- Wind speed, 10-minute average, 3-second gust and 10-minute peak gust
- Wind direction across 16 compass sectors
- Cumulative rainfall with persistent storage
- DHT22 temperature and humidity with automatic power cycling after repeated failures
- Wi-Fi and MQTT configuration through a local web portal; DHCP or static IP
- Home Assistant MQTT Discovery
- Local French-language dashboard, JSON API and MQTT diagnostics
- Arduino OTA and browser-based firmware updates

## Hardware

The original mechanical sensors are connected to a custom prototype board. Sensor cables are approximately 3 m long. Power is supplied by a standard 5 V USB supply.

<img src="images/esp32-c6-controller.jpg" width="420" alt="ESP32-C6 controller">

See the [hardware documentation](hardware/README.md) and [wiring diagram](hardware/wiring.svg) for connections and component values.

## Sensor References and Sourcing

If you do not have an old weather station to reuse, the following commercial references are useful starting points for sourcing replacement sensors.

| Sensor | Reference | Amazon | AliExpress |
|---|---|---|---|
| Cup anemometer | MISOL WH-SP-WS01 | [Search](https://www.amazon.fr/s?k=WH-SP-WS01) | [Search](https://www.aliexpress.com/wholesale?SearchText=WH-SP-WS01) |
| Wind vane | MISOL WH-SP-WD / MS-WH-SP-WD | [Search](https://www.amazon.fr/s?k=WH-SP-WD) | [Search](https://www.aliexpress.com/wholesale?SearchText=WH-SP-WD) |
| Tipping bucket rain gauge | MISOL WH-SP-RG | [Search](https://www.amazon.fr/s?k=WH-SP-RG) | [Search](https://www.aliexpress.com/wholesale?SearchText=WH-SP-RG) |
| Temperature and humidity | DHT22 / AM2302 (3-pin module) | [Search](https://www.amazon.fr/s?k=DHT22+module) | [Search](https://www.aliexpress.com/wholesale?SearchText=DHT22+module) |
| Complete passive weather sensor kit | MISOL MS-WH-SP-WS02 | [Search](https://www.amazon.fr/s?k=MS-WH-SP-WS02) | [Search](https://www.aliexpress.com/wholesale?SearchText=MS-WH-SP-WS02) |

These are sourcing references, not a guarantee of compatibility or availability. Check connector pinout, passive reed-switch outputs, wind vane resistance values and calibration before purchase. The V7 firmware counts both stable rain gauge transitions for the modified original gauge; a standard momentary-contact replacement may require a different counting mode to avoid double counting. Verify that the DHT22 module includes a data pull-up or provide one if required.

## Firmware installation

1. Install Arduino IDE and the ESP32 Arduino board package with ESP32-C6 support.
2. Install PubSubClient, Adafruit DHT sensor library and Adafruit Unified Sensor.
3. Open [Meteo_C6_V7.ino](firmware/Meteo_C6_V7/Meteo_C6_V7.ino), select the appropriate ESP32-C6 board and upload over USB.
4. Connect to the initial access point `Meteo-C6-Setup` (default password: `Meteo-C6-Setup`). Open `http://192.168.4.1/` if the portal does not appear.
5. Configure Wi-Fi and MQTT settings, then access the device at its assigned local IP address.

The original V7 firmware is preserved. Its introductory wiring comments differ from the documented physical build; follow the hardware documentation for external components.

## Sensor processing

The wind conversion factor is 2.4 km/h per pulse per second. The resistive wind vane uses a 10 kΩ divider and 16 nominal resistance values. Rainfall is configured at 0.3 mm per stable bucket transition. Both contact edges are counted on this particular modified rain gauge; other gauges may require different edge handling and calibration. The rainfall counter is saved every five minutes.

## Home Assistant

Enable the MQTT integration and configure the device to use the same broker. See [MQTT integration](home-assistant/README.md) for topics and discovered measurements.

## Security

Use only on a trusted local network. The current web configuration and OTA mechanisms are not authenticated. Do not expose the device directly to the Internet. Change the default setup password before deployment where appropriate.

## Documentation

- [Hardware and wiring](hardware/README.md)
- [MQTT and Home Assistant](home-assistant/README.md)
- [Sensor reference notes](docs/README.md)

## Project status

Firmware V7, based on a real outdoor installation. This repository documents the existing build.

## License

MIT — see [LICENSE](LICENSE).

## Support

If you find this project useful, consider giving it a star on GitHub. Feedback and contributions are welcome.
