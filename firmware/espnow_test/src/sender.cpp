
#include <Arduino.h>
#include <WiFi.h>
#include <esp_now.h>
#include <esp_wifi.h>

#define WIFI_CHANNEL 1

// Receiver ESP32 MAC address
uint8_t receiverMAC[] = {
    0x68, 0xFE, 0x71,
    0x88, 0x5B, 0xBC
};

typedef struct {
    char message[32];
} Message;

Message data;

unsigned long lastSendTime = 0;
const unsigned long SEND_INTERVAL = 3000;

// Arduino-ESP32 3.3.12 callback signature
void onDataSent(const wifi_tx_info_t *tx_info,
                esp_now_send_status_t status) {
    Serial.print("Send status: ");
    Serial.println(
        status == ESP_NOW_SEND_SUCCESS ? "Success" : "Failed"
    );
}

void setup() {
    Serial.begin(115200);
    delay(1000);

    WiFi.mode(WIFI_STA);
    WiFi.disconnect();

    esp_wifi_set_channel(WIFI_CHANNEL, WIFI_SECOND_CHAN_NONE);

    if (esp_now_init() != ESP_OK) {
        Serial.println("ESP-NOW initialization failed!");
        return;
    }

    esp_now_register_send_cb(onDataSent);

    // Register receiver as a peer
    esp_now_peer_info_t peerInfo = {};

    memcpy(peerInfo.peer_addr, receiverMAC, 6);
    peerInfo.channel = WIFI_CHANNEL;
    peerInfo.encrypt = false;

    if (esp_now_add_peer(&peerInfo) != ESP_OK) {
        Serial.println("Failed to add receiver!");
        return;
    }

    strcpy(data.message, "HELLO");

    Serial.println("ESP-NOW Sender Ready!");
}

void loop() {
    if (millis() - lastSendTime >= SEND_INTERVAL) {
        lastSendTime = millis();

        Serial.println("Sending: HELLO");

        esp_err_t result = esp_now_send(
            receiverMAC,
            (uint8_t *)&data,
            sizeof(data)
        );

        if (result != ESP_OK) {
            Serial.println("Send request failed!");
        }
    }
}
