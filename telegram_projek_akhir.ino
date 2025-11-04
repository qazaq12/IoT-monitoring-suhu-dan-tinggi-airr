#include <WiFi.h>
#include <WiFiClientSecure.h>
#include <UniversalTelegramBot.h>
#include <ArduinoJson.h>
#include <LiquidCrystal_I2C.h>
#include <DHT.h>
#include <PubSubClient.h> // MQTT

// ==================== Konfigurasi Sensor ====================
#define PIN_TRIG 25
#define PIN_ECHO 26
#define PIN_DHT 13
#define DHTTYPE DHT11

const char* mqtt_server = "broker.emqx.io";
const char* TOPIC_KONEKSI = "info/koeksi";
const char* TOPIC_DHT = "info/dht";
const char* TOPIC_JARAK = "info/jarak";
const char* TOPIC_RELAY1 = "info/relay1";
const char* TOPIC_RELAY2 = "info/relay2";
const char* TOPIC_JSON = "info/status";

int intervalPengiriman = 3; // detik

float jarak = 0;
float suhu = 0;
float kelembapan = 0;

DHT dht(PIN_DHT, DHTTYPE);
LiquidCrystal_I2C lcd(0x27, 16, 2);

// ==================== Konfigurasi Relay ====================
#define RELAY1 33
#define RELAY2 32

// ==================== Konfigurasi WiFi & Telegram ====================
const char* ssid = "kocak";
const char* password = "1sampai10";

#define BOT_TOKEN "8103294205:AAGMC7MRWdHz5Y_brFXAdka8ol1KS-qauOU"
String chat_id = "1243727539";

WiFiClientSecure client;       // secure untuk Telegram
WiFiClient espClient;          // untuk MQTT
UniversalTelegramBot bot(BOT_TOKEN, client);
PubSubClient mqttClient(espClient);

// ==================== Variabel Global ====================
unsigned long lastCheck = 0;
const int checkInterval = 2000;

unsigned long lastSensor = 0;
unsigned long lastPublish = 0;

// Mode operasi: true = otomatis, false = manual
bool modeOtomatis = true; // default otomatis sesuai permintaan

// untuk mencegah spam notifikasi
bool sudahKirimPeringatanSuhu = false;
bool sudahKirimPeringatanAir = false;

// ==================== Fungsi Pembacaan Sensor Ultrasonic ====================
float bacaUltrasonic() {
  digitalWrite(PIN_TRIG, LOW);
  delayMicroseconds(2);
  digitalWrite(PIN_TRIG, HIGH);
  delayMicroseconds(10);
  digitalWrite(PIN_TRIG, LOW);

  long duration = pulseIn(PIN_ECHO, HIGH, 30000);
  float distance = duration * 0.034 / 2.0;
  if (duration == 0 || distance > 400) return -1;
  return distance;
}

// ==================== Fungsi Tampilan LCD ====================
void tampilkanLCD() {
  lcd.clear();
  lcd.setCursor(0, 0);
  lcd.print("S:");
  lcd.print((int)suhu);
  lcd.print("C ");
  lcd.print("H:");
  lcd.print((int)kelembapan);
  lcd.print("%");

  lcd.setCursor(0, 1);
  lcd.print("CM:");
  if (jarak > 0) lcd.print((int)jarak);
  else lcd.print("Err");
  lcd.print(" R1:");
  lcd.print(digitalRead(RELAY1) == LOW ? "1 " : "0");
  lcd.print("R2:");
  lcd.print(digitalRead(RELAY2) == LOW ? "1" : "0");
}

// ==================== Fungsi Kirim Menu Utama ====================
void kirimMenuUtama(String chat_id_rcv) {
  String menu = "\n📡 /info - Info koneksi\n";
  menu += "🌡️ /suhu - Cek suhu & kelembapan\n";
  menu += "📏 /jarak - Cek jarak ultrasonic\n";
  menu += "⚙️ /relay - Kontrol relay\n";
  menu += "🔀 /mode_auto - Mode otomatis\n";
  menu += "🔀 /mode_manual - Mode manual\n";
  menu += "📊 /status - Lihat semua status";
  bot.sendMessage(chat_id_rcv, menu, "");
}

// ==================== Fungsi MQTT ====================
void mqttSetup() {
  mqttClient.setServer(mqtt_server, 1883);
}

bool mqttReconnect() {
  if (mqttClient.connected()) return true;
  String clientId = "ESP32Client-";
  clientId += String((uint32_t)ESP.getEfuseMac(), HEX);
  Serial.print("Menghubungkan ke MQTT...");
  if (mqttClient.connect(clientId.c_str())) {
    Serial.println(" connected");
    // publish initial connection info (retained)
    String payload = "ESP32 connected: ";
    payload += WiFi.localIP().toString();
    mqttClient.publish(TOPIC_KONEKSI, payload.c_str(), true);
    return true;
  } else {
    Serial.print(" failed, rc=");
    Serial.print(mqttClient.state());
    Serial.println(" retry later");
    return false;
  }
}

void publishData() {
  if (!mqttReconnect()) return;

  // DHT JSON
  StaticJsonDocument<128> dhtDoc;
  dhtDoc["suhu"] = suhu;
  dhtDoc["kelembapan"] = kelembapan;
  char dhtBuffer[128];
  size_t dhtLen = serializeJson(dhtDoc, dhtBuffer);
  mqttClient.publish(TOPIC_DHT, dhtBuffer, dhtLen);

  // Jarak JSON
  StaticJsonDocument<64> jarakDoc;
  if (jarak > 0) jarakDoc["jarak_cm"] = jarak;
  else jarakDoc["jarak_cm"] = "error";
  char jarakBuffer[64];
  size_t jarakLen = serializeJson(jarakDoc, jarakBuffer);
  mqttClient.publish(TOPIC_JARAK, jarakBuffer, jarakLen);

  // Relay1 JSON
  StaticJsonDocument<64> relay1Doc;
  relay1Doc["relay1"] = (digitalRead(RELAY1) == LOW ? "ON" : "OFF");
  char relay1Buffer[64];
  size_t relay1Len = serializeJson(relay1Doc, relay1Buffer);
  mqttClient.publish(TOPIC_RELAY1, relay1Buffer, relay1Len);

  // Relay2 JSON
  StaticJsonDocument<64> relay2Doc;
  relay2Doc["relay2"] = (digitalRead(RELAY2) == LOW ? "ON" : "OFF");
  char relay2Buffer[64];
  size_t relay2Len = serializeJson(relay2Doc, relay2Buffer);
  mqttClient.publish(TOPIC_RELAY2, relay2Buffer, relay2Len);

  // Gabungan JSON (status) termasuk mode
  StaticJsonDocument<256> doc;
  doc["suhu"] = suhu;
  doc["kelembapan"] = kelembapan;
  if (jarak > 0) doc["jarak_cm"] = jarak;
  else doc["jarak_cm"] = "error";
  doc["relay1"] = (digitalRead(RELAY1) == LOW ? "ON" : "OFF");
  doc["relay2"] = (digitalRead(RELAY2) == LOW ? "ON" : "OFF");
  doc["mode"] = modeOtomatis ? "otomatis" : "manual";
  char buffer[256];
  size_t n = serializeJson(doc, buffer);
  mqttClient.publish(TOPIC_JSON, buffer, n);
}

// ==================== Setup ====================
void setup() {
  Serial.begin(115200);

  // sensor & pin
  dht.begin();
  pinMode(PIN_TRIG, OUTPUT);
  pinMode(PIN_ECHO, INPUT);
  pinMode(RELAY1, OUTPUT);
  pinMode(RELAY2, OUTPUT);
  digitalWrite(RELAY1, HIGH); // default OFF (HIGH)
  digitalWrite(RELAY2, HIGH);

  // LCD
  lcd.init();
  lcd.backlight();
  lcd.setCursor(0, 0);
  lcd.print("Menghubungkan WiFi");
  lcd.setCursor(0, 1);
  lcd.print("Tunggu...");

  // WiFi
  WiFi.begin(ssid, password);
  Serial.print("Menghubungkan ke WiFi");
  while (WiFi.status() != WL_CONNECTED) {
    delay(500);
    Serial.print(".");
  }
  Serial.println("\n✅ WiFi Terhubung!");
  Serial.println(WiFi.localIP());

  // Telegram
  client.setInsecure();
  bot.sendMessage(chat_id, "🤖 ESP32 IoT Sistem Online!\nKetik /start untuk melihat menu.", "");

  // MQTT
  mqttSetup();

  // initial LCD
  lcd.clear();
  lcd.setCursor(0, 0);
  lcd.print("WiFi: OK");
  lcd.setCursor(0, 1);
  lcd.print(WiFi.localIP());
  delay(2000);
  tampilkanLCD();

  lastPublish = millis();
}

// ==================== Loop ====================
void loop() {
  unsigned long now = millis();

  // MQTT loop / reconnect
  if (mqttClient.connected()) {
    mqttClient.loop();
  } else {
    static unsigned long lastMqttAttempt = 0;
    if (now - lastMqttAttempt > 2000) {
      mqttReconnect();
      lastMqttAttempt = now;
    }
  }

  // Baca sensor tiap 1s
  if (now - lastSensor >= 1000) {
    jarak = bacaUltrasonic();
    suhu = dht.readTemperature();
    kelembapan = dht.readHumidity();

    Serial.println("====================");
    Serial.print("Suhu: "); Serial.println(suhu);
    Serial.print("Kelembapan: "); Serial.println(kelembapan);
    Serial.print("Jarak: "); Serial.println(jarak);

    // Hanya jalankan logika otomatis jika modeOtomatis == true
    if (modeOtomatis) {
      // Relay1 berdasarkan jarak
      if (jarak > 7) {
        digitalWrite(RELAY1, LOW);
        Serial.println("💧 Drum kosong - Relay 1 ON");
      } else if (jarak < 5) {
        digitalWrite(RELAY1, HIGH);
        Serial.println("🛑 Drum penuh - Relay 1 OFF");
      }

      // Relay2 berdasarkan suhu
      if (suhu > 28) {
        digitalWrite(RELAY2, LOW);
        Serial.println("🌡️ Suhu tinggi (>28°C) - Relay 2 ON");
      } else {
        digitalWrite(RELAY2, HIGH);
        Serial.println("🌡️ Suhu normal (<=28°C) - Relay 2 OFF");
      }
    } else {
      // mode manual -> jangan ubah relay di sini (relay dikendalikan lewat Telegram)
      Serial.println("Mode MANUAL aktif - sensor tidak mengubah relay");
    }

    // Notifikasi otomatis (tetap jalan meskipun mode manual)
    if (suhu > 30 && !sudahKirimPeringatanSuhu) {
      String pesan = "⚠️ *Peringatan!* Suhu sekarang di atas 30°C!\n";
      pesan += "🌡️ Suhu terukur: " + String(suhu, 1) + "°C\n";
      pesan += "Segera cek sistem pendingin atau misting 💨";
      bot.sendMessage(chat_id, pesan, "Markdown");
      kirimMenuUtama(chat_id);
      sudahKirimPeringatanSuhu = true;
      // publish status segera
      publishData();
    } else if (suhu <= 30) {
      sudahKirimPeringatanSuhu = false;
    }

    if (jarak > 15 && !sudahKirimPeringatanAir) {
      String pesan = "🚨 *Bahaya!* Air habis total!\n";
      pesan += "📏 Jarak air saat ini: " + String(jarak, 1) + " cm\n";
      pesan += "Segera isi ulang tangki 💧";
      bot.sendMessage(chat_id, pesan, "Markdown");
      kirimMenuUtama(chat_id);
      sudahKirimPeringatanAir = true;
      // publish status segera
      publishData();
    } else if (jarak <= 15) {
      sudahKirimPeringatanAir = false;
    }

    tampilkanLCD();
    lastSensor = now;
  }

  // publish data to MQTT tiap intervalPengiriman detik
  if (now - lastPublish >= (unsigned long)intervalPengiriman * 1000UL) {
    publishData();
    lastPublish = now;
  }

  // cek pesan Telegram tiap checkInterval
  if (now - lastCheck > checkInterval) {
    int numNewMessages = bot.getUpdates(bot.last_message_received + 1);
    while (numNewMessages) {
      handleNewMessages(numNewMessages);
      numNewMessages = bot.getUpdates(bot.last_message_received + 1);
    }
    lastCheck = now;
  }
}

// ==================== Fungsi Pesan Telegram ====================
void handleNewMessages(int numNewMessages) {
  for (int i = 0; i < numNewMessages; i++) {
    String chat_id_rcv = String(bot.messages[i].chat_id);
    String text = bot.messages[i].text;
    Serial.println("Pesan dari Telegram: " + text);

    if (text == "/start") {
      bot.sendMessage(chat_id_rcv, "Selamat datang di sistem IoT bro jek! 😎", "");
      kirimMenuUtama(chat_id_rcv);
    }

    else if (text == "/info") {
      String msg = "📡 ESP32 aktif dan terhubung ke WiFi:\n";
      msg += "IP: " + WiFi.localIP().toString();
      bot.sendMessage(chat_id_rcv, msg, "");
      kirimMenuUtama(chat_id_rcv);
    }

    else if (text == "/suhu") {
      bot.sendMessage(chat_id_rcv, "🌡️ Suhu: " + String(suhu, 1) + "°C\n💧 Kelembapan: " + String(kelembapan, 1) + "%", "");
      kirimMenuUtama(chat_id_rcv);
    }

    else if (text == "/jarak") {
      if (jarak > 0)
        bot.sendMessage(chat_id_rcv, "📏 Jarak terukur: " + String(jarak, 1) + " cm", "");
      else
        bot.sendMessage(chat_id_rcv, "⚠️ Sensor ultrasonic gagal membaca jarak!", "");
      kirimMenuUtama(chat_id_rcv);
    }

    else if (text == "/relay") {
      String msg = "⚙️ Kontrol Relay:\n";
      msg += "🔌 /relay1_on - Nyalakan Relay 1\n";
      msg += "🔌 /relay1_off - Matikan Relay 1\n";
      msg += "🔌 /relay2_on - Nyalakan Relay 2\n";
      msg += "🔌 /relay2_off - Matikan Relay 2";
      bot.sendMessage(chat_id_rcv, msg, "");
      kirimMenuUtama(chat_id_rcv);
    }

    // Mode control
    else if (text == "/mode_auto" || text == "/mode_oto" ) {
      modeOtomatis = true;
      String msg = "🔁 Mode diubah: OTOMATIS\nSensor akan mengontrol relay kembali.";
      bot.sendMessage(chat_id_rcv, msg, "");
      kirimMenuUtama(chat_id_rcv);
      publishData(); // update MQTT
      tampilkanLCD();
    }
    else if (text == "/mode_manual") {
      modeOtomatis = false;
      String msg = "🛠️ Mode diubah: MANUAL\nRelay sekarang dikontrol dari Telegram.";
      bot.sendMessage(chat_id_rcv, msg, "");
      kirimMenuUtama(chat_id_rcv);
      publishData(); // update MQTT
      tampilkanLCD();
    }

    else if (text == "/relay1_on") {
      digitalWrite(RELAY1, LOW);
      tampilkanLCD();
      bot.sendMessage(chat_id_rcv, "✅ Relay 1 dinyalakan!", "");
      kirimMenuUtama(chat_id_rcv);
      publishData(); // segera update MQTT
    }
    else if (text == "/relay1_off") {
      digitalWrite(RELAY1, HIGH);
      tampilkanLCD();
      bot.sendMessage(chat_id_rcv, "✅ Relay 1 dimatikan!", "");
      kirimMenuUtama(chat_id_rcv);
      publishData();
    }
    else if (text == "/relay2_on") {
      digitalWrite(RELAY2, LOW);
      tampilkanLCD();
      bot.sendMessage(chat_id_rcv, "✅ Relay 2 dinyalakan!", "");
      kirimMenuUtama(chat_id_rcv);
      publishData();
    }
    else if (text == "/relay2_off") {
      digitalWrite(RELAY2, HIGH);
      tampilkanLCD();
      bot.sendMessage(chat_id_rcv, "✅ Relay 2 dimatikan!", "");
      kirimMenuUtama(chat_id_rcv);
      publishData();
    }

    else if (text == "/status") {
      String msg = "📊 Status Sekarang:\n";
      msg += "🌡️ Suhu: " + String(suhu, 1) + "°C\n";
      msg += "💧 Kelembapan: " + String(kelembapan, 1) + "%\n";
      msg += "📏 Jarak: " + (jarak > 0 ? String(jarak, 1) + " cm\n" : "Error\n");
      msg += "Relay 1: " + String(digitalRead(RELAY1) == LOW ? "ON" : "OFF") + "\n";
      msg += "Relay 2: " + String(digitalRead(RELAY2) == LOW ? "ON" : "OFF") + "\n";
      msg += "Mode: " + String(modeOtomatis ? "OTOMATIS" : "MANUAL");
      bot.sendMessage(chat_id_rcv, msg, "");
      kirimMenuUtama(chat_id_rcv);
    }

    else {
      bot.sendMessage(chat_id_rcv, "⚠️ Perintah tidak dikenal.\nKetik /start untuk melihat menu.", "");
      kirimMenuUtama(chat_id_rcv);
    }
  }
}
