/*
  Station météo ESP32-C6 SuperMini — Arduino IDE
  Première configuration par point d'accès Wi-Fi et portail local
  ArduinoOTA une fois connecté au Wi-Fi domestique
  HTTP JSON : http://adresse-ip/api/status
  MQTT : publication des mesures et MQTT Discovery Home Assistant
  Bibliotheques supplementaires : PubSubClient, DHT sensor library (Adafruit), Adafruit Unified Sensor

  Matériel (à vérifier avant raccordement) :
  GPIO2 : anémomètre, contact sec vers GND, pull-up interne
  GPIO3 : pluviomètre, contact sec vers GND, pull-up interne
  GPIO0 : girouette résistive, 10 kOhm entre 3V3 et GPIO0,
          girouette entre GPIO0 et GND
  GPIO5 : DHT22, VCC=GPIO4, GND=GND, DATA=GPIO5 et 5.1 kOhm vers GPIO4
  USB-C : alimentation 5 V de la carte, GPIO jamais alimentés en 5 V

  Bibliothèques fournies par ESP32 Arduino Core : WiFi, WebServer,
  DNSServer, Preferences, ArduinoOTA.
*/
#include <Arduino.h>
#include <WiFi.h>
#include <WebServer.h>
#include <DNSServer.h>
#include <Preferences.h>
#include <ArduinoOTA.h>
#include <Update.h>
#include <PubSubClient.h>
#include <DHT.h>
#include <math.h>

constexpr uint8_t PIN_WIND = 2;
constexpr uint8_t PIN_RAIN = 3;
constexpr uint8_t PIN_VANE = 0;
constexpr uint8_t PIN_TEMP_POWER = 4;
constexpr uint8_t PIN_TEMP_DATA = 5; // DHT22 DATA, resistance 5.1 kOhm vers GPIO4
constexpr float R_PULLUP_OHM = 10000.0f;
constexpr float RAIN_MM_PER_TIP = 0.3f;
constexpr float WIND_KMH_PER_HZ = 2.4f; // 2 impulsions/tour, 2.4 km/h par imp/s 
constexpr uint32_t WIND_DEBOUNCE_US = 5000;
constexpr uint32_t RAIN_DEBOUNCE_US = 500000;
constexpr uint32_t WIND_SAMPLE_MS = 1000;
constexpr uint32_t TEMP_SAMPLE_MS = 10000;
constexpr uint32_t DHT_RETRY_MS = 600000; // intervalle minimal entre tentatives
constexpr uint32_t MQTT_PUBLISH_MS = 5000;
constexpr uint32_t SAVE_RAIN_MS = 300000;
constexpr char AP_SSID[] = "Meteo-C6-Setup";
constexpr char AP_PASSWORD[] = "Meteo-C6-Setup"; // changer avant déploiement

WebServer server(80);
DNSServer dns;
Preferences prefs;
bool portalMode = false;
bool otaReady = false;
bool webOtaSuccess = false;
uint32_t webOtaRestartAt = 0;
uint32_t configRestartAt = 0;
String wifiSsid, wifiPassword;
String mqttHost, mqttUser, mqttPassword;
bool useStaticIp = false;
String staticIp, staticGateway, staticMask, staticDns;
uint16_t mqttPort = 1883;
WiFiClient mqttNet;
PubSubClient mqtt(mqttNet);
uint32_t lastMqttAttempt = 0;
uint32_t lastMqttPublish = 0;
uint32_t mqttAttempts = 0;
uint32_t mqttLastAttemptAt = 0;
int mqttLastResult = -99;
bool mqttLastSuccess = false;
bool mqttRetryRequested = false;
constexpr char MQTT_BASE[] = "meteo_c6";
constexpr char MQTT_STATE[] = "meteo_c6/state";
constexpr char MQTT_AVAIL[] = "meteo_c6/availability";

portMUX_TYPE pulseMux = portMUX_INITIALIZER_UNLOCKED;
volatile uint32_t windPulses = 0;
volatile uint8_t rainRawState = HIGH;
uint8_t rainStableState = HIGH;
volatile uint32_t lastWindUs = 0;
volatile uint32_t lastRainUs = 0;
uint32_t lastWindSample = 0;
uint32_t lastRainSave = 0;
uint32_t totalRainTips = 0;
float windKmh = 0;
float windAverage10min = 0;
float windGust3s = 0;
float windGustPeak10min = 0;
// Historique de 600 mesures de 1 seconde : moyenne glissante sur 10 minutes.
float windHistory[600] = {0};
uint16_t windHistoryIndex = 0, windHistoryCount = 0;
float windHistorySum = 0;
float windLast3[3] = {0};
uint8_t wind3Index = 0, wind3Count = 0;
// Historique glissant des rafales 3 s pour obtenir le maximum des 10 dernieres minutes.
float gustHistory[600] = {0};
uint16_t gustHistoryIndex = 0, gustHistoryCount = 0;
DHT dht(PIN_TEMP_DATA, DHT22);
float temperatureC = NAN;
float humidityPct = NAN;
uint32_t lastTempRequest = 0;
uint8_t dhtFailures = 0;
uint8_t dhtPowerPhase = 1; // 0=normal, 1=stabilisation, 2=coupure
uint32_t dhtPhaseAt = 0;
uint32_t dhtLastRecovery = 0;
bool dhtRecoveryTried = false;


void ARDUINO_ISR_ATTR onWindPulse() {
  const uint32_t now = micros();
  portENTER_CRITICAL_ISR(&pulseMux);
  if ((uint32_t)(now - lastWindUs) >= WIND_DEBOUNCE_US) {
    windPulses++;
    lastWindUs = now;
  }
  portEXIT_CRITICAL_ISR(&pulseMux);
}
void ARDUINO_ISR_ATTR onRainPulse() {
  const uint32_t now = micros();
  portENTER_CRITICAL_ISR(&pulseMux);
  rainRawState = digitalRead(PIN_RAIN);
  lastRainUs = now;
  portEXIT_CRITICAL_ISR(&pulseMux);
}

// Table nominale WH-SP-WD : à vérifier avec les mesures réelles de la girouette.
struct VanePoint { float ohms; float degrees; };
constexpr VanePoint vaneTable[] = {
  {33000,0}, {6570,22.5}, {8200,45}, {891,67.5},
  {1000,90}, {688,112.5}, {2200,135}, {1410,157.5},
  {3900,180}, {3140,202.5}, {16000,225}, {14120,247.5},
  {120000,270}, {42120,292.5}, {64900,315}, {21880,337.5}
};

float vaneDegrees(float &resistanceOhms, uint32_t &millivolts) {
  // Moyenne pour réduire le bruit de l'ADC.
  uint32_t sum = 0;
  for (int i = 0; i < 12; i++) { sum += analogReadMilliVolts(PIN_VANE); delay(2); }
  millivolts = sum / 12;
  if (millivolts <= 5 || millivolts >= 3290) {
    resistanceOhms = NAN;
    return NAN; // circuit ouvert, court-circuit ou lecture hors plage
  }
  resistanceOhms = R_PULLUP_OHM * (float)millivolts / (3300.0f - (float)millivolts);
  float bestError = INFINITY;
  float bestAngle = NAN;
  for (const auto &v : vaneTable) {
    const float error = fabsf(logf(resistanceOhms / v.ohms));
    if (error < bestError) { bestError = error; bestAngle = v.degrees; }
  }
  // Rejette une valeur très éloignée des résistances nominales.
  return bestError <= 0.22f ? bestAngle : NAN;
}

void updateMeasurements() {
  // Valider uniquement un nouvel etat reste stable pendant 500 ms.
  portENTER_CRITICAL(&pulseMux);
  if (rainRawState != rainStableState &&
      digitalRead(PIN_RAIN) == rainRawState &&
      (uint32_t)(micros() - lastRainUs) >= RAIN_DEBOUNCE_US) {
    rainStableState = rainRawState;
    totalRainTips++;
  }
  portEXIT_CRITICAL(&pulseMux);

  const uint32_t now = millis();
  if (now - lastWindSample >= WIND_SAMPLE_MS) {
    uint32_t pulses;
    portENTER_CRITICAL(&pulseMux);
    pulses = windPulses;
    windPulses = 0;
    portEXIT_CRITICAL(&pulseMux);
    const float seconds = (now - lastWindSample) / 1000.0f;
    windKmh = (pulses / seconds) * WIND_KMH_PER_HZ;
    if (windHistoryCount == 600) windHistorySum -= windHistory[windHistoryIndex];
    else windHistoryCount++;
    windHistory[windHistoryIndex] = windKmh;
    windHistorySum += windKmh;
    windHistoryIndex = (windHistoryIndex + 1) % 600;
    windAverage10min = windHistorySum / windHistoryCount;

    windLast3[wind3Index] = windKmh;
    wind3Index = (wind3Index + 1) % 3;
    if (wind3Count < 3) wind3Count++;
    float sum3 = 0;
    for (uint8_t i = 0; i < wind3Count; i++) sum3 += windLast3[i];
    windGust3s = sum3 / wind3Count;
    // Chaque seconde, calcul du maximum des rafales 3 s sur 10 min.
    // La rafale 3 s courante peut etre plus faible que le vent moyen 10 min.
    gustHistory[gustHistoryIndex] = windGust3s;
    gustHistoryIndex = (gustHistoryIndex + 1) % 600;
    if (gustHistoryCount < 600) gustHistoryCount++;
    windGustPeak10min = 0;
    for (uint16_t i = 0; i < gustHistoryCount; ++i) {
      if (gustHistory[i] > windGustPeak10min) windGustPeak10min = gustHistory[i];
    }
    lastWindSample = now;
  }
  if (now - lastRainSave >= SAVE_RAIN_MS) {
    prefs.putUInt("rainTips", totalRainTips);
    lastRainSave = now;
  }
}

// Lecture DHT22 : une acquisition toutes les 10 secondes.
void updateTemperature() {
  const uint32_t now = millis();
  if (dhtPowerPhase == 2) {
    if (now - dhtPhaseAt >= 5000) {
      digitalWrite(PIN_TEMP_POWER, HIGH);
      dhtPowerPhase = 1;
      dhtPhaseAt = now;
    }
    return;
  }
  if (dhtPowerPhase == 1) {
    if (now - dhtPhaseAt < 3000) return;
    dht.begin();
    dhtPowerPhase = 0;
    lastTempRequest = 0;
  }
  if (lastTempRequest != 0 && now - lastTempRequest < TEMP_SAMPLE_MS) return;
  lastTempRequest = now == 0 ? 1 : now;

  const float h = dht.readHumidity();
  const float t = dht.readTemperature();
  // Une lecture en echec est transmise comme null dans le JSON.
  temperatureC = (!isnan(t) && t >= -40.0f && t <= 80.0f) ? t : NAN;
  humidityPct = (!isnan(h) && h >= 0.0f && h <= 100.0f) ? h : NAN;

  if (!isnan(temperatureC) && !isnan(humidityPct)) {
    dhtFailures = 0;
    dhtRecoveryTried = false;
    return;
  }
  if (dhtFailures < 3) dhtFailures++;
  if (dhtFailures >= 3 && (!dhtRecoveryTried || now - dhtLastRecovery >= DHT_RETRY_MS)) {
    dhtRecoveryTried = true;
    dhtLastRecovery = now;
    dhtFailures = 0;
    pinMode(PIN_TEMP_DATA, INPUT);
    digitalWrite(PIN_TEMP_POWER, LOW);
    dhtPowerPhase = 2;
    dhtPhaseAt = now;
    Serial.println("DHT22 : reinitialisation electrique GPIO4");
  }
}

const char* cardinalDirection(float degrees) {
  static const char* labels[16] = {
    "N", "NNE", "NE", "ENE", "E", "ESE", "SE", "SSE",
    "S", "SSO", "SO", "OSO", "O", "ONO", "NO", "NNO"
  };
  if (isnan(degrees)) return nullptr;
  int index = ((int)lroundf(degrees / 22.5f)) % 16;
  if (index < 0) index += 16;
  return labels[index];
}

String jsonStatus() {
  float vaneResistance;
  uint32_t vaneMv;
  float direction = vaneDegrees(vaneResistance, vaneMv);
  String s = "{";
  s += "\"device\":\"Meteo-C6\",";
  s += "\"wifi_connected\":" + String(WiFi.status() == WL_CONNECTED ? "true" : "false") + ",";
  s += "\"ip\":\"" + (WiFi.status() == WL_CONNECTED ? WiFi.localIP().toString() : WiFi.softAPIP().toString()) + "\",";
  s += "\"wind_kmh\":" + String(windKmh, 2) + ",";
  s += "\"wind_average_10min_kmh\":" + String(windAverage10min, 2) + ",";
  s += "\"wind_gust_3s_kmh\":" + String(windGust3s, 2) + ",";
  s += "\"wind_gust_peak_kmh\":" + String(windGustPeak10min, 2) + ",";
  s += "\"rain_total_mm\":" + String(totalRainTips * RAIN_MM_PER_TIP, 1) + ",";
  s += "\"rain_total_tips\":" + String(totalRainTips) + ",";
  s += "\"wind_direction_deg\":" + (isnan(direction) ? String("null") : String(direction, 1)) + ",";
  const char* cardinal = cardinalDirection(direction);
  s += "\"wind_direction_cardinal\":" + (cardinal ? "\"" + String(cardinal) + "\"" : String("null")) + ",";
  s += "\"vane_resistance_ohms\":" + (isnan(vaneResistance) ? String("null") : String(vaneResistance, 0)) + ",";
  s += "\"vane_millivolts\":" + String(vaneMv) + ",";
  s += "\"temperature_c\":" + (isnan(temperatureC) ? String("null") : String(temperatureC, 2)) + ",";
  s += "\"humidity_pct\":" + (isnan(humidityPct) ? String("null") : String(humidityPct, 1)) + ",";
  s += "\"temperature_sensor\":\"DHT22 GPIO5 / VCC GPIO4\",";
  s += "\"uptime_seconds\":" + String(millis() / 1000UL);
  s += "}";
  return s;
}

String htmlEscape(String s) {
  s.replace("&", "&amp;"); s.replace("<", "&lt;");
  s.replace(">", "&gt;"); s.replace("\"", "&quot;");
  return s;
}

String mqttConfig(const char* key, const char* name, const char* unit,
                  const char* deviceClass, const char* stateClass) {
  String j = "{\"name\":\"" + String(name) + "\",\"unique_id\":\"meteo_c6_" + String(key) + "\",";
  j += "\"state_topic\":\"" + String(MQTT_STATE) + "\",\"value_template\":\"{{ value_json." + String(key) + " }}\",";
  j += "\"availability_topic\":\"" + String(MQTT_AVAIL) + "\",\"payload_available\":\"online\",\"payload_not_available\":\"offline\",";
  if (strlen(unit)) j += "\"unit_of_measurement\":\"" + String(unit) + "\",";
  if (strlen(deviceClass)) j += "\"device_class\":\"" + String(deviceClass) + "\",";
  if (strlen(stateClass)) j += "\"state_class\":\"" + String(stateClass) + "\",";
  j += "\"device\":{\"identifiers\":[\"meteo_c6_supermini\"],\"name\":\"Station meteo jardin\",\"manufacturer\":\"DIY\",\"model\":\"ESP32-C6 SuperMini\"}}";
  return j;
}

void publishDiscovery() {
  struct Def {const char* key; const char* label; const char* unit; const char* deviceClass; const char* stateClass;};
  const Def defs[] = {
    {"wind_kmh", "Vitesse du vent", "km/h", "wind_speed", "measurement"},
    {"wind_average_10min_kmh", "Vent moyen 10 min", "km/h", "wind_speed", "measurement"},
    {"wind_gust_3s_kmh", "Rafale 3 s", "km/h", "wind_speed", "measurement"},
    {"wind_gust_peak_kmh", "Rafale maximale 10 min", "km/h", "wind_speed", "measurement"},
    {"temperature_c", "Temperature exterieure", "°C", "temperature", "measurement"},
    {"humidity_pct", "Humidite exterieure", "%", "humidity", "measurement"},
    {"rain_total_mm", "Pluie cumulee", "mm", "precipitation", "total_increasing"},
    {"wind_direction_deg", "Direction du vent", "°", "", "measurement"},
    {"wind_direction_cardinal", "Direction cardinale", "", "", ""},
    {"vane_resistance_ohms", "Resistance girouette", "Ω", "", "measurement"}
  };
  for (const auto &d : defs) {
    String topic = "homeassistant/sensor/meteo_c6/" + String(d.key) + "/config";
    String payload = mqttConfig(d.key, d.label, d.unit, d.deviceClass, d.stateClass);
    mqtt.publish(topic.c_str(), payload.c_str(), true);
    mqtt.loop();
    delay(20);
  }
}

void serviceMqtt() {
  if (WiFi.status() != WL_CONNECTED || mqttHost.isEmpty()) return;
  if (!mqtt.connected()) {
    if (millis() - lastMqttAttempt < 5000) return;
    lastMqttAttempt = millis();
    mqttLastAttemptAt = lastMqttAttempt;
    mqttAttempts++;
    String clientId = "meteo-c6-" + String((uint32_t)ESP.getEfuseMac(), HEX);
    mqtt.setServer(mqttHost.c_str(), mqttPort);
    mqtt.setBufferSize(1024);
    bool ok = mqtt.connect(clientId.c_str(), mqttUser.c_str(), mqttPassword.c_str(), MQTT_AVAIL, 1, true, "offline");
    mqttLastSuccess = ok;
    mqttLastResult = mqtt.state();
    if (ok) {
      mqtt.publish(MQTT_AVAIL, "online", true);
      publishDiscovery();
      lastMqttPublish = 0;
      Serial.println("MQTT connecte, discovery publiee");
    } else {
      Serial.printf("MQTT connexion echouee, code %d\n", mqtt.state());
    }
  }
  if (!mqtt.connected()) return;
  mqtt.loop();
  if (lastMqttPublish == 0 || millis() - lastMqttPublish >= MQTT_PUBLISH_MS) {
    String payload = jsonStatus();
    if (mqtt.publish(MQTT_STATE, payload.c_str(), true)) {
      lastMqttPublish = millis();
    }
  }
}

void startPortal() {
  portalMode = true;
  WiFi.mode(WIFI_AP_STA);
  WiFi.softAP(AP_SSID, AP_PASSWORD);
  dns.start(53, "*", WiFi.softAPIP());
  Serial.printf("Portail Wi-Fi : SSID %s, IP %s\n", AP_SSID, WiFi.softAPIP().toString().c_str());
}

String mqttDiagnosticJson() {
  String s = "{";
  s += "\"wifi_connected\":" + String(WiFi.status() == WL_CONNECTED ? "true" : "false") + ",";
  s += "\"ip\":\"" + WiFi.localIP().toString() + "\",";
  s += "\"mqtt_connected\":" + String(mqtt.connected() ? "true" : "false") + ",";
  s += "\"mqtt_host\":\"" + htmlEscape(mqttHost) + "\",";
  s += "\"mqtt_port\":" + String(mqttPort) + ",";
  s += "\"mqtt_user_configured\":" + String(!mqttUser.isEmpty() ? "true" : "false") + ",";
  s += "\"mqtt_password_configured\":" + String(!mqttPassword.isEmpty() ? "true" : "false") + ",";
  s += "\"attempts\":" + String(mqttAttempts) + ",";
  s += "\"last_result\":" + String(mqttLastResult) + ",";
  s += "\"last_attempt_seconds_ago\":" + (mqttAttempts ? String((millis() - mqttLastAttemptAt) / 1000UL) : String("null"));
  s += "}";
  return s;
}

void setupHttp() {
  server.on("/api/mqtt", HTTP_GET, []() {
    server.sendHeader("Cache-Control", "no-store");
    server.send(200, "application/json; charset=utf-8", mqttDiagnosticJson());
  });
  server.on("/api/mqtt/retry", HTTP_POST, []() {
    if (portalMode) { server.send(403, "text/plain", "Indisponible en mode portail"); return; }
    mqttRetryRequested = true;
    server.send(200, "text/plain; charset=utf-8", "Nouvelle tentative demandee");
  });
  server.on("/diagnostic", HTTP_GET, []() {
    static const char PAGE[] PROGMEM = R"DIAGHTML(<!doctype html><html lang="fr"><head><meta charset="utf-8"><meta name="viewport" content="width=device-width,initial-scale=1"><title>Diagnostic MQTT - Meteo C6</title><style>
:root{color-scheme:dark;font-family:system-ui,Arial,sans-serif}body{background:#101827;color:#e9f1ff;margin:0}.wrap{max-width:760px;margin:35px auto;padding:0 18px}a{color:#90d8ff}.card{background:#1b273b;border:1px solid #33415a;border-radius:16px;padding:22px;margin-top:18px}h1{font-size:28px}dl{display:grid;grid-template-columns:1fr 1fr;gap:12px}dt{color:#b3c5dc}dd{margin:0;font-weight:650;overflow-wrap:anywhere}button{background:#56b7f3;color:#081423;border:0;border-radius:9px;padding:12px 18px;font-weight:700;cursor:pointer}.ok{color:#8bf3c2}.bad{color:#ffb0a7}small{color:#b3c5dc}@media(max-width:540px){dl{grid-template-columns:1fr}}
</style></head><body><main class="wrap"><p><a href="/">← Tableau de bord</a> · <a href="/config">Configuration</a></p><h1>Diagnostic MQTT</h1><div class="card"><dl id="values"><dt>Chargement…</dt></dl><p id="explain"></p><button id="retry">Relancer la connexion MQTT</button><p id="action"></p><small>Actualisation automatique toutes les 3 secondes. Aucun mot de passe n'est affiché.</small></div></main><script>
const labels={wifi_connected:'Wi-Fi connecté',ip:'Adresse IP',mqtt_connected:'MQTT connecté',mqtt_host:'Broker MQTT',mqtt_port:'Port MQTT',mqtt_user_configured:'Utilisateur renseigné',mqtt_password_configured:'Mot de passe renseigné',attempts:'Tentatives depuis le démarrage',last_result:'Dernier code MQTT',last_attempt_seconds_ago:'Dernière tentative (secondes)'};
const reasons={'-99':'Aucune tentative effectuée','-4':'Délai de connexion dépassé','-3':'Connexion perdue','-2':'Connexion réseau impossible','-1':'Déconnecté','0':'Connexion établie','1':'Protocole MQTT refusé','2':'Identifiant client refusé','3':'Broker indisponible','4':'Utilisateur ou mot de passe refusé','5':'Accès non autorisé'};
async function refresh(){try{let r=await fetch('/api/mqtt',{cache:'no-store'});if(!r.ok)throw Error('HTTP '+r.status);let d=await r.json();document.getElementById('values').innerHTML=Object.entries(labels).map(([k,l])=>'<dt>'+l+'</dt><dd>'+((typeof d[k]==='boolean')?(d[k]?'Oui':'Non'):(d[k]??'—'))+'</dd>').join('');document.getElementById('explain').textContent='Diagnostic : '+(d.mqtt_connected?'Connexion MQTT active':(reasons[d.last_result]||'Code inconnu'))}catch(e){document.getElementById('explain').textContent='Lecture impossible : '+e.message}};
document.getElementById('retry').onclick=async()=>{document.getElementById('action').textContent='Tentative demandée…';try{let r=await fetch('/api/mqtt/retry',{method:'POST'});if(!r.ok)throw Error('HTTP '+r.status);setTimeout(refresh,1500)}catch(e){document.getElementById('action').textContent=e.message}};refresh();setInterval(refresh,3000);
</script></body></html>)DIAGHTML";
    server.send_P(200, "text/html; charset=utf-8", PAGE);
  });
  server.on("/api/status", HTTP_GET, []() {
    server.sendHeader("Cache-Control", "no-store");
    server.send(200, "application/json; charset=utf-8", jsonStatus());
  });
  auto pageHandler = []() {
    if (portalMode || server.uri() == "/config") {
      String h = "<!doctype html><html lang='fr'><meta name='viewport' content='width=device-width, initial-scale=1'><meta charset='utf-8'>";
      h += "<title>Meteo C6 - Configuration</title><body style='font:16px Arial;max-width:460px;margin:35px auto;padding:15px'>";
      h += "<h2>Configuration Meteo C6</h2><p><a href='/'>Retour au tableau de bord</a></p><form method='POST' action='/save'>";
      h += "<p>Nom du Wi-Fi<br><input name='ssid' required maxlength='32' style='width:100%' value='" + htmlEscape(wifiSsid) + "'></p>";
      h += "<p>Mot de passe Wi-Fi (laisser vide pour conserver l'existant)<br><input name='password' type='password' style='width:100%' autocomplete='new-password'></p>";
      h += "<h3>Adresse IP de la station</h3>";
      h += "<p><label><input type='checkbox' name='static_ip' value='1' " + String(useStaticIp ? "checked" : "") + "> Utiliser une IP fixe (sinon DHCP)</label></p>";
      h += "<p>Adresse IP<br><input name='ip' placeholder='192.168.0.90' value='" + htmlEscape(staticIp) + "'></p>";
      h += "<p>Passerelle<br><input name='gateway' placeholder='192.168.0.1' value='" + htmlEscape(staticGateway) + "'></p>";
      h += "<p>Masque<br><input name='mask' placeholder='255.255.255.0' value='" + htmlEscape(staticMask) + "'></p>";
      h += "<p>DNS<br><input name='dns' placeholder='192.168.0.1' value='" + htmlEscape(staticDns) + "'></p>";
      h += "<h3>MQTT / Home Assistant</h3>";
      h += "<p>Adresse du broker MQTT<br><input name='mqtt_host' placeholder='192.168.0.81' style='width:100%' value='" + htmlEscape(mqttHost) + "'></p>";
      h += "<p>Port MQTT<br><input name='mqtt_port' type='number' min='1' max='65535' value='" + String(mqttPort) + "'></p>";
      h += "<p>Utilisateur MQTT<br><input name='mqtt_user' value='" + htmlEscape(mqttUser) + "'></p>";
      h += "<p>Mot de passe MQTT (laisser vide pour conserver l'existant)<br><input name='mqtt_password' type='password' autocomplete='new-password'></p>";
      h += "<p>Temperature et humidite : DHT22 DATA GPIO5, VCC GPIO4.</p>";
      h += "<button type='submit'>Enregistrer et redemarrer</button></form></body></html>";
      server.send(200, "text/html; charset=utf-8", h);
    } else {
      static const char DASHBOARD[] PROGMEM = R"METEOHTML(<!doctype html><html lang="fr"><head><meta charset="utf-8"><meta name="viewport" content="width=device-width,initial-scale=1"><title>Station météo · Jardin</title><style>
:root{color-scheme:dark;font-family:system-ui,-apple-system,Segoe UI,sans-serif}*{box-sizing:border-box}body{margin:0;background:#101827;color:#eef4ff}.wrap{max-width:1040px;margin:auto;padding:28px 18px}header{display:flex;justify-content:space-between;align-items:center;gap:16px;margin-bottom:28px}h1{font-size:clamp(25px,4vw,36px);margin:0}small,.muted{color:#a5b5cc}.pill{border-radius:20px;padding:8px 13px;background:#263247;color:#cbd5e1;font-size:13px}.pill.ok{background:#123d33;color:#8bf3c2}.grid{display:grid;grid-template-columns:repeat(2,minmax(0,1fr));gap:16px}.card{background:#1b273b;border:1px solid #33415a;border-radius:18px;padding:22px;min-height:166px}.card h2{font-size:15px;color:#b8c9e1;font-weight:500;margin:0 0 20px}.value{font-size:clamp(28px,4vw,43px);font-weight:700;letter-spacing:-1px}.unit{font-size:17px;color:#a5b5cc}.sub{color:#9eafc6;margin-top:10px}.footer{margin-top:22px;padding:16px;background:#1b273b;border-radius:14px;display:flex;flex-wrap:wrap;gap:12px;justify-content:space-between}.footer a{color:#90d8ff}.compass{display:inline-block;font-size:29px;color:#76d2ff;vertical-align:middle;margin-right:12px}@media(max-width:620px){.grid{grid-template-columns:1fr}header{align-items:flex-start;flex-direction:column}}
</style></head><body><div class="wrap"><header><div><h1>Station météo · Jardin</h1><small>ESP32-C6 SuperMini · Tableau de bord local</small></div><span id="connection" class="pill">Chargement…</span></header><div class="grid"><section class="card"><h2>🌬️ Vitesse du vent</h2><div><span id="wind" class="value">—</span> <span class="unit">km/h</span></div><div class="sub">Vent moyen 10 min : <span id="windavg">—</span> km/h · Rafale 3 s : <span id="gust">—</span> km/h</div></section><section class="card"><h2>🧭 Direction du vent</h2><div><span class="compass" id="arrow">➤</span><span id="cardinal" class="value">—</span> <span class="unit" id="degrees">— °</span></div><div class="sub">Direction sur 16 secteurs</div></section><section class="card"><h2>🌧️ Pluviométrie cumulée</h2><div><span id="rain" class="value">—</span> <span class="unit">mm</span></div><div class="sub" id="tips">— basculements</div></section><section class="card"><h2>📡 État de la station</h2><div id="ip" class="value" style="font-size:27px">—</div><div class="sub" id="uptime">Durée de fonctionnement : —</div><div class="sub">OTA Wi-Fi · MQTT Home Assistant</div></section><section class="card"><h2>🌡️ Température extérieure</h2><div><span id="temperature" class="value">—</span> <span class="unit">°C</span></div><div class="sub">DHT22 · GPIO5 DATA · GPIO4 VCC · Humidité : <span id="humidity">—</span> %</div></section></div><div class="footer"><span id="updated" class="muted">En attente de mesures…</span><span><a href="/config">⚙ Configuration Wi-Fi / MQTT</a> · <a href="/api/status">Voir les données JSON ↗</a> · <a href="/diagnostic">Diagnostic MQTT</a></span></div>
<section class="card" style="margin-top:18px;min-height:0"><h2>⬆ Mise à jour du logiciel (OTA)</h2>
<p class="muted">Sélectionner le fichier <b>.bin</b> compilé dans Arduino IDE, puis envoyer la mise à jour. Ne pas couper l'alimentation.</p>
<form id="otaForm" action="/update" method="POST" enctype="multipart/form-data">
<input type="file" name="firmware" accept=".bin,application/octet-stream" required style="max-width:100%;margin:10px 0 16px">
<button type="submit" style="background:#56b7f3;color:#081423;border:0;border-radius:10px;padding:12px 20px;font-weight:700;cursor:pointer">Installer la mise à jour</button>
</form><p id="otaMessage" class="muted" role="status"></p></section></div><script>
const el=id=>document.getElementById(id);const number=(v,d=1)=>typeof v==='number'&&Number.isFinite(v)?v.toFixed(d).replace('.',','):'—';async function refresh(){try{const r=await fetch('/api/status',{cache:'no-store'});if(!r.ok)throw Error('HTTP '+r.status);const s=await r.json();el('wind').textContent=number(s.wind_kmh);el('windavg').textContent=number(s.wind_average_10min_kmh);el('gust').textContent=number(s.wind_gust_3s_kmh);el('temperature').textContent=number(s.temperature_c);el('humidity').textContent=number(s.humidity_pct);el('rain').textContent=number(s.rain_total_mm);el('tips').textContent=(s.rain_total_tips??'—')+' basculements';el('cardinal').textContent=s.wind_direction_cardinal??'—';el('degrees').textContent=s.wind_direction_deg==null?'— °':number(s.wind_direction_deg)+'°';el('arrow').style.transform=s.wind_direction_deg==null?'none':'rotate('+(-90+s.wind_direction_deg)+'deg)';el('ip').textContent=s.ip??'—';el('uptime').textContent='Fonctionnement : '+Math.floor((s.uptime_seconds??0)/3600)+' h '+Math.floor(((s.uptime_seconds??0)%3600)/60)+' min';el('connection').textContent=s.wifi_connected?'● Wi-Fi connecté':'● Mode configuration';el('connection').className=s.wifi_connected?'pill ok':'pill';el('updated').textContent='Dernière actualisation : '+new Date().toLocaleTimeString('fr-FR')}catch(e){el('connection').textContent='● Connexion perdue';el('connection').className='pill';el('updated').textContent='Impossible de lire les mesures : '+e.message}}refresh();setInterval(refresh,5000);
el('otaForm').addEventListener('submit',async e=>{e.preventDefault();const form=e.currentTarget;const f=form.querySelector('input[type=file]').files[0];if(!f)return;if(!f.name.toLowerCase().endsWith('.bin')){el('otaMessage').textContent='Choisir un fichier .bin';return}if(!confirm('Installer '+f.name+' et redémarrer la station ?'))return;const btn=form.querySelector('button');btn.disabled=true;el('otaMessage').textContent='Envoi du firmware en cours… Ne pas débrancher la station.';try{const r=await fetch('/update',{method:'POST',body:new FormData(form)});const msg=await r.text();el('otaMessage').textContent=msg;if(!r.ok)btn.disabled=false}catch(err){el('otaMessage').textContent='Erreur de transfert : '+err.message;btn.disabled=false}});
</script></body></html>)METEOHTML";
      server.send_P(200, "text/html; charset=utf-8", DASHBOARD);
    }
  };
  server.on("/", HTTP_GET, pageHandler);
  server.on("/config", HTTP_GET, pageHandler);
  // Mise à jour du firmware depuis le navigateur (aucun mot de passe demandé).
  // Ne fonctionne que sur le réseau Wi-Fi domestique, pas dans le portail AP.
  server.on("/update", HTTP_POST, []() {
    if (portalMode) {
      server.send(403, "text/plain; charset=utf-8", "Mise a jour indisponible en mode configuration.");
      return;
    }
    server.sendHeader("Connection", "close");
    if (webOtaSuccess && !Update.hasError()) {
      server.send(200, "text/plain; charset=utf-8", "Mise a jour terminee. Redemarrage de la station...");
      webOtaRestartAt = millis() + 1500;
    } else {
      server.send(500, "text/plain; charset=utf-8", "Echec de la mise a jour. Verifier le fichier .bin et reessayer.");
    }
  }, []() {
    if (portalMode) return;
    HTTPUpload &upload = server.upload();
    if (upload.status == UPLOAD_FILE_START) {
      webOtaSuccess = false;
      Serial.printf("OTA Web : reception %s\\n", upload.filename.c_str());
      if (!upload.filename.endsWith(".bin")) {
        Serial.println("OTA Web : fichier .bin requis");
        return;
      }
      if (!Update.begin(UPDATE_SIZE_UNKNOWN, U_FLASH)) {
        Update.printError(Serial);
      }
    } else if (upload.status == UPLOAD_FILE_WRITE) {
      if (Update.isRunning() && Update.write(upload.buf, upload.currentSize) != upload.currentSize) {
        Update.printError(Serial);
      }
    } else if (upload.status == UPLOAD_FILE_END) {
      if (Update.isRunning() && Update.end(true)) {
        webOtaSuccess = true;
        Serial.printf("OTA Web : %u octets installes\\n", upload.totalSize);
      } else {
        Update.printError(Serial);
      }
    } else if (upload.status == UPLOAD_FILE_ABORTED) {
      Update.abort();
      Serial.println("OTA Web : transfert interrompu");
    }
  });
  server.on("/save", HTTP_POST, []() {
    String ssid = server.arg("ssid");
    String password = server.arg("password");
    if (password.isEmpty()) password = wifiPassword;
    String broker = server.arg("mqtt_host");
    int port = server.arg("mqtt_port").toInt();
    String user = server.arg("mqtt_user");
    String mqpass = server.arg("mqtt_password");
    if (mqpass.isEmpty()) mqpass = mqttPassword;
    bool fixed = server.hasArg("static_ip");
    String ipText = server.arg("ip");
    String gwText = server.arg("gateway");
    String maskText = server.arg("mask");
    String dnsText = server.arg("dns");
    IPAddress ip, gw, mask, dnsIp;
    if (fixed && (!ip.fromString(ipText) || !gw.fromString(gwText) ||
                  !mask.fromString(maskText) || !dnsIp.fromString(dnsText) ||
                  ip == IPAddress(0,0,0,0) || gw == IPAddress(0,0,0,0) ||
                  mask == IPAddress(0,0,0,0) || dnsIp == IPAddress(0,0,0,0))) {
      server.send(400, "text/plain", "IP fixe : adresse, passerelle, masque ou DNS invalide"); return;
    }
    if (ssid.length() == 0 || ssid.length() > 32 || password.length() == 0 || port < 1 || port > 65535) {
      server.send(400, "text/plain", "Parametres invalides"); return;
    }
    prefs.putString("ssid", ssid);
    prefs.putString("password", password);
    prefs.putString("mqhost", broker);
    prefs.putUInt("mqport", port);
    prefs.putString("mquser", user);
    prefs.putString("mqpass", mqpass);
    prefs.putBool("fixedip", fixed);
    prefs.putString("ip", ipText);
    prefs.putString("gateway", gwText);
    prefs.putString("mask", maskText);
    prefs.putString("dns", dnsText);
    server.send(200, "text/html; charset=utf-8", "<meta charset='utf-8'><p>Configuration enregistree. Redemarrage...</p>");
    configRestartAt = millis() + 1500;
  });
  server.onNotFound([]() {
    if (portalMode) {
      server.sendHeader("Location", "http://192.168.4.1/", true);
      server.send(302, "text/plain", "");
    } else {
      server.send(404, "text/plain", "Introuvable");
    }
  });
  server.begin();
}

void setup() {
  Serial.begin(115200);
  delay(400);
  pinMode(PIN_WIND, INPUT_PULLUP);
  pinMode(PIN_RAIN, INPUT_PULLUP);
  pinMode(PIN_TEMP_DATA, INPUT);
  pinMode(PIN_TEMP_POWER, OUTPUT);
  digitalWrite(PIN_TEMP_POWER, HIGH);
  dhtPhaseAt = millis();
  rainStableState = rainRawState = digitalRead(PIN_RAIN);
  lastRainUs = micros();
  analogReadResolution(12);
  analogSetPinAttenuation(PIN_VANE, ADC_11db);
  attachInterrupt(digitalPinToInterrupt(PIN_WIND), onWindPulse, FALLING);
  attachInterrupt(digitalPinToInterrupt(PIN_RAIN), onRainPulse, CHANGE);
  prefs.begin("meteo-c6", false);
  totalRainTips = prefs.getUInt("rainTips", 0);
  wifiSsid = prefs.getString("ssid", "");
  wifiPassword = prefs.getString("password", "");
  mqttHost = prefs.getString("mqhost", "");
  mqttPort = (uint16_t)prefs.getUInt("mqport", 1883);
  mqttUser = prefs.getString("mquser", "");
  mqttPassword = prefs.getString("mqpass", "");
  useStaticIp = prefs.getBool("fixedip", false);
  staticIp = prefs.getString("ip", "");
  staticGateway = prefs.getString("gateway", "");
  staticMask = prefs.getString("mask", "");
  staticDns = prefs.getString("dns", "");

  WiFi.mode(WIFI_STA);
  if (!wifiSsid.isEmpty()) {
    if (useStaticIp) {
      IPAddress ip, gw, mask, dnsIp;
      if (ip.fromString(staticIp) && gw.fromString(staticGateway) &&
          mask.fromString(staticMask) && dnsIp.fromString(staticDns)) {
        if (!WiFi.config(ip, gw, mask, dnsIp)) Serial.println("Echec configuration IP fixe");
      } else {
        Serial.println("IP fixe enregistree invalide : retour au DHCP");
      }
    }
    WiFi.begin(wifiSsid.c_str(), wifiPassword.c_str());
    Serial.printf("Connexion au Wi-Fi %s", wifiSsid.c_str());
    uint32_t start = millis();
    while (WiFi.status() != WL_CONNECTED && millis() - start < 15000) {
      delay(250); Serial.print('.');
    }
    Serial.println();
  }
  if (WiFi.status() != WL_CONNECTED) {
    startPortal();
  } else {
    Serial.print("IP locale : "); Serial.println(WiFi.localIP());
    ArduinoOTA.setHostname("meteo-c6");
    ArduinoOTA.begin();
    otaReady = true;
    Serial.println("ArduinoOTA actif sans mot de passe (nom : meteo-c6)");
  }
  setupHttp();
  lastWindSample = millis();
  lastRainSave = millis();
}

void loop() {
  if (configRestartAt && (int32_t)(millis() - configRestartAt) >= 0) ESP.restart();
  if (webOtaRestartAt && (int32_t)(millis() - webOtaRestartAt) >= 0) ESP.restart();
  if (portalMode) dns.processNextRequest();
  server.handleClient();
  if (otaReady) ArduinoOTA.handle();
  updateMeasurements();
  updateTemperature();
  if (mqttRetryRequested) {
    mqttRetryRequested = false;
    mqtt.disconnect();
    lastMqttAttempt = millis() - 5000UL;
  }
  serviceMqtt();
  delay(2);
}
