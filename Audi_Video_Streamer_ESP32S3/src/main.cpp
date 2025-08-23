#include <WiFi.h>
#include <WebServer.h>
#include <DNSServer.h>
#include <Preferences.h>
#include "esp_camera.h"
#include <ESPmDNS.h>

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
// VARIABILI GLOBALI
// ============================
WebServer server(80);
DNSServer dnsServer;
Preferences preferences;

// Modalità operativa
enum DeviceMode {
  PROVISIONING_MODE,
  NORMAL_MODE
};
DeviceMode currentMode = PROVISIONING_MODE;

// Credenziali WiFi
String ssid_stored = "";
String password_stored = "";
String device_name = "ESP32-CAM";

// Captive Portal
const char* ap_ssid = "ESP32-CAM-Setup";
const char* ap_password = "12345678";
const IPAddress apIP(192, 168, 4, 1);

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
// HTML PAGES
// ============================
const char* html_setup = R"HTML(
<!DOCTYPE html>
<html>
<head>
    <meta charset='UTF-8'>
    <meta name='viewport' content='width=device-width, initial-scale=1.0'>
    <title>ESP32-CAM Setup</title>
    <style>
        * { margin: 0; padding: 0; box-sizing: border-box; }
        body { font-family: -apple-system, BlinkMacSystemFont, 'Segoe UI', Arial, sans-serif; 
               background: linear-gradient(135deg, #667eea 0%, #764ba2 100%); 
               min-height: 100vh; padding: 20px; }
        .container { max-width: 400px; margin: 50px auto; background: white; 
                     border-radius: 20px; padding: 30px; box-shadow: 0 20px 40px rgba(0,0,0,0.1); }
        h1 { text-align: center; color: #333; margin-bottom: 30px; font-size: 24px; }
        .form-group { margin-bottom: 20px; }
        label { display: block; margin-bottom: 8px; color: #555; font-weight: 500; }
        input, select { width: 100%; padding: 12px 15px; border: 2px solid #e1e5e9; 
                        border-radius: 10px; font-size: 16px; transition: all 0.3s; }
        input:focus, select:focus { outline: none; border-color: #667eea; box-shadow: 0 0 10px rgba(102,126,234,0.3); }
        button { width: 100%; padding: 15px; background: linear-gradient(45deg, #667eea, #764ba2); 
                 color: white; border: none; border-radius: 10px; font-size: 16px; font-weight: 600; 
                 cursor: pointer; transition: all 0.3s; }
        button:hover { transform: translateY(-2px); box-shadow: 0 10px 20px rgba(102,126,234,0.3); }
        .networks { background: #f8f9fa; border-radius: 10px; padding: 15px; margin-bottom: 20px; }
        .network-item { padding: 8px 12px; margin: 5px 0; background: white; border-radius: 8px; 
                        cursor: pointer; transition: all 0.3s; }
        .network-item:hover { background: #e9ecef; }
        .signal { float: right; color: #28a745; }
        .status { text-align: center; margin-top: 20px; padding: 10px; border-radius: 8px; }
        .loading { background: #fff3cd; color: #856404; }
        .success { background: #d4edda; color: #155724; }
        .error { background: #f8d7da; color: #721c24; }
        @media (max-width: 480px) {
            .container { margin: 20px auto; padding: 20px; }
        }
    </style>
</head>
<body>
    <div class='container'>
        <h1>📷 ESP32-CAM Setup</h1>
        
        <div class='networks'>
            <h3 style='margin-bottom: 15px; color: #495057;'>📶 Reti WiFi Disponibili</h3>
            <div id='networkList'>Scansione reti...</div>
        </div>
        
        <form id='wifiForm'>
            <div class='form-group'>
                <label>🌐 Nome Rete (SSID)</label>
                <input type='text' id='ssid' required placeholder='Seleziona dalla lista o inserisci manualmente'>
            </div>
            
            <div class='form-group'>
                <label>🔐 Password</label>
                <input type='password' id='password' required placeholder='Password WiFi'>
            </div>
            
            <div class='form-group'>
                <label>📱 Nome Dispositivo</label>
                <input type='text' id='deviceName' value='ESP32-CAM' placeholder='Nome per identificare il dispositivo'>
            </div>
            
            <button type='submit'>🚀 Connetti</button>
        </form>
        
        <div id='status'></div>
    </div>
    
    <script>
        // Carica reti WiFi
        fetch('/scan')
            .then(r => r.json())
            .then(networks => {
                const list = document.getElementById('networkList');
                // Nota: per compatibilità abbiamo evitato template literal multiline con backtick annidato dentro raw string C++.
                list.innerHTML = networks.map(net => {
                    return '<div class="network-item" onclick="selectNetwork(\'' + net.ssid + '\')">'
                        + net.ssid + ' <span class="signal">' + net.rssi + 'dBm</span>'
                        + '</div>';
                }).join('');
            })
            .catch(() => {
                document.getElementById('networkList').innerHTML = '❌ Errore scansione reti';
            });
            
        function selectNetwork(ssid) {
            document.getElementById('ssid').value = ssid;
        }
        
        document.getElementById('wifiForm').onsubmit = function(e) {
            e.preventDefault();
            const status = document.getElementById('status');
            status.innerHTML = '<div class="loading">🔄 Connessione in corso...</div>';
            
            const formData = new FormData();
            formData.append('ssid', document.getElementById('ssid').value);
            formData.append('password', document.getElementById('password').value);
            formData.append('deviceName', document.getElementById('deviceName').value);
            
            fetch('/save', { method: 'POST', body: formData })
                .then(r => r.text())
                .then(result => {
                    if(result === 'OK') {
                        status.innerHTML = '<div class="success">✅ Configurazione salvata!<br>Il dispositivo si riavvierà tra 3 secondi...</div>';
                        setTimeout(() => location.reload(), 3000);
                    } else {
                        status.innerHTML = '<div class="error">❌ Errore: ' + result + '</div>';
                    }
                });
        };
    </script>
</body>
</html>
)HTML";

const char* html_camera = R"HTML2(
<!DOCTYPE html>
<html>
<head>
    <meta charset='UTF-8'>
    <meta name='viewport' content='width=device-width, initial-scale=1.0'>
    <title>ESP32-CAM Live</title>
    <style>
        * { margin: 0; padding: 0; box-sizing: border-box; }
        body { font-family: Arial, sans-serif; background: #1a1a1a; color: white; }
        .header { background: #333; padding: 15px; text-align: center; }
        .controls { background: #2a2a2a; padding: 15px; text-align: center; }
        .stream-container { text-align: center; padding: 20px; }
        #stream { max-width: 100%; height: auto; border-radius: 10px; box-shadow: 0 4px 20px rgba(0,0,0,0.5); }
        button { padding: 10px 20px; margin: 5px; background: #007bff; color: white; 
                 border: none; border-radius: 5px; cursor: pointer; }
        button:hover { background: #0056b3; }
        .info { background: #444; padding: 10px; margin: 10px; border-radius: 5px; }
        .status { display: inline-block; width: 10px; height: 10px; 
                  background: #28a745; border-radius: 50%; margin-right: 10px; }
    </style>
</head>
<body>
    <div class='header'>
        <h1>📷 ESP32-CAM Live Stream</h1>
        <div class='info'>
            <span class='status'></span>
            Device: <span id='deviceName'>ESP32-CAM</span> | 
            IP: <span id='deviceIP'>-</span> | 
            <button onclick='location.reload()'>🔄 Aggiorna</button>
            <button onclick='resetWiFi()'>⚙️ Reset WiFi</button>
        </div>
    </div>
    
    <div class='controls'>
        <button onclick='changeQuality(8)'>🔥 Alta</button>
        <button onclick='changeQuality(12)'>⚖️ Media</button>
        <button onclick='changeQuality(20)'>💚 Bassa</button>
        |
        <button onclick='changeSize("VGA")'>VGA</button>
        <button onclick='changeSize("SVGA")'>SVGA</button>
        <button onclick='changeSize("XGA")'>XGA</button>
        |
        <button onclick='capturePhoto()'>📸 Foto</button>
    </div>
    
    <div class='stream-container'>
        <img id='stream' src='/stream' onerror='streamError()' onload='streamOK()'>
        <div id='streamStatus'></div>
    </div>
    
    <script>
        function streamError() {
            document.getElementById('streamStatus').innerHTML = '❌ Stream non disponibile';
            document.querySelector('.status').style.background = '#dc3545';
        }
        
        function streamOK() {
            document.getElementById('streamStatus').innerHTML = '';
            document.querySelector('.status').style.background = '#28a745';
        }
        
        function changeQuality(q) {
            fetch('/control?quality=' + q).then(() => location.reload());
        }
        
        function changeSize(size) {
            fetch('/control?framesize=' + size).then(() => location.reload());
        }
        
        function capturePhoto() {
            window.open('/capture', '_blank');
        }
        
        function resetWiFi() {
            if(confirm('Resettare la configurazione WiFi?')) {
                fetch('/reset').then(() => {
                    alert('Configurazione resettata. Il dispositivo si riavvierà.');
                    location.reload();
                });
            }
        }
        
        // Aggiorna info dispositivo
        fetch('/info')
            .then(r => r.json())
            .then(data => {
                document.getElementById('deviceName').textContent = data.name || 'ESP32-CAM';
                document.getElementById('deviceIP').textContent = data.ip || 'N/A';
            });
    </script>
</body>
</html>
)HTML2";

// ============================
// FUNZIONI SUPPORTO
// ============================
void printCurrentIP();
void loadCredentials() {
    preferences.begin("wifi_creds", false);
    ssid_stored = preferences.getString("ssid", "");
    password_stored = preferences.getString("password", "");
    device_name = preferences.getString("device_name", "ESP32-CAM");
    preferences.end();
}

void saveCredentials(String ssid, String password, String name) {
    preferences.begin("wifi_creds", false);
    preferences.putString("ssid", ssid);
    preferences.putString("password", password);
    preferences.putString("device_name", name);
    preferences.end();
}

void clearCredentials() {
    preferences.begin("wifi_creds", false);
    preferences.clear();
    preferences.end();
}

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
        Serial.println("\n✅ WiFi connesso!");
        Serial.println("IP: " + WiFi.localIP().toString());
    printCurrentIP();
        return true;
    }
    
    Serial.println("\n❌ Connessione WiFi fallita");
    return false;
}

void setupAccessPoint() {
    Serial.println("🔧 Avvio modalità Access Point...");
    WiFi.mode(WIFI_AP);
    WiFi.softAPConfig(apIP, apIP, IPAddress(255, 255, 255, 0));
    WiFi.softAP(ap_ssid, ap_password);
    
    // DNS per captive portal
    dnsServer.start(53, "*", apIP);
    
    Serial.println("📡 Access Point avviato");
    Serial.println("SSID: " + String(ap_ssid));
    Serial.println("IP: " + apIP.toString());
    printCurrentIP();
}

// Risposta standard per forzare apertura captive portal su dispositivi mobili
// Forward declaration per usare handleRoot più avanti
void handleRoot();
void handleCaptiveRedirect() {
    String host = server.hostHeader();
    // Se il client prova a risolvere un dominio a caso, restituiamo redirect alla nostra IP
    if (host != apIP.toString()) {
        server.sendHeader("Location", String("http://") + apIP.toString());
        server.send(302, "text/plain", "Redirect");
        return;
    }
    handleRoot();
}

bool initCamera() {
    Serial.println("📷 Inizializzazione camera...");
    
    esp_err_t err = esp_camera_init(&camera_config);
    if (err != ESP_OK) {
        Serial.printf("❌ Camera init failed: 0x%x\n", err);
        return false;
    }
    
    // Ottimizzazioni sensor
    sensor_t * s = esp_camera_sensor_get();
    if(s) {
        s->set_brightness(s, 0);     // -2 to 2
        s->set_contrast(s, 0);       // -2 to 2
        s->set_saturation(s, 0);     // -2 to 2
        s->set_special_effect(s, 0); // 0 to 6
        s->set_whitebal(s, 1);       // 0 = disable , 1 = enable
        s->set_awb_gain(s, 1);       // 0 = disable , 1 = enable
        s->set_wb_mode(s, 0);        // 0 to 4
        s->set_exposure_ctrl(s, 1);  // 0 = disable , 1 = enable
        s->set_aec2(s, 0);           // 0 = disable , 1 = enable
        s->set_ae_level(s, 0);       // -2 to 2
        s->set_aec_value(s, 300);    // 0 to 1200
        s->set_gain_ctrl(s, 1);      // 0 = disable , 1 = enable
        s->set_agc_gain(s, 0);       // 0 to 30
        s->set_gainceiling(s, (gainceiling_t)0); // 0 to 6
        s->set_bpc(s, 0);            // 0 = disable , 1 = enable
        s->set_wpc(s, 1);            // 0 = disable , 1 = enable
        s->set_raw_gma(s, 1);        // 0 = disable , 1 = enable
        s->set_lenc(s, 1);           // 0 = disable , 1 = enable
        s->set_hmirror(s, 0);        // 0 = disable , 1 = enable
        s->set_vflip(s, 0);          // 0 = disable , 1 = enable
        s->set_dcw(s, 1);            // 0 = disable , 1 = enable
        s->set_colorbar(s, 0);       // 0 = disable , 1 = enable
    }
    
    Serial.println("✅ Camera inizializzata");
    return true;
}

// Stampa IP corrente (STA o AP) e info accesso rapida
void printCurrentIP() {
    if(WiFi.getMode() & WIFI_STA && WiFi.status() == WL_CONNECTED) {
        Serial.println("[INFO] IP STA: " + WiFi.localIP().toString());
        Serial.println("Apri: http://" + WiFi.localIP().toString());
    }
    if(WiFi.getMode() & WIFI_AP) {
        Serial.println("[INFO] IP AP: " + WiFi.softAPIP().toString());
        Serial.println("Setup: http://" + WiFi.softAPIP().toString());
    }
}

// ============================
// HANDLER WEB SERVER
// ============================
void handleRoot() {
    if(currentMode == PROVISIONING_MODE) {
        server.send(200, "text/html", html_setup);
    } else {
        server.send(200, "text/html", html_camera);
    }
}

void handleScan() {
    Serial.println("🔍 Scansione reti WiFi...");
    
    int n = WiFi.scanNetworks();
    String json = "[";
    
    for(int i = 0; i < n; i++) {
        if(i > 0) json += ",";
        json += "{";
        json += "\"ssid\":\"" + WiFi.SSID(i) + "\",";
        json += "\"rssi\":" + String(WiFi.RSSI(i)) + ",";
        json += "\"secure\":" + String(WiFi.encryptionType(i) != WIFI_AUTH_OPEN);
        json += "}";
    }
    json += "]";
    
    server.send(200, "application/json", json);
}

void handleSave() {
    String ssid = server.arg("ssid");
    String password = server.arg("password");
    String name = server.arg("deviceName");
    
    if(ssid.length() == 0) {
        server.send(400, "text/plain", "SSID richiesto");
        return;
    }
    
    // Testa connessione
    WiFi.mode(WIFI_STA);
    WiFi.begin(ssid.c_str(), password.c_str());
    
    int attempts = 0;
    while(WiFi.status() != WL_CONNECTED && attempts < 20) {
        delay(500);
        attempts++;
    }
    
    if(WiFi.status() == WL_CONNECTED) {
        saveCredentials(ssid, password, name);
        server.send(200, "text/plain", "OK");
        
        Serial.println("✅ Credenziali salvate, riavvio...");
        delay(1000);
        ESP.restart();
    } else {
        server.send(400, "text/plain", "Connessione fallita");
        setupAccessPoint(); // Torna in AP mode
    }
}

void handleStream() {
    WiFiClient client = server.client();
    
    String response = "HTTP/1.1 200 OK\r\n";
    response += "Content-Type: multipart/x-mixed-replace; boundary=frame\r\n\r\n";
    server.sendContent(response);
    
    while(client.connected()) {
        camera_fb_t * fb = esp_camera_fb_get();
        if(!fb) {
            Serial.println("❌ Camera capture failed");
            break;
        }
        
        String header = "--frame\r\n";
        header += "Content-Type: image/jpeg\r\n";
        header += "Content-Length: " + String(fb->len) + "\r\n\r\n";
        
        server.sendContent(header);
        
        size_t sent = 0;
        uint8_t* buffer = fb->buf;
        size_t len = fb->len;
        
        // Invio chunked per buffer grandi
        while(sent < len && client.connected()) {
            size_t chunk_size = min((size_t)1024, len - sent);
            size_t written = client.write(buffer + sent, chunk_size);
            if(written == 0) break;
            sent += written;
        }
        
        server.sendContent("\r\n");
        esp_camera_fb_return(fb);
        
        if(!client.connected()) break;
        delay(30); // ~30fps max
    }
}

void handleCapture() {
    camera_fb_t * fb = esp_camera_fb_get();
    if(!fb) {
        server.send(500, "text/plain", "Camera capture failed");
        return;
    }
    
    server.sendHeader("Content-Disposition", "attachment; filename=capture.jpg");
    server.send_P(200, "image/jpeg", (const char*)fb->buf, fb->len);
    esp_camera_fb_return(fb);
}

void handleControl() {
    sensor_t * s = esp_camera_sensor_get();
    if(!s) {
        server.send(500, "text/plain", "Sensor not found");
        return;
    }
    
    if(server.hasArg("quality")) {
        int quality = server.arg("quality").toInt();
        s->set_quality(s, quality);
    }
    
    if(server.hasArg("framesize")) {
        String size = server.arg("framesize");
        framesize_t fs;
        if(size == "VGA") fs = FRAMESIZE_VGA;
        else if(size == "SVGA") fs = FRAMESIZE_SVGA;
        else if(size == "XGA") fs = FRAMESIZE_XGA;
        else fs = FRAMESIZE_VGA;
        
        s->set_framesize(s, fs);
    }
    
    server.send(200, "text/plain", "OK");
}

void handleInfo() {
    String json = "{";
    json += "\"name\":\"" + device_name + "\",";
    json += "\"ip\":\"" + WiFi.localIP().toString() + "\",";
    json += "\"mode\":\"" + String(currentMode == NORMAL_MODE ? "normal" : "provisioning") + "\"";
    json += "}";
    
    server.send(200, "application/json", json);
}

void handleReset() {
    clearCredentials();
    server.send(200, "text/plain", "Reset OK");
    delay(1000);
    ESP.restart();
}

void handleNotFound() {
    if(currentMode == PROVISIONING_MODE) {
        // Captive portal redirect
        server.sendHeader("Location", "http://" + apIP.toString(), true);
        server.send(302, "text/plain", "");
    } else {
        server.send(404, "text/plain", "Not Found");
    }
}

// ============================
// SETUP E LOOP PRINCIPALE
// ============================
void setup() {
    Serial.begin(115200);
    // Attesa breve per enumerazione USB CDC ed evitare perdita prime linee
    delay(300);
    unsigned long _t0 = millis();
    while(!Serial && millis() - _t0 < 2000) { delay(10); }
    Serial.println("\n🚀 ESP32-S3 Sense Camera Server");
    
    // Carica credenziali salvate
    loadCredentials();
    
    // Inizializza camera
    if(!initCamera()) {
        Serial.println("❌ Errore fatale: camera non inizializzata");
        while(1) delay(1000);
    }
    
    // Tentativo connessione WiFi
    if(connectToWiFi()) {
        currentMode = NORMAL_MODE;
        Serial.println("🌐 Modalità NORMALE - Server camera attivo");
        // Avvio mDNS (nome dispositivo .local). Elimina spazi.
        String mdnsName = device_name;
        mdnsName.replace(" ", "-");
        if(MDNS.begin(mdnsName.c_str())) {
            Serial.println("mDNS attivo: http://" + mdnsName + ".local");
        } else {
            Serial.println("⚠️ mDNS non avviato");
        }
    } else {
        currentMode = PROVISIONING_MODE;
        setupAccessPoint();
        Serial.println("🔧 Modalità PROVISIONING - Configura WiFi");
    }
    
    // Setup web server routes
    server.on("/", handleRoot);
    // Captive portal redirect endpoints (Android/iOS/Windows probes)
    server.on("/generate_204", handleCaptiveRedirect);        // Android
    server.on("/gen_204", handleCaptiveRedirect);
    server.on("/library/test/success.html", handleCaptiveRedirect); // Older Android
    server.on("/hotspot-detect.html", handleCaptiveRedirect); // Apple
    server.on("/kindle-wifi/wifistub.html", handleCaptiveRedirect);
    server.on("/connecttest.txt", handleCaptiveRedirect);     // Windows
    server.on("/ncsi.txt", handleCaptiveRedirect);            // Windows NCSI
    server.on("/fwlink", handleCaptiveRedirect);              // Windows redirect
    server.on("/redirect", handleCaptiveRedirect);
    // Catch-all for unknown paths in provisioning mode
    server.onNotFound([](){
        if(currentMode == PROVISIONING_MODE) {
            handleCaptiveRedirect();
        } else {
            handleNotFound();
        }
    });
    server.on("/scan", handleScan);
    server.on("/save", HTTP_POST, handleSave);
    server.on("/stream", handleStream);
    server.on("/capture", handleCapture);
    server.on("/control", handleControl);
    server.on("/info", handleInfo);
    server.on("/reset", handleReset);
    // (Custom onNotFound already set above)
    
    server.begin();
    Serial.println("🌐 Web server avviato");
    
    if(currentMode == NORMAL_MODE) {
        Serial.println("\n📱 Accedi da browser:");
        Serial.println("http://" + WiFi.localIP().toString());
    } else {
        Serial.println("\n📱 Connetti WiFi: " + String(ap_ssid));
        Serial.println("Password: " + String(ap_password));
        Serial.println("Poi vai su: http://192.168.4.1");
    }
}

void loop() {
    if(currentMode == PROVISIONING_MODE) {
        dnsServer.processNextRequest(); // Captive portal
    }
    
    server.handleClient();

    // Comandi seriali semplici senza bisogno di reset.
    if(Serial.available()) {
        char c = Serial.read();
        if(c == 'i' || c == 'I') {
            printCurrentIP();
        } else if(c == 'm' || c == 'M') {
            if(WiFi.status() == WL_CONNECTED) {
                String mdnsName = device_name; 
                mdnsName.replace(" ", "-");
                // Ri-avvio forzato mDNS (elimina necessità di confrontare hostname)
                MDNS.end();
                if(MDNS.begin(mdnsName.c_str())) {
                    Serial.println("mDNS attivo: http://" + mdnsName + ".local");
                } else {
                    Serial.println("⚠️ mDNS errore ri-avvio");
                }
                Serial.println("mDNS: http://" + mdnsName + ".local");
            } else {
                Serial.println("mDNS non disponibile (no STA connessa)");
            }
        }
    }
    
    // Watchdog - riavvia se WiFi disconnesso in modalità normale
    static unsigned long lastCheck = 0;
    if(millis() - lastCheck > 30000) { // Controlla ogni 30s
        lastCheck = millis();
        
        if(currentMode == NORMAL_MODE && WiFi.status() != WL_CONNECTED) {
            Serial.println("⚠️ WiFi disconnesso, tentativo riconnessione...");
            if(!connectToWiFi()) {
                Serial.println("🔧 Fallback a modalità provisioning");
                currentMode = PROVISIONING_MODE;
                setupAccessPoint();
            }
        }
    }

}