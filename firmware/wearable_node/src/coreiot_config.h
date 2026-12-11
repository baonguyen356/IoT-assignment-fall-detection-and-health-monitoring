#pragma once
// CoreIOT connection defaults. Fill in YOUR device access token (Devices -> your device -> Details -> Copy access token).
// Never commit a real token to GitHub or paste it in chat. The Settings page can also override these at run time.
#define COREIOT_HOST   "app.coreiot.io"
#define COREIOT_PORT   1883
#define COREIOT_TOKEN  ""                 // <-- paste your device access token between the quotes

#define TELEMETRY_TOPIC      "v1/devices/me/telemetry"
#define PUBLISH_PERIOD_MS    5000UL       // periodic telemetry (a fall is sent immediately)
#define MQTT_BACKOFF_MIN_MS  1000UL
#define MQTT_BACKOFF_MAX_MS  60000UL
