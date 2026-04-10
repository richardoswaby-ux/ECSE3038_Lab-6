#include <Arduino.h>
#include <WiFi.h>
#include <WiFiClientSecure.h>
#include <HTTPClient.h>
#include <ArduinoJson.h>
#include "env.h" 

// ====================================================================
// PHYSICAL HARDWARE WIRING & PIN ASSIGNMENTS
// ====================================================================
const int LED_PIN = 2;       // Actuator: Built-in LED for Downlink
const int SENSOR_PIN = 34;   // LM35 VOUT connected to ADC1 

// ALIGNMENT FIX: Physical LM35 Power Routing
// LM35 VCC (Pin 1)  -> ESP32 VIN or 5V (4.0V minimum required, do not use 3.3V)
// LM35 VOUT (Pin 2) -> ESP32 GPIO 34 
// LM35 GND (Pin 3)  -> ESP32 GND

unsigned long previousMillis = 0;
const long interval = 5000;  // Poll the server every 5 seconds

void setup() {
    Serial.begin(115200);
    pinMode(LED_PIN, OUTPUT);
    
   
    Serial.print("Connecting to physical Wi-Fi");
    
    
    WiFi.begin(WIFI_SSID, WIFI_PASS);  
    
    int connectionAttempts = 0;
    while (WiFi.status() != WL_CONNECTED && connectionAttempts < 20) {
        delay(500);
        Serial.print(".");
        connectionAttempts++;
    }
    
    if (WiFi.status() == WL_CONNECTED) {
        Serial.println("\nConnected! IP: " + WiFi.localIP().toString());
    } else {
        Serial.println("\nWi-Fi timeout. Booting in offline mode.");
    }
}

void loop() {
    unsigned long currentMillis = millis();

    // 1. Enterprise Wi-Fi Reconnection Guard
    if (WiFi.status() != WL_CONNECTED) {
        if (currentMillis - previousMillis >= interval) {
            previousMillis = currentMillis;
            Serial.println("Network dropped. Attempting to reconnect...");
            WiFi.disconnect();
            WiFi.reconnect();
        }
        return; // Safely abort the HTTP requests until reconnected
    }

    // Non-Blocking Execution Gate
    if (currentMillis - previousMillis >= interval) {
        previousMillis = currentMillis;

        // ====================================================================
        // 1. HARDWARE LAYER: LM35 ACQUISITION & FILTERING
        // ====================================================================
        long sum = 0;
        for (int i = 0; i < 20; i++) {
            sum += analogRead(SENSOR_PIN);
            delay(2); 
        }
        float smoothed_raw = sum / 20.0f;
        
        float millivolts = (smoothed_raw / 4095.0f) * 3300.0f;
        float tempC = millivolts / 10.0f;
        
        Serial.printf("LM35 Temp: %.2f C\n", tempC); // Rubric Requirement: Print temp

        // ====================================================================
      
        WiFiClientSecure secureClient;
        secureClient.setInsecure(); // Bypass SSL certificate validation for lab testing

        // ====================================================================
        // 2. DOWNLINK: HTTP GET LOGIC (/api/light)
      
        HTTPClient httpGet;
        httpGet.begin(secureClient, String(SERVER_BASE_URL) + "/api/light");
        httpGet.addHeader("api-key", API_KEY);
        
        int getResponseCode = httpGet.GET();
        
        // Rubric Requirement: Print HTTP response codes to serial monitor
        Serial.printf("Downlink Sync Status: %d\n", getResponseCode);
        
        // Validate successful HTTP communication
        if (getResponseCode == 200) {
            String payload = httpGet.getString();
            JsonDocument doc;
            DeserializationError error = deserializeJson(doc, payload);
        
            // Validate JSON structural integrity
            if (!error) {
                bool isLightOn = doc["light"];
                digitalWrite(LED_PIN, isLightOn ? HIGH : LOW);
        
                
                Serial.printf("Cloud Switch State: %s\n", isLightOn ? "ON" : "OFF");
            } else {
                Serial.printf("Downlink Error: JSON Deserialization failed - %s\n", error.c_str());
            }
        } else {
            
            Serial.printf("Downlink Error: HTTP GET failed. Code: %d - %s\n", getResponseCode, httpGet.errorToString(getResponseCode).c_str());
        }
        
        httpGet.end(); 
        
        
        // 3. UPLINK: HTTP PUT LOGIC (/api/temp)
        
        
      
        if (WiFi.status() != WL_CONNECTED) {
            Serial.println("Uplink Error: Network dropped mid-cycle. Aborting PUT request.");
            return;
        }  
        
        JsonDocument putDoc;
        putDoc["temp"] = tempC; 
        
        String putPayload;
        serializeJson(putDoc, putPayload);
        
        
        Serial.print("Transmitting Payload: ");
        Serial.println(putPayload);
        
        HTTPClient httpPut;
        httpPut.begin(secureClient, String(SERVER_BASE_URL) + "/api/temp");
        httpPut.addHeader("api-key", API_KEY);
        httpPut.addHeader("Content-Type", "application/json");
        
        int putResponseCode = httpPut.PUT(putPayload);
        
        
        Serial.printf("Uplink Sync Status: %d\n\n", putResponseCode);
        
        // Validate RESTful PUT update constraint (200 OK or 204 No Content)
        if (putResponseCode == 200 || putResponseCode == 204) {
            Serial.println("Dashboard successfully updated.");
        } else if (putResponseCode < 0) {
            // FIX: Translate negative internal ESP32 network codes into human-readable strings
            Serial.printf("Uplink Error: HTTP PUT failed. Code: %d - %s\n",
                           putResponseCode, httpPut.errorToString(putResponseCode).c_str());
        } else {
            // Catches 400/500 level server errors
            Serial.printf("Warning: Data contract violation. Payload rejected! Status: %d\n", putResponseCode);
        }
        
        httpPut.end(); 
    }
}