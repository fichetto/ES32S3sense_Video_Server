// ============================================
// TEST MINIMALE - Decommentare per test hardware
// ============================================
// #define MINIMAL_TEST  // Commenta questa linea per il codice completo

// DEBUG: Disabilita componenti per trovare il problema
// #define DISABLE_CAMERA    // Commenta per abilitare camera
// #define DISABLE_HX711     // Commenta per abilitare bilancia

#ifdef MINIMAL_TEST

#include <Arduino.h>

#define LED_PIN 21  // LED integrato su XIAO ESP32S3

void setup() {
    delay(3000);
    Serial.begin(115200);
    delay(1000);
    Serial.println("\n\n=== TEST MINIMALE ESP32-S3 ===");
    Serial.println("Se vedi questo, la scheda funziona!");
    pinMode(LED_PIN, OUTPUT);
}

void loop() {
    Serial.println("Blink...");
    digitalWrite(LED_PIN, HIGH);
    delay(500);
    digitalWrite(LED_PIN, LOW);
    delay(500);
}

#else
// ============================================
// CODICE COMPLETO CAT FEEDER
// ============================================
#include <WiFi.h>
#include <WebServer.h>
#include <DNSServer.h>
#include <Preferences.h>
#include "esp_camera.h"
#include <ESPmDNS.h>
#include <PubSubClient.h>
#include <HX711.h>
#include <ArduinoJson.h>
#include <time.h>

// ============================
// CONFIGURAZIONE PIN CAMERA
// ============================
#define CAM_PIN_PWDN    -1
#define CAM_PIN_RESET   -1
#define CAM_PIN_XCLK    10
#define CAM_PIN_SIOD    40
#define CAM_PIN_SIOC    39
#define CAM_PIN_D7      48
#define CAM_PIN_D6      11
#define CAM_PIN_D5      12
#define CAM_PIN_D4      14
#define CAM_PIN_D3      16
#define CAM_PIN_D2      18
#define CAM_PIN_D1      17
#define CAM_PIN_D0      15
#define CAM_PIN_VSYNC   38
#define CAM_PIN_HREF    47
#define CAM_PIN_PCLK    13

// ============================
// CONFIGURAZIONE PIN HX711 & RELAY
// ============================
// NOTA: GPIO 6-11 sono riservati per flash/PSRAM su ESP32-S3!
// Usa solo pin disponibili sul XIAO ESP32S3 Sense:
// GPIO 1, 2, 3, 4, 5, 43, 44 (dopo esclusione camera)
#define HX711_DT_PIN    2    // D0 su XIAO
#define HX711_SCK_PIN   3    // D1 su XIAO
#define RELAY_PIN       1    // D2 su XIAO (era GPIO 6 - INVALIDO!)
#define LED_STATUS_PIN  4    // D3 su XIAO

// ============================
// CONFIGURAZIONE BILANCIA
// ============================
#define WEIGHT_CALIBRATION_FACTOR  2280.0f  // Da calibrare con peso noto
#define WEIGHT_OFFSET              0.0f
#define WEIGHT_SETTLING_TIME_MS    2000     // Tempo stabilizzazione peso
#define WEIGHT_TOLERANCE_KG        0.05f    // Tolleranza variazione peso
#define WEIGHT_MIN_KG              1.0f     // Peso minimo per rilevamento gatto
#define WEIGHT_MAX_KG              10.0f    // Peso massimo valido
#define WEIGHT_SAMPLES             10       // Campioni per media

// ============================
// CONFIGURAZIONE MQTT
// ============================
#define MQTT_RECONNECT_INTERVAL_MS 5000

// Topic MQTT
#define MQTT_TOPIC_WEIGHT_RAW       "casa/gatti/mangiatoia/peso/raw"
#define MQTT_TOPIC_WEIGHT_STABLE    "casa/gatti/mangiatoia/peso/stable"
#define MQTT_TOPIC_CAT_DETECTED     "casa/gatti/mangiatoia/evento/gatto_rilevato"
#define MQTT_TOPIC_CAT_LEFT         "casa/gatti/mangiatoia/evento/gatto_partito"
#define MQTT_TOPIC_PHOTO_REQUEST    "casa/gatti/mangiatoia/foto/richiesta"
#define MQTT_TOPIC_PHOTO_DATA       "casa/gatti/mangiatoia/foto/data"
#define MQTT_TOPIC_DISPENSE_CMD     "casa/gatti/mangiatoia/erogazione/comando"
#define MQTT_TOPIC_DISPENSE_STATUS  "casa/gatti/mangiatoia/erogazione/stato"
#define MQTT_TOPIC_CONFIG_UPDATE    "casa/gatti/mangiatoia/config/update"
#define MQTT_TOPIC_STATUS           "casa/gatti/sistema/status/esp32"
#define MQTT_TOPIC_DEBUG            "casa/gatti/sistema/debug/log"

// ============================
// CONFIGURAZIONE EROGAZIONE
// ============================
#define DISPENSE_DURATION_MS        2000    // Durata attivazione relè
#define DISPENSE_COOLDOWN_MS        300000  // 5 minuti tra erogazioni stesso gatto

// ============================
// STRUTTURE DATI
// ============================
struct CatInfo {
    String id;
    String name;
    float weight_min;
    float weight_max;
    bool authorized;
    unsigned long last_fed_timestamp;
};

// Cache locale gatti (max 10)
#define MAX_CATS 10
CatInfo catDatabase[MAX_CATS];
int catCount = 0;
int catDatabaseVersion = 0;

// Stato bilancia
struct ScaleState {
    float currentWeight;
    float lastStableWeight;
    bool isStable;
    bool catPresent;
    unsigned long lastWeightChange;
    unsigned long catArrivalTime;
    String detectedCatId;
    float rawReadings[WEIGHT_SAMPLES];
    int readingIndex;
};
ScaleState scaleState = {0};

// Stato erogazione
struct DispenserState {
    bool isDispensing;
    unsigned long dispenseStartTime;
    String lastCatFed;
    unsigned long lastFeedTime;
};
DispenserState dispenserState = {0};

// ============================
// VARIABILI GLOBALI
// ============================
WebServer server(80);
DNSServer dnsServer;
Preferences preferences;
WiFiClient wifiClient;
PubSubClient mqttClient(wifiClient);
HX711 scale;

// Modalità operativa
enum DeviceMode {
    PROVISIONING_MODE,
    NORMAL_MODE
};
DeviceMode currentMode = PROVISIONING_MODE;

// Credenziali WiFi e MQTT
String ssid_stored = "";
String password_stored = "";
String device_name = "CatFeeder-ESP32";
String mqtt_server = "";
int mqtt_port = 1883;
String mqtt_user = "";
String mqtt_password = "";

// Captive Portal
const char* ap_ssid = "CatFeeder-Setup";
const char* ap_password = "12345678";
const IPAddress apIP(192, 168, 4, 1);

// Timing
unsigned long lastMqttReconnectAttempt = 0;
unsigned long lastWeightRead = 0;
unsigned long lastHeartbeat = 0;
#define WEIGHT_READ_INTERVAL_MS    100
#define HEARTBEAT_INTERVAL_MS      30000

// ============================
// CONFIGURAZIONE CAMERA
// ============================
camera_config_t camera_config = {
    .pin_pwdn = CAM_PIN_PWDN,
    .pin_reset = CAM_PIN_RESET,
    .pin_xclk = CAM_PIN_XCLK,
    .pin_sccb_sda = CAM_PIN_SIOD,
    .pin_sccb_scl = CAM_PIN_SIOC,

    .pin_d7 = CAM_PIN_D7,
    .pin_d6 = CAM_PIN_D6,
    .pin_d5 = CAM_PIN_D5,
    .pin_d4 = CAM_PIN_D4,
    .pin_d3 = CAM_PIN_D3,
    .pin_d2 = CAM_PIN_D2,
    .pin_d1 = CAM_PIN_D1,
    .pin_d0 = CAM_PIN_D0,
    .pin_vsync = CAM_PIN_VSYNC,
    .pin_href = CAM_PIN_HREF,
    .pin_pclk = CAM_PIN_PCLK,

    .xclk_freq_hz = 20000000,
    .ledc_timer = LEDC_TIMER_0,
    .ledc_channel = LEDC_CHANNEL_0,

    .pixel_format = PIXFORMAT_JPEG,
    .frame_size = FRAMESIZE_VGA,
    .jpeg_quality = 12,
    .fb_count = 2,
    .fb_location = CAMERA_FB_IN_PSRAM,
    .grab_mode = CAMERA_GRAB_LATEST
};

// ============================
// PROTOTIPI FUNZIONI
// ============================
void printCurrentIP();
void handleRoot();
void handleCaptiveRedirect();
void mqttCallback(char* topic, byte* payload, unsigned int length);
void publishWeight(float weight, bool stable);
void publishCatEvent(const String& eventType, const String& catId, float weight);
void publishPhoto(const String& catId, float weight);
void publishStatus();
void publishDebug(const String& message);
String identifyCatByWeight(float weight);
void processWeightReading();
void checkDispenser();
void updateCatDatabase(const String& jsonData);

// ============================
// HTML PAGES
// ============================
const char* html_setup = R"HTML(
<!DOCTYPE html>
<html>
<head>
    <meta charset='UTF-8'>
    <meta name='viewport' content='width=device-width, initial-scale=1.0'>
    <title>Cat Feeder Setup</title>
    <style>
        * { margin: 0; padding: 0; box-sizing: border-box; }
        body { font-family: -apple-system, BlinkMacSystemFont, 'Segoe UI', Arial, sans-serif;
               background: linear-gradient(135deg, #667eea 0%, #764ba2 100%);
               min-height: 100vh; padding: 20px; }
        .container { max-width: 450px; margin: 30px auto; background: white;
                     border-radius: 20px; padding: 30px; box-shadow: 0 20px 40px rgba(0,0,0,0.1); }
        h1 { text-align: center; color: #333; margin-bottom: 10px; font-size: 24px; }
        h2 { text-align: center; color: #666; margin-bottom: 25px; font-size: 14px; font-weight: normal; }
        .section { margin-bottom: 25px; padding-bottom: 20px; border-bottom: 1px solid #eee; }
        .section:last-child { border-bottom: none; margin-bottom: 0; }
        .section-title { font-size: 14px; color: #888; margin-bottom: 15px; text-transform: uppercase; letter-spacing: 1px; }
        .form-group { margin-bottom: 15px; }
        label { display: block; margin-bottom: 6px; color: #555; font-weight: 500; font-size: 14px; }
        input, select { width: 100%; padding: 12px 15px; border: 2px solid #e1e5e9;
                        border-radius: 10px; font-size: 15px; transition: all 0.3s; }
        input:focus, select:focus { outline: none; border-color: #667eea; box-shadow: 0 0 10px rgba(102,126,234,0.3); }
        button { width: 100%; padding: 15px; background: linear-gradient(45deg, #667eea, #764ba2);
                 color: white; border: none; border-radius: 10px; font-size: 16px; font-weight: 600;
                 cursor: pointer; transition: all 0.3s; margin-top: 10px; }
        button:hover { transform: translateY(-2px); box-shadow: 0 10px 20px rgba(102,126,234,0.3); }
        .networks { background: #f8f9fa; border-radius: 10px; padding: 15px; margin-bottom: 15px; max-height: 200px; overflow-y: auto; }
        .network-item { padding: 10px 12px; margin: 5px 0; background: white; border-radius: 8px;
                        cursor: pointer; transition: all 0.3s; display: flex; justify-content: space-between; }
        .network-item:hover { background: #e9ecef; }
        .signal { color: #28a745; font-size: 12px; }
        .status { text-align: center; margin-top: 15px; padding: 12px; border-radius: 8px; }
        .loading { background: #fff3cd; color: #856404; }
        .success { background: #d4edda; color: #155724; }
        .error { background: #f8d7da; color: #721c24; }
        .optional { font-size: 11px; color: #999; font-weight: normal; }
    </style>
</head>
<body>
    <div class='container'>
        <h1>Cat Feeder Setup</h1>
        <h2>Sistema Alimentazione Gatti</h2>

        <form id='setupForm'>
            <div class='section'>
                <div class='section-title'>Configurazione WiFi</div>
                <div class='networks'>
                    <div id='networkList'>Scansione reti...</div>
                </div>
                <div class='form-group'>
                    <label>Nome Rete (SSID)</label>
                    <input type='text' id='ssid' required placeholder='Seleziona o inserisci'>
                </div>
                <div class='form-group'>
                    <label>Password WiFi</label>
                    <input type='password' id='password' required placeholder='Password'>
                </div>
            </div>

            <div class='section'>
                <div class='section-title'>Configurazione MQTT</div>
                <div class='form-group'>
                    <label>Server MQTT (IP o hostname)</label>
                    <input type='text' id='mqttServer' required placeholder='es. 192.168.1.100'>
                </div>
                <div class='form-group'>
                    <label>Porta MQTT <span class='optional'>(default: 1883)</span></label>
                    <input type='number' id='mqttPort' value='1883' placeholder='1883'>
                </div>
                <div class='form-group'>
                    <label>Username MQTT <span class='optional'>(opzionale)</span></label>
                    <input type='text' id='mqttUser' placeholder='Username'>
                </div>
                <div class='form-group'>
                    <label>Password MQTT <span class='optional'>(opzionale)</span></label>
                    <input type='password' id='mqttPass' placeholder='Password'>
                </div>
            </div>

            <div class='section'>
                <div class='section-title'>Identificazione Dispositivo</div>
                <div class='form-group'>
                    <label>Nome Dispositivo</label>
                    <input type='text' id='deviceName' value='CatFeeder-ESP32' placeholder='Nome univoco'>
                </div>
            </div>

            <button type='submit'>Salva e Connetti</button>
        </form>

        <div id='status'></div>
    </div>

    <script>
        fetch('/scan')
            .then(r => r.json())
            .then(networks => {
                const list = document.getElementById('networkList');
                if(networks.length === 0) {
                    list.innerHTML = 'Nessuna rete trovata';
                    return;
                }
                list.innerHTML = networks.map(net => {
                    const signal = net.rssi > -50 ? 'Ottimo' : net.rssi > -70 ? 'Buono' : 'Debole';
                    return '<div class="network-item" onclick="selectNetwork(\'' + net.ssid.replace(/'/g, "\\'") + '\')">'
                        + '<span>' + net.ssid + '</span>'
                        + '<span class="signal">' + signal + ' (' + net.rssi + 'dBm)</span>'
                        + '</div>';
                }).join('');
            })
            .catch(() => {
                document.getElementById('networkList').innerHTML = 'Errore scansione';
            });

        function selectNetwork(ssid) {
            document.getElementById('ssid').value = ssid;
        }

        document.getElementById('setupForm').onsubmit = function(e) {
            e.preventDefault();
            const status = document.getElementById('status');
            status.innerHTML = '<div class="loading">Connessione in corso...</div>';

            const formData = new FormData();
            formData.append('ssid', document.getElementById('ssid').value);
            formData.append('password', document.getElementById('password').value);
            formData.append('mqttServer', document.getElementById('mqttServer').value);
            formData.append('mqttPort', document.getElementById('mqttPort').value);
            formData.append('mqttUser', document.getElementById('mqttUser').value);
            formData.append('mqttPass', document.getElementById('mqttPass').value);
            formData.append('deviceName', document.getElementById('deviceName').value);

            fetch('/save', { method: 'POST', body: formData })
                .then(r => r.text())
                .then(result => {
                    if(result === 'OK') {
                        status.innerHTML = '<div class="success">Configurazione salvata! Riavvio in corso...</div>';
                    } else {
                        status.innerHTML = '<div class="error">Errore: ' + result + '</div>';
                    }
                })
                .catch(() => {
                    status.innerHTML = '<div class="error">Errore di comunicazione</div>';
                });
        };
    </script>
</body>
</html>
)HTML";

const char* html_dashboard = R"HTML2(
<!DOCTYPE html>
<html>
<head>
    <meta charset='UTF-8'>
    <meta name='viewport' content='width=device-width, initial-scale=1.0'>
    <title>Cat Feeder Dashboard</title>
    <style>
        * { margin: 0; padding: 0; box-sizing: border-box; }
        body { font-family: Arial, sans-serif; background: #1a1a2e; color: white; min-height: 100vh; }
        .header { background: linear-gradient(135deg, #667eea 0%, #764ba2 100%); padding: 20px; text-align: center; }
        .header h1 { font-size: 24px; margin-bottom: 5px; }
        .header .subtitle { font-size: 14px; opacity: 0.8; }
        .main { display: grid; grid-template-columns: 1fr 1fr; gap: 20px; padding: 20px; max-width: 1200px; margin: 0 auto; }
        @media (max-width: 768px) { .main { grid-template-columns: 1fr; } }
        .card { background: #16213e; border-radius: 15px; padding: 20px; }
        .card-title { font-size: 14px; color: #888; text-transform: uppercase; margin-bottom: 15px; }
        .stream-container { text-align: center; }
        #stream { max-width: 100%; border-radius: 10px; background: #0f0f23; }
        .weight-display { text-align: center; padding: 30px 0; }
        .weight-value { font-size: 64px; font-weight: bold; color: #4CAF50; }
        .weight-unit { font-size: 24px; color: #888; }
        .weight-status { margin-top: 10px; font-size: 14px; color: #888; }
        .cat-indicator { background: #1f4068; padding: 15px; border-radius: 10px; margin-top: 15px; text-align: center; }
        .cat-indicator.detected { background: #2e7d32; }
        .cat-indicator.unknown { background: #f57c00; }
        .controls { display: grid; grid-template-columns: repeat(2, 1fr); gap: 10px; }
        .btn { padding: 15px; border: none; border-radius: 10px; font-size: 14px; cursor: pointer; transition: all 0.3s; }
        .btn-primary { background: #667eea; color: white; }
        .btn-success { background: #4CAF50; color: white; }
        .btn-warning { background: #ff9800; color: white; }
        .btn-danger { background: #f44336; color: white; }
        .btn:hover { transform: translateY(-2px); opacity: 0.9; }
        .btn:disabled { opacity: 0.5; cursor: not-allowed; transform: none; }
        .stats { display: grid; grid-template-columns: repeat(2, 1fr); gap: 10px; }
        .stat-item { background: #1f4068; padding: 15px; border-radius: 10px; text-align: center; }
        .stat-value { font-size: 24px; font-weight: bold; color: #4CAF50; }
        .stat-label { font-size: 12px; color: #888; margin-top: 5px; }
        .cat-list { max-height: 200px; overflow-y: auto; }
        .cat-item { display: flex; justify-content: space-between; align-items: center;
                    padding: 10px; background: #1f4068; border-radius: 8px; margin-bottom: 8px; }
        .cat-name { font-weight: bold; }
        .cat-weight { font-size: 12px; color: #888; }
        .cat-status { width: 10px; height: 10px; border-radius: 50%; }
        .cat-status.authorized { background: #4CAF50; }
        .cat-status.banned { background: #f44336; }
        .info-bar { background: #0f3460; padding: 10px 20px; display: flex; justify-content: space-between; font-size: 12px; }
        .mqtt-status { display: flex; align-items: center; gap: 8px; }
        .mqtt-dot { width: 8px; height: 8px; border-radius: 50%; }
        .mqtt-dot.connected { background: #4CAF50; }
        .mqtt-dot.disconnected { background: #f44336; }
        .log-container { max-height: 150px; overflow-y: auto; font-family: monospace; font-size: 11px;
                         background: #0f0f23; padding: 10px; border-radius: 8px; }
        .log-entry { padding: 3px 0; border-bottom: 1px solid #1a1a2e; }
    </style>
</head>
<body>
    <div class='header'>
        <h1>Cat Feeder Dashboard</h1>
        <div class='subtitle' id='deviceInfo'>Caricamento...</div>
    </div>

    <div class='info-bar'>
        <div class='mqtt-status'>
            <span class='mqtt-dot' id='mqttDot'></span>
            <span id='mqttStatus'>MQTT: --</span>
        </div>
        <div id='lastUpdate'>Ultimo aggiornamento: --</div>
    </div>

    <div class='main'>
        <div class='card'>
            <div class='card-title'>Camera Live</div>
            <div class='stream-container'>
                <img id='stream' src='/stream' onerror='streamError()'>
            </div>
            <div style='margin-top: 15px; display: flex; gap: 10px; justify-content: center;'>
                <button class='btn btn-primary' onclick='capturePhoto()'>Cattura Foto</button>
                <button class='btn btn-warning' onclick='refreshStream()'>Ricarica Stream</button>
            </div>
        </div>

        <div class='card'>
            <div class='card-title'>Bilancia</div>
            <div class='weight-display'>
                <span class='weight-value' id='currentWeight'>--</span>
                <span class='weight-unit'>kg</span>
                <div class='weight-status' id='weightStatus'>In attesa...</div>
            </div>
            <div class='cat-indicator' id='catIndicator'>
                <div id='catName'>Nessun gatto rilevato</div>
                <div id='catDetails' style='font-size: 12px; margin-top: 5px;'></div>
            </div>
            <div style='margin-top: 15px;'>
                <button class='btn btn-success' id='btnDispense' onclick='manualDispense()' disabled>
                    Eroga Manualmente
                </button>
            </div>
        </div>

        <div class='card'>
            <div class='card-title'>Gatti Registrati</div>
            <div class='cat-list' id='catList'>
                <div style='color: #888; text-align: center; padding: 20px;'>Nessun gatto nel database</div>
            </div>
        </div>

        <div class='card'>
            <div class='card-title'>Statistiche Oggi</div>
            <div class='stats'>
                <div class='stat-item'>
                    <div class='stat-value' id='feedingsToday'>0</div>
                    <div class='stat-label'>Pasti Erogati</div>
                </div>
                <div class='stat-item'>
                    <div class='stat-value' id='visitsToday'>0</div>
                    <div class='stat-label'>Visite</div>
                </div>
                <div class='stat-item'>
                    <div class='stat-value' id='unauthorizedToday'>0</div>
                    <div class='stat-label'>Non Autorizzati</div>
                </div>
                <div class='stat-item'>
                    <div class='stat-value' id='uptime'>--</div>
                    <div class='stat-label'>Uptime</div>
                </div>
            </div>
        </div>

        <div class='card' style='grid-column: span 2;'>
            <div class='card-title'>Controlli Sistema</div>
            <div class='controls'>
                <button class='btn btn-primary' onclick='calibrateScale()'>Calibra Bilancia</button>
                <button class='btn btn-primary' onclick='tareScale()'>Tara Bilancia</button>
                <button class='btn btn-warning' onclick='refreshCatDB()'>Aggiorna DB Gatti</button>
                <button class='btn btn-danger' onclick='resetWiFi()'>Reset Configurazione</button>
            </div>
        </div>

        <div class='card' style='grid-column: span 2;'>
            <div class='card-title'>Log Eventi</div>
            <div class='log-container' id='logContainer'>
                <div class='log-entry'>Sistema avviato</div>
            </div>
        </div>
    </div>

    <script>
        let updateInterval;

        function formatTime() {
            return new Date().toLocaleTimeString('it-IT');
        }

        function addLog(message) {
            const container = document.getElementById('logContainer');
            const entry = document.createElement('div');
            entry.className = 'log-entry';
            entry.textContent = '[' + formatTime() + '] ' + message;
            container.insertBefore(entry, container.firstChild);
            if(container.children.length > 50) container.removeChild(container.lastChild);
        }

        function updateStatus() {
            fetch('/status')
                .then(r => r.json())
                .then(data => {
                    document.getElementById('currentWeight').textContent = data.weight.toFixed(2);
                    document.getElementById('weightStatus').textContent = data.weightStable ? 'Stabile' : 'In movimento';
                    document.getElementById('mqttDot').className = 'mqtt-dot ' + (data.mqttConnected ? 'connected' : 'disconnected');
                    document.getElementById('mqttStatus').textContent = 'MQTT: ' + (data.mqttConnected ? 'Connesso' : 'Disconnesso');
                    document.getElementById('lastUpdate').textContent = 'Ultimo aggiornamento: ' + formatTime();
                    document.getElementById('uptime').textContent = Math.floor(data.uptime / 60) + 'm';
                    document.getElementById('feedingsToday').textContent = data.feedingsToday || 0;
                    document.getElementById('visitsToday').textContent = data.visitsToday || 0;

                    const indicator = document.getElementById('catIndicator');
                    const btnDispense = document.getElementById('btnDispense');
                    if(data.catPresent) {
                        if(data.catId) {
                            indicator.className = 'cat-indicator detected';
                            document.getElementById('catName').textContent = data.catName || data.catId;
                            document.getElementById('catDetails').textContent = 'Peso: ' + data.weight.toFixed(2) + ' kg';
                            btnDispense.disabled = !data.catAuthorized;
                        } else {
                            indicator.className = 'cat-indicator unknown';
                            document.getElementById('catName').textContent = 'Gatto non riconosciuto';
                            document.getElementById('catDetails').textContent = 'Peso: ' + data.weight.toFixed(2) + ' kg';
                            btnDispense.disabled = true;
                        }
                    } else {
                        indicator.className = 'cat-indicator';
                        document.getElementById('catName').textContent = 'Nessun gatto rilevato';
                        document.getElementById('catDetails').textContent = '';
                        btnDispense.disabled = true;
                    }
                })
                .catch(err => console.error('Status error:', err));
        }

        function loadCatList() {
            fetch('/cats')
                .then(r => r.json())
                .then(cats => {
                    const list = document.getElementById('catList');
                    if(cats.length === 0) {
                        list.innerHTML = '<div style="color: #888; text-align: center; padding: 20px;">Nessun gatto nel database</div>';
                        return;
                    }
                    list.innerHTML = cats.map(cat => {
                        return '<div class="cat-item">'
                            + '<div><div class="cat-name">' + cat.name + '</div>'
                            + '<div class="cat-weight">' + cat.weight_min.toFixed(1) + ' - ' + cat.weight_max.toFixed(1) + ' kg</div></div>'
                            + '<div class="cat-status ' + (cat.authorized ? 'authorized' : 'banned') + '"></div>'
                            + '</div>';
                    }).join('');
                });
        }

        function loadDeviceInfo() {
            fetch('/info')
                .then(r => r.json())
                .then(data => {
                    document.getElementById('deviceInfo').textContent = data.name + ' | IP: ' + data.ip;
                });
        }

        function streamError() {
            document.getElementById('stream').style.opacity = '0.3';
            addLog('Stream video non disponibile');
        }

        function refreshStream() {
            const stream = document.getElementById('stream');
            stream.src = '/stream?' + Date.now();
            stream.style.opacity = '1';
        }

        function capturePhoto() {
            window.open('/capture', '_blank');
            addLog('Foto catturata');
        }

        function manualDispense() {
            if(confirm('Erogare cibo manualmente?')) {
                fetch('/dispense', { method: 'POST' })
                    .then(r => r.json())
                    .then(data => {
                        if(data.success) {
                            addLog('Erogazione manuale completata');
                        } else {
                            addLog('Errore erogazione: ' + data.error);
                        }
                    });
            }
        }

        function calibrateScale() {
            const weight = prompt('Inserisci il peso di riferimento in kg (es. 1.0):');
            if(weight) {
                fetch('/calibrate?weight=' + parseFloat(weight), { method: 'POST' })
                    .then(r => r.json())
                    .then(data => {
                        if(data.success) {
                            addLog('Calibrazione completata: fattore = ' + data.factor);
                        } else {
                            addLog('Errore calibrazione');
                        }
                    });
            }
        }

        function tareScale() {
            fetch('/tare', { method: 'POST' })
                .then(r => r.json())
                .then(data => {
                    if(data.success) {
                        addLog('Tara bilancia completata');
                    }
                });
        }

        function refreshCatDB() {
            fetch('/refresh-cats', { method: 'POST' })
                .then(() => {
                    addLog('Richiesta aggiornamento DB gatti inviata');
                    setTimeout(loadCatList, 2000);
                });
        }

        function resetWiFi() {
            if(confirm('Resettare tutta la configurazione? Il dispositivo tornerà in modalità setup.')) {
                fetch('/reset').then(() => {
                    alert('Configurazione resettata. Il dispositivo si riavvierà.');
                });
            }
        }

        // Inizializzazione
        loadDeviceInfo();
        loadCatList();
        updateStatus();
        updateInterval = setInterval(updateStatus, 2000);
    </script>
</body>
</html>
)HTML2";

// ============================
// FUNZIONI CREDENTIALS
// ============================
void loadCredentials() {
    preferences.begin("catfeeder", false);
    ssid_stored = preferences.getString("ssid", "");
    password_stored = preferences.getString("password", "");
    device_name = preferences.getString("device_name", "CatFeeder-ESP32");
    mqtt_server = preferences.getString("mqtt_server", "");
    mqtt_port = preferences.getInt("mqtt_port", 1883);
    mqtt_user = preferences.getString("mqtt_user", "");
    mqtt_password = preferences.getString("mqtt_pass", "");
    preferences.end();
}

void saveCredentials(String ssid, String password, String name,
                     String mqttSrv, int mqttPrt, String mqttUsr, String mqttPwd) {
    preferences.begin("catfeeder", false);
    preferences.putString("ssid", ssid);
    preferences.putString("password", password);
    preferences.putString("device_name", name);
    preferences.putString("mqtt_server", mqttSrv);
    preferences.putInt("mqtt_port", mqttPrt);
    preferences.putString("mqtt_user", mqttUsr);
    preferences.putString("mqtt_pass", mqttPwd);
    preferences.end();
}

void clearCredentials() {
    preferences.begin("catfeeder", false);
    preferences.clear();
    preferences.end();
}

// ============================
// FUNZIONI WIFI
// ============================
bool connectToWiFi() {
    if(ssid_stored.length() == 0) return false;

    Serial.println("Tentativo connessione a: " + ssid_stored);
    WiFi.mode(WIFI_STA);
    WiFi.begin(ssid_stored.c_str(), password_stored.c_str());

    int attempts = 0;
    while(WiFi.status() != WL_CONNECTED && attempts < 20) {
        delay(500);
        Serial.print(".");
        attempts++;
    }

    if(WiFi.status() == WL_CONNECTED) {
        Serial.println("\nWiFi connesso!");
        Serial.println("IP: " + WiFi.localIP().toString());

        // Configura NTP per timestamp
        configTime(3600, 3600, "pool.ntp.org", "time.nist.gov");

        return true;
    }

    Serial.println("\nConnessione WiFi fallita");
    return false;
}

void setupAccessPoint() {
    Serial.println("Avvio Access Point...");
    WiFi.mode(WIFI_AP);
    WiFi.softAPConfig(apIP, apIP, IPAddress(255, 255, 255, 0));
    WiFi.softAP(ap_ssid, ap_password);
    dnsServer.start(53, "*", apIP);

    Serial.println("AP avviato - SSID: " + String(ap_ssid));
    Serial.println("IP: " + apIP.toString());
}

void printCurrentIP() {
    if(WiFi.getMode() & WIFI_STA && WiFi.status() == WL_CONNECTED) {
        Serial.println("[INFO] IP: " + WiFi.localIP().toString());
    }
    if(WiFi.getMode() & WIFI_AP) {
        Serial.println("[INFO] AP IP: " + WiFi.softAPIP().toString());
    }
}

// ============================
// FUNZIONI MQTT
// ============================
void mqttCallback(char* topic, byte* payload, unsigned int length) {
    String topicStr = String(topic);
    String message = "";
    for(unsigned int i = 0; i < length; i++) {
        message += (char)payload[i];
    }

    Serial.println("MQTT [" + topicStr + "]: " + message);

    if(topicStr == MQTT_TOPIC_PHOTO_REQUEST) {
        // Richiesta foto dal Raspberry Pi
        JsonDocument doc;
        deserializeJson(doc, message);
        String catId = doc["cat_id"] | "";
        float weight = doc["weight"] | scaleState.currentWeight;
        publishPhoto(catId, weight);
    }
    else if(topicStr == MQTT_TOPIC_DISPENSE_CMD) {
        // Comando erogazione dal Raspberry Pi
        JsonDocument doc;
        deserializeJson(doc, message);
        bool authorize = doc["authorize"] | false;
        String catId = doc["cat_id"] | "";

        if(authorize && !dispenserState.isDispensing) {
            Serial.println("Erogazione autorizzata per: " + catId);
            dispenserState.isDispensing = true;
            dispenserState.dispenseStartTime = millis();
            dispenserState.lastCatFed = catId;
            dispenserState.lastFeedTime = millis();
            digitalWrite(RELAY_PIN, HIGH);

            // Pubblica stato
            JsonDocument statusDoc;
            statusDoc["status"] = "dispensing";
            statusDoc["cat_id"] = catId;
            String statusJson;
            serializeJson(statusDoc, statusJson);
            mqttClient.publish(MQTT_TOPIC_DISPENSE_STATUS, statusJson.c_str());
        }
    }
    else if(topicStr == MQTT_TOPIC_CONFIG_UPDATE) {
        // Aggiornamento database gatti
        updateCatDatabase(message);
    }
}

bool mqttReconnect() {
    if(mqtt_server.length() == 0) return false;

    String clientId = device_name + "-" + String(random(0xffff), HEX);

    bool connected = false;
    if(mqtt_user.length() > 0) {
        connected = mqttClient.connect(clientId.c_str(), mqtt_user.c_str(), mqtt_password.c_str());
    } else {
        connected = mqttClient.connect(clientId.c_str());
    }

    if(connected) {
        Serial.println("MQTT connesso a " + mqtt_server);

        // Sottoscrivi ai topic
        mqttClient.subscribe(MQTT_TOPIC_PHOTO_REQUEST);
        mqttClient.subscribe(MQTT_TOPIC_DISPENSE_CMD);
        mqttClient.subscribe(MQTT_TOPIC_CONFIG_UPDATE);

        // Pubblica stato online
        publishStatus();
        publishDebug("ESP32 Cat Feeder online");

        return true;
    }

    Serial.println("MQTT connessione fallita, rc=" + String(mqttClient.state()));
    return false;
}

void publishWeight(float weight, bool stable) {
    if(!mqttClient.connected()) return;

    JsonDocument doc;
    doc["timestamp"] = millis();
    doc["weight"] = weight;
    doc["stable"] = stable;

    String json;
    serializeJson(doc, json);

    const char* topic = stable ? MQTT_TOPIC_WEIGHT_STABLE : MQTT_TOPIC_WEIGHT_RAW;
    mqttClient.publish(topic, json.c_str());
}

void publishCatEvent(const String& eventType, const String& catId, float weight) {
    if(!mqttClient.connected()) return;

    JsonDocument doc;
    doc["timestamp"] = millis();
    doc["weight"] = weight;
    doc["cat_id"] = catId;
    doc["event"] = eventType;

    // Aggiungi info gatto se identificato
    for(int i = 0; i < catCount; i++) {
        if(catDatabase[i].id == catId) {
            doc["cat_name"] = catDatabase[i].name;
            doc["authorized"] = catDatabase[i].authorized;
            break;
        }
    }

    String json;
    serializeJson(doc, json);

    const char* topic = (eventType == "detected") ? MQTT_TOPIC_CAT_DETECTED : MQTT_TOPIC_CAT_LEFT;
    mqttClient.publish(topic, json.c_str());
}

void publishPhoto(const String& catId, float weight) {
    camera_fb_t* fb = esp_camera_fb_get();
    if(!fb) {
        Serial.println("Errore cattura foto");
        return;
    }

    // Codifica Base64
    size_t encodedLen = 4 * ((fb->len + 2) / 3);
    char* encoded = (char*)malloc(encodedLen + 1);

    if(encoded) {
        // Base64 encoding semplificato (usa libreria esterna per produzione)
        const char* base64_chars = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
        size_t i = 0, j = 0;
        uint8_t* data = fb->buf;
        size_t len = fb->len;

        while(i < len) {
            uint32_t octet_a = i < len ? data[i++] : 0;
            uint32_t octet_b = i < len ? data[i++] : 0;
            uint32_t octet_c = i < len ? data[i++] : 0;
            uint32_t triple = (octet_a << 16) + (octet_b << 8) + octet_c;

            encoded[j++] = base64_chars[(triple >> 18) & 0x3F];
            encoded[j++] = base64_chars[(triple >> 12) & 0x3F];
            encoded[j++] = base64_chars[(triple >> 6) & 0x3F];
            encoded[j++] = base64_chars[triple & 0x3F];
        }

        // Padding
        int mod = len % 3;
        if(mod > 0) {
            for(int k = 0; k < 3 - mod; k++) {
                encoded[encodedLen - 1 - k] = '=';
            }
        }
        encoded[encodedLen] = '\0';

        // Pubblica in chunks se necessario (MQTT ha limiti)
        JsonDocument doc;
        doc["timestamp"] = millis();
        doc["cat_id"] = catId;
        doc["weight"] = weight;
        doc["image_size"] = fb->len;
        doc["resolution"] = String(fb->width) + "x" + String(fb->height);
        doc["image_base64"] = encoded;

        String json;
        serializeJson(doc, json);

        // Per immagini grandi, potrebbe essere necessario chunking
        if(json.length() < 50000) {
            mqttClient.publish(MQTT_TOPIC_PHOTO_DATA, json.c_str());
        } else {
            Serial.println("Foto troppo grande per MQTT singolo");
            publishDebug("Foto troppo grande: " + String(fb->len) + " bytes");
        }

        free(encoded);
    }

    esp_camera_fb_return(fb);
}

void publishStatus() {
    if(!mqttClient.connected()) return;

    JsonDocument doc;
    doc["device"] = device_name;
    doc["ip"] = WiFi.localIP().toString();
    doc["uptime"] = millis() / 1000;
    doc["weight"] = scaleState.currentWeight;
    doc["cat_present"] = scaleState.catPresent;
    doc["cat_id"] = scaleState.detectedCatId;
    doc["rssi"] = WiFi.RSSI();
    doc["free_heap"] = ESP.getFreeHeap();

    String json;
    serializeJson(doc, json);
    mqttClient.publish(MQTT_TOPIC_STATUS, json.c_str());
}

void publishDebug(const String& message) {
    if(!mqttClient.connected()) return;

    JsonDocument doc;
    doc["device"] = device_name;
    doc["timestamp"] = millis();
    doc["message"] = message;

    String json;
    serializeJson(doc, json);
    mqttClient.publish(MQTT_TOPIC_DEBUG, json.c_str());
}

// ============================
// FUNZIONI BILANCIA
// ============================
void initScale() {
    Serial.println("Inizializzazione bilancia HX711...");
    scale.begin(HX711_DT_PIN, HX711_SCK_PIN);

    if(scale.is_ready()) {
        scale.set_scale(WEIGHT_CALIBRATION_FACTOR);
        scale.tare();
        Serial.println("Bilancia inizializzata");
    } else {
        Serial.println("ERRORE: HX711 non risponde!");
    }
}

float readWeight() {
    if(!scale.is_ready()) return -1;

    float weight = scale.get_units(3); // Media di 3 letture
    if(weight < 0) weight = 0;
    return weight;
}

String identifyCatByWeight(float weight) {
    for(int i = 0; i < catCount; i++) {
        if(weight >= catDatabase[i].weight_min && weight <= catDatabase[i].weight_max) {
            return catDatabase[i].id;
        }
    }
    return "";
}

void processWeightReading() {
    float weight = readWeight();
    if(weight < 0) return;

    // Aggiorna buffer circolare per media mobile
    scaleState.rawReadings[scaleState.readingIndex] = weight;
    scaleState.readingIndex = (scaleState.readingIndex + 1) % WEIGHT_SAMPLES;

    // Calcola media
    float sum = 0;
    for(int i = 0; i < WEIGHT_SAMPLES; i++) {
        sum += scaleState.rawReadings[i];
    }
    float avgWeight = sum / WEIGHT_SAMPLES;

    // Verifica stabilità
    float variance = 0;
    for(int i = 0; i < WEIGHT_SAMPLES; i++) {
        variance += (scaleState.rawReadings[i] - avgWeight) * (scaleState.rawReadings[i] - avgWeight);
    }
    variance /= WEIGHT_SAMPLES;

    bool isStable = (variance < WEIGHT_TOLERANCE_KG * WEIGHT_TOLERANCE_KG);

    // Rileva cambio significativo peso
    if(abs(avgWeight - scaleState.currentWeight) > WEIGHT_TOLERANCE_KG) {
        scaleState.lastWeightChange = millis();
        scaleState.isStable = false;
    }

    scaleState.currentWeight = avgWeight;

    // Pubblica peso raw periodicamente
    static unsigned long lastRawPublish = 0;
    if(millis() - lastRawPublish > 1000) {
        publishWeight(avgWeight, false);
        lastRawPublish = millis();
    }

    // Logica rilevamento gatto
    bool catNowPresent = (avgWeight >= WEIGHT_MIN_KG && avgWeight <= WEIGHT_MAX_KG);

    // Stabilizzazione peso
    if(isStable && (millis() - scaleState.lastWeightChange > WEIGHT_SETTLING_TIME_MS)) {
        if(!scaleState.isStable) {
            scaleState.isStable = true;
            scaleState.lastStableWeight = avgWeight;
            publishWeight(avgWeight, true);

            // Gatto arrivato
            if(catNowPresent && !scaleState.catPresent) {
                scaleState.catPresent = true;
                scaleState.catArrivalTime = millis();
                scaleState.detectedCatId = identifyCatByWeight(avgWeight);

                Serial.println("Gatto rilevato! Peso: " + String(avgWeight) + " kg, ID: " +
                              (scaleState.detectedCatId.length() > 0 ? scaleState.detectedCatId : "sconosciuto"));

                publishCatEvent("detected", scaleState.detectedCatId, avgWeight);
                digitalWrite(LED_STATUS_PIN, HIGH);
            }
        }
    }

    // Gatto partito
    if(scaleState.catPresent && avgWeight < WEIGHT_MIN_KG && isStable) {
        unsigned long visitDuration = millis() - scaleState.catArrivalTime;
        Serial.println("Gatto partito. Durata visita: " + String(visitDuration / 1000) + " sec");

        publishCatEvent("left", scaleState.detectedCatId, 0);

        scaleState.catPresent = false;
        scaleState.detectedCatId = "";
        digitalWrite(LED_STATUS_PIN, LOW);
    }
}

void checkDispenser() {
    if(dispenserState.isDispensing) {
        if(millis() - dispenserState.dispenseStartTime >= DISPENSE_DURATION_MS) {
            digitalWrite(RELAY_PIN, LOW);
            dispenserState.isDispensing = false;

            Serial.println("Erogazione completata");

            JsonDocument doc;
            doc["status"] = "completed";
            doc["cat_id"] = dispenserState.lastCatFed;
            doc["duration"] = DISPENSE_DURATION_MS;
            String json;
            serializeJson(doc, json);
            mqttClient.publish(MQTT_TOPIC_DISPENSE_STATUS, json.c_str());
        }
    }
}

void updateCatDatabase(const String& jsonData) {
    JsonDocument doc;
    DeserializationError error = deserializeJson(doc, jsonData);

    if(error) {
        Serial.println("Errore parsing JSON database gatti");
        return;
    }

    int newVersion = doc["version"] | 0;
    if(newVersion <= catDatabaseVersion) {
        Serial.println("Database gatti già aggiornato (v" + String(catDatabaseVersion) + ")");
        return;
    }

    catCount = 0;
    JsonArray cats = doc["cats"].as<JsonArray>();

    for(JsonObject cat : cats) {
        if(catCount >= MAX_CATS) break;

        catDatabase[catCount].id = cat["id"].as<String>();
        catDatabase[catCount].name = cat["name"].as<String>();
        catDatabase[catCount].weight_min = cat["weight_min"] | 0.0f;
        catDatabase[catCount].weight_max = cat["weight_max"] | 0.0f;
        catDatabase[catCount].authorized = cat["authorized"] | true;
        catDatabase[catCount].last_fed_timestamp = 0;

        catCount++;
    }

    catDatabaseVersion = newVersion;
    Serial.println("Database gatti aggiornato: " + String(catCount) + " gatti (v" + String(catDatabaseVersion) + ")");

    publishDebug("DB gatti aggiornato: " + String(catCount) + " entries");
}

// ============================
// FUNZIONI CAMERA
// ============================
bool initCamera() {
    Serial.println("Inizializzazione camera...");

    esp_err_t err = esp_camera_init(&camera_config);
    if (err != ESP_OK) {
        Serial.printf("Camera init failed: 0x%x\n", err);
        return false;
    }

    sensor_t* s = esp_camera_sensor_get();
    if(s) {
        s->set_brightness(s, 0);
        s->set_contrast(s, 0);
        s->set_saturation(s, 0);
        s->set_whitebal(s, 1);
        s->set_awb_gain(s, 1);
        s->set_exposure_ctrl(s, 1);
        s->set_gain_ctrl(s, 1);
        s->set_lenc(s, 1);
    }

    Serial.println("Camera inizializzata");
    return true;
}

// ============================
// HANDLER WEB SERVER
// ============================
void handleRoot() {
    if(currentMode == PROVISIONING_MODE) {
        server.send(200, "text/html", html_setup);
    } else {
        server.send(200, "text/html", html_dashboard);
    }
}

void handleCaptiveRedirect() {
    server.sendHeader("Location", String("http://") + apIP.toString());
    server.send(302, "text/plain", "Redirect");
}

void handleScan() {
    int n = WiFi.scanNetworks();
    String json = "[";

    for(int i = 0; i < n; i++) {
        if(i > 0) json += ",";
        json += "{\"ssid\":\"" + WiFi.SSID(i) + "\",\"rssi\":" + String(WiFi.RSSI(i)) + "}";
    }
    json += "]";

    server.send(200, "application/json", json);
}

void handleSave() {
    String ssid = server.arg("ssid");
    String password = server.arg("password");
    String name = server.arg("deviceName");
    String mqttSrv = server.arg("mqttServer");
    int mqttPrt = server.arg("mqttPort").toInt();
    String mqttUsr = server.arg("mqttUser");
    String mqttPwd = server.arg("mqttPass");

    if(ssid.length() == 0 || mqttSrv.length() == 0) {
        server.send(400, "text/plain", "SSID e MQTT server richiesti");
        return;
    }

    if(mqttPrt == 0) mqttPrt = 1883;

    // Test connessione WiFi
    WiFi.mode(WIFI_STA);
    WiFi.begin(ssid.c_str(), password.c_str());

    int attempts = 0;
    while(WiFi.status() != WL_CONNECTED && attempts < 20) {
        delay(500);
        attempts++;
    }

    if(WiFi.status() == WL_CONNECTED) {
        saveCredentials(ssid, password, name, mqttSrv, mqttPrt, mqttUsr, mqttPwd);
        server.send(200, "text/plain", "OK");

        Serial.println("Configurazione salvata, riavvio...");
        delay(1000);
        ESP.restart();
    } else {
        server.send(400, "text/plain", "Connessione WiFi fallita");
        setupAccessPoint();
    }
}

void handleStream() {
    WiFiClient client = server.client();

    String response = "HTTP/1.1 200 OK\r\n";
    response += "Content-Type: multipart/x-mixed-replace; boundary=frame\r\n\r\n";
    server.sendContent(response);

    while(client.connected()) {
        camera_fb_t* fb = esp_camera_fb_get();
        if(!fb) break;

        String header = "--frame\r\nContent-Type: image/jpeg\r\nContent-Length: " + String(fb->len) + "\r\n\r\n";
        server.sendContent(header);

        size_t sent = 0;
        while(sent < fb->len && client.connected()) {
            size_t chunk = min((size_t)1024, fb->len - sent);
            size_t written = client.write(fb->buf + sent, chunk);
            if(written == 0) break;
            sent += written;
        }

        server.sendContent("\r\n");
        esp_camera_fb_return(fb);

        if(!client.connected()) break;
        delay(30);
    }
}

void handleCapture() {
    camera_fb_t* fb = esp_camera_fb_get();
    if(!fb) {
        server.send(500, "text/plain", "Camera error");
        return;
    }

    server.sendHeader("Content-Disposition", "attachment; filename=capture.jpg");
    server.send_P(200, "image/jpeg", (const char*)fb->buf, fb->len);
    esp_camera_fb_return(fb);
}

void handleStatus() {
    JsonDocument doc;
    doc["weight"] = scaleState.currentWeight;
    doc["weightStable"] = scaleState.isStable;
    doc["catPresent"] = scaleState.catPresent;
    doc["catId"] = scaleState.detectedCatId;
    doc["mqttConnected"] = mqttClient.connected();
    doc["uptime"] = millis() / 1000;
    doc["freeHeap"] = ESP.getFreeHeap();

    // Trova nome gatto
    for(int i = 0; i < catCount; i++) {
        if(catDatabase[i].id == scaleState.detectedCatId) {
            doc["catName"] = catDatabase[i].name;
            doc["catAuthorized"] = catDatabase[i].authorized;
            break;
        }
    }

    String json;
    serializeJson(doc, json);
    server.send(200, "application/json", json);
}

void handleInfo() {
    JsonDocument doc;
    doc["name"] = device_name;
    doc["ip"] = WiFi.localIP().toString();
    doc["mode"] = (currentMode == NORMAL_MODE) ? "normal" : "provisioning";
    doc["mqtt_server"] = mqtt_server;
    doc["mqtt_connected"] = mqttClient.connected();
    doc["cat_db_version"] = catDatabaseVersion;
    doc["cat_count"] = catCount;

    String json;
    serializeJson(doc, json);
    server.send(200, "application/json", json);
}

void handleCats() {
    JsonDocument doc;
    JsonArray arr = doc.to<JsonArray>();

    for(int i = 0; i < catCount; i++) {
        JsonObject cat = arr.add<JsonObject>();
        cat["id"] = catDatabase[i].id;
        cat["name"] = catDatabase[i].name;
        cat["weight_min"] = catDatabase[i].weight_min;
        cat["weight_max"] = catDatabase[i].weight_max;
        cat["authorized"] = catDatabase[i].authorized;
    }

    String json;
    serializeJson(doc, json);
    server.send(200, "application/json", json);
}

void handleDispense() {
    if(dispenserState.isDispensing) {
        server.send(400, "application/json", "{\"success\":false,\"error\":\"Erogazione già in corso\"}");
        return;
    }

    dispenserState.isDispensing = true;
    dispenserState.dispenseStartTime = millis();
    digitalWrite(RELAY_PIN, HIGH);

    server.send(200, "application/json", "{\"success\":true}");
    publishDebug("Erogazione manuale attivata");
}

void handleTare() {
    scale.tare();
    server.send(200, "application/json", "{\"success\":true}");
    publishDebug("Tara bilancia eseguita");
}

void handleCalibrate() {
    float knownWeight = server.arg("weight").toFloat();
    if(knownWeight <= 0) {
        server.send(400, "application/json", "{\"success\":false,\"error\":\"Peso non valido\"}");
        return;
    }

    float rawValue = scale.get_value(10);
    float newFactor = rawValue / knownWeight;
    scale.set_scale(newFactor);

    JsonDocument doc;
    doc["success"] = true;
    doc["factor"] = newFactor;

    String json;
    serializeJson(doc, json);
    server.send(200, "application/json", json);

    publishDebug("Calibrazione: fattore = " + String(newFactor));
}

void handleReset() {
    clearCredentials();
    server.send(200, "text/plain", "Reset OK");
    delay(1000);
    ESP.restart();
}

void handleNotFound() {
    if(currentMode == PROVISIONING_MODE) {
        handleCaptiveRedirect();
    } else {
        server.send(404, "text/plain", "Not Found");
    }
}

// ============================
// SETUP
// ============================
void setup() {
    // Prima cosa: Serial con delay lungo per stabilizzazione USB CDC
    delay(2000);  // Tempo per USB CDC
    Serial.begin(115200);
    delay(1000);

    Serial.println("\n\n*** BOOT START ***");
    Serial.flush();

    Serial.println("\n========================================");
    Serial.println("   CAT FEEDER ESP32-S3 - Avvio");
    Serial.println("========================================");
    Serial.flush();

    // GPIO setup
    Serial.println("[1] GPIO setup...");
    Serial.flush();
    pinMode(RELAY_PIN, OUTPUT);
    pinMode(LED_STATUS_PIN, OUTPUT);
    digitalWrite(RELAY_PIN, LOW);
    digitalWrite(LED_STATUS_PIN, LOW);

    // Carica configurazione
    Serial.println("[2] Loading credentials...");
    Serial.flush();
    loadCredentials();

    // Inizializza camera
    #ifndef DISABLE_CAMERA
    Serial.println("[3] Init camera...");
    Serial.flush();
    if(!initCamera()) {
        Serial.println("ERRORE: Camera non inizializzata!");
    }
    Serial.println("[3] Camera done");
    Serial.flush();
    #else
    Serial.println("[3] Camera DISABILITATA");
    #endif

    // Inizializza bilancia
    #ifndef DISABLE_HX711
    Serial.println("[4] Init scale...");
    Serial.flush();
    initScale();
    Serial.println("[4] Scale done");
    Serial.flush();
    #else
    Serial.println("[4] HX711 DISABILITATO");
    #endif

    // Connessione WiFi
    if(connectToWiFi()) {
        currentMode = NORMAL_MODE;
        Serial.println("Modalità NORMALE");

        // mDNS
        String mdnsName = device_name;
        mdnsName.replace(" ", "-");
        if(MDNS.begin(mdnsName.c_str())) {
            Serial.println("mDNS: http://" + mdnsName + ".local");
        }

        // Setup MQTT
        if(mqtt_server.length() > 0) {
            mqttClient.setServer(mqtt_server.c_str(), mqtt_port);
            mqttClient.setCallback(mqttCallback);
            mqttClient.setBufferSize(51200); // 50KB per foto
        }
    } else {
        currentMode = PROVISIONING_MODE;
        setupAccessPoint();
        Serial.println("Modalità PROVISIONING");
    }

    // Setup web server
    server.on("/", handleRoot);
    server.on("/scan", handleScan);
    server.on("/save", HTTP_POST, handleSave);
    server.on("/stream", handleStream);
    server.on("/capture", handleCapture);
    server.on("/status", handleStatus);
    server.on("/info", handleInfo);
    server.on("/cats", handleCats);
    server.on("/dispense", HTTP_POST, handleDispense);
    server.on("/tare", HTTP_POST, handleTare);
    server.on("/calibrate", HTTP_POST, handleCalibrate);
    server.on("/reset", handleReset);

    // Captive portal endpoints
    server.on("/generate_204", handleCaptiveRedirect);
    server.on("/gen_204", handleCaptiveRedirect);
    server.on("/hotspot-detect.html", handleCaptiveRedirect);
    server.on("/connecttest.txt", handleCaptiveRedirect);
    server.on("/ncsi.txt", handleCaptiveRedirect);
    server.onNotFound(handleNotFound);

    server.begin();
    Serial.println("Web server avviato");
    printCurrentIP();

    Serial.println("========================================\n");
}

// ============================
// LOOP PRINCIPALE
// ============================
void loop() {
    // Captive portal
    if(currentMode == PROVISIONING_MODE) {
        dnsServer.processNextRequest();
    }

    // Web server
    server.handleClient();

    // MQTT
    if(currentMode == NORMAL_MODE && mqtt_server.length() > 0) {
        if(!mqttClient.connected()) {
            if(millis() - lastMqttReconnectAttempt > MQTT_RECONNECT_INTERVAL_MS) {
                lastMqttReconnectAttempt = millis();
                mqttReconnect();
            }
        } else {
            mqttClient.loop();
        }
    }

    // Lettura peso
    if(currentMode == NORMAL_MODE) {
        if(millis() - lastWeightRead > WEIGHT_READ_INTERVAL_MS) {
            lastWeightRead = millis();
            processWeightReading();
        }
    }

    // Controllo erogazione
    checkDispenser();

    // Heartbeat MQTT
    if(currentMode == NORMAL_MODE && millis() - lastHeartbeat > HEARTBEAT_INTERVAL_MS) {
        lastHeartbeat = millis();
        publishStatus();
    }

    // Comandi seriali
    if(Serial.available()) {
        char c = Serial.read();
        switch(c) {
            case 'i':
            case 'I':
                printCurrentIP();
                break;
            case 'w':
            case 'W':
                Serial.println("Peso: " + String(scaleState.currentWeight) + " kg");
                break;
            case 't':
            case 'T':
                Serial.println("Eseguo tara...");
                scale.tare();
                Serial.println("Tara completata");
                break;
            case 'd':
            case 'D':
                Serial.println("Test erogazione...");
                dispenserState.isDispensing = true;
                dispenserState.dispenseStartTime = millis();
                digitalWrite(RELAY_PIN, HIGH);
                break;
            case 'c':
            case 'C':
                Serial.println("Gatti nel database: " + String(catCount));
                for(int i = 0; i < catCount; i++) {
                    Serial.println("  " + catDatabase[i].name + " (" + catDatabase[i].id + "): " +
                                  String(catDatabase[i].weight_min) + "-" + String(catDatabase[i].weight_max) + " kg");
                }
                break;
        }
    }

    // Watchdog WiFi
    static unsigned long lastWiFiCheck = 0;
    if(millis() - lastWiFiCheck > 30000) {
        lastWiFiCheck = millis();

        if(currentMode == NORMAL_MODE && WiFi.status() != WL_CONNECTED) {
            Serial.println("WiFi disconnesso, tentativo riconnessione...");
            if(!connectToWiFi()) {
                Serial.println("Fallback a modalità provisioning");
                currentMode = PROVISIONING_MODE;
                setupAccessPoint();
            }
        }
    }
}

#endif // MINIMAL_TEST
