# Home Assistant MQTT integration

Configure the MQTT integration in Home Assistant and enter the same broker settings in the station web configuration. Discovery is automatic.

- State: `meteo_c6/state`
- Availability: `meteo_c6/availability`
- Discovery: `homeassistant/sensor/meteo_c6/<key>/config`

| JSON key | Measurement |
|---|---|
| wind_kmh | Wind speed |
| wind_average_10min_kmh | Average wind speed |
| wind_gust_3s_kmh | 3-second gust |
| wind_gust_peak_kmh | 10-minute peak gust |
| temperature_c | Temperature |
| humidity_pct | Humidity |
| rain_total_mm | Cumulative rainfall |
| wind_direction_deg | Wind direction |
| wind_direction_cardinal | Compass direction |
| vane_resistance_ohms | Vane resistance |

Actual entity IDs depend on the Home Assistant installation. No manual YAML is required for discovery. The local JSON endpoint is `/api/status`.
