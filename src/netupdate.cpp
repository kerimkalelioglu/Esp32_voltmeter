#include "netupdate.h"

#include <Arduino.h>
#include <Preferences.h>
#include <Update.h>
#include <WebServer.h>
#include <WiFi.h>
#include <esp_random.h>

#include "buttons.h"
#include "debug_serial.h"
#include "gui.h"
#include "version.h"

#include <algorithm>
#include <vector>

namespace NetUpdate {
namespace {

constexpr char kNamespace[] = "voltmeter";
constexpr std::uint32_t kRequest = 0x57694669;
constexpr std::uint32_t kConnectMs = 15000;
constexpr std::uint32_t kIdleMs = 10 * 60 * 1000;
constexpr std::uint32_t kShowEvery = 65536;
constexpr int kMaxWrongCodes = 5;
constexpr unsigned kMinPassword = 8, kMaxPassword = 63;  // WPA

RTC_NOINIT_ATTR std::uint32_t g_request;  // survives a restart, random after power-up

WebServer g_server(80);
String g_code;          // shown on the screen, needed for the upload
int g_wrongCodes = 0;
String g_error;         // of the current upload, empty = good so far
bool g_received = false;
std::uint32_t g_size = 0, g_shown = 0;
std::uint32_t g_activeAt = 0;

constexpr char kPage[] = R"html(<!DOCTYPE html>
<html lang="en"><head><meta charset="utf-8"><title>Voltmeter update</title>
<meta name="viewport" content="width=device-width, initial-scale=1">
<style>
body{font:16px system-ui,sans-serif;max-width:26rem;margin:3rem auto;padding:0 1rem}
label{display:block;margin:1rem 0}input{display:block;margin-top:.3rem;font:inherit}
button{font:inherit;padding:.5rem 1.5rem}progress{width:100%}
</style></head><body>
<h1>Voltmeter update</h1><p>Running: V)html" FW_VERSION_STRING R"html(</p>
<form id="f">
<label>Firmware file (voltmeter_v....bin)<input type="file" id="file" accept=".bin" required></label>
<label>Code on the display<input id="code" inputmode="numeric" pattern="[0-9]{6}" maxlength="6" autocomplete="off" required></label>
<button id="go">Update</button></form>
<p><progress id="bar" max="1" value="0" hidden></progress></p><p id="msg" role="status"></p>
<script>
const $=i=>document.getElementById(i);
$('f').onsubmit=e=>{
  e.preventDefault();
  const file=$('file').files[0],data=new FormData(),x=new XMLHttpRequest();
  data.append('firmware',file);
  x.open('POST','/update?'+new URLSearchParams({code:$('code').value,name:file.name,size:file.size}));
  x.upload.onprogress=p=>{if(p.lengthComputable)$('bar').value=p.loaded/p.total};
  x.onload=()=>{$('msg').textContent=x.responseText;$('go').disabled=x.status==200};
  x.onerror=()=>{$('msg').textContent='Connection lost. Look at the display.';$('go').disabled=false};
  $('bar').hidden=false;$('go').disabled=true;$('msg').textContent='Uploading...';
  x.send(data);
};
</script></body></html>)html";

void show(const char* title, const String& detail, Gui::Tone tone, const char* up = nullptr,
          const char* ok = nullptr, const char* down = nullptr) {
  Gui::message(title, detail.c_str(), tone, {up, ok, down});
}

void showAddress() {
  show("WI-FI UPDATE",
       "http://" + WiFi.localIP().toString() + "\nCODE: " + g_code + "\nNETWORK: " + WiFi.SSID(),
       Gui::Tone::Accent, "WI-FI", nullptr, "EXIT");
}

// Everything that can be refused before the flash is touched.
String check() {
  if (g_wrongCodes >= kMaxWrongCodes) return "Too many wrong codes. Restart the update mode.";
  if (g_server.arg("code") != g_code) {
    ++g_wrongCodes;
    return "Wrong code.";
  }
  String name = g_server.arg("name");
  name.toLowerCase();
  // The gear hobbing firmware for the same board is called fw_v*.bin.
  if (!name.startsWith("voltmeter_v") || !name.endsWith(".bin")) return "Not a voltmeter_v*.bin file.";
  g_size = g_server.arg("size").toInt();
  if (g_size == 0 || !Update.begin(g_size)) return "The file does not fit.";
  return "";
}

void fail() {
  Serial.printf("[NET] %s\n", Update.errorString());
  Update.abort();
  g_error = "The file is damaged or not a firmware file.";
}

void onUpload() {
  HTTPUpload& up = g_server.upload();
  switch (up.status) {
    case UPLOAD_FILE_START:
      g_received = false;
      g_shown = 0;
      g_error = check();
      if (g_error.isEmpty()) show("UPDATING", "0 %\nKEEP THE POWER ON", Gui::Tone::Accent);
      break;
    case UPLOAD_FILE_WRITE:
      if (!g_error.isEmpty()) break;
      if (Update.write(up.buf, up.currentSize) != up.currentSize) {
        fail();
        break;
      }
      if (Update.progress() - g_shown >= kShowEvery) {
        g_shown = Update.progress();
        show("UPDATING", String((int)(g_shown * 100ULL / g_size)) + " %\nKEEP THE POWER ON",
             Gui::Tone::Accent);
      }
      break;
    case UPLOAD_FILE_END:
      g_received = true;
      // end() verifies the image and only then selects it for the next start.
      if (g_error.isEmpty() && !Update.end()) {
        fail();
      }
      break;
    case UPLOAD_FILE_ABORTED:
      if (g_error.isEmpty()) Update.abort();
      g_error = "Upload interrupted.";
      showAddress();
      break;
  }
}

void onUploaded() {
  g_activeAt = millis();
  const bool ok = g_received && g_error.isEmpty();
  g_received = false;
  g_server.sendHeader("Connection", "close");
  g_server.send(ok ? 200 : 400, "text/plain",
                ok ? "Done. The voltmeter restarts." : g_error + " The old firmware is kept.");
  Serial.printf("[NET] upload: %s\n", ok ? "ok" : g_error.c_str());
  if (!ok) {
    showAddress();
    return;
  }
  show("UPDATE COMPLETE", "RESTARTING", Gui::Tone::Good);
  delay(1500);
  ESP.restart();
}

// Next button event or None. Answers the serial test tool; leaves the update
// mode when nothing happens for a long time.
Buttons::Event poll() {
  if (DebugSerial::valuesRequested()) Serial.println("@@END 0 0 0 0");
  const Buttons::Event e = Buttons::poll();
  if (e != Buttons::Event::None) g_activeAt = millis();
  if (millis() - g_activeAt > kIdleMs) ESP.restart();
  return e;
}

Buttons::Event wait() {
  while (true) {
    const Buttons::Event e = poll();
    if (e != Buttons::Event::None) return e;
    delay(5);
  }
}

// Shows a list until a row is chosen.
int choose(const char* title, const String& subtitle, const std::vector<Gui::Row>& rows,
           int selected = 0) {
  Gui::ListView v;
  v.title = title;
  v.subtitle = subtitle.c_str();
  v.rows = rows.data();
  v.count = (int)rows.size();
  v.selected = selected;
  while (true) {
    v.top = std::clamp(v.top, std::max(0, v.selected - Gui::kVisibleRows + 1), v.selected);
    Gui::list(v);
    const Buttons::Event e = wait();
    if (e == Buttons::Event::Up) v.selected = (v.selected + v.count - 1) % v.count;
    if (e == Buttons::Event::Down) v.selected = (v.selected + 1) % v.count;
    if (e == Buttons::Event::OkShort) return v.selected;
  }
}

struct Network {
  String ssid, password;
  bool open = false;
};

// Scans and lets the user choose. False: EXIT.
bool chooseNetwork(Network& network) {
  while (true) {
    show("WI-FI UPDATE", "SEARCHING FOR NETWORKS", Gui::Tone::Accent);
    WiFi.disconnect();
    delay(100);
    const int found = WiFi.scanNetworks();  // strongest first
    std::vector<Network> networks;
    std::vector<String> signal;
    for (int i = 0; i < found; ++i) {
      const String ssid = WiFi.SSID(i);
      const bool known = std::any_of(networks.begin(), networks.end(),
                                     [&](const Network& n) { return n.ssid == ssid; });
      if (ssid.isEmpty() || known) continue;  // hidden, or another access point
      const bool open = WiFi.encryptionType(i) == WIFI_AUTH_OPEN;
      networks.push_back({ssid, "", open});
      signal.push_back(String(open ? "OPEN  " : "") + WiFi.RSSI(i) + " dBm");
    }
    WiFi.scanDelete();
    std::vector<Gui::Row> rows;
    for (std::size_t i = 0; i < networks.size(); ++i)
      rows.push_back({networks[i].ssid.c_str(), signal[i].c_str(), Gui::Tone::Muted});
    rows.push_back({"SEARCH AGAIN"});
    rows.push_back({"EXIT"});
    for (std::size_t i = 0; i < networks.size(); ++i)
      Serial.printf("[NET] %u: %s\n", (unsigned)i, networks[i].ssid.c_str());
    Serial.printf("[NET] %u networks\n", (unsigned)networks.size());
    const int row = choose("SELECT A NETWORK", String(networks.size()) + " FOUND, 2.4 GHz", rows);
    if (row == (int)networks.size() + 1) return false;
    if (row == (int)networks.size()) continue;
    network = networks[row];
    return true;
  }
}

// Adds characters of one set until OK is held.
void addCharacters(const String& title, const char* chars, String& password) {
  const int count = (int)strlen(chars);
  int selected = 0;
  while (true) {
    Gui::picker(title.c_str(), password.c_str(), chars, selected, {"<", "ADD", ">"});
    switch (wait()) {
      case Buttons::Event::Up: selected = (selected + count - 1) % count; break;
      case Buttons::Event::Down: selected = (selected + 1) % count; break;
      case Buttons::Event::OkShort:
        if (password.length() < kMaxPassword) password += chars[selected];
        break;
      case Buttons::Event::OkLong: return;
      default: break;
    }
  }
}

// False: CANCEL.
bool enterPassword(Network& network) {
  static constexpr const char* kSets[] = {
      "abcdefghijklmnopqrstuvwxyz", "ABCDEFGHIJKLMNOPQRSTUVWXYZ", "0123456789",
      ".-_@!#$%&*+/=?:;,'\"()[]{}<>^~|\\` "};
  const String title = "PASSWORD FOR " + network.ssid;
  String& password = network.password;
  int row = 0;
  while (true) {
    const bool complete = password.length() >= kMinPassword;
    const std::vector<Gui::Row> rows = {
        {"a - z"}, {"A - Z"}, {"0 - 9"}, {"SYMBOLS, SPACE"}, {"DELETE LAST"},
        {"CONNECT", complete ? nullptr : "MIN. 8 CHARS", Gui::Tone::Muted}, {"CANCEL"}};
    // The end of the password; the subtitle has room for about 20 characters.
    const int length = (int)password.length();
    row = choose(title.c_str(),
                 password.isEmpty() ? String("EMPTY") : password.substring(std::max(0, length - 20)),
                 rows, row);
    if (row < (int)std::size(kSets)) addCharacters(title, kSets[row], password);
    else if (row == 4) password.remove(std::max(0, length - 1));
    else if (row == 5 && complete) return true;
    else if (row == 6) return false;
  }
}

bool connect(const Network& network) {
  show("WI-FI UPDATE", "CONNECTING TO\n" + network.ssid, Gui::Tone::Accent, nullptr, nullptr,
       "STOP");
  WiFi.begin(network.ssid.c_str(), network.open ? nullptr : network.password.c_str());
  for (const std::uint32_t start = millis(); millis() - start < kConnectMs; delay(10)) {
    if (WiFi.status() == WL_CONNECTED) return true;
    if (poll() == Buttons::Event::Down) break;
  }
  WiFi.disconnect();
  return false;
}

// Serves the page until UP (true: change the network) or DOWN (false).
bool serve() {
  char code[8];
  snprintf(code, sizeof(code), "%06lu", (unsigned long)(esp_random() % 1000000));
  g_code = code;
  g_wrongCodes = 0;
  Serial.printf("[NET] http://%s code %s\n", WiFi.localIP().toString().c_str(), code);
  g_server.begin();
  showAddress();
  while (true) {
    g_server.handleClient();
    const Buttons::Event e = poll();
    if (e == Buttons::Event::Up || e == Buttons::Event::Down) {
      g_server.stop();
      return e == Buttons::Event::Up;
    }
    delay(2);
  }
}

void run() {
  g_activeAt = millis();
  g_server.on("/", HTTP_GET, [] { g_server.send(200, "text/html", kPage); });
  g_server.on("/update", HTTP_POST, onUploaded, onUpload);
  WiFi.persistent(false);
  WiFi.mode(WIFI_STA);

  Network network;
  Preferences p;
  if (p.begin(kNamespace, true)) {
    network.ssid = p.getString("ssid", "");
    network.password = p.getString("pass", "");
    network.open = network.password.isEmpty();
    p.end();
  }
  bool select = network.ssid.isEmpty(), edit = false, isNew = false;
  while (true) {
    if (select) {
      if (!chooseNetwork(network)) return;
      isNew = true;
    }
    if ((select || edit) && !network.open && !enterPassword(network)) {
      select = true;
      edit = false;
      continue;
    }
    if (connect(network)) {
      if (isNew) saveNetwork(network.ssid.c_str(), network.password.c_str());
      isNew = false;
      if (!serve()) return;
      select = true;
      edit = false;
      continue;
    }
    show("CANNOT CONNECT", network.ssid + "\nCHECK THE PASSWORD", Gui::Tone::Warn,
         network.open ? nullptr : "EDIT", "WI-FI", "EXIT");
    while (true) {
      const Buttons::Event e = wait();
      if (e == Buttons::Event::Down) return;
      edit = e == Buttons::Event::Up && !network.open;
      select = e == Buttons::Event::OkShort;
      if (edit || select) break;
    }
    if (edit) isNew = true;
  }
}

}  // namespace

void restartInto() {
  g_request = kRequest;
  ESP.restart();
  while (true) {}
}

void runIfRequested() {
  const bool requested = g_request == kRequest && esp_reset_reason() == ESP_RST_SW;
  g_request = 0;
  if (!requested) return;
  Buttons::waitRelease();
  run();
  ESP.restart();
}

bool saveNetwork(const char* ssid, const char* password) {
  Preferences p;
  if (!p.begin(kNamespace, false)) return false;
  const bool ok = p.putString("ssid", ssid) == strlen(ssid) &&
                  p.putString("pass", password) == strlen(password);
  p.end();
  return ok;
}

}  // namespace NetUpdate
