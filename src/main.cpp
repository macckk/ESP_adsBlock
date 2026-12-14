// ESP32 ADS blocker: servidor DNS "sinkhole" + WiFiManager.
// Configure o DNS do roteador (ou do dispositivo) para o IP mostrado no Serial / portal.
#include <Arduino.h>
#include <WiFi.h>
#include <WiFiUdp.h>
#include <WebServer.h>
#include <WiFiManager.h>
#include <Preferences.h>
#include <ESPmDNS.h>
#include <LittleFS.h>
#include <HTTPClient.h>
#include <WiFiClientSecure.h>
#include "certs.h"
#include <algorithm>
#include <time.h>
#include <vector>
#include <unordered_set>
#include <string>

#define FW_VERSION "1.3.1"  // mostrada no rodape do painel; manter igual a web/manifest.json

static const uint16_t DNS_PORT = 53;
static const uint32_t UPSTREAM_TIMEOUT_MS = 2000;
static const int RESET_PIN = 0;  // botão BOOT: segure 3s no boot para apagar o WiFi salvo

// Lista embutida. Domínios e todos os subdomínios são bloqueados.
static const char *const DEFAULT_BLOCKLIST[] = {
    "doubleclick.net", "googlesyndication.com", "googleadservices.com", "adservice.google.com",
    "pagead2.googlesyndication.com", "google-analytics.com", "googletagmanager.com",
    "googletagservices.com", "2mdn.net", "adnxs.com", "adsrvr.org", "advertising.com",
    "adform.net", "criteo.com", "criteo.net", "taboola.com", "outbrain.com", "rubiconproject.com",
    "pubmatic.com", "openx.net", "casalemedia.com", "smartadserver.com", "amazon-adsystem.com",
    "moatads.com", "scorecardresearch.com", "quantserve.com", "hotjar.com", "mixpanel.com",
    "segment.io", "branch.io", "appsflyer.com", "adjust.com", "applovin.com", "unityads.unity3d.com",
    "ads.mopub.com", "mopub.com", "inmobi.com", "vungle.com", "chartboost.com", "ironsrc.com",
    "supersonicads.com", "flurry.com", "adcolony.com", "startapp.com", "tapjoy.com",
    "ads.facebook.com", "an.facebook.com", "ads.twitter.com", "analytics.twitter.com",
    "ads.linkedin.com", "ads.tiktok.com", "analytics.tiktok.com", "ads.yahoo.com",
    "adtech.com", "yieldmo.com", "sharethrough.com", "media.net", "revcontent.com", "mgid.com",
    "zedo.com", "adroll.com", "bidswitch.net", "contextweb.com", "lijit.com", "sovrn.com",
    "teads.tv", "33across.com", "tremorhub.com", "spotxchange.com", "adsafeprotected.com",
    "doubleverify.com", "serving-sys.com", "demdex.net", "bluekai.com", "krxd.net",
    "exelator.com", "everesttech.net", "omtrdc.net", "2o7.net", "adskeeper.com", "popads.net",
    "popcash.net", "propellerads.com", "exoclick.com", "juicyads.com", "trafficjunky.net",
    "ad.gt", "ads.pubmatic.com", "pixel.facebook.com", "connect.facebook.net",
    // Provedores de DNS sobre HTTPS (DoH): sem resolver o nome, o navegador volta ao DNS da rede.
    // Quem quiser usar um deles pode coloca-lo em "Dominios permitidos".
    "dns.google", "dns.google.com", "cloudflare-dns.com", "one.one.one.one", "dns.quad9.net",
    "dns9.quad9.net", "dns10.quad9.net", "dns11.quad9.net", "doh.opendns.com", "dns.adguard.com",
    "dns.adguard-dns.com", "dns-family.adguard.com", "doh.cleanbrowsing.org", "dns.nextdns.io",
    "doh.dns.sb", "dns.sb", "doh.mullvad.net", "dns.mullvad.net", "doh.libredns.gr", "dns.controld.com",
    "freedns.controld.com", "doh.pub", "dns.alidns.com", "doh.applied-privacy.net", "dns.digitale-gesellschaft.ch",
    "doh.li", "dns.switch.ch", "dnsforge.de",
};

// "Canarios": nomes que navegadores/sistemas consultam para saber se devem usar DoH/relay privado.
// Responder NXDOMAIN faz Firefox (use-application-dns.net) e iCloud Private Relay (mask*.icloud.com)
// desligarem o recurso nesta rede.
static const char *const DOH_CANARY[] = {"use-application-dns.net", "mask.icloud.com", "mask-h2.icloud.com"};
static bool isCanary(const std::string &d) {
  for (auto x : DOH_CANARY) if (d == x) return true;
  return false;
}

static std::unordered_set<std::string> blocklist;
static WiFiUDP udp, upstream;
static WebServer web(80);

// ---------- Senha do painel (HTTP Basic, usuario fixo "admin") ----------
// Sem senha definida o painel fica aberto (como nas versoes anteriores). A senha fica no NVS e e
// definida no portal de WiFi, no proprio painel, e apagada junto com o WiFi (BOOT 3 s ao ligar).
static const char *PANEL_USER = "admin";
static String panelPw;
static const size_t PW_MIN = 6, PW_MAX = 32;
static void savePanelPw(const String &pw) {
  Preferences p;
  p.begin("adsb", false);
  if (pw.length()) p.putString("pw", pw); else p.remove("pw");
  p.end();
  panelPw = pw;
}
static bool authOK() {
  // POST vindo de outra origem (pagina de terceiros no navegador) e recusado: protege contra CSRF
  if (web.method() == HTTP_POST) {
    String o = web.header("Origin");
    if (o.length() && !o.endsWith("//" + web.header("Host"))) { web.send(403, "text/plain", "origem recusada"); return false; }
  }
  if (!panelPw.length()) return true;
  static uint8_t fails = 0;
  static uint32_t lockUntil = 0;
  if (lockUntil && millis() < lockUntil) { web.send(429, "text/plain", "muitas tentativas, aguarde 1 minuto"); return false; }
  if (web.authenticate(PANEL_USER, panelPw.c_str())) { fails = 0; return true; }
  if (web.header("Authorization").length() && ++fails >= 5) { fails = 0; lockUntil = millis() + 60000; }
  else if (web.header("Authorization").length()) delay(500);
  web.requestAuthentication(BASIC_AUTH, "ESP32 ADS Block");
  return false;
}
typedef void (*Handler)();
static WebServer::THandlerFunction guard(Handler h) { return [h]() { if (authOK()) h(); }; }

// ---------- Configuracoes (NVS) ----------
// DNS de origem: servidor principal e reserva de cada provedor. Se o ativo ficar mudo, o ESP32 troca para o outro.
struct UpPreset { const char *name; IPAddress a, b; };
static const UpPreset UP_PRESETS[] = {
    {"Cloudflare", IPAddress(1, 1, 1, 1), IPAddress(1, 0, 0, 1)},
    {"Google", IPAddress(8, 8, 8, 8), IPAddress(8, 8, 4, 4)},
    {"Quad9", IPAddress(9, 9, 9, 9), IPAddress(149, 112, 112, 112)},
};
static const int N_PRESETS = sizeof(UP_PRESETS) / sizeof(UP_PRESETS[0]);
static uint8_t upPreset = 0;               // provedor escolhido
static volatile uint8_t upIdx = 0;         // 0 = principal, 1 = reserva (em uso)
static volatile uint8_t upFails = 0;       // timeouts seguidos do servidor em uso
static volatile uint32_t upSwitchedAt = 0;
static bool autoUpd = false;               // atualizacao semanal da lista grande (4h)
static uint32_t lastAuto = 0;              // epoch da ultima atualizacao automatica
static volatile uint32_t pauseUntil = 0;   // millis() ate quando o bloqueio esta pausado (0 = ativo)
static void loadSettings() {
  Preferences p;
  p.begin("adsb", true);
  upPreset = p.getUChar("up", 0);
  if (upPreset >= N_PRESETS) upPreset = 0;
  autoUpd = p.getBool("au", false);
  lastAuto = p.getUInt("la", 0);
  p.end();
}
static void saveSetting(const char *key, uint32_t v) {
  Preferences p;
  p.begin("adsb", false);
  p.putUInt(key, v);
  p.end();
}
static IPAddress upstreamIP() { return upIdx ? UP_PRESETS[upPreset].b : UP_PRESETS[upPreset].a; }
static bool isPaused() { uint32_t u = pauseUntil; return u && (int32_t)(millis() - u) < 0; }
static uint32_t statTotal = 0, statBlocked = 0;
// Ultimos dominios bloqueados, sem repeticao (A e AAAA contam como uma so), mais recente no fim.
struct Recent { std::string name; uint32_t count; uint32_t ip; };  // ip = ultimo cliente que pediu
static std::vector<Recent> lastBlocked;
static const size_t MAX_RECENT = 50;

// Dominios do usuario (persistidos) e lista de permitidos (tem prioridade sobre qualquer bloqueio).
static std::vector<std::string> customList, allowList;
static std::unordered_set<std::string> allowSet;
static SemaphoreHandle_t listMtx;  // protege blocklist/allowSet/customList/allowList

static bool validDomain(String &d) {
  d.trim(); d.toLowerCase();
  if (d.length() < 4 || d.length() > 200 || d.indexOf('.') < 1) return false;
  for (size_t i = 0; i < d.length(); i++) {
    char c = d[i];
    if (!((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '.' || c == '-' || c == '_')) return false;
  }
  return d[0] != '.' && d[d.length() - 1] != '.';
}

static void saveList(const char *path, const std::vector<std::string> &v) {
  File f = LittleFS.open(path, "w");
  if (!f) return;
  for (auto &d : v) f.println(d.c_str());
  f.close();
}

static void readList(const char *path, std::vector<std::string> &v) {
  if (!LittleFS.exists(path)) return;
  File f = LittleFS.open(path, "r");
  while (f.available()) {
    String line = f.readStringUntil('\n');
    line.trim();
    if (line.isEmpty() || line[0] == '#') continue;
    // aceita formato hosts ("0.0.0.0 dominio") ou só o domínio
    int sp = line.lastIndexOf(' ');
    if (sp >= 0) line = line.substring(sp + 1);
    if (validDomain(line)) v.push_back(line.c_str());
  }
  f.close();
}

static bool isDefault(const std::string &d) {
  for (auto x : DEFAULT_BLOCKLIST) if (d == x) return true;
  return false;
}

static void loadBlocklist() {
  LittleFS.begin(true);
  for (auto d : DEFAULT_BLOCKLIST) blocklist.insert(d);
  readList("/blocklist.txt", customList);
  readList("/allow.txt", allowList);
  for (auto &d : customList) blocklist.insert(d);
  for (auto &d : allowList) allowSet.insert(d);
  Serial.printf("Blocklist: %u dominios, permitidos: %u\n", (unsigned)blocklist.size(), (unsigned)allowSet.size());
}

// ---------- Clientes (quem faz as consultas) + historico persistente ----------
struct DnsClient { bool used; uint32_t ip, q, b, seen, tried; char alias[24]; char name[32]; };
static DnsClient clients[40];
static bool stateDirty = false;
static uint32_t lastSave = 0;
static const uint32_t SAVE_EVERY_MS = 10UL * 60 * 1000;  // grava na flash no maximo a cada 10 min, e so se mudou

static DnsClient *findClient(uint32_t ip, bool create) {
  DnsClient *freeSlot = nullptr, *oldest = nullptr;
  for (auto &c : clients) {
    if (c.used && c.ip == ip) return &c;
    if (!c.used) { if (!freeSlot) freeSlot = &c; }
    else if (!c.alias[0] && (!oldest || c.seen < oldest->seen)) oldest = &c;
  }
  if (!create) return nullptr;
  DnsClient *c = freeSlot ? freeSlot : (oldest ? oldest : &clients[0]);
  memset(c, 0, sizeof(*c));
  c->used = true; c->ip = ip;
  return c;
}

static void noteClient(IPAddress ip, bool blocked) {
  xSemaphoreTake(listMtx, portMAX_DELAY);
  DnsClient *c = findClient((uint32_t)ip, true);
  c->q++;
  if (blocked) c->b++;
  c->seen = millis() | 1;
  stateDirty = true;
  xSemaphoreGive(listMtx);
}

static String clientLabel(uint32_t ip) {  // chamar com listMtx
  String s = IPAddress(ip).toString();
  DnsClient *c = findClient(ip, false);
  if (c && c->alias[0]) s += String(" (") + c->alias + ")";
  else if (c && c->name[0]) s += String(" (") + c->name + ")";
  return s;
}

static String agoStr(uint32_t seen) {
  if (!seen) return "antes do reinicio";
  uint32_t s = (millis() - seen) / 1000;
  if (s < 60) return String(s) + " s";
  if (s < 3600) return String(s / 60) + " min";
  return String(s / 3600) + " h";
}

static String cleanText(String s, bool allowSpace) {
  String o;
  for (size_t i = 0; i < s.length() && o.length() < 23; i++) {
    char c = s[i];
    if (isalnum((uint8_t)c) || c == '-' || c == '_' || c == '.' || (allowSpace && c == ' ')) o += c;
  }
  o.trim();
  return o;
}

static void saveState() {
  String r, c;
  xSemaphoreTake(listMtx, portMAX_DELAY);
  for (auto &e : lastBlocked) r += String(e.name.c_str()) + "\t" + e.count + "\t" + e.ip + "\n";
  for (auto &k : clients)
    if (k.used) c += String(k.ip) + "\t" + k.q + "\t" + k.b + "\t" + k.alias + "\t" + k.name + "\n";
  stateDirty = false;
  xSemaphoreGive(listMtx);
  lastSave = millis();
  File f = LittleFS.open("/recent.txt", "w");
  if (f) { f.print(r); f.close(); }
  f = LittleFS.open("/clients.txt", "w");
  if (f) { f.print(c); f.close(); }
}

static void splitTabs(const String &line, String *out, int n) {
  int start = 0;
  for (int i = 0; i < n; i++) {
    int t = (i == n - 1) ? -1 : line.indexOf('\t', start);
    out[i] = t < 0 ? line.substring(start) : line.substring(start, t);
    if (t < 0) { for (int j = i + 1; j < n; j++) out[j] = ""; return; }
    start = t + 1;
  }
}

static void loadState() {
  String p[5];
  if (LittleFS.exists("/recent.txt")) {
    File f = LittleFS.open("/recent.txt", "r");
    while (f.available() && lastBlocked.size() < MAX_RECENT) {
      String line = f.readStringUntil('\n'); line.trim();
      splitTabs(line, p, 3);
      if (p[0].length()) lastBlocked.push_back({p[0].c_str(), (uint32_t)p[1].toInt(), (uint32_t)strtoul(p[2].c_str(), nullptr, 10)});
    }
    f.close();
  }
  if (LittleFS.exists("/clients.txt")) {
    File f = LittleFS.open("/clients.txt", "r");
    while (f.available()) {
      String line = f.readStringUntil('\n'); line.trim();
      splitTabs(line, p, 5);
      uint32_t ip = strtoul(p[0].c_str(), nullptr, 10);
      if (!ip) continue;
      DnsClient *c = findClient(ip, true);
      c->q = p[1].toInt(); c->b = p[2].toInt();
      strlcpy(c->alias, p[3].c_str(), sizeof(c->alias));
      if (p[4].toInt() == 0) strlcpy(c->name, p[4].c_str(), sizeof(c->name));  // descarta nomes numericos antigos
    }
    f.close();
  }
  Serial.printf("Historico: %u bloqueados recentes\n", (unsigned)lastBlocked.size());
}

// Descobre o nome do aparelho perguntando ao roteador (PTR). Retorna "" se ele nao souber.
static String ptrQuery(IPAddress ip, IPAddress dest, uint16_t port) {
  uint8_t q[128];
  char qn[64];
  snprintf(qn, sizeof(qn), "%u.%u.%u.%u.in-addr.arpa", ip[3], ip[2], ip[1], ip[0]);
  memset(q, 0, 12);
  q[0] = 0x4E; q[1] = 0x01; q[2] = 0x01; q[5] = 1;
  int n = 12;
  for (char *tok = strtok(qn, "."); tok; tok = strtok(nullptr, ".")) { q[n++] = strlen(tok); memcpy(q + n, tok, strlen(tok)); n += strlen(tok); }
  q[n++] = 0; q[n++] = 0; q[n++] = 12; q[n++] = 0; q[n++] = 1;
  WiFiUDP u;
  u.begin(0);
  u.beginPacket(dest, port);
  u.write(q, n);
  u.endPacket();
  uint8_t r[300];
  int len = 0;
  for (uint32_t t0 = millis(); millis() - t0 < 400 && !len;) { if (u.parsePacket() > 0) len = u.read(r, sizeof(r)); else delay(5); }
  u.stop();
  if (len < 12 || (r[3] & 0x0F) != 0 || (r[6] == 0 && r[7] == 0)) return "";
  int i = 12;
  while (i < len && r[i]) i += (r[i] & 0xC0) ? 2 : r[i] + 1;   // pergunta
  i += 5;
  if (i < len && (r[i] & 0xC0) == 0xC0) i += 2; else { while (i < len && r[i]) i += r[i] + 1; i++; }  // nome da resposta
  i += 10;  // type, class, ttl, rdlength
  String name;
  for (int hops = 0; i < len && hops < 10;) {
    uint8_t l = r[i];
    if (l == 0) break;
    if ((l & 0xC0) == 0xC0) { i = ((l & 0x3F) << 8) | r[i + 1]; hops++; continue; }
    if (i + 1 + l > len) break;
    if (name.length()) break;                  // so o primeiro rotulo (ex.: "iPhone" de "iPhone.lan")
    for (int k = 0; k < l; k++) name += (char)r[i + 1 + k];
    i += 1 + l;
  }
  name = cleanText(name, false);
  bool numeric = true;
  for (size_t k = 0; k < name.length(); k++) if (!isdigit((uint8_t)name[k])) numeric = false;
  return numeric ? String("") : name;  // o roteador as vezes devolve so o IP
}

// 1) pergunta ao roteador (PTR)  2) se nao souber, pergunta ao proprio aparelho por mDNS (porta 5353)
static String ptrLookup(IPAddress ip) {
  String n = ptrQuery(ip, WiFi.gatewayIP(), 53);
  if (n.length()) return n;
  return ptrQuery(ip, ip, 5353);
}

// Extrai o nome da pergunta. Retorna offset logo após QTYPE/QCLASS ou -1.
static int parseQuestion(const uint8_t *p, int len, std::string &name, uint16_t &qtype) {
  int i = 12;
  name.clear();
  while (i < len && p[i]) {
    int l = p[i++];
    if (l & 0xC0 || i + l > len) return -1;
    if (!name.empty()) name += '.';
    for (int k = 0; k < l; k++) {  // so [a-z0-9._-]: o nome vai para a pagina e para arquivos
      char ch = (char)tolower(p[i + k]);
      name += (isalnum((uint8_t)ch) || ch == '-' || ch == '_') ? ch : '_';
    }
    i += l;
  }
  if (i + 5 > len) return -1;
  qtype = (p[i + 1] << 8) | p[i + 2];
  return i + 5;
}

// ---------- Lista grande na flash: hashes FNV-1a de 32 bits ordenados em /big.bin ----------
static String listUrl = "https://raw.githubusercontent.com/StevenBlack/hosts/master/hosts";
static SemaphoreHandle_t bigMtx;
static File bigFile;
static uint32_t bigCount = 0;
static volatile bool building = false;
// Texto de status lido pela pagina enquanto a tarefa de download o altera: buffer fixo, sem realocar memoria
// (uma String compartilhada entre tarefas causava PANICO ao ser trocada no meio da leitura).
struct StatusText {
  char buf[200] = "";
  void operator=(const String &s) { strlcpy(buf, s.c_str(), sizeof(buf)); }
  void operator=(const char *s) { strlcpy(buf, s, sizeof(buf)); }
  operator String() const { char t[sizeof(buf)]; strlcpy(t, buf, sizeof(t)); return String(t); }
};
static StatusText buildStatus;

static uint32_t fnv(const char *s, size_t n) {
  uint32_t h = 2166136261u;
  for (size_t i = 0; i < n; i++) { h ^= (uint8_t)s[i]; h *= 16777619u; }
  return h ? h : 1;
}

// Indice esparso na RAM: 1 hash a cada IDX_STEP. A busca vira: indice (RAM) + 1 leitura de flash.
static const uint32_t IDX_STEP = 64;
static std::vector<uint32_t> bigIdx;

static void openBig() {
  xSemaphoreTake(bigMtx, portMAX_DELAY);
  if (bigFile) bigFile.close();
  bigCount = 0;
  bigIdx.clear();
  if (LittleFS.exists("/big.bin")) {
    bigFile = LittleFS.open("/big.bin", "r");
    if (bigFile) {
      bigCount = bigFile.size() / 4;
      bigIdx.reserve(bigCount / IDX_STEP + 1);
      static uint32_t buf[256];
      uint32_t i = 0;
      while (i < bigCount) {
        size_t n = bigFile.read((uint8_t *)buf, sizeof(buf)) / 4;
        if (!n) break;
        for (size_t k = 0; k < n; k++, i++) if (i % IDX_STEP == 0) bigIdx.push_back(buf[k]);
      }
    }
  }
  xSemaphoreGive(bigMtx);
}

static bool inBig(uint32_t h) {
  static struct { uint32_t h; bool v; } cache[64];
  auto &c = cache[h & 63];
  if (c.h == h) return c.v;
  bool found = false;
  xSemaphoreTake(bigMtx, portMAX_DELAY);
  if (bigFile && !bigIdx.empty() && h >= bigIdx[0]) {
    size_t b = std::upper_bound(bigIdx.begin(), bigIdx.end(), h) - bigIdx.begin() - 1;
    uint32_t start = b * IDX_STEP, cnt = std::min<uint32_t>(IDX_STEP, bigCount - start);
    uint32_t blk[IDX_STEP];
    bigFile.seek(start * 4);
    if (bigFile.read((uint8_t *)blk, cnt * 4) == cnt * 4) {
      for (uint32_t k = 0; k < cnt; k++) if (blk[k] == h) { found = true; break; }
    }
  }
  xSemaphoreGive(bigMtx);
  c.h = h; c.v = found;
  return found;
}

// Linha de arquivo hosts -> hash do dominio. Aceita "0.0.0.0 dominio" ou so "dominio".
static bool parseHostsLine(String &line, uint32_t &h) {
  line.trim();
  if (line.isEmpty() || line[0] == '#') return false;
  int sp = line.indexOf(' ');
  if (sp < 0) sp = line.indexOf('\t');
  String dom;
  if (sp < 0) dom = line;
  else {
    String ip = line.substring(0, sp);
    if (ip != "0.0.0.0" && ip != "127.0.0.1") return false;
    dom = line.substring(sp + 1);
    dom.trim();
  }
  int e = dom.indexOf('#');
  if (e >= 0) dom = dom.substring(0, e);
  e = dom.indexOf(' ');
  if (e >= 0) dom = dom.substring(0, e);
  dom.trim(); dom.toLowerCase();
  if (dom.length() < 4 || dom.indexOf('.') < 0 || dom == "0.0.0.0" || dom == "localhost.localdomain") return false;
  h = fnv(dom.c_str(), dom.length());
  return true;
}

// Linha de hosts ("0.0.0.0 dominio" ou so "dominio") -> hash. Opera no buffer, sem alocar memoria.
static bool parseHostsLineC(char *s, uint32_t &h) {
  while (*s == ' ' || *s == '\t' || *s == '\r') s++;
  if (!*s || *s == '#') return false;
  char *t1 = s;
  while (*s && *s != ' ' && *s != '\t' && *s != '\r') s++;
  char *dom = t1;
  if (*s) {
    char saved = *s; *s = 0;
    bool ipOk = !strcmp(t1, "0.0.0.0") || !strcmp(t1, "127.0.0.1");
    *s = saved;
    if (!ipOk) return false;
    while (*s == ' ' || *s == '\t') s++;
    dom = s;
  }
  char *e = dom;
  while (*e && *e != ' ' && *e != '\t' && *e != '\r' && *e != '#') { *e = tolower((uint8_t)*e); e++; }
  size_t n = e - dom;
  if (n < 4 || !memchr(dom, '.', n)) return false;
  if ((n == 7 && !strncmp(dom, "0.0.0.0", 7)) || (n == 21 && !strncmp(dom, "localhost.localdomain", 21))) return false;
  h = fnv(dom, n);
  return true;
}

// Contorna um defeito do WiFiClientSecure (Arduino-ESP32 2.0.x): depois de stop() o campo do socket fica em 0, e o
// proximo stop() (o destrutor, sempre) fecha o descritor 0, que pode ser o /big.bin aberto. O ESP32 entrava em
// panico na atualizacao seguinte da lista.
struct SafeTLS : public WiFiClientSecure {
  void stop() override {
    WiFiClientSecure::stop();
    sslclient->socket = -1;
  }
  ~SafeTLS() { stop(); }
};

// Atualiza a lista grande em 3 etapas, com pouca RAM:
//  1) baixa UMA vez e grava os hashes crus na flash (a RAM fica livre para o TLS)
//  2) ordena em blocos de ate 48 KB (ja sem TLS na RAM) -> /runs.bin
//  3) junta os blocos ordenados lendo da flash -> /big.bin
static void buildTask(void *) {
  size_t RUN = 12000;                // hashes por bloco (48 KB); encolhe se a RAM estiver fragmentada
  static const int B = 128;          // hashes lidos por bloco na juncao
  static uint32_t runLen[64];
  building = true;
  uint32_t total = 0, lidos = 0;
  int runs = 0;
  bool ok = true;
  LittleFS.remove("/raw.bin"); LittleFS.remove("/runs.bin"); LittleFS.remove("/big.tmp");

  // ---- 1) download ----
  {
    File raw = LittleFS.open("/raw.bin", "w");
    if (!raw) { buildStatus = "Erro: nao abriu arquivo"; ok = false; }
    else {
      buildStatus = "Baixando a lista...";
      SafeTLS sec; sec.setCACert(ROOT_CAS);  // confere quem esta do outro lado
      WiFiClient plain;
      HTTPClient http;
      http.useHTTP10(true);
      http.setTimeout(15000);
      http.setFollowRedirects(HTTPC_FORCE_FOLLOW_REDIRECTS);
      bool began = listUrl.startsWith("https") ? http.begin(sec, listUrl) : http.begin(plain, listUrl);
      int code = began ? http.GET() : -1;
      if (code != 200) {
        char eb[100] = "";
        sec.lastError(eb, sizeof(eb));
        if (strstr(eb, "X509"))
          buildStatus = "Erro: certificado do site nao reconhecido. Use uma URL do GitHub ou do jsDelivr.";
        else
          buildStatus = "Erro HTTP " + String(code) + " (" + HTTPClient::errorToString(code) + ") tls='" + eb +
                      "' heap=" + String(ESP.getFreeHeap()) + " maior=" + String(ESP.getMaxAllocHeap());
        ok = false;
      } else {
        WiFiClient *s = http.getStreamPtr();
        static char chunk[1024];
        static char lineBuf[300];
        static uint32_t hb[256];
        size_t ll = 0, nb = 0;
        uint32_t last = millis();
        while (ok && (http.connected() || s->available())) {
          int av = s->available();
          if (av <= 0) { if (millis() - last > 15000) break; delay(1); continue; }
          int n = s->readBytes(chunk, av < (int)sizeof(chunk) ? av : sizeof(chunk));
          last = millis();
          for (int i = 0; i < n && ok; i++) {
            char ch = chunk[i];
            if (ch != '\n') { if (ll < sizeof(lineBuf) - 1) lineBuf[ll++] = ch; continue; }
            lineBuf[ll] = 0; ll = 0;
            uint32_t h;
            if (!parseHostsLineC(lineBuf, h)) continue;
            hb[nb++] = h; lidos++;
            if (nb == 256) {
              if (raw.write((uint8_t *)hb, sizeof(hb)) != sizeof(hb)) { buildStatus = "Erro: flash cheia"; ok = false; }
              nb = 0;
              if ((lidos & 0x1FFF) == 0) buildStatus = "Baixando a lista... " + String(lidos) + " dominios lidos";
            }
          }
        }
        if (ok && nb && raw.write((uint8_t *)hb, nb * 4) != nb * 4) { buildStatus = "Erro: flash cheia"; ok = false; }
      }
      http.end();
      raw.close();
    }
  }
  if (ok && lidos == 0) { buildStatus = "Erro: lista vazia/invalida"; ok = false; }

  // ---- 2) ordena em blocos ----
  if (ok) {
    buildStatus = "Ordenando " + String(lidos) + " dominios...";
    uint32_t *v = (uint32_t *)malloc(RUN * 4);
    while (!v && RUN > 2000) { RUN = RUN * 3 / 4; v = (uint32_t *)malloc(RUN * 4); }
    File raw = LittleFS.open("/raw.bin", "r");
    File rn = LittleFS.open("/runs.bin", "w");
    if (!v || !raw || !rn) { buildStatus = "Erro: memoria/arquivo na ordenacao"; ok = false; }
    while (ok) {
      size_t n = raw.read((uint8_t *)v, RUN * 4) / 4;
      if (!n) break;
      if (runs >= 64) { buildStatus = "Erro: lista grande demais"; ok = false; break; }
      std::sort(v, v + n);
      if (rn.write((uint8_t *)v, n * 4) != n * 4) { buildStatus = "Erro: flash cheia"; ok = false; break; }
      runLen[runs++] = n;
      delay(1);
    }
    free(v);
    raw.close(); rn.close();
  }
  LittleFS.remove("/raw.bin");

  // ---- 3) junta os blocos ordenados (sem repetidos) ----
  if (ok) {
    buildStatus = "Juntando os blocos...";
    uint32_t *buf = (uint32_t *)malloc((size_t)runs * B * 4);
    File rn = LittleFS.open("/runs.bin", "r");
    File out = LittleFS.open("/big.tmp", "w");
    uint32_t used[64], got[64], idx[64];  // consumidos do bloco, lidos no buffer, posicao no buffer
    if (!buf || !rn || !out) { buildStatus = "Erro: memoria/arquivo na juncao"; ok = false; }
    auto refill = [&](int r) {
      uint32_t want = std::min<uint32_t>(B, runLen[r] - used[r]);
      got[r] = 0; idx[r] = 0;
      if (!want) return;
      rn.seek(((uint32_t)r * RUN + used[r]) * 4);
      got[r] = rn.read((uint8_t *)(buf + r * B), want * 4) / 4;
      used[r] += got[r];
    };
    if (ok) for (int r = 0; r < runs; r++) { used[r] = 0; refill(r); }
    static uint32_t ob[256];
    size_t no = 0;
    uint32_t prev = 0;
    bool first = true;
    while (ok) {
      int best = -1;
      uint32_t bv = 0;
      for (int r = 0; r < runs; r++)
        if (idx[r] < got[r] && (best < 0 || buf[r * B + idx[r]] < bv)) { best = r; bv = buf[r * B + idx[r]]; }
      if (best < 0) break;
      if (++idx[best] == got[best]) refill(best);
      if (!first && bv == prev) continue;
      first = false; prev = bv;
      ob[no++] = bv; total++;
      if (no == 256) {
        if (out.write((uint8_t *)ob, sizeof(ob)) != sizeof(ob)) { buildStatus = "Erro: flash cheia"; ok = false; }
        no = 0;
        if ((total & 0x3FFF) == 0) delay(1);
      }
    }
    if (ok && no && out.write((uint8_t *)ob, no * 4) != no * 4) { buildStatus = "Erro: flash cheia"; ok = false; }
    free(buf);
    rn.close(); out.close();
  }
  LittleFS.remove("/runs.bin");

  if (ok && total > 0) {
    xSemaphoreTake(bigMtx, portMAX_DELAY);
    if (bigFile) bigFile.close();
    LittleFS.remove("/big.bin");
    LittleFS.rename("/big.tmp", "/big.bin");
    xSemaphoreGive(bigMtx);
    openBig();
    buildStatus = "Pronto: " + String(total) + " dominios";
  } else {
    LittleFS.remove("/big.tmp");
    if (!String(buildStatus).startsWith("Erro")) buildStatus = "Erro: lista vazia";
  }
  Serial.println(String(buildStatus));
  building = false;
  vTaskDelete(nullptr);
}

static bool isBlocked(const std::string &name) {
  // 1) lista de permitidos (dominio ou qualquer pai) vence tudo
  // 2) lista na RAM (padrao + propria) 3) lista grande na flash
  bool hit = false;
  xSemaphoreTake(listMtx, portMAX_DELAY);
  for (size_t pos = 0;;) {
    std::string suf = name.substr(pos);
    if (allowSet.count(suf)) { xSemaphoreGive(listMtx); return false; }
    if (blocklist.count(suf)) hit = true;
    pos = name.find('.', pos);
    if (pos == std::string::npos) break;
    pos++;
  }
  xSemaphoreGive(listMtx);
  if (hit) return true;
  if (!bigCount) return false;
  for (size_t pos = 0;;) {
    if (inBig(fnv(name.c_str() + pos, name.size() - pos))) return true;
    pos = name.find('.', pos);
    if (pos == std::string::npos) return false;
    pos++;
  }
}

static void answerBlocked(IPAddress ip, uint16_t port, uint8_t *q, int qEnd, uint16_t qtype, bool nx = false) {
  uint8_t r[512];
  memcpy(r, q, qEnd);
  r[2] = 0x81; r[3] = nx ? 0x83 : 0x80;  // resposta, RD+RA, NOERROR (ou NXDOMAIN)
  r[6] = 0; r[7] = 0;             // ANCOUNT
  r[8] = r[9] = r[10] = r[11] = 0;
  int n = qEnd;
  if (!nx && (qtype == 1 || qtype == 28)) {  // A / AAAA -> 0.0.0.0 / ::
    int rdlen = qtype == 1 ? 4 : 16;
    r[7] = 1;
    const uint8_t hdr[] = {0xC0, 0x0C, (uint8_t)(qtype >> 8), (uint8_t)qtype, 0, 1, 0, 0, 0, 60, 0, (uint8_t)rdlen};
    memcpy(r + n, hdr, sizeof(hdr)); n += sizeof(hdr);
    memset(r + n, 0, rdlen); n += rdlen;
  }
  udp.beginPacket(ip, port);
  udp.write(r, n);
  udp.endPacket();
}

// ---------- Encaminhamento assincrono (varias consultas ao mesmo tempo) + cache ----------
struct Pending { bool used; uint16_t uid, oid; IPAddress ip; uint16_t port; uint32_t t, key; uint32_t tus; };
// Tempo medio de processamento DENTRO do ESP32 (media movel), em microssegundos
static float avgBlockedUs = 0, avgFwdUs = 0, avgCacheUs = 0;
static inline void ema(float &a, uint32_t v) { a = a == 0 ? v : a * 0.95f + v * 0.05f; }
struct CacheEnt { uint32_t key, t; uint16_t len; uint8_t *data; };
static Pending pend[48];
static CacheEnt dcache[48];
static int dcacheNext = 0;
static uint16_t nextUid = 1;
static uint32_t statCached = 0;
static const uint32_t CACHE_MS = 60000;

static uint32_t queryKey(const std::string &name, uint16_t qtype) { return fnv(name.c_str(), name.size()) ^ (qtype * 2654435761u); }

static bool sendCached(uint32_t key, IPAddress ip, uint16_t port, const uint8_t *q) {
  for (auto &c : dcache) {
    if (c.data && c.key == key && millis() - c.t < CACHE_MS) {
      uint8_t buf[512];
      memcpy(buf, c.data, c.len);
      buf[0] = q[0]; buf[1] = q[1];  // id do cliente
      udp.beginPacket(ip, port);
      udp.write(buf, c.len);
      udp.endPacket();
      statCached++;
      return true;
    }
  }
  return false;
}

static void cacheStore(uint32_t key, const uint8_t *r, int n) {
  if (n > 512 || n < 12 || (r[3] & 0x0F) != 0 || (r[6] == 0 && r[7] == 0)) return;  // so respostas OK com dados
  CacheEnt *e = nullptr;
  for (auto &c : dcache) if (c.data && c.key == key) { e = &c; break; }
  if (!e) { e = &dcache[dcacheNext]; dcacheNext = (dcacheNext + 1) % 48; }
  uint8_t *d = (uint8_t *)realloc(e->data, n);
  if (!d) return;
  memcpy(d, r, n);
  e->data = d; e->len = n; e->key = key; e->t = millis();
}

static void forward(IPAddress ip, uint16_t port, uint8_t *q, int len, uint32_t key) {
  Pending *p = nullptr;
  for (auto &x : pend) if (!x.used || millis() - x.t > UPSTREAM_TIMEOUT_MS) { p = &x; break; }
  if (!p) return;  // tabela cheia: o cliente faz retry
  p->used = true; p->uid = nextUid++; p->oid = (q[0] << 8) | q[1];
  p->ip = ip; p->port = port; p->t = millis(); p->key = key; p->tus = micros();
  uint8_t out[512];
  memcpy(out, q, len);
  out[0] = p->uid >> 8; out[1] = p->uid & 0xFF;
  upstream.beginPacket(upstreamIP(), DNS_PORT);
  upstream.write(out, len);
  upstream.endPacket();
}

static void pollUpstream() {
  static uint8_t buf[1024];
  while (upstream.parsePacket() > 0) {
    int n = upstream.read(buf, sizeof(buf));
    if (n < 12) continue;
    uint16_t uid = (buf[0] << 8) | buf[1];
    for (auto &x : pend) {
      if (x.used && x.uid == uid) {
        cacheStore(x.key, buf, n);
        upFails = 0;
        buf[0] = x.oid >> 8; buf[1] = x.oid & 0xFF;
        udp.beginPacket(x.ip, x.port);
        udp.write(buf, n);
        udp.endPacket();
        ema(avgFwdUs, micros() - x.tus);
        x.used = false;
        break;
      }
    }
  }
}

// Conta consultas sem resposta do servidor em uso; 4 seguidas = troca para o outro (e volta a tentar o principal depois de 5 min).
static void checkUpstream() {
  static uint32_t last = 0;
  if (millis() - last < 500) return;
  last = millis();
  for (auto &x : pend)
    if (x.used && millis() - x.t > UPSTREAM_TIMEOUT_MS) {
      x.used = false;
      if (++upFails >= 4) { upIdx ^= 1; upFails = 0; upSwitchedAt = millis(); Serial.printf("DNS de origem: trocando para %s\n", upstreamIP().toString().c_str()); }
    }
  if (upIdx && millis() - upSwitchedAt > 300000) { upIdx = 0; upFails = 0; upSwitchedAt = millis(); }
}

// ---------- Historico por dia: resumo gravado na flash (/hist/AAAAMMDD.txt, ~2-3 KB por dia) ----------
static const long TZ_SEC = -3 * 3600;                 // Brasilia
static const int HIST_DAYS = 60;                      // dias guardados
static const uint32_t HIST_MIN_FREE = 700UL * 1024;   // a atualizacao da lista grande precisa de ~640 KB livres

struct DayClient { uint32_t ip, q, b; };
struct DayDomain { char name[44]; uint32_t cnt; };
struct DayStat { char date[9]; uint32_t total, blocked; int ncl, ndom; DayClient cl[24]; DayDomain dom[150]; uint32_t ht[24], hb[24]; };
static DayStat day;           // dia corrente, na RAM
static bool dayValid = false; // so conta depois de sincronizar o relogio (NTP)

static String todayStr() {
  time_t t = time(nullptr);
  if (t < 1700000000) return "";
  struct tm tm;
  localtime_r(&t, &tm);
  char b[9];
  strftime(b, sizeof(b), "%Y%m%d", &tm);
  return String(b);
}

static String fmtDate(const String &d) { return d.substring(6, 8) + "/" + d.substring(4, 6) + "/" + d.substring(0, 4); }

static void dayNote(uint32_t ip, bool blocked, const std::string &name) {
  if (!dayValid) return;
  xSemaphoreTake(listMtx, portMAX_DELAY);
  day.total++;
  if (blocked) day.blocked++;
  {
    int hr = (int)(((int64_t)time(nullptr) + TZ_SEC) / 3600 % 24);
    if (hr >= 0 && hr < 24) { day.ht[hr]++; if (blocked) day.hb[hr]++; }
  }
  DayClient *c = nullptr;
  for (int i = 0; i < day.ncl; i++) if (day.cl[i].ip == ip) { c = &day.cl[i]; break; }
  if (!c && day.ncl < 24) { c = &day.cl[day.ncl++]; c->ip = ip; c->q = c->b = 0; }
  if (c) { c->q++; if (blocked) c->b++; }
  if (blocked) {  // "space-saving": guarda os 150 mais frequentes, sem crescer
    DayDomain *d = nullptr, *mn = &day.dom[0];
    for (int i = 0; i < day.ndom; i++) {
      if (!strncmp(day.dom[i].name, name.c_str(), 43)) { d = &day.dom[i]; break; }
      if (day.dom[i].cnt < mn->cnt) mn = &day.dom[i];
    }
    if (d) d->cnt++;
    else if (day.ndom < 150) { d = &day.dom[day.ndom++]; strlcpy(d->name, name.c_str(), sizeof(d->name)); d->cnt = 1; }
    else { strlcpy(mn->name, name.c_str(), sizeof(mn->name)); mn->cnt++; }
  }
  xSemaphoreGive(listMtx);
}

static String dayFileText() {  // chamar com listMtx
  String s = String("D ") + day.date + "\nT " + String(day.total) + " " + String(day.blocked) + "\n";
  s += "H";
  for (int i = 0; i < 24; i++) s += " " + String(day.ht[i]) + " " + String(day.hb[i]);
  s += "\n";
  for (int i = 0; i < day.ncl; i++) s += "C " + String(day.cl[i].ip) + " " + String(day.cl[i].q) + " " + String(day.cl[i].b) + "\n";
  int idx[150];
  for (int i = 0; i < day.ndom; i++) idx[i] = i;
  std::sort(idx, idx + day.ndom, [](int a, int b) { return day.dom[a].cnt > day.dom[b].cnt; });
  for (int i = 0; i < day.ndom && i < 50; i++) s += "B " + String(day.dom[idx[i]].cnt) + " " + day.dom[idx[i]].name + "\n";
  return s;
}

static uint32_t lastSavedTotal = 0;
static void saveDay() {
  if (!dayValid) return;
  xSemaphoreTake(listMtx, portMAX_DELAY);
  String s = dayFileText();
  String path = String("/hist/") + day.date + ".txt";
  lastSavedTotal = day.total;
  xSemaphoreGive(listMtx);
  LittleFS.mkdir("/hist");
  File f = LittleFS.open(path, "w");
  if (f) { f.print(s); f.close(); }
}

static void parseDay(const String &body, DayStat &o) {
  int pos = 0;
  while (pos < (int)body.length()) {
    int e = body.indexOf('\n', pos);
    if (e < 0) e = body.length();
    String line = body.substring(pos, e);
    pos = e + 1;
    unsigned a = 0, b = 0, c = 0;
    char nm[48];
    if (line.startsWith("T ") && sscanf(line.c_str() + 2, "%u %u", &a, &b) == 2) { o.total = a; o.blocked = b; }
    else if (line.startsWith("H ")) {
      const char *q = line.c_str() + 1;
      for (int i = 0; i < 24; i++) {
        int used = 0; unsigned x = 0, y = 0;
        if (sscanf(q, "%u %u%n", &x, &y, &used) != 2) break;
        o.ht[i] = x; o.hb[i] = y; q += used;
      }
    }
    else if (line.startsWith("C ") && o.ncl < 24 && sscanf(line.c_str() + 2, "%u %u %u", &a, &b, &c) == 3) { o.cl[o.ncl].ip = a; o.cl[o.ncl].q = b; o.cl[o.ncl].b = c; o.ncl++; }
    else if (line.startsWith("B ") && o.ndom < 150 && sscanf(line.c_str() + 2, "%u %43s", &a, nm) == 2) { strlcpy(o.dom[o.ndom].name, nm, sizeof(o.dom[0].name)); o.dom[o.ndom].cnt = a; o.ndom++; }
  }
}

static String readDayFile(const String &date) {
  String path = "/hist/" + date + ".txt", body;
  if (LittleFS.exists(path)) { File f = LittleFS.open(path, "r"); body = f.readString(); f.close(); }
  return body;
}

static void loadDay(const String &date) {
  String body = readDayFile(date);
  xSemaphoreTake(listMtx, portMAX_DELAY);
  memset(&day, 0, sizeof(day));
  strlcpy(day.date, date.c_str(), sizeof(day.date));
  parseDay(body, day);
  lastSavedTotal = day.total;
  xSemaphoreGive(listMtx);
}

static std::vector<String> histDays() {  // datas AAAAMMDD em ordem crescente
  std::vector<String> v;
  File dir = LittleFS.open("/hist");
  if (dir && dir.isDirectory()) {
    for (File f = dir.openNextFile(); f; f = dir.openNextFile()) {
      String n = f.name();
      int sl = n.lastIndexOf('/');
      if (sl >= 0) n = n.substring(sl + 1);
      if (n.length() == 12 && n.endsWith(".txt")) v.push_back(n.substring(0, 8));
    }
  }
  std::sort(v.begin(), v.end());
  return v;
}

static void histInfo(int &count, uint32_t &bytes) {
  count = 0; bytes = 0;
  File dir = LittleFS.open("/hist");
  if (dir && dir.isDirectory())
    for (File f = dir.openNextFile(); f; f = dir.openNextFile()) { count++; bytes += f.size(); }
}

// Apaga os dias mais antigos: acima de HIST_DAYS, ou se a flash livre ficar abaixo do minimo.
static void pruneHist() {
  if (building) return;
  auto v = histDays();
  size_t i = 0;
  while (v.size() - i > 1 && (v.size() - i > (size_t)HIST_DAYS || LittleFS.totalBytes() - LittleFS.usedBytes() < HIST_MIN_FREE)) {
    LittleFS.remove("/hist/" + v[i] + ".txt");
    i++;
  }
}

// total/bloqueadas de um dia (o dia corrente vem da RAM)
static bool daySummary(const String &date, uint32_t &t, uint32_t &b) {
  if (dayValid && date == day.date) {
    xSemaphoreTake(listMtx, portMAX_DELAY);
    t = day.total; b = day.blocked;
    xSemaphoreGive(listMtx);
    return true;
  }
  String path = "/hist/" + date + ".txt";
  if (!LittleFS.exists(path)) return false;
  File f = LittleFS.open(path, "r");
  f.readStringUntil('\n');
  String l = f.readStringUntil('\n');
  f.close();
  unsigned a = 0, c = 0;
  if (!l.startsWith("T ") || sscanf(l.c_str() + 2, "%u %u", &a, &c) != 2) return false;
  t = a; b = c;
  return true;
}

static void dnsTask(void *) {
  static uint8_t buf[512];
  for (;;) {
    pollUpstream();
    checkUpstream();
    int len = udp.parsePacket();
    if (len <= 0) { delay(1); continue; }
    if (len > (int)sizeof(buf)) { udp.flush(); continue; }
    IPAddress cip = udp.remoteIP();
    uint16_t cport = udp.remotePort();
    len = udp.read(buf, sizeof(buf));
    std::string name; uint16_t qtype;
    int qEnd = len >= 12 ? parseQuestion(buf, len, name, qtype) : -1;
    if (qEnd < 0) continue;
    statTotal++;
    uint32_t t0 = micros();
    bool paused = isPaused();
    bool nx = !paused && isCanary(name);
    if (nx || (!paused && isBlocked(name))) {
      statBlocked++;
      xSemaphoreTake(listMtx, portMAX_DELAY);
      uint32_t cnt = 1;
      for (auto it = lastBlocked.begin(); it != lastBlocked.end(); ++it)
        if (it->name == name) { cnt = it->count + 1; lastBlocked.erase(it); break; }
      lastBlocked.push_back({name, cnt, (uint32_t)cip});
      if (lastBlocked.size() > MAX_RECENT) lastBlocked.erase(lastBlocked.begin());
      xSemaphoreGive(listMtx);
      answerBlocked(cip, cport, buf, qEnd, qtype, nx);
      ema(avgBlockedUs, micros() - t0);
      noteClient(cip, true);
      dayNote((uint32_t)cip, true, name);
    } else {
      noteClient(cip, false);
      dayNote((uint32_t)cip, false, name);
      uint32_t key = queryKey(name, qtype);
      if (sendCached(key, cip, cport, buf)) ema(avgCacheUs, micros() - t0);
      else forward(cip, cport, buf, len, key);
    }
  }
}

static const char PAGE_CSS[] PROGMEM = R"css(
:root{--bg:#f4f6f8;--card:#fff;--tx:#1d2733;--mut:#6b7785;--bd:#e3e8ee;--ac:#2563eb;--ok:#16a34a;--bad:#dc2626}
@media(prefers-color-scheme:dark){:root:not([data-theme=light]){--bg:#0f1419;--card:#18202a;--tx:#e6edf3;--mut:#8b98a5;--bd:#2a3541;--ac:#60a5fa;--ok:#4ade80;--bad:#f87171;color-scheme:dark}}
:root[data-theme=dark]{--bg:#0f1419;--card:#18202a;--tx:#e6edf3;--mut:#8b98a5;--bd:#2a3541;--ac:#60a5fa;--ok:#4ade80;--bad:#f87171;color-scheme:dark}
*{box-sizing:border-box}
body{margin:0;background:var(--bg);color:var(--tx);font:15px/1.45 system-ui,-apple-system,"Segoe UI",Roboto,sans-serif}
.wrap{max-width:1200px;margin:0 auto;padding:16px}
header{display:flex;justify-content:space-between;align-items:flex-start;flex-wrap:wrap;gap:10px 16px;margin-bottom:16px}
.hl{display:flex;flex-direction:column;gap:6px}
.hl .r1{display:flex;align-items:center;gap:12px;flex-wrap:wrap}
.clock{font-size:13px;color:var(--mut);font-variant-numeric:tabular-nums}
h1{font-size:20px;margin:0}
.tt{display:flex;justify-content:space-between;align-items:baseline;gap:14px;flex-wrap:wrap}
.dns{font-weight:600;color:var(--ac);font-size:13px;white-space:nowrap}
.grid{display:grid;grid-template-columns:repeat(auto-fit,minmax(150px,1fr));gap:12px;margin-bottom:16px}
.stat{background:var(--card);border:1px solid var(--bd);border-radius:12px;padding:12px 14px}
.stat b{display:block;font-size:24px;line-height:1.2}
.stat span{font-size:12px;color:var(--mut)}
.bar{height:6px;border-radius:3px;background:var(--bd);margin-top:8px;overflow:hidden}
.bar i{display:block;height:100%;background:var(--bad)}
section,details{background:var(--card);border:1px solid var(--bd);border-radius:12px;padding:14px 16px;margin-bottom:16px}
h2{font-size:16px;margin:0 0 10px}
summary{font-size:16px;font-weight:600;cursor:pointer}
details[open] summary{margin-bottom:10px}
.tw{overflow-x:auto}
table{width:100%;border-collapse:collapse;font-size:14px}
th{text-align:left;color:var(--mut);font-weight:500;font-size:12px;padding:6px 8px;border-bottom:1px solid var(--bd)}
td{padding:7px 8px;border-bottom:1px solid var(--bd);vertical-align:middle}
tr:last-child td{border-bottom:0}
.r{text-align:right}
.mut{color:var(--mut)}
.sm{font-size:12px}
.nw{white-space:nowrap}
a{color:var(--ac);text-decoration:none}
a:hover{text-decoration:underline}
.m.nw{word-break:normal}
.m{font-family:ui-monospace,Consolas,monospace;font-size:13px;word-break:break-all}
ul.l{list-style:none;margin:0;padding:0}
ul.l li{display:flex;align-items:center;gap:8px;padding:7px 0;border-bottom:1px solid var(--bd)}
ul.l li:last-child{border-bottom:0}
.grow{flex:1;min-width:0}
.tag{font-size:11px;background:var(--bd);color:var(--mut);padding:1px 7px;border-radius:99px;white-space:nowrap}
form{margin:0}
button{font:inherit;font-size:13px;padding:5px 11px;border-radius:8px;border:1px solid var(--bd);background:var(--card);color:var(--tx);cursor:pointer}
button:hover{border-color:var(--ac);color:var(--ac)}
button.p{background:var(--ac);border-color:var(--ac);color:#fff}
button.p:hover{opacity:.9;color:#fff}
button:disabled{opacity:.5;cursor:default}
input{font:inherit;font-size:14px;padding:6px 9px;border-radius:8px;border:1px solid var(--bd);background:var(--bg);color:var(--tx);min-width:0}
.row{display:flex;gap:8px;flex-wrap:wrap;margin-bottom:10px}
.row input{flex:1;min-width:140px}
.inl{display:flex;gap:6px}
.inl input{width:110px;padding:4px 8px;font-size:13px}
.note{font-size:12px;color:var(--mut);margin:0 0 10px}
.ok{color:var(--ok)}
.bad{color:var(--bad)}
.busy{color:var(--ac);font-weight:600}
footer{font-size:12px;color:var(--mut);text-align:center;padding:8px}
.hd{display:flex;gap:8px;align-items:center;flex-wrap:wrap}
.esp{background:var(--card);border:1px solid var(--bd);border-radius:12px;padding:8px 12px;font-size:12px;margin-left:auto}
.ch{width:100%;height:90px;display:block}
.ct{fill:var(--ac);opacity:.35}.cb{fill:var(--bad)}.cur{stroke:var(--ac);stroke-width:.6}
.hx{display:flex;justify-content:space-between;font-size:11px;color:var(--mut);margin-top:2px}
.kv{display:grid;grid-template-columns:repeat(3,auto auto);gap:2px 10px;margin-top:4px}
.kv span{color:var(--mut)}
.kv b{font-weight:500;white-space:nowrap}
@media(max-width:600px){.kv{grid-template-columns:repeat(2,auto auto)}.esp{flex:1 1 100%}}
.cols{display:grid;grid-template-columns:minmax(0,1fr) minmax(0,1fr);gap:16px;align-items:start}
.col{display:flex;flex-direction:column;min-width:0}
@media(max-width:1100px){.hide{display:none}}
@media(max-width:900px){.cols{display:flex;flex-direction:column;gap:0}.col{display:contents}
#cl{order:1}#ub{order:2}#hs{order:3}#lg{order:4}#bl{order:5}#pm{order:6}#sy{order:7}}
.lb{display:none}
@media(max-width:600px){.wrap{padding:10px}section,details{padding:12px}.grid{gap:8px}
.tw table,.tw tbody{display:block}
.tw tr{display:grid;grid-template-columns:1fr auto auto;gap:0 12px;align-items:center;border-bottom:1px solid var(--bd)}
.tw tr:first-child{display:none}
.tw td{border:0;padding:5px 2px}
.tw td:last-child{grid-column:1/-1;padding-bottom:10px}
.inl input{flex:1;width:auto}.lb{display:inline}}
)css";

static const char *resetWhy() {
  switch (esp_reset_reason()) {
    case ESP_RST_POWERON: return "ligado na energia";
    case ESP_RST_EXT: return "botao EN";
    case ESP_RST_SW: return "reinicio por software";
    case ESP_RST_PANIC: return "PANICO (crash do programa)";
    case ESP_RST_INT_WDT: return "watchdog de interrupcao";
    case ESP_RST_TASK_WDT: return "watchdog de tarefa (travou)";
    case ESP_RST_WDT: return "watchdog";
    case ESP_RST_BROWNOUT: return "QUEDA DE TENSAO";
    default: return "outro";
  }
}

static String uptimeStr() {
  uint32_t sec = (uint32_t)(esp_timer_get_time() / 1000000);
  uint32_t d = sec / 86400, h = sec / 3600 % 24, m = sec / 60 % 60;
  if (d) return String(d) + "d " + String(h) + "h";
  if (h) return String(h) + "h " + String(m) + "min";
  return String(m) + "min";
}

// Card com os dados do hardware/firmware, mostrado no topo da pagina.
static String espCard() {
  uint32_t rev = ESP.getChipRevision();
  String revS = rev >= 100 ? String(rev / 100) + "." + String(rev % 100) : String(rev);
  uint32_t sk = ESP.getSketchSize(), fr = ESP.getFreeSketchSpace();
  String s = "<div class=esp><div class=tt><span><b>" + String(ESP.getChipModel()) + "</b> <span class=mut>rev " + revS + " &middot; " +
             String(ESP.getChipCores()) + " nucleos &middot; " + String(ESP.getCpuFreqMHz()) + " MHz</span></span>"
             "<span class=dns>DNS " + WiFi.localIP().toString() + "</span></div><div class=kv>"
             "<span>Flash</span><b>" + String(ESP.getFlashChipSize() / 1048576) + " MB</b>"
             "<span>RAM</span><b>" + String(ESP.getHeapSize() / 1024) + " KB</b>"
             "<span>WiFi</span><b>" + WiFi.SSID() + " &middot; " + String(WiFi.RSSI()) + " dBm</b>"
             "<span>MAC</span><b>" + WiFi.macAddress() + "</b>"
             "<span>Firmware</span><b>" + String(sk / 1024) + " de " + String(fr / 1024) + " KB (" + String(100.0 * sk / fr, 0) + "%)</b>"
             "<span>Temp.</span><b>" + String(temperatureRead(), 0) + " &deg;C</b>"
             "<span>Nome</span><b>adsblock.local</b>"
             "<span>Ativo</span><b>" + uptimeStr() + "</b>"
             "<span>Reinicio</span><b>" + String(resetWhy()) + "</b></div></div>";
  return s;
}

static void flushChunk(String &h, bool force = false) {
  if (force || h.length() > 1200) { web.sendContent(h); h = ""; }
}

static String autoTimeStr() {
  time_t t = lastAuto;
  struct tm tmv;
  localtime_r(&t, &tmv);
  char b[24];
  strftime(b, sizeof(b), "%d/%m/%Y %H:%M", &tmv);
  return String(b);
}

static String hourChart(const uint32_t *ht, const uint32_t *hb, int cur) {
  uint32_t mx = 1;
  for (int i = 0; i < 24; i++) if (ht[i] > mx) mx = ht[i];
  String s = "<svg class=ch viewBox='0 0 240 60' preserveAspectRatio=none role=img aria-label='Consultas por hora'>";
  for (int i = 0; i < 24; i++) {
    float a = ht[i] * 56.0f / mx, b = hb[i] * 56.0f / mx;
    s += "<g><title>" + String(i) + "h: " + String(ht[i]) + " consultas, " + String(hb[i]) + " bloqueadas</title>"
         "<rect class='ct" + String(i == cur ? " cur" : "") + "' x=" + String(i * 10 + 1) + " y=" + String(58 - a, 1) + " width=8 height=" + String(a, 1) + " />"
         "<rect class=cb x=" + String(i * 10 + 1) + " y=" + String(58 - b, 1) + " width=8 height=" + String(b, 1) + " /></g>";
  }
  s += "</svg><div class=hx><span>0h</span><span>6h</span><span>12h</span><span>18h</span><span>23h</span></div>";
  return s;
}

static void handleRoot() {
  // 1) copia rapida dos dados sob o mutex; 2) monta e envia a pagina em pedacos, sem segurar o mutex
  std::vector<DnsClient> cl;
  std::vector<Recent> rec;
  std::vector<std::string> cust, alw;
  size_t ramCount;
  xSemaphoreTake(listMtx, portMAX_DELAY);
  for (auto &c : clients) if (c.used) cl.push_back(c);
  rec = lastBlocked; cust = customList; alw = allowList; ramCount = blocklist.size();
  xSemaphoreGive(listMtx);
  std::sort(cl.begin(), cl.end(), [](const DnsClient &a, const DnsClient &b) { return a.q > b.q; });

  auto label = [&](uint32_t ip) {
    String s = IPAddress(ip).toString();
    for (auto &c : cl)
      if (c.ip == ip) { if (c.alias[0]) s = String(c.alias) + " &middot; " + s; else if (c.name[0]) s = String(c.name) + " &middot; " + s; break; }
    return s;
  };
  // botao dentro de formulario: acao, dominio, lista, texto
  const char *btn = "<form method=post action=%s><input type=hidden name=d value='%s'>"
                    "<input type=hidden name=l value=%s><button>%s</button></form>";
  char tmp[400];

  web.setContentLength(CONTENT_LENGTH_UNKNOWN);
  web.send(200, "text/html; charset=utf-8", "");
  web.sendContent("<!doctype html><html lang=pt-BR><meta charset=utf-8><meta name=viewport content='width=device-width,initial-scale=1'>"
                  "<script>try{var t=localStorage.getItem('t');if(t)document.documentElement.dataset.theme=t}catch(e){}</script>"
                  "<title>ESP32 ADS Block</title><style>");
  web.sendContent_P(PAGE_CSS);
  String h = "</style>";
  if (building) h += "<meta http-equiv=refresh content=10>";
  time_t nowT = time(nullptr);
  bool timeOk = nowT > 1700000000;
  String clk = "sem hora (NTP)";
  if (timeOk) {
    static const char *wd[] = {"dom", "seg", "ter", "qua", "qui", "sex", "sab"};
    struct tm tmv;
    localtime_r(&nowT, &tmv);
    char tb[24];
    strftime(tb, sizeof(tb), "%d/%m/%Y %H:%M:%S", &tmv);
    clk = String(wd[tmv.tm_wday]) + " " + tb;
  }
  h += "<div class=wrap><header><div class=hl><div class=r1><h1>ESP32 ADS Block</h1>"
       "<button id=tb type=button onclick=tg()>Tema</button></div><div class=clock id=clk>" + clk + "</div></div>" + espCard() + "</header>";
  if (!panelPw.length())
    h += "<section><h2>Painel sem senha</h2><p class=note>Qualquer aparelho da rede pode alterar as listas. "
         "Defina uma senha (usuario <b>admin</b>, minimo 6 caracteres). Para recuperar o acesso, segure o botao BOOT por 3 s ao ligar "
         "(isso tambem apaga o WiFi).</p><form method=post action=/setpw class=row>"
         "<input type=password name=pw placeholder='nova senha' minlength=6 maxlength=32 autocomplete=new-password>"
         "<button class=p>Definir senha</button></form></section>";

  // ---- cartoes de resumo ----
  float pct = statTotal ? 100.0f * statBlocked / statTotal : 0;
  h += "<div class=grid>"
       "<div class=stat><b>" + String(statTotal) + "</b><span>consultas</span></div>"
       "<div class=stat><b>" + String(statBlocked) + "</b><span>bloqueadas (" + String(pct, 1) + "%)</span>"
       "<div class=bar><i style='width:" + String(pct, 0) + "%'></i></div></div>"
       "<div class=stat><b>" + String(statCached) + "</b><span>respondidas do cache</span></div>"
       "<div class=stat><b>" + String((unsigned)ramCount + bigCount) + "</b><span>dominios na lista</span></div>"
       "<div class=stat><b>" + String(avgBlockedUs / 1000, 1) + " ms</b><span>tempo de bloqueio &middot; encaminhada " +
       String(avgFwdUs / 1000, 0) + " ms</span></div></div>";
  {  // pausa do bloqueio
    uint32_t pu = pauseUntil;
    if (isPaused())
      h += "<section style='border-color:var(--bad)'><div class=row style='margin:0;align-items:center'><b>Bloqueio PAUSADO</b>"
           "<span class='mut grow'>volta em ~" + String((pu - millis()) / 60000 + 1) + " min</span>"
           "<form method=post action=/pause><input type=hidden name=m value=0><button class=p>Retomar agora</button></form></div></section>";
    else
      h += "<div class=row style='align-items:center'><span class=mut>Bloqueio ativo</span>"
           "<form method=post action=/pause><input type=hidden name=m value=10><button>Pausar 10 min</button></form>"
           "<form method=post action=/pause><input type=hidden name=m value=30><button>Pausar 30 min</button></form></div>";
  }
  if (dayValid) {  // grafico de hoje, por hora
    uint32_t hT[24], hB[24];
    xSemaphoreTake(listMtx, portMAX_DELAY);
    memcpy(hT, day.ht, sizeof(hT)); memcpy(hB, day.hb, sizeof(hB));
    xSemaphoreGive(listMtx);
    int curH = (int)(((int64_t)nowT + TZ_SEC) / 3600 % 24);
    h += "<section><h2>Hoje, por hora</h2>" + hourChart(hT, hB, curH) +
         "<p class=note style='margin:6px 0 0'>Barra clara: consultas. Vermelho: bloqueadas. Contorno: hora atual.</p></section>";
  }
  flushChunk(h, true);

  // ---- clientes ----
  h += "<div class=cols><div class=col><section id=cl><h2>Clientes (" + String((unsigned)cl.size()) + ")</h2><div class=tw><table>"
       "<tr><th>Aparelho</th><th class=r>Consultas</th><th class=r>Bloqueadas</th><th>Nome</th></tr>";
  for (auto &c : cl) {
    String ip = IPAddress(c.ip).toString();
    String p = c.q ? String(100.0 * c.b / c.q, 0) + "%" : "-";
    const char *nm = c.alias[0] ? c.alias : c.name;
    h += "<tr><td>" + String(nm[0] ? nm : "sem nome") + (c.alias[0] || !c.name[0] ? "" : " <span class=tag>auto</span>") +
         "<div class='m mut sm nw'>" + ip + "</div><div class='mut sm nw'>visto " +
         (c.seen ? "ha " + agoStr(c.seen) : String("antes do reinicio")) + "</div></td><td class=r>" + String(c.q) + "<span class='lb mut sm'> cons.</span></td><td class=r>" + String(c.b) +
         " <span class='mut sm'>" + p + "</span><span class='lb mut sm'> bloq.</span></td><td>"
         "<form method=post action=/alias class=inl><input type=hidden name=ip value=" + ip + ">"
         "<input name=alias maxlength=23 placeholder=nome value='" + String(c.alias) + "'><button>Salvar</button></form></td></tr>";
    flushChunk(h);
  }
  h += "</table></div><p class=note style='margin:10px 0 0'>O nome automatico vem do proprio aparelho (mDNS). Se vier vazio ou errado, digite um nome. "
       "Os dados sao gravados na flash a cada 10 min.</p></section>";
  flushChunk(h, true);

  // ---- historico por dia ----
  {
    std::vector<String> dates;
    if (!building) dates = histDays();  // crescente; nao listar a flash durante o download da lista
    if (dayValid && (dates.empty() || dates.back() != day.date)) dates.push_back(String(day.date));
    h += "<section id=hs><h2>Historico por dia (" + String((unsigned)dates.size()) + ")</h2>";
    if (!dayValid) h += "<p class=note>Aguardando o horario da internet (NTP) para comecar a contar os dias.</p>";
    else if (dates.empty()) h += "<p class=note>Nenhum dia salvo ainda.</p>";
    else {
      h += "<div class=tw><table><tr><th>Dia</th><th class=r>Consultas</th><th class=r>Bloqueadas</th><th class=r>%</th></tr>";
      int shown = 0;
      for (int i = (int)dates.size() - 1; i >= 0 && shown < 30; i--, shown++) {
        uint32_t t = 0, b = 0;
        if (!daySummary(dates[i], t, b)) continue;
        h += "<tr><td><a href='/day?d=" + dates[i] + "'>" + fmtDate(dates[i]) + "</a></td><td class=r>" + String(t) + "</td><td class=r>" +
             String(b) + "</td><td class=r>" + (t ? String(100.0 * b / t, 0) + "%" : String("-")) + "</td></tr>";
        flushChunk(h);
      }
      h += "</table></div>";
    }
    h += "<p class=note style='margin:10px 0 0'><a href=/hist.csv>Baixar resumo (CSV)</a> &middot; guarda os ultimos " + String(HIST_DAYS) +
         " dias (resumo: totais, aparelhos e 50 dominios mais bloqueados). Clique no dia para ver o detalhe.</p></section>";
    flushChunk(h, true);
  }

  // ---- bloquear / permitir ----
  h += "<details id=bl><summary>Bloquear dominio (" + String((unsigned)cust.size()) + ")</summary>"
       "<form method=post action=/add class=row><input name=d placeholder='exemplo.com' autocapitalize=off><button class=p>Bloquear</button></form><ul class=l>";
  for (auto &d : cust) {
    snprintf(tmp, sizeof(tmp), btn, "/remove", d.c_str(), "b", "Remover");
    h += "<li><div class='grow m'>" + String(d.c_str()) + "</div>" + tmp + "</li>";
    flushChunk(h);
  }
  h += "</ul></details><details id=pm><summary>Dominios permitidos (" + String((unsigned)alw.size()) + ")</summary>"
       "<p class=note>Nunca bloqueados, nem os subdominios, mesmo que estejam na lista grande.</p>"
       "<form method=post action=/allow class=row><input name=d placeholder='exemplo.com' autocapitalize=off><button class=p>Permitir</button></form><ul class=l>";
  for (auto &d : alw) {
    snprintf(tmp, sizeof(tmp), btn, "/remove", d.c_str(), "a", "Remover");
    h += "<li><div class='grow m'>" + String(d.c_str()) + "</div>" + tmp + "</li>";
    flushChunk(h);
  }
  h += "</ul></details></div><div class=col>";
  flushChunk(h, true);

  // ---- ultimos bloqueados (coluna da direita) ----
  h += "<section id=ub><h2>Ultimos bloqueados (" + String((unsigned)rec.size()) + ")</h2>"
       "<p class=note>Sem repeticao, mais recente primeiro. &quot;Liberar&quot; adiciona o dominio aos permitidos.</p><ul class=l>";
  for (auto it = rec.rbegin(); it != rec.rend(); ++it) {
    snprintf(tmp, sizeof(tmp), btn, "/allow", it->name.c_str(), "a", "Liberar");
    h += "<li><div class=grow><div class=m>" + String(it->name.c_str()) + "</div><div class='mut sm'>" + String(it->count) + "x &middot; " +
         label(it->ip) + "</div></div>" + tmp + "</li>";
    flushChunk(h);
  }
  if (rec.empty()) h += "<li class=mut>Nenhum bloqueio ainda.</li>";
  h += "</ul></section>";
  flushChunk(h, true);

  // ---- DNS de origem ----
  {
    String o;
    for (int i = 0; i < N_PRESETS; i++)
      o += String("<option value=") + i + (i == upPreset ? " selected" : "") + ">" + UP_PRESETS[i].name + " (" +
           UP_PRESETS[i].a.toString() + " / " + UP_PRESETS[i].b.toString() + ")</option>";
    h += "<details id=up><summary>DNS de origem</summary><p class='" + String(upIdx ? "bad" : "ok") + "'>Em uso: " + upstreamIP().toString() +
         (upIdx ? " (reserva: o principal parou de responder; volta a tentar em 5 min)" : " (principal)") + "</p>"
         "<form method=post action=/upstream class=row><select name=p>" + o + "</select><button class=p>Salvar</button></form>"
         "<p class=note>Para onde vao as consultas que nao sao bloqueadas. Se o servidor em uso ficar mudo, o ESP32 troca sozinho para o outro.</p></details>";
  }

  // ---- lista grande ----
  String st = String(buildStatus);
  bool err = st.startsWith("Erro");
  h += String("<details id=lg") + (building || err ? " open" : "") + "><summary>Lista grande (hosts)</summary>"
       "<p class='" + (building ? "busy" : (err ? "bad" : (st.length() ? "ok" : "mut"))) + "'>" + (st.length() ? st : String("Nenhuma atualizacao nesta sessao.")) + "</p>"
       "<form method=post action=/update class=row><input name=url value='" + listUrl + "'>"
       "<button class=p" + (building ? " disabled" : "") + ">Baixar / atualizar</button></form>"
       "<p class=note>Leva alguns minutos. O DNS continua funcionando durante a atualizacao.</p>"
       "<form method=post action=/autoupd class=row><input type=hidden name=on value=" + String(autoUpd ? 0 : 1) + ">"
       "<button>" + String(autoUpd ? "Desativar atualizacao automatica" : "Ativar atualizacao automatica (toda semana, as 4h)") + "</button></form>"
       + String(autoUpd && lastAuto ? "<p class=note>Ultima automatica: " + autoTimeStr() + "</p>" : "") + "</details>";

  // ---- historico e sistema ----
  h += "<details id=sy><summary>Historico e sistema</summary><div class=row>"
       "<form method=post action=/save><button>Salvar agora</button></form>"
       "<form method=post action=/clear onsubmit=\"return confirm('Apagar a lista de ultimos bloqueados e os contadores?')\"><button>Limpar ultimos bloqueados</button></form>"
       "<form method=post action=/clearhist onsubmit=\"return confirm('Apagar todo o historico diario salvo na flash?')\"><button>Apagar historico diario</button></form></div>"
       + String(panelPw.length() ?
         "<p class=note style='margin:4px 0'>Painel protegido (usuario <b>admin</b>).</p><div class=row>"
         "<form method=post action=/setpw class=row style='margin:0'><input type=password name=pw placeholder='nova senha' minlength=6 maxlength=32 autocomplete=new-password><button>Trocar senha</button></form>"
         "<form method=post action=/setpw onsubmit=\"return confirm('Remover a senha? O painel ficara aberto na rede.')\"><input type=hidden name=rm value=1><button>Remover senha</button></form></div>" : "") +
       "<p class='note m'>";
  flushChunk(h, true);
  {
    time_t now = time(nullptr);
    char tb[24] = "sem hora (NTP)";
    if (now > 1700000000) { struct tm tmv; localtime_r(&now, &tmv); strftime(tb, sizeof(tb), "%d/%m/%Y %H:%M", &tmv); }
    int hc; uint32_t hb;
    histInfo(hc, hb);
    h += "Hora: " + String(tb) + "<br>Historico diario: " + String(hc) + " dias, " + String(hb / 1024.0, 1) + " KB<br>";
  }
  if (!building)  // usedBytes() percorre o sistema de arquivos: nao fazer durante o download
    h += "Flash livre: " + String((LittleFS.totalBytes() - LittleFS.usedBytes()) / 1024) + " KB de " + String(LittleFS.totalBytes() / 1024) + " KB<br>";
  h += "Ultimo reinicio: " + String(resetWhy()) + "<br>Ligado ha " + String(millis() / 60000) + " min<br>Memoria livre: " +
       String(ESP.getFreeHeap() / 1024) + " KB (minimo ja visto " + String(ESP.getMinFreeHeap() / 1024) + " KB)</p></details>"
       "</div></div><footer>ESP32 ADS Block v" FW_VERSION "</footer></div>"
       "<script>var T0=" + String(timeOk ? (long)nowT : 0L) + ",TZ=" + String(TZ_SEC) + ",P0=performance.now();"
       "function p2(n){return(n<10?'0':'')+n}"
       "function ck(){if(!T0)return;var d=new Date(T0*1000+(performance.now()-P0)+TZ*1000),w=['dom','seg','ter','qua','qui','sex','sab'];"
       "document.getElementById('clk').textContent=w[d.getUTCDay()]+' '+p2(d.getUTCDate())+'/'+p2(d.getUTCMonth()+1)+'/'+d.getUTCFullYear()+' '+"
       "p2(d.getUTCHours())+':'+p2(d.getUTCMinutes())+':'+p2(d.getUTCSeconds())}"
       "setInterval(ck,1000);ck()</script>"
       "<script>function th(){var d=document.documentElement.dataset.theme;return d||(matchMedia('(prefers-color-scheme:dark)').matches?'dark':'light')}"
       "function lab(){document.getElementById('tb').innerHTML=th()=='dark'?'&#9728; Claro':'&#9790; Escuro'}"
       "function tg(){var n=th()=='dark'?'light':'dark';document.documentElement.dataset.theme=n;try{localStorage.setItem('t',n)}catch(e){}lab()}"
       "lab()</script></html>";
  flushChunk(h, true);
  web.sendContent("");
}

// ---------- paginas do historico diario ----------
static bool validDate(const String &d) {
  if (d.length() != 8) return false;
  for (size_t i = 0; i < 8; i++) if (!isdigit((uint8_t)d[i])) return false;
  return true;
}

static String devLabel(uint32_t ip) {
  String s = IPAddress(ip).toString();
  xSemaphoreTake(listMtx, portMAX_DELAY);
  DnsClient *c = findClient(ip, false);
  if (c && c->alias[0]) s = String(c->alias) + " &middot; " + s;
  else if (c && c->name[0]) s = String(c->name) + " &middot; " + s;
  xSemaphoreGive(listMtx);
  return s;
}

static void handleDay() {
  String d = web.arg("d");
  if (!validDate(d)) { web.send(400, "text/plain", "data invalida"); return; }
  if (dayValid && d == day.date) saveDay();  // garante que o arquivo do dia corrente esta atualizado
  String body = readDayFile(d);
  if (!body.length()) { web.send(404, "text/plain", "sem dados para este dia"); return; }
  DayStat *o = (DayStat *)calloc(1, sizeof(DayStat));
  if (!o) { web.send(500, "text/plain", "sem memoria"); return; }
  parseDay(body, *o);
  std::sort(o->cl, o->cl + o->ncl, [](const DayClient &a, const DayClient &b) { return a.q > b.q; });

  web.setContentLength(CONTENT_LENGTH_UNKNOWN);
  web.send(200, "text/html; charset=utf-8", "");
  web.sendContent("<!doctype html><html lang=pt-BR><meta charset=utf-8><meta name=viewport content='width=device-width,initial-scale=1'>"
                  "<script>try{var t=localStorage.getItem('t');if(t)document.documentElement.dataset.theme=t}catch(e){}</script>"
                  "<title>Historico</title><style>");
  web.sendContent_P(PAGE_CSS);
  float pct = o->total ? 100.0f * o->blocked / o->total : 0;
  String h = "</style><div class=wrap><header><h1>Historico de " + fmtDate(d) + "</h1><div class=hd>"
             "<form action=/ method=get><button>&larr; Voltar</button></form></div></header>"
             "<div class=grid><div class=stat><b>" + String(o->total) + "</b><span>consultas</span></div>"
             "<div class=stat><b>" + String(o->blocked) + "</b><span>bloqueadas (" + String(pct, 1) + "%)</span><div class=bar><i style='width:" +
             String(pct, 0) + "%'></i></div></div></div><div class=cols><div class=col><section><h2>Aparelhos (" + String(o->ncl) + ")</h2><div class=tw><table>"
             "<tr><th>Aparelho</th><th class=r>Consultas</th><th class=r>Bloqueadas</th></tr>";
  for (int i = 0; i < o->ncl; i++) {
    h += "<tr><td>" + devLabel(o->cl[i].ip) + "</td><td class=r>" + String(o->cl[i].q) + "</td><td class=r>" + String(o->cl[i].b) + " <span class='mut sm'>" +
         (o->cl[i].q ? String(100.0 * o->cl[i].b / o->cl[i].q, 0) + "%" : String("-")) + "</span></td></tr>";
    flushChunk(h);
  }
  h += "</table></div></section></div><div class=col><section><h2>Dominios mais bloqueados (" + String(o->ndom) + ")</h2><div class=tw><table>"
       "<tr><th>Dominio</th><th class=r>Vezes</th></tr>";
  for (int i = 0; i < o->ndom; i++) {
    h += "<tr><td class=m>" + String(o->dom[i].name) + "</td><td class=r>" + String(o->dom[i].cnt) + "</td></tr>";
    flushChunk(h);
  }
  h += "</table></div></section></div></div><p class=note><a href='/day.csv?d=" + d + "'>Baixar este dia (CSV)</a></p>"
       "<footer>ESP32 ADS Block v" FW_VERSION "</footer></div><script>try{var t=localStorage.getItem('t')}catch(e){}</script></html>";
  flushChunk(h, true);
  web.sendContent("");
  free(o);
}

static void handleHistCsv() {
  std::vector<String> dates = histDays();
  if (dayValid && (dates.empty() || dates.back() != day.date)) dates.push_back(String(day.date));
  String s = "data,consultas,bloqueadas,percentual_bloqueio\n";
  for (auto &dt : dates) {
    uint32_t t = 0, b = 0;
    if (!daySummary(dt, t, b)) continue;
    s += dt.substring(0, 4) + "-" + dt.substring(4, 6) + "-" + dt.substring(6, 8) + "," + String(t) + "," + String(b) + "," + (t ? String(100.0 * b / t, 1) : String("0")) + "\n";
  }
  web.sendHeader("Content-Disposition", "attachment; filename=historico.csv");
  web.send(200, "text/csv; charset=utf-8", s);
}

static void handleDayCsv() {
  String d = web.arg("d");
  if (!validDate(d)) { web.send(400, "text/plain", "data invalida"); return; }
  if (dayValid && d == day.date) saveDay();
  String body = readDayFile(d);
  if (!body.length()) { web.send(404, "text/plain", "sem dados para este dia"); return; }
  DayStat *o = (DayStat *)calloc(1, sizeof(DayStat));
  if (!o) { web.send(500, "text/plain", "sem memoria"); return; }
  parseDay(body, *o);
  String s = "tipo,item,consultas_ou_vezes,bloqueadas\n";
  for (int i = 0; i < o->ncl; i++) s += "aparelho," + IPAddress(o->cl[i].ip).toString() + "," + String(o->cl[i].q) + "," + String(o->cl[i].b) + "\n";
  for (int i = 0; i < o->ndom; i++) s += "dominio," + String(o->dom[i].name) + "," + String(o->dom[i].cnt) + ",\n";
  free(o);
  web.sendHeader("Content-Disposition", "attachment; filename=historico-" + d + ".csv");
  web.send(200, "text/csv; charset=utf-8", s);
}

static void handleClearHist() {
  for (auto &dt : histDays()) LittleFS.remove("/hist/" + dt + ".txt");
  if (dayValid) {
    String keep = String(day.date);
    xSemaphoreTake(listMtx, portMAX_DELAY);
    memset(&day, 0, sizeof(day));
    strlcpy(day.date, keep.c_str(), sizeof(day.date));
    lastSavedTotal = 0;
    xSemaphoreGive(listMtx);
  }
  web.sendHeader("Location", "/");
  web.send(303);
}

static void startBuild() {
  buildStatus = "Iniciando...";
  xTaskCreatePinnedToCore(buildTask, "build", 12288, nullptr, 1, nullptr, 1);
}

static void handleUpdate() {
  String u = web.arg("url");
  u.trim();
  if (!building && (u.startsWith("http://") || u.startsWith("https://"))) {
    listUrl = u;
    File f = LittleFS.open("/url.txt", "w");
    if (f) { f.print(u); f.close(); }
    startBuild();
  }
  web.sendHeader("Location", "/");
  web.send(303);
}

static void handleUpstream() {
  int v = web.arg("p").toInt();
  if (v >= 0 && v < N_PRESETS) { upPreset = v; upIdx = 0; upFails = 0; saveSetting("up", v); }
  web.sendHeader("Location", "/");
  web.send(303);
}

static void handlePause() {
  int m = web.arg("m").toInt();
  if (m < 0) m = 0;
  if (m > 120) m = 120;
  uint32_t u = m ? millis() + (uint32_t)m * 60000UL : 0;
  if (m && !u) u = 1;
  pauseUntil = u;
  web.sendHeader("Location", "/");
  web.send(303);
}

static void handleAutoUpd() {
  autoUpd = web.arg("on") == "1";
  saveSetting("au", autoUpd ? 1 : 0);
  web.sendHeader("Location", "/");
  web.send(303);
}

// Atualizacao semanal da lista grande, as 4h (horario local). Se falhar, tenta de novo no dia seguinte.
static void autoUpdateTick() {
  static uint32_t lastChk = 0;
  static bool autoRun = false;
  if (millis() - lastChk < 30000) return;
  lastChk = millis();
  time_t now = time(nullptr);
  if (now < 1700000000) return;
  if (autoRun && !building) {
    autoRun = false;
    if (String(buildStatus).startsWith("Erro")) { lastAuto = (uint32_t)now - 6 * 86400UL; saveSetting("la", lastAuto); }
  }
  if (!autoUpd || building || autoRun) return;
  struct tm tmv;
  localtime_r(&now, &tmv);
  if (tmv.tm_hour != 4) return;
  if (lastAuto && (uint32_t)now - lastAuto < 6 * 86400UL + 12 * 3600UL) return;
  if (ESP.getFreeHeap() < 90000) return;
  lastAuto = (uint32_t)now;
  saveSetting("la", lastAuto);
  autoRun = true;
  startBuild();
}

// ESP32 novo (sem lista grande) baixa a lista sozinho. Se falhar, tenta de novo a cada 15 min.
static void firstListTick() {
  static uint32_t next = 15000;  // espera o boot assentar e o relogio sincronizar
  if (bigCount || building || (int32_t)(millis() - next) < 0) return;
  next = millis() + 15UL * 60 * 1000;
  if (WiFi.status() != WL_CONNECTED || ESP.getFreeHeap() < 90000) { next = millis() + 30000; return; }
  Serial.println("Sem lista grande: baixando");
  startBuild();
}

static void redirectHome() {
  web.sendHeader("Location", "/");
  web.send(303);
}

static bool contains(const std::vector<std::string> &v, const std::string &d) {
  return std::find(v.begin(), v.end(), d) != v.end();
}

static void handleAlias() {
  IPAddress ip;
  if (ip.fromString(web.arg("ip"))) {
    String a = cleanText(web.arg("alias"), true);
    xSemaphoreTake(listMtx, portMAX_DELAY);
    DnsClient *c = findClient((uint32_t)ip, true);
    strlcpy(c->alias, a.c_str(), sizeof(c->alias));
    xSemaphoreGive(listMtx);
    saveState();
  }
  redirectHome();
}

static void handleSetPw() {
  if (web.arg("rm") == "1") { savePanelPw(""); redirectHome(); return; }
  String pw = web.arg("pw");
  if (pw.length() < PW_MIN || pw.length() > PW_MAX) { web.send(400, "text/plain; charset=utf-8", "A senha precisa ter de 6 a 32 caracteres."); return; }
  savePanelPw(pw);  // o navegador vai pedir a nova senha no proximo acesso
  redirectHome();
}

static void handleSave() { saveState(); saveDay(); redirectHome(); }

static void handleClear() {
  xSemaphoreTake(listMtx, portMAX_DELAY);
  lastBlocked.clear();
  for (auto &c : clients) if (c.used) { c.q = c.b = 0; if (!c.alias[0] && !c.name[0]) c.used = false; }
  xSemaphoreGive(listMtx);
  statTotal = statBlocked = statCached = 0;
  saveState();
  redirectHome();
}

static void handleAdd() {
  String d = web.arg("d");
  if (validDomain(d)) {
    std::string s = d.c_str();
    xSemaphoreTake(listMtx, portMAX_DELAY);
    if (!contains(customList, s)) { customList.push_back(s); saveList("/blocklist.txt", customList); }
    blocklist.insert(s);
    xSemaphoreGive(listMtx);
  }
  redirectHome();
}

static void handleAllow() {
  String d = web.arg("d");
  if (validDomain(d)) {
    std::string s = d.c_str();
    xSemaphoreTake(listMtx, portMAX_DELAY);
    if (!contains(allowList, s)) { allowList.push_back(s); saveList("/allow.txt", allowList); }
    allowSet.insert(s);
    xSemaphoreGive(listMtx);
  }
  redirectHome();
}

// POST /remove?l=b|a&d=dominio : remove da lista propria (b) ou da lista de permitidos (a)
static void handleRemove() {
  String d = web.arg("d");
  std::string s = d.c_str();
  bool fromAllow = web.arg("l") == "a";
  xSemaphoreTake(listMtx, portMAX_DELAY);
  auto &v = fromAllow ? allowList : customList;
  auto it = std::find(v.begin(), v.end(), s);
  if (it != v.end()) {
    v.erase(it);
    saveList(fromAllow ? "/allow.txt" : "/blocklist.txt", v);
    if (fromAllow) allowSet.erase(s);
    else if (!isDefault(s)) blocklist.erase(s);
  }
  xSemaphoreGive(listMtx);
  redirectHome();
}

void setup() {
  Serial.begin(115200);
  Serial.println("\nESP32 ADS Block v" FW_VERSION);
  delay(300);
  pinMode(RESET_PIN, INPUT_PULLUP);

  WiFiManager wm;
  if (digitalRead(RESET_PIN) == LOW) {
    delay(3000);
    if (digitalRead(RESET_PIN) == LOW) { wm.resetSettings(); savePanelPw(""); Serial.println("WiFi e senha do painel apagados"); }
  }
  {
    Preferences p;
    p.begin("adsb", true);
    panelPw = p.getString("pw", "");
    p.end();
  }
  WiFiManagerParameter pwParam("pw", "Senha do painel (opcional, 6 a 32 caracteres)", "", PW_MAX);
  wm.addParameter(&pwParam);
  wm.setConfigPortalTimeout(300);
  if (!wm.autoConnect("ADS-Block-Setup")) {
    Serial.println("Sem WiFi, reiniciando");
    ESP.restart();
  }
  {
    String np = pwParam.getValue();  // so vem preenchido quando o portal foi usado
    if (np.length() >= PW_MIN && np.length() <= PW_MAX) savePanelPw(np);
  }
  WiFi.setSleep(false);  // sem modem-sleep: tira ~100 ms de latencia por consulta
  configTime(TZ_SEC, 0, "pool.ntp.org", "time.google.com");  // horario para o historico por dia
  Serial.print("Conectado. Use este IP como DNS: ");
  Serial.println(WiFi.localIP());

  bigMtx = xSemaphoreCreateMutex();
  listMtx = xSemaphoreCreateMutex();
  loadSettings();
  if (MDNS.begin("adsblock")) MDNS.addService("http", "tcp", 80);
  loadBlocklist();
  if (LittleFS.exists("/url.txt")) {
    File f = LittleFS.open("/url.txt", "r");
    String u = f.readString(); f.close(); u.trim();
    if (u.startsWith("http")) listUrl = u;
  }
  loadState();
  openBig();
  Serial.printf("Lista grande: %u hashes\n", (unsigned)bigCount);
  udp.begin(DNS_PORT);
  upstream.begin(0);
  web.on("/", guard(handleRoot));
  web.on("/add", HTTP_POST, guard(handleAdd));
  web.on("/allow", HTTP_POST, guard(handleAllow));
  web.on("/remove", HTTP_POST, guard(handleRemove));
  web.on("/alias", HTTP_POST, guard(handleAlias));
  web.on("/save", HTTP_POST, guard(handleSave));
  web.on("/clear", HTTP_POST, guard(handleClear));
  web.on("/day", HTTP_GET, guard(handleDay));
  web.on("/hist.csv", HTTP_GET, guard(handleHistCsv));
  web.on("/day.csv", HTTP_GET, guard(handleDayCsv));
  web.on("/clearhist", HTTP_POST, guard(handleClearHist));
  web.on("/update", HTTP_POST, guard(handleUpdate));
  web.on("/setpw", HTTP_POST, guard(handleSetPw));
  web.on("/upstream", HTTP_POST, guard(handleUpstream));
  web.on("/pause", HTTP_POST, guard(handlePause));
  web.on("/autoupd", HTTP_POST, guard(handleAutoUpd));
  { static const char *keys[] = {"Origin", "Host", "Authorization"}; web.collectHeaders(keys, 3); }
  web.begin();
  xTaskCreatePinnedToCore(dnsTask, "dns", 8192, nullptr, 1, nullptr, 0);
}

void loop() {
  web.handleClient();
  static uint32_t lastPtr = 0;
  if (millis() - lastPtr > 3000) {  // descobre o nome de 1 cliente por vez
    lastPtr = millis();
    uint32_t target = 0;
    xSemaphoreTake(listMtx, portMAX_DELAY);
    for (auto &c : clients)
      if (c.used && !c.alias[0] && !c.name[0] && (c.tried == 0 || millis() - c.tried > 600000)) { target = c.ip; c.tried = millis() | 1; break; }
    xSemaphoreGive(listMtx);
    if (target) {
      String n = ptrLookup(IPAddress(target));
      if (n.length()) {
        xSemaphoreTake(listMtx, portMAX_DELAY);
        if (DnsClient *c = findClient(target, false)) { strlcpy(c->name, n.c_str(), sizeof(c->name)); stateDirty = true; }
        xSemaphoreGive(listMtx);
      }
    }
  }
  if (stateDirty && millis() - lastSave > SAVE_EVERY_MS) saveState();
  if (pauseUntil && (int32_t)(millis() - pauseUntil) >= 0) pauseUntil = 0;  // evita reativar a pausa apos ~25 dias de uptime
  firstListTick();
  autoUpdateTick();

  // historico diario: carrega o dia ao sincronizar o relogio, grava a cada 10 min e troca de dia a meia-noite
  static uint32_t lastDayCheck = 0, lastDaySave = 0;
  if (millis() - lastDayCheck > 5000) {
    lastDayCheck = millis();
    String t = todayStr();
    if (t.length()) {
      if (!dayValid) { loadDay(t); dayValid = true; pruneHist(); }
      else if (t != day.date) { saveDay(); loadDay(t); pruneHist(); lastDaySave = millis(); }
    }
  }
  if (dayValid && millis() - lastDaySave > SAVE_EVERY_MS) {
    lastDaySave = millis();
    if (day.total != lastSavedTotal) saveDay();
  }
  if (WiFi.status() != WL_CONNECTED) { WiFi.reconnect(); delay(5000); }
  delay(2);
}
