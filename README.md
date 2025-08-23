# ESP32-S3 Sense Camera Server

Firmware per **Seeed Studio XIAO ESP32S3 / ESP32-S3 Sense** che offre:

- Provisioning WiFi tramite **Captive Portal** (SoftAP + DNS redirect)
- Memorizzazione credenziali in **NVS / Preferences**
- Streaming **MJPEG** live (`/stream`)
- Scatto foto singola (`/capture`)
- Pagina web di **setup** e pagina **live camera** moderne (HTML/CSS/JS embedded)
- Controllo parametri base della camera (qualità, frame size) via endpoint `/control`
- API informazioni (`/info`) e reset credenziali (`/reset`)
- **Watchdog riconnessione** automatica + fallback in modalità provisioning
- **mDNS opzionale** (`http://<nome>.local`) e comandi seriali rapidi (`i`, `m`)

---
## Indice
1. [Hardware Supportato](#hardware-supportato)
2. [Mappa Pin Camera](#mappa-pin-camera)
3. [Architettura & Flusso Modalità](#architettura--flusso-modalità)
4. [Build & Flash](#build--flash)
5. [Provisioning Iniziale](#provisioning-iniziale)
6. [Uso in Modalità Normale](#uso-in-modalità-normale)
7. [Endpoint HTTP / API](#endpoint-http--api)
8. [Comandi Seriali](#comandi-seriali)
9. [mDNS](#mdns)
10. [Personalizzazione](#personalizzazione)
11. [Troubleshooting](#troubleshooting)
12. [Sicurezza](#sicurezza)
13. [Changelog](#changelog)
14. [Licenza](#licenza)

---
## Hardware Supportato
- Seeed Studio XIAO ESP32S3 (versione Sense con camera + PSRAM). 
- Altre schede ESP32-S3 con pin compatibili (adattare la sezione `camera_config_t`).

Richiede PSRAM attiva per buffering frame JPEG.

## Mappa Pin Camera
Configurata in `src/main.cpp`:
```
PWDN -1   RESET -1   XCLK 10
SIOD 40   SIOC 39
D7 48 D6 11 D5 12 D4 14 D3 16 D2 18 D1 17 D0 15
VSYNC 38  HREF 47  PCLK 13
```
Modificare se si usa una camera differente.

## Architettura & Flusso Modalità
Modalità principali:
- **PROVISIONING_MODE**: il dispositivo avvia un Access Point `ESP32-CAM-Setup` (pass: `12345678`), DNS cattura tutto e reindirizza alla pagina di configurazione. L'utente seleziona SSID + password, salva, il device riavvia.
- **NORMAL_MODE**: si collega alla rete salvata, avvia server web streaming + (opzionale) mDNS. Se il WiFi cade e non si riconnette, dopo tentativi ricade in provisioning.

Persistenza: credenziali salvate in NVS (`Preferences` namespace `wifi_creds`).

## Build & Flash
Prerequisiti:
- [PlatformIO](https://platformio.org/) (VS Code consigliato)
- Cavo USB dati

`platformio.ini` (env `seeed_xiao_esp32s3`) già configurato.

Passi:
1. Collegare la scheda.
2. Compilare:
   - VS Code: `Terminal > Run Task > Compila progetto PlatformIO`
   - CLI: `platformio run`
3. Flash:
   - VS Code: `PlatformIO: Upload`
   - CLI: `platformio run --target upload`
4. Aprire monitor seriale 115200 baud (porta es. `COM6`).

## Provisioning Iniziale
1. Alimentare il dispositivo (prima volta nessuna credenziale → provisioning).
2. Collegarsi alla rete WiFi: `ESP32-CAM-Setup` (pass `12345678`).
3. Si aprirà (o forzare) il captive portal. In caso non si apra automaticamente: visitare `http://192.168.4.1`.
4. Selezionare rete, inserire password, opzionalmente cambiare nome dispositivo, cliccare **Connetti**.
5. Il device riavvia e tenta connessione. Su successo entra in modalità normale.

## Uso in Modalità Normale
- Accedere via IP stampato sulla seriale o (se attivo) `http://<nome>.local`.
- Pagina live: pulsanti per qualità (JPEG) e frame size, refresh, foto, reset WiFi.
- Endpoint streaming MJPEG: `/stream` (utilizzabile anche in player/iframe).

## Endpoint HTTP / API
| Endpoint | Metodo | Modalità | Descrizione |
|----------|--------|----------|-------------|
| `/` | GET | Entrambe | Setup page (provisioning) o Live camera (normale) |
| `/scan` | GET | Provisioning | JSON lista reti WiFi |
| `/save` | POST (form-data) | Provisioning | Salva `ssid`, `password`, `deviceName` |
| `/stream` | GET | Normale | Stream MJPEG (`multipart/x-mixed-replace`) |
| `/capture` | GET | Normale | Foto singola JPEG (download) |
| `/control?quality=<q>` | GET | Normale | Set qualità JPEG (più basso = migliore) |
| `/control?framesize=<SIZE>` | GET | Normale | Cambia risoluzione (`VGA`, `SVGA`, `XGA`) |
| `/info` | GET | Entrambe | JSON: name, ip, mode |
| `/reset` | GET | Entrambe | Cancella credenziali e riavvia |

Note captive portal: vari path di probe (es. `/generate_204`, `/hotspot-detect.html`, ecc.) reindirizzano automaticamente.

## Comandi Seriali
| Comando | Azione |
|---------|--------|
| `i` | Stampa IP STA e/o AP, URL di accesso |
| `m` | Riavvia e ristampa servizio mDNS (`http://<nome>.local`) |

All'avvio è già stampato l'IP se connesso. Nessun tasto reset richiesto: usare i/m.

## mDNS
- Attivato solo se la connessione STA va a buon fine.
- Nome derivato da `device_name` con spazi → `-`.
- Accesso: `http://<device_name_sanitizzato>.local`
- Se non risolve: provare comando seriale `m`, oppure verificare supporto mDNS nel sistema operativo (Windows richiede a volte Bonjour).

## Personalizzazione
Modificare in `main.cpp`:
- `device_name` valore di default.
- Credenziali AP: `ap_ssid`, `ap_password`.
- Frame iniziale: `camera_config.frame_size`.
- Qualità JPEG: `camera_config.jpeg_quality` (0 = max, 63 = peggiore; tipico 10–15).
- Aggiungere nuovi endpoint via `server.on(...)` prima di `server.begin()`.

## Troubleshooting
| Problema | Possibili Cause / Soluzioni |
|----------|-----------------------------|
| Monitor seriale vuoto | Controlla baud 115200, corretto `COM`. Stacca/riattacca USB. Flags USB CDC già abilitati. |
| Non parte captive portal | Cancella credenziali via `/reset` o svuota NVS (oppure forzare AP cambiando `ssid_stored` manualmente) |
| Stream si blocca | Segnale WiFi debole / PSRAM insufficiente / browser tab sospesa. Ridurre qualità o frame size. |
| mDNS non risolve | Usa IP diretto; invia `m` via seriale; installa Bonjour (Windows). |
| Nessun IP stampato | Connessione fallita → modalità provisioning (vedi AP). |
| Foto corrotta | Aumenta `fb_count` o abbassa frame size. |

## Sicurezza
- AP provisioning usa password statica (`12345678`) → cambiarla prima di distribuzione.
- Nessuna autenticazione sugli endpoint (valutare Basic Auth o token se necessario).
- Streaming MJPEG in chiaro (HTTP). Per WAN considerare proxy HTTPS esterno.

## Changelog
- **v0.1.0**: Provisioning captive portal, streaming MJPEG, controllo qualità/frame, salvataggio credenziali, mDNS opzionale, comandi seriali, watchdog.

## Licenza
Inserire la licenza desiderata (es. MIT). Aggiungere un file `LICENSE` se necessario.

---
### Breve Riassunto (English)
ESP32-S3 Camera firmware with WiFi captive portal provisioning, MJPEG streaming, snapshot, basic controls, credential persistence, mDNS and simple serial commands (`i`, `m`). Easy to build with PlatformIO.

---
### Prossimi Possibili Miglioramenti
- Autenticazione / protezione stream
- Regolazione parametri avanzati sensore (ISO, esposizione) via UI
- API WebSocket per eventi
- Salvataggio immagini su SD / SPIFFS

Contributi e suggerimenti benvenuti.
