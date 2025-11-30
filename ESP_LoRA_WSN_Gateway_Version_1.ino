#include <WiFi.h>
#include <PubSubClient.h>
#include <SPI.h>
#include <LoRa.h>

// ===================== WIFI + MQTT =====================
const char* ssid = "Wifi_for_esp32";
const char* password = "123456789";

const char* mqtt_server = "demo.thingsboard.io";
const int mqtt_port = 1883;

WiFiClient espClient;
PubSubClient client(espClient);

// ===================== NODE STRUCT =====================
typedef struct {
  int id;
  float temperature;
  float humidity;
  float soil;
  bool received;
  const char* token;
} Node;

// ===================== NODE LIST =====================
Node nodes[] = {
  {1, 0,0,0,false, "FDxdurpOltHZcwzozd6e"},
  {2, 0,0,0,false, "RQuEFXGAv0Y9qzBVKd48"}
};

const int NODE_COUNT = sizeof(nodes)/sizeof(nodes[0]);

// ===================== LORA PINS =====================
#define LORA_SCK   18
#define LORA_MISO  23
#define LORA_MOSI  19
#define LORA_SS    5
#define LORA_RST   14
#define LORA_DIO0  26

// ===================== FSM =====================
int currentNode = 0;
unsigned long waitStart = 0;
const unsigned long TIMEOUT = 2000; // 2 giây timeout
const int MAX_RETRY = 2;
int retryCount = 0;

// ===================== MQTT =====================
bool connectMQTT(const char* token)
{
  if (client.connected()) client.disconnect();

  Serial.print("MQTT connect (token as clientID): ");
  Serial.println(token);

  if (client.connect(token, token, "")) {
    Serial.println("MQTT OK");
    return true;
  }

  Serial.print("MQTT ERROR rc=");
  Serial.println(client.state());
  return false;
}

void sendTelemetry(Node &n)
{
  if (!connectMQTT(n.token)) return;

  String payload = "{";
  payload += "\"temperature\":" + String(n.temperature) + ",";
  payload += "\"humidity\":"    + String(n.humidity) + ",";
  payload += "\"soil\":"        + String(n.soil);
  payload += "}";

  client.publish("v1/devices/me/telemetry", payload.c_str());

  Serial.print("Sent TB (Node ");
  Serial.print(n.id);
  Serial.print("): ");
  Serial.println(payload);
}

// ===================== SEND REQUEST =====================
void sendRequest(int nodeID){
  String req = "REQ_" + String(nodeID);
  LoRa.beginPacket();
  LoRa.print(req);
  LoRa.endPacket();
  Serial.print("[Gateway] Request sent to Node ");
  Serial.println(nodeID);
}

// ===================== SETUP =====================
void setup() {
  Serial.begin(115200);

  // Wifi
  WiFi.begin(ssid, password);
  while (WiFi.status() != WL_CONNECTED) {
    delay(200);
    Serial.print(".");
  }
  Serial.println("\nWiFi OK");
  client.setServer(mqtt_server, mqtt_port);

  // LoRa init
  SPI.begin(LORA_SCK, LORA_MISO, LORA_MOSI, LORA_SS);
  LoRa.setPins(LORA_SS, LORA_RST, LORA_DIO0);

  if (!LoRa.begin(433E6)) {
    Serial.println("LoRa init failed!");
    while (1);
  }

  Serial.println("LoRa Gateway started!");
}

// ===================== LOOP =====================
void loop() {
  unsigned long now = millis();

  // 1. Nếu node chưa gửi dữ liệu và timeout → gửi request
  if(currentNode < NODE_COUNT){
    if(waitStart == 0 || now - waitStart > TIMEOUT){
      if(retryCount <= MAX_RETRY){
        sendRequest(nodes[currentNode].id);
        waitStart = now;
        retryCount++;
      } else {
        Serial.print("[Gateway] Node ");
        Serial.print(nodes[currentNode].id);
        Serial.println(" timeout, skip to next node.");
        // Chuyển node tiếp theo
        currentNode++;
        waitStart = 0;
        retryCount = 0;
      }
    }
  }

  // 2. Nhận packet
  int packetSize = LoRa.parsePacket();
  if(packetSize){
    String payload = "";
    while(LoRa.available()) payload += (char)LoRa.read();

    Serial.print("[Gateway] Received: "); Serial.println(payload);

    // Parse payload: "ID:2;TEMP:28.5;HUM:55.0;SOIL:30.0"
    int idIndex = payload.indexOf("ID:");
    int tempIndex = payload.indexOf(";TEMP:");
    int humIndex  = payload.indexOf(";HUM:");
    int soilIndex = payload.indexOf(";SOIL:");

    if(idIndex != -1 && tempIndex != -1 && humIndex != -1 && soilIndex != -1){
      int nodeID = payload.substring(idIndex+3,tempIndex).toInt();
      float temp = payload.substring(tempIndex+6,humIndex).toFloat();
      float hum  = payload.substring(humIndex+5,soilIndex).toFloat();
      float soil = payload.substring(soilIndex+6).toFloat();

      for(int i=0;i<NODE_COUNT;i++){
        if(nodes[i].id == nodeID){
          nodes[i].temperature = temp;
          nodes[i].humidity = hum;
          nodes[i].soil = soil;
          nodes[i].received = true;
          sendTelemetry(nodes[i]);

          Serial.print("[Gateway] Data received from Node "); 
          Serial.println(nodeID);

          // Chuyển node tiếp theo
          currentNode++;
          waitStart = 0;
          retryCount = 0;
          break;
        }
      }
    }
  }

  // 3. Khi tất cả node xong → reset chu kỳ 5 phút
  static unsigned long lastCycle = 0;
  if(now - lastCycle > 300000){ // 5 phút
    lastCycle = now;
    currentNode = 0;
    retryCount = 0;
    waitStart = 0;
    for(int i=0;i<NODE_COUNT;i++) nodes[i].received = false;
    Serial.println("\n=== START NEW CYCLE ===\n");
  }
}
