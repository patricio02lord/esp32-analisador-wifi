#include <Arduino.h>
#include <WiFi.h>
#include <WebServer.h>
#include <SD_MMC.h>
#include <vector>
#include <algorithm>
#include <math.h>
#include "secrets.h"

// ===== Pinos =====
#define LED_VERDE    42
#define LED_AZUL     47
#define LED_VERMELHO 41
#define BUZZER_PIN   19
#define BOTAO_PIN    3

// ===== microSD (Freenove ESP32-S3) =====
#define SD_CLK 39
#define SD_CMD 38
#define SD_D0  40

WebServer web(80);
bool sdOK = false;

// ===== Redes encontradas =====
struct Rede { String ssid; int canal; int rssi; bool aberta; bool minha; };
std::vector<Rede> redes;
float ocupacao[14];          // canais 1..13 (potencia relativa)
int canalRecomendado = 0;
unsigned long ultimoScan = 0;
bool aScanear = false;

// ===== Mapa de cobertura =====
struct Ponto { String nome; int rssi; };
std::vector<Ponto> pontos;

// ===== Sinal ao vivo =====
float rssiMedio = -100;
bool primeiraLeitura = true;
unsigned long ultimaLeitura = 0, ultimoBip = 0, ultimoPrint = 0;
bool somLigado = false;

// ===== Botao =====
bool leituraAnt = HIGH, estavel = HIGH, longoFeito = false;
unsigned long ultMudanca = 0, inicioPressao = 0;

// ===== Utilitarios =====
void leds(bool verde, bool azul, bool vermelho) {
  digitalWrite(LED_VERDE, verde);
  digitalWrite(LED_AZUL, azul);
  digitalWrite(LED_VERMELHO, vermelho);
}

const char* qualidade(int r) {
  if (r >= -50) return "Excelente";
  if (r >= -60) return "Muito bom";
  if (r >= -67) return "Bom";
  if (r >= -72) return "Razoavel";
  if (r >= -80) return "Fraco";
  return "Muito fraco";
}

String jsonEsc(const String& s) {
  String o;
  for (char c : s) {
    if (c == '"' || c == '\\') { o += '\\'; o += c; }
    else if ((uint8_t)c < 0x20) o += ' ';
    else o += c;
  }
  return o;
}

// ===== Sinal ao vivo =====
void atualizarRSSI() {
  if (millis() - ultimaLeitura < 200) return;
  ultimaLeitura = millis();

  if (WiFi.status() != WL_CONNECTED) {
    rssiMedio = -100;
    primeiraLeitura = true;
    return;
  }
  int r = WiFi.RSSI();
  if (r >= 0 || r < -120) return;
  if (primeiraLeitura) { rssiMedio = r; primeiraLeitura = false; }
  else rssiMedio = 0.7f * rssiMedio + 0.3f * r;   // suaviza
}

void atualizarLEDs() {
  bool pisca = (millis() / 250) % 2;
  if (WiFi.status() != WL_CONNECTED) { leds(false, false, pisca); return; }
  int r = (int)rssiMedio;
  if (r >= -60)      leds(true,  false, false);   // bom
  else if (r >= -72) leds(false, true,  false);   // medio
  else if (r >= -85) leds(false, false, true);    // fraco
  else               leds(false, false, pisca);   // muito fraco
}

void atualizarSom() {
  if (!somLigado || WiFi.status() != WL_CONNECTED) return;
  int r = constrain((int)rssiMedio, -90, -40);
  unsigned long intervalo = map(r, -90, -40, 1000, 80);   // mais forte = mais rapido
  if (millis() - ultimoBip >= intervalo) {
    ultimoBip = millis();
    tone(BUZZER_PIN, 1800, 30);
  }
}

// ===== Analise de canais =====
void gerirScan() {
  if (!aScanear && (ultimoScan == 0 || millis() - ultimoScan > 20000)) {
    WiFi.scanNetworks(true, true);   // assincrono, inclui ocultas
    aScanear = true;
    return;
  }
  if (!aScanear) return;

  int n = WiFi.scanComplete();
  if (n == WIFI_SCAN_RUNNING) return;
  aScanear = false;
  ultimoScan = millis();
  if (n < 0) return;

  redes.clear();
  for (int c = 0; c < 14; c++) ocupacao[c] = 0;
  String meuBSSID = WiFi.BSSIDstr();

  for (int i = 0; i < n; i++) {
    Rede r;
    r.ssid   = WiFi.SSID(i).length() ? WiFi.SSID(i) : "(oculta)";
    r.canal  = WiFi.channel(i);
    r.rssi   = WiFi.RSSI(i);
    r.aberta = WiFi.encryptionType(i) == WIFI_AUTH_OPEN;
    r.minha  = WiFi.BSSIDstr(i) == meuBSSID;
    redes.push_back(r);

    if (r.minha) continue;   // o meu router nao conta como interferencia
    float pot = pow(10, r.rssi / 10.0);
    for (int c = 1; c <= 13; c++) {
      int d = abs(c - r.canal);
      if (d < 5) ocupacao[c] += pot * (5 - d) / 5.0;   // canais vizinhos sobrepoem-se
    }
  }
  std::sort(redes.begin(), redes.end(), [](const Rede& a, const Rede& b) { return a.rssi > b.rssi; });

  // Melhor canal entre os 3 que nao se sobrepoem: 1, 6, 11
  int cands[3] = {1, 6, 11};
  float melhor = 1e9;
  for (int c : cands) {
    if (ocupacao[c] < melhor) { melhor = ocupacao[c]; canalRecomendado = c; }
  }
  WiFi.scanDelete();
  Serial.printf("Scan: %d redes | o teu canal: %d | recomendado: %d\n",
                n, WiFi.channel(), canalRecomendado);
}

// ===== Pontos de cobertura =====
void guardarPonto(String nome) {
  nome.replace(",", " "); nome.replace("\n", " "); nome.replace("\r", " ");
  nome.trim();
  if (nome.length() > 30) nome = nome.substring(0, 30);
  if (!nome.length()) nome = "Ponto " + String(pontos.size() + 1);

  int r = (int)lround(rssiMedio);
  pontos.push_back({nome, r});

  if (sdOK) {
    bool novo = !SD_MMC.exists("/cobertura.csv");
    File f = SD_MMC.open("/cobertura.csv", FILE_APPEND);
    if (f) {
      if (novo) f.println("local,rssi_dbm,qualidade");
      f.printf("%s,%d,%s\n", nome.c_str(), r, qualidade(r));
      f.close();
    }
  }
  Serial.printf("Ponto guardado: %s = %d dBm (%s)\n", nome.c_str(), r, qualidade(r));
  tone(BUZZER_PIN, 2000, 80);
}

void loadPontos() {
  pontos.clear();
  if (!sdOK || !SD_MMC.exists("/cobertura.csv")) return;
  File f = SD_MMC.open("/cobertura.csv", FILE_READ);
  bool cabecalho = true;
  while (f.available()) {
    String l = f.readStringUntil('\n');
    l.trim();
    if (cabecalho) { cabecalho = false; continue; }
    int v1 = l.indexOf(',');
    int v2 = l.indexOf(',', v1 + 1);
    if (v1 > 0 && v2 > v1) pontos.push_back({l.substring(0, v1), l.substring(v1 + 1, v2).toInt()});
  }
  f.close();
}

// ===== Botao =====
void lerBotao() {
  bool r = digitalRead(BOTAO_PIN);
  if (r != leituraAnt) { ultMudanca = millis(); leituraAnt = r; }
  if (millis() - ultMudanca > 30 && r != estavel) {
    estavel = r;
    if (estavel == LOW) { inicioPressao = millis(); longoFeito = false; }
    else if (!longoFeito) guardarPonto("");          // clique curto
  }
  if (estavel == LOW && !longoFeito && millis() - inicioPressao > 1500) {
    longoFeito = true;                               // clique longo
    somLigado = !somLigado;
    tone(BUZZER_PIN, somLigado ? 1500 : 500, 200);
    Serial.println(somLigado ? "Som caca-sinal: LIGADO" : "Som caca-sinal: DESLIGADO");
  }
}

// ===== Pagina web =====
static const char PAGINA[] = R"rawliteral(
<!DOCTYPE html><html><head><meta charset='utf-8'>
<meta name='viewport' content='width=device-width,initial-scale=1'>
<title>Analisador Wi-Fi</title><style>
body{background:#111;color:#eee;font-family:sans-serif;padding:14px;max-width:680px;margin:auto}
.c{background:#1e1e1e;border-radius:10px;padding:14px;margin:10px 0}
#rssi{font-size:3em;font-weight:bold}
.bars{display:flex;align-items:flex-end;height:140px;gap:4px;margin-top:10px}
.bar{flex:1;background:#2196f3;border-radius:4px 4px 0 0;min-height:2px}
.bar.rec{background:#4caf50}.bar.meu{background:#ff9800}
.lbl{display:flex;gap:4px}.lbl div{flex:1;text-align:center;font-size:.8em;color:#aaa}
table{width:100%;border-collapse:collapse;font-size:.9em;margin-top:8px}
td,th{padding:4px;border-bottom:1px solid #333;text-align:left}
input{padding:8px;border-radius:6px;border:none;width:55%}
button{padding:8px 12px;border-radius:6px;border:none;background:#4caf50;color:#fff;margin:2px}
.cz{background:#555}a{color:#64b5f6}
</style></head><body>
<h2>Analisador Wi-Fi</h2>

<div class='c'><div id='rede'></div><div id='rssi'>--</div><div id='qual'></div>
<button class='cz' onclick="fetch('/som')">Som on/off</button> <span id='som'></span></div>

<div class='c'><b>Ocupacao dos canais 2.4 GHz</b>
<div class='bars' id='bars'></div><div class='lbl' id='lbl'></div>
<p id='rec'>A analisar...</p>
<small>Verde = canal recomendado · Laranja = canal do teu router</small></div>

<div class='c'><b>Mapa de cobertura da casa</b><br><br>
<input id='nome' placeholder='ex: Quarto'><button onclick='guardar()'>Guardar ponto</button>
<table id='pontos'></table><br>
<a href='/cobertura.csv'>Descarregar CSV</a> · <a href='#' onclick="if(confirm('Apagar pontos?'))fetch('/limpar');return false">Limpar</a></div>

<div class='c'><b>Redes a volta</b> (⭐ = a tua · 🔓 = aberta)<table id='redes'></table></div>

<script>
function esc(s){return s.replace(/[&<>"']/g,c=>({'&':'&amp;','<':'&lt;','>':'&gt;','"':'&quot;',"'":'&#39;'}[c]))}
function cor(r){return r>=-60?'#4caf50':r>=-72?'#2196f3':r>=-85?'#f44336':'#b71c1c'}
function guardar(){let n=document.getElementById('nome').value;fetch('/ponto?nome='+encodeURIComponent(n));document.getElementById('nome').value=''}
async function atualizar(){
 try{
  let d=await (await fetch('/dados')).json();
  document.getElementById('rede').textContent=d.ligado?('Rede: '+d.ssid+' (canal '+d.canal+')'):'Sem ligacao';
  let r=document.getElementById('rssi');r.textContent=d.rssi+' dBm';r.style.color=cor(d.rssi);
  document.getElementById('qual').textContent=d.qual;
  document.getElementById('som').textContent=d.som?'🔊 ligado':'🔇 desligado';
  let b='',l='';
  for(let c=1;c<=13;c++){
   let v=d.oc[c-1],p=Math.max(2,Math.min(100,(v+100)*100/70));
   let cls=c==d.rec?'bar rec':(c==d.canal?'bar meu':'bar');
   b+=`<div class='${cls}' style='height:${p}%'></div>`;l+=`<div>${c}</div>`;
  }
  document.getElementById('bars').innerHTML=b;document.getElementById('lbl').innerHTML=l;
  if(d.rec)document.getElementById('rec').innerHTML=`O teu router esta no canal <b>${d.canal}</b>. Canal recomendado: <b>${d.rec}</b>.`;
  let t='<tr><th>Rede</th><th>Canal</th><th>Sinal</th></tr>';
  for(let x of d.redes)t+=`<tr><td>${esc(x.s)}${x.m?' ⭐':''}${x.a?' 🔓':''}</td><td>${x.c}</td><td style='color:${cor(x.r)}'>${x.r} dBm</td></tr>`;
  document.getElementById('redes').innerHTML=t;
  let p='<tr><th>Local</th><th>Sinal</th><th>Qualidade</th></tr>';
  for(let x of d.pontos)p+=`<tr><td>${esc(x.n)}</td><td style='color:${cor(x.r)}'>${x.r} dBm</td><td>${x.q}</td></tr>`;
  document.getElementById('pontos').innerHTML=p;
 }catch(e){}
}
setInterval(atualizar,1000);atualizar();
</script></body></html>
)rawliteral";

void handleDados() {
  bool lig = WiFi.status() == WL_CONNECTED;
  int r = (int)lround(rssiMedio);
  String j = "{";
  j += "\"ligado\":" + String(lig ? "true" : "false");
  j += ",\"ssid\":\"" + jsonEsc(lig ? WiFi.SSID() : "") + "\"";
  j += ",\"canal\":" + String(lig ? WiFi.channel() : 0);
  j += ",\"rssi\":" + String(r);
  j += ",\"qual\":\"" + String(qualidade(r)) + "\"";
  j += ",\"som\":" + String(somLigado ? "true" : "false");
  j += ",\"rec\":" + String(canalRecomendado);
  j += ",\"oc\":[";
  for (int c = 1; c <= 13; c++) {
    float dbm = ocupacao[c] > 0 ? 10 * log10(ocupacao[c]) : -100;
    j += String(dbm, 1);
    if (c < 13) j += ",";
  }
  j += "],\"redes\":[";
  for (size_t i = 0; i < redes.size(); i++) {
    auto& x = redes[i];
    j += "{\"s\":\"" + jsonEsc(x.ssid) + "\",\"c\":" + String(x.canal) +
         ",\"r\":" + String(x.rssi) + ",\"a\":" + String(x.aberta ? 1 : 0) +
         ",\"m\":" + String(x.minha ? 1 : 0) + "}";
    if (i + 1 < redes.size()) j += ",";
  }
  j += "],\"pontos\":[";
  for (size_t i = 0; i < pontos.size(); i++) {
    j += "{\"n\":\"" + jsonEsc(pontos[i].nome) + "\",\"r\":" + String(pontos[i].rssi) +
         ",\"q\":\"" + String(qualidade(pontos[i].rssi)) + "\"}";
    if (i + 1 < pontos.size()) j += ",";
  }
  j += "]}";
  web.send(200, "application/json", j);
}

void handleCSV() {
  if (!sdOK || !SD_MMC.exists("/cobertura.csv")) {
    web.send(404, "text/plain", "Ainda nao ha pontos guardados");
    return;
  }
  File f = SD_MMC.open("/cobertura.csv", FILE_READ);
  web.streamFile(f, "text/csv");
  f.close();
}

// ===== Setup / Loop =====
void setup() {
  Serial.begin(115200);
  delay(1000);
  Serial.println("\n=== Analisador Wi-Fi ESP32-S3 ===");

  pinMode(LED_VERDE, OUTPUT);
  pinMode(LED_AZUL, OUTPUT);
  pinMode(LED_VERMELHO, OUTPUT);
  pinMode(BUZZER_PIN, OUTPUT);
  pinMode(BOTAO_PIN, INPUT_PULLUP);
  leds(false, true, false);

  SD_MMC.setPins(SD_CLK, SD_CMD, SD_D0);
  sdOK = SD_MMC.begin("/sdcard", true);
  Serial.println(sdOK ? "microSD OK" : "microSD NAO detetado");
  loadPontos();

  WiFi.mode(WIFI_STA);
  WiFi.setSleep(false);
  WiFi.setAutoReconnect(true);
  WiFi.begin(WIFI_SSID, WIFI_PASS);
  Serial.print("A ligar ao Wi-Fi");
  while (WiFi.status() != WL_CONNECTED) {
    leds(false, (millis() / 300) % 2, false);
    delay(200);
    Serial.print(".");
  }
  Serial.println("\nLigado! Canal do router: " + String(WiFi.channel()));

  web.on("/", []() { web.send_P(200, "text/html", PAGINA); });
  web.on("/dados", handleDados);
  web.on("/ponto", []() { guardarPonto(web.arg("nome")); web.send(200, "text/plain", "ok"); });
  web.on("/som", []() { somLigado = !somLigado; web.send(200, "text/plain", "ok"); });
  web.on("/limpar", []() {
    pontos.clear();
    if (sdOK) SD_MMC.remove("/cobertura.csv");
    web.send(200, "text/plain", "ok");
  });
  web.on("/cobertura.csv", handleCSV);
  web.begin();

  Serial.println("Abre no telemovel: http://" + WiFi.localIP().toString());
  tone(BUZZER_PIN, 1500, 80);
}

void loop() {
  web.handleClient();
  lerBotao();
  atualizarRSSI();
  atualizarLEDs();
  atualizarSom();
  gerirScan();

  if (millis() - ultimoPrint > 1000) {
    ultimoPrint = millis();
    Serial.printf("RSSI: %d dBm (%s)\n", (int)lround(rssiMedio), qualidade((int)lround(rssiMedio)));
  }
}