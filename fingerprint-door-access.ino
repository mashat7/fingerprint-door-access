/*
  =========================================================================
  PARMAK İZİ İLE KAPI GEÇİŞ KONTROL SİSTEMİ (WiFi Loglu)
  FINGERPRINT-BASED DOOR ACCESS CONTROL SYSTEM (WiFi Logging)
  =========================================================================

  TR: AS608 parmak izi sensörüyle kişiyi tanır, kapıyı 2 saniye açar,
      kişinin içeride/dışarıda olma durumunu takip eder (GİRİŞ/ÇIKIŞ) ve
      WiFi varsa bunu bir web adresine (Google Apps Script vb.) loglar.
      WiFi yoksa sistem yine çalışır, sadece loglama atlanır.

  EN: Recognizes a person via the AS608 fingerprint sensor, unlocks the
      door for 2 seconds, tracks whether the person is inside/outside
      (ENTRY/EXIT), and logs this to a web endpoint (Google Apps Script
      etc.) if WiFi is available. Without WiFi the system still works,
      logging is just skipped.
  =========================================================================
*/

#include <WiFi.h>
#include <HTTPClient.h>
#include <Adafruit_Fingerprint.h>
#include <time.h>

// ===== PİNLER / PINS =====
#define KAPI_PIN 25          // TR: Kapı kilidi rölesi   EN: Door lock relay
#define KAPI_ACIK_SURE 2000  // TR: Kapının açık kalma süresi (ms)   EN: Door open duration (ms)
#define FP_RX 16             // TR: Parmak izi sensörü RX   EN: Fingerprint sensor RX
#define FP_TX 17             // TR: Parmak izi sensörü TX   EN: Fingerprint sensor TX

// ===== WIFI / SUNUCU AYARLARI / WIFI / SERVER SETTINGS =====
// TR: Boş bırakılmış, kullanılmadan önce doldurulması gerekiyor.
// EN: Left empty, must be filled in before use.
const char* WIFI_SSID  = "";
const char* WIFI_PASS  = "";
const char* SCRIPT_URL = "";

HardwareSerial mySerial(2); // TR: Sensörle haberleşen donanımsal seri port  EN: Hardware serial port that talks to the sensor
Adafruit_Fingerprint finger = Adafruit_Fingerprint(&mySerial);

bool inside[128];  // TR: Her ID için içeride/dışarıda durumu   EN: Inside/outside state per ID
bool wifiOK = false; // TR: WiFi bağlantısı başarılı mı?   EN: Is WiFi connected?

String isimler[] = {}; // TR: İsim listesi — henüz doldurulmamış   EN: Name list — not yet filled in

// TR: Kapıyı açar, bekler, kapatır (röle aktif-LOW).
// EN: Opens the door, waits, closes it (active-LOW relay).
void kapiyiAc() {
  Serial.println("🔓 KAPI ACILIYOR");
  digitalWrite(KAPI_PIN, LOW);
  delay(KAPI_ACIK_SURE);
  digitalWrite(KAPI_PIN, HIGH);
  Serial.println("🔒 KAPI KAPANDI");
}

// TR: Giriş/çıkış bilgisini web adresine GET isteğiyle gönderir.
// EN: Sends the entry/exit info to the web endpoint via a GET request.
void sendLog(int id, const String& islem) {
  if (!wifiOK) {
    Serial.println("WiFi yok, log atlanıyor"); // No WiFi, skipping log
    return;
  }

  HTTPClient http;
  String url = String(SCRIPT_URL) +
               "?id=" + String(id) +
               "&islem=" + islem;

  http.begin(url);
  http.setFollowRedirects(HTTPC_STRICT_FOLLOW_REDIRECTS);
  int code = http.GET();

  if (code == 200) {
    Serial.println("LOG yazildi ✅"); // Log written
  } else {
    Serial.print("LOG hatasi ❌ Kod: "); // Log error, code:
    Serial.println(code);
  }
  http.end();
}

void setup() {
  Serial.begin(115200);

  pinMode(KAPI_PIN, OUTPUT);
  digitalWrite(KAPI_PIN, HIGH); // TR: Kapı başlangıçta kilitli  EN: Door starts locked

  // TR: WiFi'ye bağlanmayı 15 saniye dener, olmazsa offline devam eder.
  // EN: Tries to connect to WiFi for 15 seconds, continues offline if not.
  Serial.print("WiFi baglaniyor");
  WiFi.begin(WIFI_SSID, WIFI_PASS);

  unsigned long start = millis();
  while (WiFi.status() != WL_CONNECTED && millis() - start < 15000) {
    delay(500);
    Serial.print(".");
  }
  Serial.println();

  if (WiFi.status() == WL_CONNECTED) {
    wifiOK = true;
    Serial.println("WiFi OK ✅");

    // TR: NTP ile saat senkronizasyonu (UTC+3, Türkiye saati).
    // EN: Time sync via NTP (UTC+3, Turkey time).
    configTime(3 * 3600, 0, "pool.ntp.org", "time.nist.gov");
    Serial.print("Saat senkronize ediliyor"); // Syncing time
    struct tm timeinfo;
    while (!getLocalTime(&timeinfo)) {
      delay(500);
      Serial.print(".");
    }
    Serial.println();
    Serial.println("Saat OK ✅");
  } else {
    Serial.println("WiFi YOK (offline mod)"); // No WiFi (offline mode)
  }

  // TR: Parmak izi sensörünü başlatır, hazır olana kadar bekler.
  // EN: Initializes the fingerprint sensor, waits until it's ready.
  mySerial.begin(57600, SERIAL_8N1, FP_RX, FP_TX);
  finger.begin(57600);

  Serial.println("AS608 baslatiliyor..."); // Initializing AS608...
  while (!finger.verifyPassword()) {
    Serial.println("AS608 bekleniyor..."); // Waiting for AS608...
    delay(500);
  }

  Serial.println("AS608 HAZIR ✅");
  Serial.println("Parmagini okut..."); // Scan your finger...
}

void loop() {
  uint8_t p;

  // TR: Parmak algılanana kadar bekler.
  // EN: Waits until a finger is detected.
  do {
    p = finger.getImage();
  } while (p == FINGERPRINT_NOFINGER);

  if (p != FINGERPRINT_OK) return;
  if (finger.image2Tz(1) != FINGERPRINT_OK) return;

  // TR: Kayıtlı parmak izleri arasında arama yapar.
  // EN: Searches among enrolled fingerprints.
  if (finger.fingerFastSearch() != FINGERPRINT_OK) {
    Serial.println("❌ Tanimlanmamis parmak"); // Unrecognized fingerprint
    delay(1000);
    return;
  }

  int id = finger.fingerID;

  if (id >= 1 && id <= 127) {
    String islem;

    // TR: Kişi içerideyse şimdi çıkıyor, değilse şimdi giriyor demektir.
    // EN: If the person was inside, they're now exiting; otherwise entering.
    if (!inside[id]) {
      islem = "GIRIS"; // ENTRY
      inside[id] = true;
    } else {
      islem = "CIKIS"; // EXIT
      inside[id] = false;
    }

    Serial.print("✅ ID ");
    Serial.print(id);
    Serial.print(" (");
    Serial.print(isimler[id]);
    Serial.print(") -> ");
    Serial.println(islem);

    kapiyiAc();
    sendLog(id, islem);

    // TR: Parmak sensörden çekilene kadar bekler (tekrar okumayı önler).
    // EN: Waits until the finger is removed from the sensor (prevents re-reading).
    while (finger.getImage() != FINGERPRINT_NOFINGER) {
      delay(100);
    }
    delay(500);
  }
}