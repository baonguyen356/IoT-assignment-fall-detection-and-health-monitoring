# Tasmota I2C sensor node (T01, 0.5 pt)
Goal: a spare ESP32 running **Tasmota** with an I2C sensor (SHT30 / BME280 are supported) sending room temperature/humidity to CoreIOT.
1. Flash Tasmota (use the web installer at tasmota.github.io/install, ESP32 build).
2. Configure -> Configure Module -> set I2C SDA/SCL GPIOs. Console should show the sensor in `Status 10`.
3. Configure -> MQTT: host + port of CoreIOT, user = device access token.
4. Challenge for you: Tasmota publishes to its own topics, but CoreIOT wants `v1/devices/me/telemetry` with a flat JSON.
   Look into Tasmota **Rules** (`Rule1 ON Tele-SHT3X#Temperature DO Publish ... ENDON`) or `SetOption` JSON formatting.
Evidence for the report: screenshot of Tasmota sensor page + CoreIOT latest telemetry.
