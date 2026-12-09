# Hardware

The outdoor sensor assembly and mounting hardware were recovered from an old DKW / MISOL weather station after its 433 MHz wireless communication failed. The original radio electronics were replaced by the ESP32-C6 controller.

## Wiring

![Wiring diagram](wiring.svg)

| Pin | Connection | External components |
|---|---|---|
| GPIO0 | Wind vane to GND | 10 kΩ to 3.3 V |
| GPIO2 | Anemometer contact to GND | 4.7 kΩ to 3.3 V |
| GPIO3 | Rain gauge contact to GND | 4.7 kΩ to 3.3 V; 100 nF to GND |
| GPIO4 | DHT22 module VCC | 100 nF across VCC/GND at sensor |
| GPIO5 | DHT22 DATA | No additional external pull-up |
| GND | Common ground | — |
| USB-C | 5 V USB supply | — |

4.7 kΩ is the recommended reproduction value; installed resistor values could not be verified. The DHT22 module may include its own pull-up; verify the module before reproducing the circuit. The local capacitor is assumed to be across its supply. Verify GPIO current requirements before powering a different sensor module. Never apply 5 V to GPIO pins.

The firmware also enables internal pull-ups on GPIO2 and GPIO3. The original source comments do not reflect all external components. Sensor cables are approximately 3 m long. Verify modular connector pin assignments with a meter before connecting.

## Installation photographs

### Temperature Humidity Sensor

<img src="../images/temperature-humidity-sensor.jpg" width="420" alt="temperature-humidity-sensor">

### Wind Vane

<img src="../images/wind-vane.jpg" width="420" alt="wind-vane">

### Anemometer

<img src="../images/anemometer.jpg" width="420" alt="anemometer">

### Sensor Housing

<img src="../images/sensor-housing.jpg" width="420" alt="sensor-housing">

### Radiation Shield

<img src="../images/radiation-shield.jpg" width="420" alt="radiation-shield">

### Weather Station

<img src="../images/weather-station.jpg" width="420" alt="weather-station">

### Esp32 C6 Controller

<img src="../images/esp32-c6-controller.jpg" width="420" alt="esp32-c6-controller">
