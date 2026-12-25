/*
   Host test for the display logic: the office configuration on the built
   design, driven by the events the display sends.
*/

#include "appdisplay/ButtonGesture.h"
#include "appdisplay/Engine.h"
#include "appdisplay/Icons.h"
#include "appdisplay/OhIcons.h"

#include <cJSON.h>

#include <algorithm>
#include <array>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <map>
#include <tuple>
#include <sstream>
#include <string>
#include <vector>

using namespace appdisplay;

namespace {
int g_failures = 0;
#define CHECK(cond)                                                                   \
  do {                                                                                \
    if (!(cond)) {                                                                    \
      std::fprintf(stderr, "%s:%d: CHECK failed: %s\n", __FILE__, __LINE__, #cond); \
      g_failures++;                                                                   \
    }                                                                                 \
  } while (0)

std::string read(const char *path) {
  std::ifstream f(path, std::ios::binary);
  std::stringstream ss;
  ss << f.rdbuf();
  return ss.str();
}

struct Recorder : Sink {
  std::vector<std::string> out;
  void send(const std::string &c) override { out.push_back(c); }
  bool has(const std::string &c) const {
    for (const auto &x : out)
      if (x == c) return true;
    return false;
  }
  /* position of a command (its n-th occurrence, from 0), or -1 */
  int pos(const std::string &c, int n = 0) const {
    for (size_t i = 0; i < out.size(); i++)
      if (out[i] == c && n-- == 0) return static_cast<int>(i);
    return -1;
  }
  bool has_prefix(const std::string &p) const {
    for (const auto &x : out)
      if (x.rfind(p, 0) == 0) return true;
    return false;
  }
  bool has_suffix_of(const std::string &p, const std::string &suffix) const {
    for (const auto &x : out)
      if (x.rfind(p, 0) == 0 && x.size() >= suffix.size() && x.compare(x.size() - suffix.size(), suffix.size(), suffix) == 0)
        return true;
    return false;
  }
  /* the first command starting with `p`, or "" */
  std::string with_prefix(const std::string &p) const {
    for (const auto &x : out)
      if (x.rfind(p, 0) == 0) return x;
    return "";
  }
  void dump() const {
    for (const auto &x : out) std::fprintf(stderr, "    %s\n", x.c_str());
  }
};

std::map<std::string, appoh::ItemState> g_states;

void set_state(const char *item, const char *state, const char *type, const char *display = nullptr,
               double numeric = 0, bool has = false) {
  appoh::ItemState s;
  s.state = state;
  s.type = type;
  s.display = display ? display : state;
  s.numeric = numeric;
  s.has_numeric = has;
  g_states[item] = s;
}

nextion::Message event(const std::string &page, const std::string &component, const std::string &value) {
  nextion::Message m;
  m.kind = nextion::Message::Kind::Event;
  m.name = "nspanelevent";
  m.text = "{\"page\": \"" + page + "\", \"component\": \"" + component + "\", \"value\": \"" + value + "\"}";
  return m;
}
nextion::Message loaded(const std::string &page) { return event(page, "currentpage", "pagechange"); }

/* A picture id from the manifest the build wrote: background -> slot -> picture. */
int manifest_pic(const char *bg, const char *slot, const char *picture) {
  cJSON *m = cJSON_Parse(read("boards/nspanel/nextion/display-manifest-eu.json").c_str());
  const cJSON *p = cJSON_GetObjectItem(cJSON_GetObjectItem(cJSON_GetObjectItem(cJSON_GetObjectItem(m, "pictures"), bg),
                                                           slot), picture);
  const int id = cJSON_IsNumber(p) ? p->valueint : -1;
  cJSON_Delete(m);
  return id;
}
int background_pic(const char *id) {
  cJSON *m = cJSON_Parse(read("boards/nspanel/nextion/display-manifest-eu.json").c_str());
  int pic = -1;
  const cJSON *bgs = cJSON_GetObjectItem(m, "backgrounds");
  for (const cJSON *b = bgs ? bgs->child : nullptr; b; b = b->next)
    if (std::string(cJSON_GetStringValue(cJSON_GetObjectItem(b, "id"))) == id)
      pic = static_cast<int>(cJSON_GetNumberValue(cJSON_GetObjectItem(b, "pic")));
  cJSON_Delete(m);
  return pic;
}
/* "page <id>" for a page of the design, its id from the manifest. */
std::string page_cmd(const char *page) {
  cJSON *m = cJSON_Parse(read("boards/nspanel/nextion/display-manifest-eu.json").c_str());
  const int id = cJSON_GetObjectItem(cJSON_GetObjectItem(cJSON_GetObjectItem(m, "pages"), page), "id")->valueint;
  cJSON_Delete(m);
  return "page " + std::to_string(id);
}
std::string pic_cmd(const char *obj, const char *bg, const char *slot, const char *picture) {
  return std::string(obj) + ".pic=" + std::to_string(manifest_pic(bg, slot, picture));
}
}  // namespace

int main(int argc, char **argv) {
  setenv("TZ", "CET-1CEST,M3.5.0,M10.5.0/3", 1);
  static std::string icons = read(argc > 1 ? argv[1] : "test/host/build/icons.bin");
  icons_use(reinterpret_cast<const uint8_t *>(icons.data()), icons.size());

  set_state("Office_Temperature", "23.2 °C", "Quantity", nullptr, 23.2, true);
  g_states["Office_Temperature"].unit = "°C";
  set_state("weatherCurrentConditionIconId", "10d", "String");
  set_state("weatherTodayCondition", "Light rain", "String");
  for (const auto &[item, state, value] : {std::tuple{"gOutdoorTemperature", "17.4 °C", 17.4},
                                           std::tuple{"weatherTodayMaxTemperature", "19.2 °C", 19.2},
                                           std::tuple{"weatherTodayMinTemperature", "8.6 °C", 8.6}}) {
    set_state(item, state, "Quantity", nullptr, value, true);
    g_states[item].unit = "°C";
  }
  set_state("DeskLamp_Switch", "OFF", "OnOff");
  set_state("Blind_Left", "30", "Percent", nullptr, 30, true);
  set_state("PV_Production_ActivePowerTotal", "-12 W", "Quantity", "-12 W", -12, true);
  set_state("nextDepartureLine", "92", "String");
  set_state("nextDepartureDestination", "Central Station via Market Square and Old Town", "String");  // too long for its field

  Recorder rec;
  std::vector<std::pair<std::string, std::string>> commands;
  std::vector<std::pair<int, bool>> relays;
  Callbacks cb;
  static std::map<std::string, appoh::Limits> limits;   // items' ranges in openHAB (appoh::limits)
  cb.limits = [](const std::string &item, appoh::Limits &out) {
    const auto it = limits.find(item);
    if (it != limits.end())
      out = it->second;
    return it != limits.end();
  };
  cb.state = [](const std::string &item, appoh::ItemState &out) {
    auto it = g_states.find(item);
    if (it == g_states.end()) return false;
    out = it->second;
    return true;
  };
  cb.command = [&](const std::string &item, const std::string &cmd) { commands.push_back({item, cmd}); };
  std::vector<std::pair<std::string, std::string>> updates;   // states set (Callbacks::update)
  cb.update = [&](const std::string &item, const std::string &state) { updates.push_back({item, state}); };
  cb.relay = [&](int i, bool on) { relays.push_back({i, on}); };
  std::vector<std::pair<std::string, int>> remembered;
  cb.remember = [&](const std::string &key, int value) { remembered.push_back({key, value}); };
  std::vector<std::pair<std::string, int>> sounds;   // tones played (Callbacks::sound): tone, volume
  cb.sound = [&](const std::string &tone, int volume) { sounds.push_back({tone, volume}); };
  static bool outdated = false;
  static std::string ssid = "home";
  // a station catalogue (appoh::options), known from the start
  static std::vector<std::pair<std::string, bool>> asked;   // options asked for: item, afresh
  cb.options = [](const std::string &item, std::vector<appoh::Option> &out, bool refresh) {
    asked.push_back({item, refresh});
    if (item != "RadioStations")
      return false;
    // Radio One with a logo (tools/station_logo.py): 2 x 2 px, a white row over a half-transparent red one
    out = {{"uri:eins", "Radio One", "", "AQICAv___wD4gAAAAgEAAAECAQE", "One", "Radio One live"},
           {"uri:info", "News Radio", "newspaper", "", "", ""}, {"uri:fritz", "Radio Three", "", "", "", ""},
           {"uri:para", "Radio Four", "palm-tree", "", "", ""}, {"uri:pd", "Radio Five", "", "", "", ""}};
    for (int k = 1; k <= 5; k++)   // more than a sheet
      out.push_back({"uri:x" + std::to_string(k), "X" + std::to_string(k), "", "", "", ""});
    return true;
  };
  // groups' members (appoh::members): unknown until set here
  static std::map<std::string, std::vector<appoh::Member>> members;
  static std::vector<std::pair<std::string, bool>> members_asked;   // group, afresh
  cb.members = [](const std::string &group, std::vector<appoh::Member> &out, bool refresh) {
    members_asked.push_back({group, refresh});
    const auto it = members.find(group);
    if (it != members.end())
      out = it->second;
    return it != members.end();
  };
  // items' own metadata (appoh::metadata): unknown until set here
  static std::map<std::string, std::map<std::string, appoh::Metadata>> metadata;
  cb.metadata = [](const std::string &item, std::map<std::string, appoh::Metadata> &out, bool) {
    const auto it = metadata.find(item);
    if (it != metadata.end())
      out = it->second;
    return it != metadata.end();
  };
  // covers asked for (Callbacks::cover): source, size, scale, radius; pictures (fit_w > 0): source, fit_w, fit_h, scale
  static std::vector<std::tuple<std::string, int, int, int>> covers, pictures;
  cb.cover = [](const std::string &source, int size, int scale, int radius, Reveal, int fit_w, int fit_h) {
    if (fit_w > 0)
      pictures.push_back({source, fit_w, fit_h, scale});
    else
      covers.push_back({source, size, scale, radius});
  };
  cb.system = [] {
    SystemInfo i;
    i.display_outdated = outdated;
    i.version = "v1.2";
    i.uptime_s = 2 * 86400 + 3 * 3600 + 4 * 60;
    i.ip = "192.168.1.20";
    i.rssi = -61;
    i.ssid = ssid;
    i.openhab = "openhab:8080";
    i.heap_free = 145 * 1024;
    i.heap_min = 98 * 1024;
    i.psram_free = 1887437;
    i.psram_total = 2097152;
    i.temperature = 23.44;
    i.display_model = "NX4832F035_011R";
    i.display_design = "fc44925a";
    i.display_firmware = "163";
    return i;
  };

  {  // a cover as rectangles: one colour is one rectangle but at the rounded corners, which stay free
    std::vector<uint8_t> red(10 * 10 * 3);
    for (size_t i = 0; i < red.size(); i += 3)
      red[i] = 255;
    const Cover c = cover_rects(red.data(), 10, 2, 4);
    CHECK(c.side == 20 && c.rects.size() > 1 && c.rects.size() < 8);
    int area = 0;
    for (const auto &r : c.rects) {
      area += r.w * r.h;
      CHECK(r.colour == 0xF800 && r.x + r.w <= 20 && r.y + r.h <= 20);
      CHECK(!(r.y == 0 && r.x == 0));   // the top left corner left out
    }
    CHECK(area < 400 && area > 380);
    // the orders: blurred passes first (more rectangles), wiped on row by row
    std::vector<uint8_t> noise(16 * 16 * 3);
    for (size_t i = 0; i < noise.size(); i++)
      noise[i] = static_cast<uint8_t>(i * 37 % 251);
    const Cover centre = cover_rects(noise.data(), 16, 2, 4), sharpen = cover_rects(noise.data(), 16, 2, 4, Reveal::Sharpen);
    const Cover wipe = cover_rects(noise.data(), 16, 2, 4, Reveal::Wipe);
    CHECK(sharpen.rects.size() > centre.rects.size() && sharpen.rects.front().w >= 8);
    CHECK(wipe.rects.size() == centre.rects.size() && wipe.rects.front().y == 0 && wipe.rects.back().y > 20);
    CHECK(reveal_of("center") == Reveal::Center && reveal_of("") == Reveal::Dissolve && reveal_of("x") == Reveal::Dissolve);
    Chunks bytes;
    uint8_t got[8] = {};
    CHECK(data_uri_bytes("data:image/jpeg;base64,/9j/4A==", bytes) && bytes.size == 4 && bytes.read(0, got, 8) == 4 &&
          std::memcmp(got, "\xff\xd8\xff\xe0", 4) == 0);
    CHECK(!data_uri_bytes("https://x/y.jpg", bytes));
    // in parts of 16 KB: read back across them, the same bytes
    {
      Chunks c;
      std::string all;
      for (int i = 0; i < 40000; i++)
        all.push_back(static_cast<char>(i * 7 % 251));
      for (size_t at = 0; at < all.size(); at += 1000)
        c.append(all.data() + at, std::min<size_t>(1000, all.size() - at));
      CHECK(c.size == all.size() && c.parts.size() == 3 && c.parts[0].size() == Chunks::kPart);
      std::string back(all.size(), '\0');
      size_t at = 0;
      while (at < all.size())
        at += c.read(at, reinterpret_cast<uint8_t *>(back.data()) + at, 999);
      CHECK(back == all && c.read(all.size(), got, 8) == 0);
    }
    // what a picture is, from its first bytes
    const auto kind = [](const char *head, size_t n) { return not_jpeg(reinterpret_cast<const uint8_t *>(head), n); };
    CHECK(kind("\xff\xd8\xff\xe0", 4).empty() && kind("\x89PNG\r\n", 6) == "a PNG" && kind("GIF89a", 6) == "a GIF");
    CHECK(kind("RIFF\0\0\0\0WEBPVP8 ", 16) == "a WebP" && kind("<html>", 6) == "a web page" && !kind("xyz", 3).empty());
    CHECK(cover_source("https://i.scdn.co/image/ab67") && cover_source("/rest/items/A/state") &&
          cover_source("data:image/png;base64,AAAA") && !cover_source("") && !cover_source("UNDEF") &&
          !cover_source("//x"));
  }

  Engine e(rec, cb);
  e.release_wait(0);   // releases act at once (the swipe check: its own test)
  CHECK(e.load_design(read("boards/nspanel/nextion/display-manifest-eu.json").c_str(), read("../shared/design/weather-icons.json").c_str()));
  e.set_config(read("../shared/test/office.json"));
  e.tick(1791196439);  // Mon 5 Oct 2026 12:33 local

  // start: home
  e.start();
  CHECK(rec.has("page 0"));
  CHECK(rec.has_prefix("th_accent=") && rec.has_prefix("th_text="));  // the theme in the display's globals,
  CHECK(rec.out.front().rfind("th_", 0) == 0);                         // before the page loads
  rec.out.clear();
  e.on_message(loaded("home"));
  CHECK(rec.has("vis 255,1"));
  CHECK(rec.pos("busy_tm.en=0") == 0);                               // the busy indicator stays away,
  CHECK(rec.pos("vis busy3,0", 1) > rec.pos("vis 255,1"));             // also after all is shown again
  CHECK(rec.pos("vis busy3,0", 1) < rec.pos("ref_star"));
  CHECK(rec.has("row1_n4.txt=\"23\""));        // the number rounded (no decimals asked for), in the
  CHECK(rec.has("row1_u4.txt=\"°C\""));         // field as wide (26 px: four half digits), its unit right after it
  CHECK(rec.has("vis row1_n4,1") && rec.has("vis row1_u4,1"));
  CHECK(rec.has("vis row1_u1,0") && rec.has("vis row1,0"));
  CHECK(rec.pos("vis row1,0") < rec.pos("vis row1_n4,1"));   // hidden first: it would paint over
  CHECK(!rec.has_prefix("row1.txt="));
  CHECK(rec.has("clock.txt=\"12:33\""));
  // outdoors as weather apps show it: degrees only, the sign in the number's size and colour (its wide field)
  CHECK(rec.has("outdoor.txt=\"17°\"") && rec.has("vis outdoor,1") && rec.has("vis outdoor_n4,0"));
  // today's high and low: "↑19° ↓9°", the high first as on the weather page (forum #182): in the design's first
  // field (lowK, as wide as it), its arrow written up; the low's arrow (written down) and value right after it
  {
    CHECK(rec.has("low_arrow.txt=\"\xEF\xA6\xB1\"") && rec.has("vis low_arrow,1"));
    int k = 0;   // the high's place: as many half digits as "19°" needs
    for (int j = 1; j <= 7 && !k; j++)
      if (rec.has("low" + std::to_string(j) + ".txt=\"19°\""))
        k = j;
    CHECK(k > 0 && rec.has("vis low" + std::to_string(k) + ",1"));
    const std::string K = std::to_string(k);
    CHECK(rec.has("high_arrow" + K + ".txt=\"\xEF\xA6\xB2\"") && rec.has("high" + K + ".txt=\"9°\""));
    CHECK(rec.has("vis high_arrow" + K + ",1") && rec.has("vis high" + K + ",1"));
    CHECK(rec.has("vis high0,0") && rec.pos("vis high0,0") < rec.pos("vis high" + K + ",1"));   // hidden first
  }
  CHECK(rec.has("date.txt=\"Mo, 5. Okt. 26\""));
  CHECK(rec.has("date.font=3"));                          // fits: the design's font
  CHECK(!rec.has_prefix("date.pco="));                    // coloured by the page (th_dim)
  CHECK(!rec.has_prefix("info1_right.pco="));
  CHECK(rec.has(pic_cmd("weather_pic", "aurora", "weather_home", "rain")));  // 10d -> rain
  CHECK(rec.has("relay1_text.txt=\"Light\""));
  CHECK(rec.has("info1_tag.txt=\"92\""));             // tram line
  {  // too long for its field: cut, with "..."
    const std::string main = rec.with_prefix("info1_wide.txt=\"Central St");
    CHECK(main.size() > 4 && main.compare(main.size() - 4, 4, "...\"") == 0);
    CHECK(main.find("Old Town") == std::string::npos);
  }
  CHECK(rec.has_prefix("short3_icon.txt="));           // guest wifi shortcut (always shown)
  if (g_failures) rec.dump();

  {  // an info line's main text: on the whole line ("_wide") while the right field is empty, and back
    set_state("nextDepartureDestination", "Central Station via Old Town", "String");
    set_state("nextDepartureTime", "12:41 PM", "String");
    e.on_state("nextDepartureTime");
    set_state("nextDepartureTime", "", "String");
    rec.out.clear();
    e.on_state("nextDepartureTime");
    CHECK(rec.has("vis info1_right,0") && rec.has("vis info1_text,0") && rec.has("vis info1_wide,1"));
    CHECK(rec.pos("vis info1_right,0") < rec.pos("vis info1_wide,1"));   // hidden first: it would paint over
    CHECK(rec.pos("vis info1_text,0") < rec.pos("vis info1_wide,1"));
    CHECK(rec.has_prefix("info1_wide.txt=\"Central Station via"));
    rec.out.clear();
    e.on_state("nextDepartureDestination");                 // a new text goes to the field showing
    CHECK(!rec.has_prefix("info1_text.txt="));
    set_state("nextDepartureTime", "12:41 PM", "String");
    rec.out.clear();
    e.on_state("nextDepartureTime");
    CHECK(rec.has("vis info1_wide,0") && rec.has("vis info1_text,1") && rec.has("vis info1_right,1"));
    CHECK(rec.pos("vis info1_wide,0") < rec.pos("vis info1_right,1"));   // the same the other way
    CHECK(rec.has("info1_right.txt=\"12:41 PM\""));
  }

  {  // what counts as on: the states "on" names (a player's String item says PLAYING)
    cJSON *doc = cJSON_Parse(read("../shared/test/office.json").c_str());
    cJSON *sc = cJSON_GetArrayItem(cJSON_GetObjectItem(cJSON_GetObjectItem(doc, "home"), "shortcuts"), 0);
    cJSON_AddStringToObject(sc, "on", "PLAYING");
    char *text = cJSON_PrintUnformatted(doc);
    e.set_config(text);
    cJSON_free(text);
    cJSON_Delete(doc);
    set_state("officeSpeakerState", "PLAYING", "String");
    rec.out.clear();
    e.on_message(loaded("home"));
    CHECK(rec.has_prefix("short1_icon.txt=") && !rec.has("short1_icon.txt=\"\""));   // shown
    set_state("officeSpeakerState", "STOPPED", "String");
    e.on_state("officeSpeakerState");
    CHECK(rec.has("short1_icon.txt=\"\""));                                          // hidden again
    e.set_config(read("../shared/test/office.json"));
    e.on_message(loaded("home"));
  }

  {  // several icons are shown in turn while the indicator shows, every "interval" ms
    cJSON *doc = cJSON_Parse(read("../shared/test/office.json").c_str());
    cJSON *sc = cJSON_GetArrayItem(cJSON_GetObjectItem(cJSON_GetObjectItem(doc, "home"), "shortcuts"), 0);
    cJSON_ReplaceItemInObject(sc, "icon", cJSON_Parse("[\"equalizer\", \"poll\"]"));
    cJSON_AddNumberToObject(sc, "interval", 400);
    cJSON_AddStringToObject(sc, "on", "PLAYING");
    char *text = cJSON_PrintUnformatted(doc);
    e.set_config(text);
    cJSON_free(text);
    cJSON_Delete(doc);
    set_state("officeSpeakerState", "PLAYING", "String");
    e.on_message(loaded("home"));
    const std::string eq = "short1_icon.txt=\"" + nextion::quote(icon_glyph("equalizer")) + "\"",
                      poll = "short1_icon.txt=\"" + nextion::quote(icon_glyph("poll")) + "\"";
    CHECK(e.animating() && rec.has(eq));
    rec.out.clear();
    e.animate(1000);   // starts its clock
    e.animate(1399);
    CHECK(rec.out.empty());
    e.animate(1400);
    CHECK(rec.has(poll));
    e.animate(1800);
    CHECK(rec.has(eq));
    set_state("officeSpeakerState", "STOPPED", "String");
    e.on_state("officeSpeakerState");
    CHECK(!e.animating() && rec.has("short1_icon.txt=\"\""));
    // its page opened: no frame after "page" -- the objects are the next page's then, the display answers 0x1A
    set_state("officeSpeakerState", "PLAYING", "String");
    e.on_state("officeSpeakerState");
    CHECK(e.animating());
    e.on_message(event("home", "short1", "release"));
    CHECK(e.current() == "speaker");
    rec.out.clear();
    e.animate(5000);
    e.animate(5400);
    CHECK(!rec.has_prefix("short1_icon"));
    e.set_config(read("../shared/test/office.json"));
    e.on_message(loaded("home"));
  }

  {  // twelve shortcuts, three rows of four: the twelfth shows and opens its page, not the first's
    cJSON *doc = cJSON_Parse(read("../shared/test/office.json").c_str());
    cJSON *list = cJSON_GetObjectItem(cJSON_GetObjectItem(doc, "home"), "shortcuts");
    while (cJSON_GetArraySize(list) < 11)
      cJSON_AddItemToArray(list, cJSON_CreateNull());
    cJSON_AddItemToArray(list, cJSON_Parse("{\"icon\":\"wifi\",\"open\":\"guest-wifi\"}"));
    char *text = cJSON_PrintUnformatted(doc);
    e.set_config(text);
    cJSON_free(text);
    cJSON_Delete(doc);
    rec.out.clear();
    e.on_message(loaded("home"));
    CHECK(rec.has_prefix("short12_icon.txt=") && !rec.has("short12_icon.txt=\"\""));
    CHECK(rec.has("short11_icon.txt=\"\""));   // a gap: empty
    e.on_message(event("home", "short12", "release"));
    CHECK(e.current() == "guest-wifi");
    e.on_message(event("guest-wifi", "close", "release"));
    e.set_config(read("../shared/test/office.json"));
  }

  {  // "on" as a limit: a number above 7 W counts as on, so the shortcut shows and opens only then
    cJSON *doc = cJSON_Parse(read("../shared/test/office.json").c_str());
    cJSON *list = cJSON_GetObjectItem(cJSON_GetObjectItem(doc, "home"), "shortcuts");
    cJSON_ReplaceItemInArray(list, 0, cJSON_Parse(
        R"({"item": "Battery_Power", "icon": "home-battery", "on": {"above": 7}, "open": "guest-wifi"})"));
    char *text = cJSON_PrintUnformatted(doc);
    set_state("Battery_Power", "5 W", "Quantity", nullptr, 5, true);
    e.set_config(text);
    cJSON_free(text);
    cJSON_Delete(doc);
    rec.out.clear();
    e.on_message(loaded("home"));
    CHECK(rec.has("short1_icon.txt=\"\""));                // 5 W: off, hidden
    e.on_message(event("home", "short1", "release"));
    CHECK(e.current() == "home");
    set_state("Battery_Power", "12 W", "Quantity", nullptr, 12, true);
    rec.out.clear();
    e.on_state("Battery_Power");
    CHECK(rec.has_prefix("short1_icon.txt=") && !rec.has("short1_icon.txt=\"\""));   // 12 W: on
    e.on_message(event("home", "short1", "release"));
    CHECK(e.current() == "guest-wifi");
    e.on_message(event("guest-wifi", "close", "release"));
    e.on_message(loaded("home"));   // home's states bound again once it has loaded
    set_state("Battery_Power", "7 W", "Quantity", nullptr, 7, true);
    rec.out.clear();
    e.on_state("Battery_Power");
    CHECK(rec.has("short1_icon.txt=\"\""));                // 7 W: not above 7
    e.set_config(read("../shared/test/office.json"));
  }

  {  // a shortcut opens its page whenever it is shown: with an item by default only while the item is on
    e.on_message(loaded("home"));
    set_state("officeSpeakerState", "OFF", "OnOff");
    e.on_state("officeSpeakerState");
    e.on_message(event("home", "short1", "release"));
    CHECK(e.current() == "home");                       // off: not followed
    set_state("officeSpeakerState", "ON", "OnOff");
    e.on_state("officeSpeakerState");
    e.on_message(event("home", "short1", "release"));
    CHECK(e.current() == "speaker");
    {  // shown always, it opens while the item is off too; the older "open_when_off" opens nothing hidden
      e.on_message(loaded("home"));
      set_state("officeSpeakerState", "OFF", "OnOff");
      e.on_state("officeSpeakerState");
      const auto with = [&](const char *name, cJSON *value) {
        cJSON *doc = cJSON_Parse(read("../shared/test/office.json").c_str());
        cJSON *sc = cJSON_GetArrayItem(cJSON_GetObjectItem(cJSON_GetObjectItem(doc, "home"), "shortcuts"), 0);
        cJSON_AddItemToObject(sc, name, value);
        char *text = cJSON_PrintUnformatted(doc);
        e.set_config(text);
        cJSON_free(text);
        cJSON_Delete(doc);
        e.on_message(loaded("home"));
        e.on_message(event("home", "short1", "release"));
      };
      with("open_when_off", cJSON_CreateTrue());
      CHECK(e.current() == "home");
      with("show", cJSON_CreateString("always"));
      CHECK(e.current() == "speaker");
      e.set_config(read("../shared/test/office.json"));
    }
    // any text too wide for its field is cut (the manifest's "fit", Engine::txt), not only home's
    set_state("officeSpeakerCurrentTitle",
              "Ein sehr langer Titel, der nie und nimmer in die Zeile passt, auch nicht klein", "String");
    set_state("officeSpeakerCurrentArtist", "Kurz", "String");
    rec.out.clear();
    e.on_message(loaded("media"));
    {
      // what plays fills the page; no favourites page: no star
      const std::string track = rec.with_prefix("track.txt=\"Ein sehr");
      CHECK(track.size() > 4 && track.compare(track.size() - 4, 4, "...\"") == 0);
      CHECK(rec.has("artist.txt=\"Kurz\""));
      CHECK(rec.has("vis track,1") && rec.has("vis play_hs,1") && rec.has("vis fav_pic,0"));
      // play/pause: a disc in the accent drawn by rows (its widest: 13 rows across the middle), the triangle on it
      // in rows (paused)
      CHECK(rec.has_prefix("fill 183,246,85,13,") && !rec.has_prefix("cirs "));
    }
    e.on_message(event("media", "close", "release"));
    e.on_message(loaded("home"));
    e.on_message(event("home", "short3", "release"));
    CHECK(e.current() == "guest-wifi");                 // no item: always
    rec.out.clear();
    e.on_message(loaded("qr"));
    // the QR page: the title, the caption, the code drawn by the firmware in its area (boards/nspanel/nextion/display-manifest-eu.json
    // "boxes"): first its white card, then the modules in the theme's accent, inside the card
    CHECK(rec.has("title.txt=\"Guest WiFi\"") && rec.has("caption1.txt=\"\""));
    {
      std::vector<std::array<int, 5>> fills;
      for (const auto &l : rec.out) {
        std::array<int, 5> f{};
        if (std::sscanf(l.c_str(), "fill %d,%d,%d,%d,%d", &f[0], &f[1], &f[2], &f[3], &f[4]) == 5)
          fills.push_back(f);
      }
      CHECK(fills.size() > 50 && fills.size() < 600);
      const auto card = fills.at(0);   // the middle of the card, its corners' rows after it
      CHECK(card[4] == 65535 && card[0] >= 127 && card[0] + card[2] <= 127 + 196);
      const auto module = fills.at(1 + 2 * 6);
      CHECK(module[4] != 65535 && module[0] >= card[0] + 6 && module[0] + module[2] <= card[0] + card[2] - 6);
      rec.out.clear();
      e.on_state("officeSpeakerState");                 // a state of no concern: the code is not drawn again
      CHECK(!rec.has_prefix("fill "));
    }
    e.on_message(event("qr", "close", "release"));
    e.on_message(loaded("home"));
    set_state("officeSpeakerState", "OFF", "OnOff");
  }

  {  // display.home_after: back to home once another page has not been touched that long
    cJSON *doc = cJSON_Parse(read("../shared/test/office.json").c_str());
    cJSON *display = cJSON_GetObjectItem(doc, "display");
    if (!display)
      display = cJSON_AddObjectToObject(doc, "display");
    cJSON_AddNumberToObject(display, "home_after", 30);
    char *text = cJSON_PrintUnformatted(doc);
    e.set_config(text);
    cJSON_free(text);
    cJSON_Delete(doc);
    e.idle(1000000);
    e.on_message(event("home", "short3", "release"));   // guest wifi page, touched at 1000 s
    e.on_message(loaded("qr"));
    e.idle(1029000);
    CHECK(e.current() == "guest-wifi");                     // 29 s: stays
    e.idle(1030000);
    CHECK(e.current() == "home");                           // 30 s: home
    e.on_message(loaded("home"));
    e.idle(1049000);
    e.on_message(event("home", "short3", "release"));     // the page again, touched at 1049 s
    e.on_message(loaded("qr"));
    e.idle(1049000 + 10000);
    e.on_message(event("qr", "qrcode_value", "press"));     // any touch there starts it again, at 1059 s
    e.idle(1059000 + 29000);
    CHECK(e.current() == "guest-wifi");                     // ... 29 s after it: stays
    e.idle(1059000 + 30000);
    CHECK(e.current() == "home");                           // 30 s after the last touch: home
    e.on_message(loaded("home"));
    e.idle(1059000 + 90000);
    CHECK(e.current() == "home");                           // on home nothing happens
    // without the setting: a minute
    e.set_config(read("../shared/test/office.json"));
    e.on_message(event("home", "short3", "release"));
    e.on_message(loaded("qr"));
    e.idle(1149000 + 59000);
    CHECK(e.current() == "guest-wifi");
    e.idle(1149000 + 60000);
    CHECK(e.current() == "home");
    e.on_message(loaded("home"));
    // a player that plays stays; paused, it counts from then
    set_state("officeSpeakerState", "ON", "OnOff");
    e.on_state("officeSpeakerState");
    set_state("officeSpeakerControl", "PLAY", "Player");
    e.on_message(event("home", "short1", "release"));
    e.on_message(loaded("media"));
    e.idle(1209000 + 300000);
    CHECK(e.current() == "speaker");
    set_state("officeSpeakerControl", "PAUSE", "Player");
    e.on_state("officeSpeakerControl");
    e.idle(1509000 + 59000);
    CHECK(e.current() == "speaker");
    e.idle(1509000 + 61000);
    CHECK(e.current() == "home");
    e.on_message(loaded("home"));
    // 0: never
    doc = cJSON_Parse(read("../shared/test/office.json").c_str());
    display = cJSON_GetObjectItem(doc, "display");
    if (!display)
      display = cJSON_AddObjectToObject(doc, "display");
    cJSON_AddNumberToObject(display, "home_after", 0);
    text = cJSON_PrintUnformatted(doc);
    e.set_config(text);
    cJSON_free(text);
    cJSON_Delete(doc);
    e.on_message(event("home", "short3", "release"));
    e.on_message(loaded("qr"));
    e.idle(1149000 + 999000);
    CHECK(e.current() == "guest-wifi");
    e.on_message(event("qr", "close", "release"));
    e.on_message(loaded("home"));
  }

  {  // the image page: a picture under the title as large as fits (its shape kept), on the QR page's design
    cJSON *doc = cJSON_Parse(read("../shared/test/office.json").c_str());
    cJSON *pages = cJSON_GetObjectItem(doc, "pages");
    cJSON_AddItemToArray(pages, cJSON_Parse(R"({"id":"cam","type":"image","title":"Driveway","url":"http://cam/x.jpg"})"));
    cJSON_AddItemToArray(pages, cJSON_Parse(R"({"id":"pic","type":"image","title":"Door","item":"CamPic","pixel":2})"));
    cJSON_ReplaceItemInObject(doc, "swipe", cJSON_Parse(R"(["home", "cam", "pic"])"));
    cJSON *display = cJSON_GetObjectItem(doc, "display");
    if (!display)
      display = cJSON_AddObjectToObject(doc, "display");
    cJSON_DeleteItemFromObject(display, "home_after");
    cJSON_AddNumberToObject(display, "home_after", 0);   // the test's clock jumps: no way back home meanwhile
    char *text = cJSON_PrintUnformatted(doc);
    e.set_config(text);
    cJSON_free(text);
    cJSON_Delete(doc);
    e.on_message(loaded("home"));
    e.on_message(event("home", "swipe", "left"));
    CHECK(e.current() == "cam");
    pictures.clear();
    rec.out.clear();
    e.on_message(loaded("qr"));
    CHECK(rec.has("title.txt=\"Driveway\""));
    // a fixed address: fetched again every 10 s (its key counts on); the area under the title, 3 px a pixel
    CHECK(pictures.size() == 1);
    if (!pictures.empty()) {
      const auto &[source, w, h, scale] = pictures.back();
      CHECK(source == "http://cam/x.jpg#ohpanel:img0" && scale == 3 && w == (450 - 20) / 3 && h == (320 - 40 - 32) / 3);
    }
    std::vector<uint8_t> px(16 * 9 * 3, 200);
    rec.out.clear();
    e.on_cover("http://cam/x.jpg#ohpanel:img0", std::make_shared<Cover>(picture_rects(px.data(), 16, 9, 3, 8)));
    int64_t t = 5000000;
    for (int i = 0; i < 40 && e.pending(); i++)
      e.idle(t += 50);
    CHECK(!e.pending());
    // 48 x 27 px, centred in the area (10..440 x 40..288)
    CHECK(rec.has_prefix("fill ") && !rec.has_prefix("page "));
    CHECK(rec.with_prefix("fill ").rfind("fill 20", 0) == 0);   // x from 201 on
    // its time come: fetched again, drawn over the one shown (the page not loaded anew)
    pictures.clear();
    e.idle(t += 10001);
    CHECK(pictures.size() == 1 && std::get<0>(pictures.back()) == "http://cam/x.jpg#ohpanel:img1");
    rec.out.clear();
    e.on_cover("http://cam/x.jpg#ohpanel:img1", std::make_shared<Cover>(picture_rects(px.data(), 16, 9, 3, 8)));
    for (int i = 0; i < 40 && e.pending(); i++)
      e.idle(t += 50);
    CHECK(rec.has_prefix("fill ") && !rec.has_prefix("page "));
    // one of another shape: the page anew first (what the old one covered would stay)
    pictures.clear();
    e.idle(t += 10001);
    rec.out.clear();
    std::vector<uint8_t> tall(9 * 16 * 3, 90);
    e.on_cover("http://cam/x.jpg#ohpanel:img2", std::make_shared<Cover>(picture_rects(tall.data(), 9, 16, 3, 8)));
    for (int i = 0; i < 5 && !rec.has_prefix("page "); i++)
      e.idle(t += 50);
    CHECK(rec.has_prefix("page "));
    rec.out.clear();
    e.on_message(loaded("qr"));
    for (int i = 0; i < 40 && e.pending(); i++)
      e.idle(t += 50);
    CHECK(rec.has_prefix("fill "));
    // left, and shown again after its time: a new picture asked at once, the old one not drawn first (GitHub #10)
    e.on_message(event("qr", "swipe", "right"));
    CHECK(e.current() == "home");
    e.on_message(loaded("home"));
    e.idle(t += 20000);
    pictures.clear();
    e.on_message(event("home", "swipe", "left"));
    CHECK(e.current() == "cam");
    rec.out.clear();
    e.on_message(loaded("qr"));
    for (int i = 0; i < 10; i++)
      e.idle(t += 50);
    CHECK(pictures.size() == 1 && std::get<0>(pictures.back()) == "http://cam/x.jpg#ohpanel:img3" &&
          !rec.has_prefix("fill "));
    // an Image item: its address from the stream (appoh::rest_state_path), fetched only when it changes
    set_state("CamPic", "/rest/items/CamPic/state?v=0000000000000001", "Raw");
    e.on_message(event("qr", "swipe", "left"));
    CHECK(e.current() == "pic");
    pictures.clear();
    rec.out.clear();
    e.on_message(loaded("qr"));
    CHECK(rec.has("title.txt=\"Door\""));
    CHECK(pictures.size() == 1 && std::get<0>(pictures.back()) == "/rest/items/CamPic/state?v=0000000000000001#ohpanel:img" &&
          std::get<3>(pictures.back()) == 2);
    // a new picture while one is being drawn: the old one goes on until the new one has come, then the new one
    // over it (the same shape: the page not anew), the rest of the old one left out; one between them is never drawn
    {
      std::vector<uint8_t> a(40 * 40 * 3), b(40 * 40 * 3, 30);
      for (size_t i = 0; i < a.size(); i++)
        a[i] = static_cast<uint8_t>(i * 37);   // a noisy one: many rectangles, many parts to draw
      e.on_cover("/rest/items/CamPic/state?v=0000000000000001#ohpanel:img", std::make_shared<Cover>(picture_rects(a.data(), 40, 40, 2, 8)));
      e.idle(t += 50);
      e.idle(t += 50);
      CHECK(e.pending());   // still drawing
      set_state("CamPic", "/rest/items/CamPic/state?v=00000000000000aa", "Raw");
      e.on_state("CamPic");
      set_state("CamPic", "/rest/items/CamPic/state?v=00000000000000bb", "Raw");
      e.on_state("CamPic");
      CHECK(std::get<0>(pictures.back()) == "/rest/items/CamPic/state?v=00000000000000bb#ohpanel:img");
      rec.out.clear();
      e.idle(t += 50);
      CHECK(rec.has_prefix("fill "));   // the old one goes on meanwhile
      e.on_cover("/rest/items/CamPic/state?v=00000000000000aa#ohpanel:img", std::make_shared<Cover>(picture_rects(b.data(), 40, 40, 2, 8)));
      e.idle(t += 50);
      e.on_cover("/rest/items/CamPic/state?v=00000000000000bb#ohpanel:img", std::make_shared<Cover>(picture_rects(b.data(), 40, 40, 2, 8)));
      rec.out.clear();
      for (int i = 0; i < 400 && e.pending(); i++)
        e.idle(t += 50);
      CHECK(!e.pending() && !rec.has_prefix("page "));
      // the new one only: its colour (30, 30, 30 -> RGB565), none of the old one's after it came
      bool only_new = true;
      for (const std::string &l : rec.out)
        if (l.rfind("fill ", 0) == 0 && l.substr(l.rfind(',') + 1) != std::to_string((30 >> 3) << 11 | ((30 >> 3) << 1 | (30 >> 3) >> 4) << 5 | (30 >> 3)))
          only_new = false;
      CHECK(only_new && rec.has_prefix("fill "));
    }
    pictures.clear();
    set_state("CamPic", "/rest/items/CamPic/state?v=0000000000000001", "Raw");
    e.on_state("CamPic");
    CHECK(pictures.size() == 1 && std::get<0>(pictures.back()) == "/rest/items/CamPic/state?v=0000000000000001#ohpanel:img");
    e.on_cover("/rest/items/CamPic/state?v=0000000000000001#ohpanel:img", nullptr);   // it could not be fetched
    e.idle(t += 60000);
    CHECK(pictures.size() == 1);   // no refresh: not again by itself
    set_state("CamPic", "/rest/items/CamPic/state?v=0000000000000002", "Raw");
    e.on_state("CamPic");
    CHECK(pictures.size() == 2 && std::get<0>(pictures.back()) == "/rest/items/CamPic/state?v=0000000000000002#ohpanel:img");
    e.set_config(read("../shared/test/office.json"));
    e.on_message(loaded("home"));
  }

  {  // home is always the first of the swipe row, wherever an older configuration names it
    cJSON *doc = cJSON_Parse(read("../shared/test/office.json").c_str());
    cJSON_ReplaceItemInObject(doc, "swipe", cJSON_Parse("[\"misc\", \"lights\", \"home\"]"));
    char *text = cJSON_PrintUnformatted(doc);
    e.set_config(text);
    cJSON_free(text);
    cJSON_Delete(doc);
    e.on_message(loaded("home"));
    e.on_message(event("home", "swipe", "left"));
    CHECK(e.current() == "misc");                     // home, misc, lights
    e.on_message(loaded("buttons"));
    e.on_message(event("buttons", "swipe", "right"));
    CHECK(e.current() == "home");
    e.on_message(loaded("home"));
    e.on_message(event("home", "swipe", "right"));
    CHECK(e.current() == "lights");                   // round the row
    e.set_config(read("../shared/test/office.json"));
    e.on_message(loaded("buttons"));
    e.on_message(event("buttons", "close", "release"));
    e.on_message(loaded("home"));
  }

  {  // a 12-hour clock: AM/PM above the minutes, drawn again with the time, after it, refreshing paused
    cJSON *doc = cJSON_Parse(read("../shared/test/office.json").c_str());
    cJSON *disp = cJSON_GetObjectItem(doc, "display");
    if (!disp) disp = cJSON_AddObjectToObject(doc, "display");
    cJSON_DeleteItemFromObject(disp, "time_format");
    cJSON_AddStringToObject(disp, "time_format", "%-I:%M %p");
    char *text = cJSON_PrintUnformatted(doc);
    e.set_config(text);
    cJSON_free(text);
    cJSON_Delete(doc);
    e.on_message(loaded("home"));
    CHECK(rec.has("vis ampm,1"));
    rec.out.clear();
    e.tick(1791196439 + 120);   // the next minute: 12:35 PM
    const int stop = rec.pos("ref_stop"), time = rec.pos("clock.txt=\"12:35\""), pm = rec.pos("ampm.txt=\"PM\""),
              star = rec.pos("ref_star");
    CHECK(stop >= 0 && stop < time && time < pm && pm < star);
    if (g_failures) rec.dump();
    e.set_config(read("../shared/test/office.json"));
    e.on_message(loaded("home"));
  }

  {  // the display restarted (the link down, then up again): nothing sent meanwhile; once it is up, the
     // theme and the page asked for, once
    e.link_down();
    rec.out.clear();
    e.on_state("officeTemperature");
    e.tick(1791196439 + 30);
    e.set_status(PanelStatus{});
    CHECK(rec.out.empty());
    e.link_up();
    CHECK(rec.has_prefix("th_accent=") && rec.has_prefix("bg_pic="));
    CHECK(std::count_if(rec.out.begin(), rec.out.end(), [](const std::string &c) { return c.rfind("page ", 0) == 0; }) == 1);
    CHECK(rec.has("page 0"));   // home
    rec.out.clear();
    e.on_message(loaded("home"));
    CHECK(rec.has("vis 255,1"));
    if (g_failures) rec.dump();
  }

  {  // the display rewritten (or restarting): nothing drawn on whatever it shows meanwhile
    e.display_away();
    rec.out.clear();
    for (const char *item : {"nextDepartureLine", "officeTemperature"})
      e.on_state(item);
    e.tick(1791196439 + 60);
    CHECK(rec.out.empty());
    e.on_message(loaded("home"));   // not asked for: home after a restart
    CHECK(rec.has("vis 255,1"));
    if (g_failures) rec.dump();
  }

  // swipe left on home -> next page in the row: "lights" (button page)
  rec.out.clear();
  e.on_message(event("home", "swipe", "left"));
  CHECK(rec.has(page_cmd("buttons")));
  CHECK(e.current() == "lights");
  rec.out.clear();
  e.on_message(loaded("buttons"));
  CHECK(rec.has("title.txt=\"Office and bedroom lamp\""));
  CHECK(rec.has("tile1_name.txt=\"Desk\""));
  CHECK(rec.has("tile1_value.txt=\"Aus\""));
  CHECK(rec.has(pic_cmd("tile1_pic", "aurora", "button1", "off")));  // inactive
  CHECK(rec.has("vis tile3_pic,0"));                   // empty slot hidden
  // the buttons appear together, after the title: shown while refreshing is paused
  CHECK(rec.pos("vis title,1") >= 0 && rec.pos("vis title,1") < rec.pos("ref_stop"));
  CHECK(rec.pos("ref_stop") < rec.pos("vis tile1_pic,1") && rec.pos("vis tile1_pic,1") < rec.pos("ref_star"));
  CHECK(!rec.has("vis tile3_pic,1"));
  CHECK(rec.has_prefix("dots.txt="));

  // a button toggles its item
  e.on_message(event("buttons", "tile1", "release"));
  CHECK(!commands.empty() && commands.back() == std::make_pair(std::string("DeskLamp_Switch"),
                                                                std::string("ON")));  // was OFF
  // ... and the state coming back redraws it
  rec.out.clear();
  set_state("DeskLamp_Switch", "ON", "OnOff");
  e.on_state("DeskLamp_Switch");
  CHECK(rec.has("tile1_value.txt=\"An\""));
  CHECK(rec.has(pic_cmd("tile1_pic", "aurora", "button1", "on")));
  CHECK(rec.out.front() == "ref_stop" && rec.out.back() == "ref_star");   // the tile and its fields in one go
  rec.out.clear();
  set_state("DeskLamp_Switch", "OFF", "OnOff");
  e.on_state("DeskLamp_Switch");
  CHECK(rec.has("tile1_value.txt=\"Aus\""));
  CHECK(rec.has(pic_cmd("tile1_pic", "aurora", "button1", "off")));
  CHECK(rec.out.front() == "ref_stop" && rec.out.back() == "ref_star");
  // unchanged values are not resent
  rec.out.clear();
  e.on_state("DeskLamp_Switch");
  CHECK(rec.out.empty());

  // a button opens a page; close goes back
  rec.out.clear();
  e.on_message(event("buttons", "tile2", "release"));
  CHECK(rec.has(page_cmd("light")) && e.current() == "desk-lamp");
  e.on_message(loaded("light"));
  CHECK(rec.has("title.txt=\"Desk lamp\""));
  CHECK(rec.has("vis side1_pic,0") && rec.has("vis slider,1"));   // only a brightness: no tiles to choose a view
  CHECK(rec.has("vis power_pic,1"));                                // but its on / off
  rec.out.clear();
  const auto value = [](const char *name, int v) {
    nextion::Message m;
    m.kind = nextion::Message::Kind::Value;
    m.name = name;
    m.value = v;
    return m;
  };
  e.on_message(value("cslu", 40));                        // the slider let go
  CHECK(commands.back() == std::make_pair(std::string("DeskLamp_Brightness"), std::string("40")));
  CHECK(rec.has("value.txt=\"40 %\""));
  // the lamp fading reports where it is on the way: not shown on the slider while the finger is on it, nor
  // just after -- then what the item says
  e.clock(5000000);
  e.on_message(value("cslu", 40));
  rec.out.clear();
  set_state("DeskLamp_Brightness", "25", "Percent", nullptr, 25, true);
  e.on_state("DeskLamp_Brightness");
  CHECK(!rec.has_prefix("slider.val=") && !rec.has_prefix("value.txt="));
  set_state("DeskLamp_Brightness", "39", "Percent", nullptr, 39, true);   // the lamp's 39 for 40
  e.on_state("DeskLamp_Brightness");
  e.idle(5000000 + 2500);
  CHECK(!rec.has_prefix("slider.val=") && rec.has("value.txt=\"39 %\""));   // the handle stays: nothing drawn anew
  // a lamp that did not follow: once the hold is over the slider shows where it is
  e.on_message(loaded("light"));
  e.clock(6000000);
  e.on_message(value("cslu", 80));
  set_state("DeskLamp_Brightness", "25", "Percent", nullptr, 25, true);
  e.on_state("DeskLamp_Brightness");
  rec.out.clear();
  e.idle(6000000 + 2500);
  CHECK(rec.has("slider.val=25"));
  e.on_message(event("light", "close", "release"));
  CHECK(rec.has(page_cmd("buttons")) && e.current() == "lights");

  // swipe right from the first row page returns home
  e.on_message(loaded("buttons"));
  e.on_message(event("buttons", "swipe", "right"));
  CHECK(e.current() == "home");

  // cover page: the position large and in words, the cover drawn, buttons and the drawing send commands
  e.on_message(loaded("home"));
  e.on_message(event("home", "swipe", "left"));
  e.on_message(event("buttons", "swipe", "left"));  // plants-covers
  CHECK(e.current() == "plants-covers");
  e.on_message(loaded("buttons"));
  rec.out.clear();
  e.on_message(event("buttons", "tile4", "release"));
  CHECK(e.current() == "cover-left");
  e.on_message(loaded("cover"));
  CHECK(rec.has("value.txt=\"30 %\"") && rec.has("state.txt=\"geschlossen\""));   // closed this far
  CHECK(rec.has_prefix("fill 18,48,142,"));                     // the shutter drawn in its window (draw_hs, inside the frame)
  CHECK(rec.has("vis foot1_icon,1") && rec.has("vis foot3_hs,1") && !rec.has("vis btn1_hs,1"));   // no presets: at the foot
  // its presets come from openHAB later: the page anew, the buttons above them
  metadata["Blind_Left"] = {{"cover", appoh::Metadata{" ", {{"presets", "Sun=70"}}}}};
  rec.out.clear();
  e.on_options("Blind_Left");
  e.on_message(loaded("cover"));
  CHECK(rec.has("vis btn1_icon,1") && rec.has("vis btn3_hs,1") && rec.has("vis preset1_hs,1") && !rec.has("vis foot1_hs,1"));
  metadata.erase("Blind_Left");
  e.on_options("Blind_Left");
  e.on_message(loaded("cover"));
  const size_t sent = commands.size();
  e.on_message(event("cover", "stop_cover", "press"));       // touching: nothing yet
  CHECK(commands.size() == sent);
  e.on_message(event("cover", "stop_cover", "release"));     // letting go
  CHECK(commands.back() == std::make_pair(std::string("Blind_Left"), std::string("STOP")));
  e.on_message(value("cdrw", 80 * 1000 + 106));            // the finger on the drawing, a quarter down: only shown
  CHECK(commands.back().second == "STOP" && rec.has("value.txt=\"25 %\""));
  e.on_message(value("cdru", 80 * 1000 + 106));            // let go there
  CHECK(commands.back().second == "25");
  e.on_message(event("cover", "close_cover", "release"));
  CHECK(commands.back().second == "DOWN");
  // a jump straight to the end (the binding's echo of DOWN, a device's target): shown only once it lasts
  e.idle(6050000);
  set_state("Blind_Left", "100", "Percent", nullptr, 100, true);
  rec.out.clear();
  e.on_state("Blind_Left");
  CHECK(!rec.has("value.txt=\"100 %\""));
  e.idle(6050000 + 1600);
  CHECK(!rec.has("value.txt=\"100 %\""));
  e.idle(6050000 + 2600);
  CHECK(rec.has("value.txt=\"100 %\""));
  set_state("Blind_Left", "30", "Percent", nullptr, 30, true);
  e.on_state("Blind_Left");
  // sent down: the device's first word (where it was, a point higher) does not turn it to "opening"
  e.idle(6060000);
  e.on_message(value("cdru", 80 * 1000 + 180));            // to about 55 %
  set_state("Blind_Left", "29", "Percent", nullptr, 29, true);
  rec.out.clear();
  e.on_state("Blind_Left");
  e.idle(6060000 + 2100);                                   // the drag over: which way it goes shows
  CHECK(!rec.has("moving.txt=\"fährt hoch\"") && rec.has("moving.txt=\"fährt runter\""));

  // entity page with colour rules
  e.on_message(event("cover", "close", "release"));
  e.on_message(loaded("buttons"));
  e.on_message(event("buttons", "swipe", "left"));  // misc
  e.on_message(loaded("buttons"));
  rec.out.clear();
  e.on_message(event("buttons", "tile5", "release"));  // PV
  e.on_message(loaded("entities"));
  CHECK(rec.has("title.txt=\"Solar power\""));
  CHECK(rec.has("row1_shortval.txt=\"-12 W\""));             // narrow: in the narrow field,
  CHECK(rec.has("vis row1_longtext,1") && rec.has("vis row1_text,0"));   // the label beside it the long one
  CHECK(rec.has("row1_shortval.pco=63488"));                // below 0 -> red
  // a value too wide for the narrow field: the wide value column and the label as long as it leaves
  set_state("PV_Production_ActivePowerTotal", "-123456789 W", "Quantity", "-123456789.5 W", -123456789.5, true);
  rec.out.clear();
  e.on_state("PV_Production_ActivePowerTotal");
  CHECK(rec.has("row1_value.txt=\"-123456789,5 W\"") && rec.has("vis row1_shortval,0") && rec.has("vis row1_value,1"));
  CHECK(rec.has("vis row1_longtext,0") && rec.has("vis row1_text,1"));
  CHECK(rec.pos("vis row1_shortval,0") < rec.pos("vis row1_value,1"));   // the one going first: no overpainting
  set_state("PV_Production_ActivePowerTotal", "-12 W", "Quantity", "-12 W", -12, true);
  e.on_state("PV_Production_ActivePowerTotal");

  // the hardware button without an item switches its relay
  e.hardware_button(0);
  CHECK(!relays.empty() && relays.back() == std::make_pair(0, true));

  // another background: the display's globals change before the page is shown again, which takes them
  // on loading (boards/nspanel/nextion/ohpanel_hmi.py background_globals) -- nothing coloured over after drawing
  std::string cfg = read("../shared/test/office.json");
  cfg.replace(cfg.find("\"aurora\""), 8, "\"dunes\"");
  rec.out.clear();
  e.set_config(cfg);
  const std::string dunes = std::to_string(background_pic("dunes"));
  CHECK(rec.has("bg_pic=" + dunes));
  CHECK(rec.has("bg_close=" + std::to_string(manifest_pic("dunes", "close", "x"))));
  rec.out.clear();
  e.on_message(loaded("entities"));
  CHECK(!rec.has_prefix("entities.pic=") && !rec.has_prefix("row1_value.picc=") && !rec.has("ref 0"));
  // icons and tiles come in the dunes background's variants
  e.on_message(event("entities", "close", "release"));
  rec.out.clear();
  e.on_message(loaded("buttons"));
  CHECK(rec.has(pic_cmd("tile5_pic", "dunes", "button5", "on")));  // PV, always active

  // the info page: from the misc page (shown since the step above), on a page of its own -- eight cards, an
  // icon, a label and the value each
  CHECK(e.current() == "misc");
  e.on_message(event("buttons", "tile6", "release"));
  CHECK(e.current() == "info" && rec.has(page_cmd("system")));
  rec.out.clear();
  e.on_message(loaded("system"));
  CHECK(rec.has("title.txt=\"Panel-Info\""));
  CHECK(rec.has("card1_text.txt=\"Firmware\"") && rec.has("card1_value.txt=\"v1.2\"") && rec.has("vis card1_value,1"));
  CHECK(rec.has("card2_text.txt=\"Display\"") && rec.has("card2_value.txt=\"fc44925a\""));
  CHECK(rec.has("card3_value.txt=\"2 d 03:04\""));
  CHECK(rec.has("card4_text.txt=\"Speicher\"") && rec.has("card4_value.txt=\"145 KB frei\""));
  CHECK(rec.has("card5_value.txt=\"1,8 / 2,0 MB\""));
  CHECK(rec.has("card6_text.txt=\"WLAN\"") && rec.has("card6_value.txt=\"home\""));
  CHECK(rec.has(std::string("card6_badge.txt=\"") + icon_glyph("wifi-strength-3") + "\"") && rec.has("vis card6_badge,1"));
  CHECK(rec.has("card7_value.txt=\"192.168.1.20\""));
  CHECK(rec.has("card8_text.txt=\"openHAB · http 8080\"") && rec.has("card8_value.txt=\"openhab\""));
  CHECK(rec.has(std::string("card8_icon.txt=\"") + icon_glyph("ohpanel-openhab") + "\""));
  if (g_failures) rec.dump();
  rec.out.clear();
  e.tick(1791196440);  // a second later: nothing changed, nothing resent
  CHECK(!rec.has_prefix("card7_value"));
  outdated = true;  // the display runs another design: the display card says so
  e.tick(1791196441);
  CHECK(rec.has_prefix("card2_value.txt=\"Design veraltet") || rec.has_prefix("card2_line1.txt=\"Design"));
  outdated = false;
  // a WiFi name too long for its line: in two, broken between words, under the label set higher
  ssid = "FRITZ!Box 7590 Gastzugang Erdgeschoss";
  rec.out.clear();
  e.tick(1791196442);
  CHECK(rec.has("card6_top.txt=\"WLAN\"") && rec.has("vis card6_value,0") && rec.has("vis card6_line2,1"));
  CHECK(rec.has_prefix("card6_line1.txt=\"FRITZ!Box") && rec.has_prefix("card6_line2.txt=\""));
  if (g_failures) rec.dump();
  ssid = "home";

  // the entity page's styles, a design page each: the list (seven rows, a line between them), the cards (eight),
  // the rows on cards of their own
  for (const char *style : {"cards", "rows", "list"}) {
    std::string scfg = read("../shared/test/office.json");
    scfg.insert(scfg.find("\"title\": \"Solar power\""), std::string("\"style\": \"") + style + "\", ");
    e.set_config(scfg);
    e.on_message(event(e.current() == "info" ? "system" : "entities", "close", "release"));
    CHECK(e.current() == "misc");
    e.on_message(loaded("buttons"));
    rec.out.clear();
    e.on_message(event("buttons", "tile5", "release"));   // PV: seven rows
    const std::string design = std::string(style) == "list" ? "entities" : std::string("entities_") + style;
    CHECK(rec.has(page_cmd(design.c_str())));
    rec.out.clear();
    e.on_message(loaded(design));
    const std::string n = std::string(style) == "cards" ? "card" : "row";
    CHECK(rec.has(n + (std::string(style) == "cards" ? "1_text" : "1_longtext") + ".txt=\"Solar output\"") &&
          rec.has("vis " + n + (std::string(style) == "cards" ? "1_value,1" : "1_shortval,1")));   // "-12 W": narrow
    CHECK(rec.has("vis " + n + "1_icon,1"));
    if (std::string(style) == "cards") {
      CHECK(rec.has(pic_cmd("card1_pic", "aurora", "card1", "box")) && rec.has("vis card1_pic,1"));
      CHECK(rec.has("vis card8_pic,0") && rec.has("vis card8_value,0"));   // an eighth place, empty
    } else if (std::string(style) == "rows") {
      CHECK(rec.has(pic_cmd("row1_pic", "aurora", "rowcard1", "box")) && rec.has("vis row7_pic,1"));
      CHECK(rec.has("vis row1_wide,0"));
    } else {
      CHECK(rec.has("vis row1_line,1") && rec.has("vis row6_line,1") && !rec.has("vis row7_line,1"));
    }
    CHECK(rec.has("vis dots,0"));   // one sheet: no dot
    if (g_failures) rec.dump();
  }
  {  // an eighth row in the list: a second sheet, dots for the two at the bottom, swiped to from the right
    std::string scfg = read("../shared/test/office.json");
    const size_t pv = scfg.find("\"rows\": [", scfg.find("\"title\": \"Solar power\""));
    scfg.insert(pv + 9, "{\"item\": \"Extra_Item\", \"label\": \"Extra\"}, {\"item\": \"Day_Item\", \"wide\": true, \"value_color\": \"blue\"}, ");
    e.set_config(scfg);
    rec.out.clear();
    e.on_message(loaded("entities"));
    const std::string full = icon_glyph("circle-medium"), small = icon_glyph("circle-small");
    CHECK(rec.has("row1_longtext.txt=\"Extra\"") && rec.has("dots.txt=\"" + full + small + "\"") && rec.has("vis dots,1"));
    CHECK(rec.has("vis row7_line,0"));
    CHECK(rec.has("vis row2_wide,1") && rec.has("vis row2_text,0") && rec.has("vis row2_longtext,0"));   // a wide row
    CHECK(rec.has("vis row1_wide,0"));                                                                     // beside one that is not
    CHECK(rec.has("row2_wide.pco=1055"));   // its value in its own colour, no rule needed
    rec.out.clear();
    e.on_message(event("entities", "swipe", "up"));   // up and down: nothing
    CHECK(!rec.has_prefix("page "));
    e.on_message(event("entities", "swipe", "left"));
    CHECK(e.current() == "pv" && rec.has_prefix("page "));   // still the page, its second sheet
    rec.out.clear();
    e.on_message(loaded("entities"));
    CHECK(rec.has("dots.txt=\"" + small + full + "\"") && rec.has("vis row3_icon,0"));
    e.on_message(event("entities", "swipe", "left"));   // past the last: nothing
    e.on_message(event("entities", "swipe", "right"));
    rec.out.clear();
    e.on_message(loaded("entities"));
    CHECK(rec.has("row1_longtext.txt=\"Extra\""));
    if (g_failures) rec.dump();
  }
  {  // texts too long for their fields scroll where the page or the row says so -- the others end in "..."
    std::string scfg = read("../shared/test/office.json");
    const size_t pv = scfg.find("\"rows\": [", scfg.find("\"title\": \"Solar power\""));
    scfg.insert(pv + 9, "{\"item\": \"Long_Item\", \"label\": \"Ein sehr langer Name, der nicht in sein Feld passt\"}, "
                        "{\"item\": \"Long_Item\", \"label\": \"Ein sehr langer Name, der nicht in sein Feld passt\", "
                        "\"scroll\": false}, ");
    scfg.insert(scfg.find("\"title\": \"Solar power\""), "\"scroll\": true, ");
    set_state("Long_Item", "fd00::1234:5678:9abc:def0:1234", "String");
    e.set_config(scfg);
    rec.out.clear();
    e.on_message(loaded("entities"));
    // the first: the label scrolls (beside the wide value column, the value too long for the narrow one); the value
    // ends in "..." -- a page scrolls 10 texts at most, the display's limit
    CHECK(rec.has("vis row1_textscr,1") && rec.has("row1_textscr.en=1") && rec.has("vis row1_text,0"));
    CHECK(rec.has_prefix("row1_textscr.txt=\"Ein sehr langer Name, der nicht in sein Feld passt "));
    CHECK(rec.pos("vis row1_text,0") < rec.pos("vis row1_textscr,1"));   // the field going first
    CHECK(rec.has("vis row1_value,1") && rec.has_prefix("row1_value.txt=\"fd00::"));
    // the second says no: shortened
    CHECK(rec.has("vis row2_text,1") && rec.has_prefix("row2_text.txt=\"Ein sehr langer") && !rec.has("vis row2_textscr,1"));
    // the third (as before) fits: no scrolling
    CHECK(rec.has("vis row3_shortval,1") && !rec.has("vis row3_textscr,1"));
    if (g_failures) rec.dump();
  }
  {  // a group's members as the rows: asked for afresh when the page opens, drawn when they come, by label, with
     // the page's icon, colour and rules
    e.on_message(event("entities", "close", "release"));
    e.on_message(loaded("buttons"));
    e.on_message(event("buttons", "swipe", "right"));   // misc -> plants-covers
    e.on_message(loaded("buttons"));
    members_asked.clear();
    e.on_message(event("buttons", "tile1", "release"));
    CHECK(e.current() == "plants-indoor");
    rec.out.clear();
    e.on_message(loaded("entities_rows"));   // the example's style: rows
    CHECK(members_asked.size() >= 1 && members_asked.front() == std::make_pair(std::string("gPlantsIndoor"), true));
    CHECK(rec.has("title.txt=\"Plant sensors (indoor)\"") && rec.has("vis row1_icon,0") && rec.has("vis dots,0"));
    members["gPlantsIndoor"] = {{"Plant_Aloe", "Aloe", {}}, {"Plant_Ficus", "Ficus", {}}};   // by label (appoh::members)
    set_state("Plant_Aloe", "12", "Decimal", "12 %", 12, true);
    set_state("Plant_Ficus", "40", "Decimal", "40 %", 40, true);
    rec.out.clear();
    e.on_options("gPlantsIndoor");
    CHECK(rec.has("row1_longtext.txt=\"Aloe\"") && rec.has("row2_longtext.txt=\"Ficus\"") && !rec.has("vis row3_icon,1"));
    CHECK(rec.has(std::string("row1_icon.txt=\"") + icon_glyph("sprout") + "\""));
    CHECK(rec.has("row1_shortval.txt=\"12 %\"") && rec.has("row1_shortval.pco=21920"));   // no metadata, no threshold: green
    CHECK(!rec.has("row1_icon.pco=21920"));   // the rule's colour is the value's: the icon keeps its own (icon_color would change it)
    rec.out.clear();
    set_state("Plant_Ficus", "10", "Decimal", "10 %", 10, true);
    e.on_state("Plant_Ficus");
    CHECK(rec.has("row2_shortval.txt=\"10 %\""));
    members["gPlantsIndoor"].erase(members["gPlantsIndoor"].begin());   // a member gone
    rec.out.clear();
    e.on_options("gPlantsIndoor");
    CHECK(rec.has("row1_longtext.txt=\"Ficus\"") && rec.has("vis row2_icon,0"));
    // with "plant" metadata: the label from the template, sorted by "order" (none: last), "hidden": true left out,
    // the thresholds the member's own
    auto plant = [](const char *name, const char *location, const char *order, const char *hidden) {
      appoh::Metadata md{std::string(name) + " (long)", {{"room", location}, {"short_name", name}, {"warn", "14"}, {"critical", "8"}}};
      if (*order) md.config["order"] = order;
      if (*hidden) md.config["hidden"] = hidden;
      appoh::Member m{std::string("Mi_") + name, "Bodenfeuchtigkeit", {{"plant", md}}};
      return m;
    };
    members["gPlantsIndoor"] = {plant("Ficus", "Wohnz.", "2", ""), plant("Palme", "Arbeitsz.", "", ""),
                                plant("Hibiskus", "Wohnz.", "1", "false"), plant("Bambus", "Dacht.", "3", "true")};
    set_state("Mi_Hibiskus", "8", "Decimal", "8 %", 8, true);
    set_state("Mi_Ficus", "14", "Decimal", "14 %", 14, true);
    set_state("Mi_Palme", "UNDEF", "UnDef");
    rec.out.clear();
    e.on_options("gPlantsIndoor");
    CHECK(rec.has("row1_longtext.txt=\"Wohnz. > Hibiskus\"") && rec.has("row2_longtext.txt=\"Wohnz. > Ficus\""));
    CHECK(rec.has("row3_longtext.txt=\"Arbeitsz. > Palme\"") && !rec.has("vis row4_icon,1"));
    CHECK(rec.has("row1_shortval.pco=63488") && rec.has("row2_shortval.pco=65472"));   // <= critical, <= warn
    CHECK(rec.has("row3_shortval.txt=\"–\""));
    // a member's own line badge in its metadata: in place of its icon
    members["gPlantsIndoor"][0].metadata["plant"].config["badge"] = "F";
    rec.out.clear();
    e.on_options("gPlantsIndoor");
    CHECK(rec.has("vis row2_icon,0") && rec.has_prefix("row2_badge.txt=\"" + icon_glyph("ohpanel-badge-start")));
    if (g_failures) rec.dump();
  }
  {  // the weather page: home's weather icon opens its first day; the days are sheets, swiped left and right
    e.on_message(event("entities_rows", "close", "release"));   // plants-indoor -> plants-covers
    e.on_message(loaded("buttons"));
    e.on_message(event("buttons", "swipe", "right"));          // -> lights
    e.on_message(loaded("buttons"));
    e.on_message(event("buttons", "swipe", "right"));          // -> home
    e.on_message(loaded("home"));
    CHECK(e.current() == "home");
    e.on_message(event("home", "weather", "release"));
    CHECK(e.current() == "weather");
    rec.out.clear();
    e.on_message(loaded("weather"));
    CHECK(rec.has_prefix("title.txt=\"Heute · "));            // no title of its own: today, then the date
    // with the condition in words: the high and the low on the line at the top, each after its arrow, the
    // condition under them; the line in the middle hidden (forum #173)
    CHECK(rec.has("high_line.txt=\"19°\"") && rec.has("vis high_line,1") && rec.has("vis line_arrow,1"));
    CHECK(rec.has("vis high,0") && rec.has("vis high_arrow,0") && rec.has("vis mlow1,0"));
    CHECK(rec.has("condition.txt=\"Light rain\"") && rec.has("vis condition,1"));
    CHECK(rec.has_prefix("vis low_arrow") && rec.has_prefix("low"));
    {
      const std::string low = rec.with_prefix("low");   // lowK.txt="9°", K the place after "19°"
      CHECK(low.find(".txt=\"9°\"") != std::string::npos && low != "low.txt=\"9°\"");
    }
    CHECK(rec.has(pic_cmd("weather_pic", "aurora", "weather_page", "rain")) || rec.has_prefix("weather_pic.pic="));
    CHECK(rec.has("chip1_text.txt=\"Wind\"") && rec.has("vis chip1_pic,1") && rec.has("vis chip4_value,1"));
    CHECK(rec.has(pic_cmd("chip1_pic", "aurora", "wchip1", "box")));
    CHECK(rec.has("vis chip5_pic,0") && rec.has("vis chip6_icon,0"));   // four extras: two cards empty
    const std::string full = icon_glyph("circle-medium"), small = icon_glyph("circle-small");
    CHECK(rec.has("dots.txt=\"" + full + small + small + "\"") && rec.has("vis dots,1"));
    e.on_message(event("weather", "swipe", "left"));           // tomorrow
    CHECK(e.current() == "weather" && rec.has_prefix("page "));
    rec.out.clear();
    e.on_message(loaded("weather"));
    CHECK(rec.has_prefix("title.txt=\"Morgen · ") && rec.has("dots.txt=\"" + small + full + small + "\""));
    // no condition that day: the line in the middle beside the icon, the one at the top hidden
    CHECK(rec.has("vis high,1") && rec.has("vis high_arrow,1") && rec.has("vis condition,0"));
    CHECK(rec.has("vis high_line,0") && rec.has_prefix("mlow") && rec.with_prefix("mlow").find(".txt=\"") != std::string::npos);
    e.on_message(event("weather", "swipe", "left"));           // the day after: its weekday
    rec.out.clear();
    e.on_message(loaded("weather"));
    CHECK(!rec.has_prefix("title.txt=\"Morgen") && rec.has_prefix("title.txt=\""));
    if (g_failures) rec.dump();
    e.on_message(event("weather", "close", "release"));
    e.on_message(loaded("home"));
  }

  // a relay with an item: switches at once, tells openHAB, follows openHAB
  {
    std::string rcfg = read("../shared/test/office.json");
    const std::string desk = "\"label\": \"Desk lamp\"";
    rcfg.replace(rcfg.find(desk), desk.size(), desk + ", \"item\": \"Relay_Desk\"");
    e.set_config(rcfg);
    PanelStatus online;
    online.openhab = true;
    e.set_status(online);
    set_state("Relay_Desk", "OFF", "OnOff");
    relays.clear();
    e.hardware_button(1);
    CHECK(relays.size() == 1 && relays.back() == std::make_pair(1, true));
    CHECK(commands.back() == std::make_pair(std::string("Relay_Desk"), std::string("ON")));
    set_state("Relay_Desk", "ON", "OnOff");  // the echo changes nothing
    e.on_state("Relay_Desk");
    CHECK(relays.size() == 1);
    set_state("Relay_Desk", "OFF", "OnOff");  // openHAB switches it off
    e.on_state("Relay_Desk");
    CHECK(relays.size() == 2 && relays.back() == std::make_pair(1, false));

    // pressed while openHAB is away: the panel's state wins after the reconnect
    PanelStatus offline;
    e.set_status(offline);
    e.hardware_button(1);
    CHECK(relays.back() == std::make_pair(1, true));
    commands.clear();
    e.set_status(online);
    e.on_state("Relay_Desk");  // the snapshot after the reconnect still says OFF
    CHECK(relays.back() == std::make_pair(1, true));
    CHECK(!commands.empty() && commands.back() == std::make_pair(std::string("Relay_Desk"), std::string("ON")));
    // on home the bar under it in the theme's accent while on (aurora: #4fc3f7), dark grey while off
    rec.out.clear();
    e.on_message(loaded("home"));
    CHECK(rec.has("relay2_bar.bco=19998"));
    set_state("Relay_Desk", "OFF", "OnOff");
    e.on_state("Relay_Desk");
    CHECK(rec.has("relay2_bar.bco=10597"));

    // openHAB restarts: its items are NULL until restored -- the relay stays as it is, and openHAB is told
    set_state("Relay_Desk", "ON", "OnOff");
    e.on_state("Relay_Desk");
    CHECK(relays.back() == std::make_pair(1, true));
    e.set_status(offline);
    e.set_status(online);
    commands.clear();
    relays.clear();
    set_state("Relay_Desk", "NULL", "UnDef");
    e.on_state("Relay_Desk");
    CHECK(relays.empty());                                              // not switched off
    CHECK(commands.size() == 1 && commands.back() == std::make_pair(std::string("Relay_Desk"), std::string("ON")));
    e.on_state("Relay_Desk");
    CHECK(commands.size() == 1);                                        // told once
    set_state("Relay_Desk", "ON", "OnOff");                             // restored, or the command's echo
    e.on_state("Relay_Desk");
    CHECK(relays.empty());
    set_state("Relay_Desk", "OFF", "OnOff");                            // and followed again afterwards
    e.on_state("Relay_Desk");
    CHECK(relays.size() == 1 && relays.back() == std::make_pair(1, false));
    // NULL while openHAB is away (a stale snapshot): nothing sent, nothing switched
    e.set_status(offline);
    commands.clear();
    set_state("Relay_Desk", "UNDEF", "UnDef");
    e.on_state("Relay_Desk");
    CHECK(commands.empty() && relays.size() == 1);
    e.set_status(online);
    e.set_config(read("../shared/test/office.json"));
  }

  // a relay with an item of its own: only that item switches it, the button acts on the other, independently
  {
    const std::string desk = "\"label\": \"Desk lamp\"";
    std::string rcfg = read("../shared/test/office.json");
    rcfg.replace(rcfg.find(desk), desk.size(), desk + ", \"item\": \"Desk_Scene\", \"relay\": {\"item\": \"Relay_Desk\"}");
    PanelStatus online;
    online.openhab = true;
    e.set_status(online);
    e.set_config(rcfg);
    e.on_message(loaded("home"));
    set_state("Desk_Scene", "OFF", "OnOff");
    set_state("Relay_Desk", "OFF", "OnOff");
    e.on_state("Relay_Desk");
    relays.clear();
    commands.clear();
    e.hardware_button(1);
    CHECK(relays.empty());
    CHECK(commands.size() == 1 && commands.back() == std::make_pair(std::string("Desk_Scene"), std::string("ON")));
    set_state("Desk_Scene", "ON", "OnOff");  // its state switches no relay
    e.on_state("Desk_Scene");
    CHECK(relays.empty());
    set_state("Relay_Desk", "ON", "OnOff");  // the relay's own does
    e.on_state("Relay_Desk");
    CHECK(relays.size() == 1 && relays.back() == std::make_pair(1, true));
    rec.out.clear();
    set_state("Desk_Scene", "OFF", "OnOff");  // the bar is the button's: its item, whatever the relay does
    e.on_state("Desk_Scene");
    CHECK(rec.has("relay2_bar.bco=10597"));
    CHECK(relays.size() == 1);

    // restarting openHAB: as with an item of the button's, the relay stays and openHAB is told -- its own item
    commands.clear();
    set_state("Relay_Desk", "NULL", "UnDef");
    e.on_state("Relay_Desk");
    CHECK(relays.size() == 1);
    CHECK(commands.size() == 1 && commands.back() == std::make_pair(std::string("Relay_Desk"), std::string("ON")));
    set_state("Relay_Desk", "ON", "OnOff");
    e.on_state("Relay_Desk");

    // without a button's item a press does nothing, also without openHAB, and the bar shows the relay
    rcfg = read("../shared/test/office.json");
    rcfg.replace(rcfg.find(desk), desk.size(), desk + ", \"relay\": {\"item\": \"Relay_Desk\"}");
    e.set_config(rcfg);
    e.on_message(loaded("home"));
    relays.clear();
    commands.clear();
    e.hardware_button(1);
    PanelStatus away;
    e.set_status(away);
    e.hardware_button(1);
    e.set_status(online);
    CHECK(relays.empty() && commands.empty());
    rec.out.clear();
    set_state("Relay_Desk", "OFF", "OnOff");
    e.on_state("Relay_Desk");
    CHECK(relays.size() == 1 && relays.back() == std::make_pair(1, false));
    CHECK(rec.has("relay2_bar.bco=10597"));
    rec.out.clear();
    set_state("Relay_Desk", "ON", "OnOff");
    e.on_state("Relay_Desk");
    CHECK(rec.has("relay2_bar.bco=19998"));

    // a configuration saved: the relay (on) takes the state its item has, which no event will bring
    set_state("Relay_Desk", "OFF", "OnOff");
    relays.clear();
    e.set_config(rcfg);
    CHECK(relays.size() == 1 && relays.back() == std::make_pair(1, false));
    // not without openHAB: what the panel knows may be old
    e.set_status(away);
    set_state("Relay_Desk", "ON", "OnOff");
    e.set_config(rcfg);
    CHECK(relays.size() == 1);
    e.set_status(online);
    e.on_state("Relay_Desk");

    // a label is no condition for the bar
    rcfg = read("../shared/test/office.json");
    rcfg.replace(rcfg.find(desk), desk.size(), "\"relay\": {\"item\": \"Relay_Desk\"}");
    e.set_config(rcfg);
    rec.out.clear();
    e.on_message(loaded("home"));
    CHECK(rec.has_prefix("relay2_bar.bco=") && !rec.has("vis relay2_bar,0"));

    // "hidden": nothing of it shows, with a label too, and it works all the same
    rcfg = read("../shared/test/office.json");
    rcfg.replace(rcfg.find(desk), desk.size(), desk + ", \"relay\": {\"item\": \"Relay_Desk\"}, \"hidden\": true");
    e.set_config(rcfg);
    rec.out.clear();
    e.on_message(loaded("home"));
    CHECK(rec.has("vis relay2_text,0") && rec.has("vis relay2_bar,0"));
    CHECK(!rec.has_prefix("relay2_bar.bco=") && !rec.has_prefix("relay2_text.txt="));
    rec.out.clear();
    relays.clear();
    set_state("Relay_Desk", "OFF", "OnOff");   // (the relay off again, for what follows)
    e.on_state("Relay_Desk");
    CHECK(relays.size() == 1 && relays.back() == std::make_pair(1, false));
    CHECK(!rec.has_prefix("relay2_bar.bco="));
    e.set_config(read("../shared/test/office.json"));
  }

  {  // value_style: a rule may set another icon, a colour and blinking -- icons and texts
    cJSON *doc = cJSON_Parse(read("../shared/test/office.json").c_str());
    cJSON *home = cJSON_GetObjectItem(doc, "home");
    cJSON_DeleteItemFromObject(home, "status_icons");
    cJSON_AddItemToObject(home, "status_icons", cJSON_Parse(R"([{"item": "Window_Test", "icon": "window-closed-variant",
        "show": "always", "value_style": [{"equals": "OPEN", "icon": "window-open-variant", "color": "red",
                                           "blink": 500}]}])"));
    cJSON *line = cJSON_GetArrayItem(cJSON_GetObjectItem(home, "info"), 0);
    cJSON_AddItemToObject(cJSON_GetObjectItem(line, "right"), "value_style",
                          cJSON_Parse(R"([{"equals": "12:00", "color": "yellow", "blink": 250}])"));
    char *text = cJSON_PrintUnformatted(doc);
    e.set_config(text);
    cJSON_free(text);
    cJSON_Delete(doc);
    set_state("Window_Test", "CLOSED", "OpenClosed");
    set_state("nextDepartureTime", "12:00", "String");
    rec.out.clear();
    e.on_message(loaded("home"));
    const std::string closed = "top1.txt=\"" + icon_glyph("window-closed-variant") + "\"";
    const std::string open_ = "top1.txt=\"" + icon_glyph("window-open-variant") + "\"";
    CHECK(rec.has(closed) && !rec.has(open_));
    CHECK(rec.has("info1_right.txt=\"12:00\"") && rec.has("info1_right.pco=65472"));   // yellow (#f8f800)
    set_state("Window_Test", "OPEN", "OpenClosed");
    rec.out.clear();
    e.on_state("Window_Test");
    CHECK(rec.has(open_) && rec.has("top1.pco=63488"));                        // red
    e.animate(200000);
    rec.out.clear();
    e.animate(200250);
    CHECK(rec.has("info1_right.txt=\"\""));          // the time blinks (250 ms) ...
    e.animate(200500);
    CHECK(rec.has("top1.txt=\"\""));        // ... and the icon (500 ms)
    set_state("Window_Test", "CLOSED", "OpenClosed");
    rec.out.clear();
    e.on_state("Window_Test");
    CHECK(rec.has(closed));
    e.set_config(read("../shared/test/office.json"));
    set_state("nextDepartureTime", "21:53", "String");
    e.on_message(loaded("home"));
  }

  {  // a blinking status icon: the icon and nothing in turn, "blink" ms each
    cJSON *doc = cJSON_Parse(read("../shared/test/office.json").c_str());
    cJSON *home = cJSON_GetObjectItem(doc, "home");
    cJSON_DeleteItemFromObject(home, "status_icons");
    cJSON_AddItemToObject(home, "status_icons", cJSON_Parse(R"([{"icon": "alert", "blink": 500}])"));
    char *text = cJSON_PrintUnformatted(doc);
    e.set_config(text);
    cJSON_free(text);
    cJSON_Delete(doc);
    rec.out.clear();
    e.on_message(loaded("home"));
    const std::string alert = "top1.txt=\"" + icon_glyph("alert") + "\"";
    CHECK(rec.has(alert) && e.animating());
    e.animate(100000);
    rec.out.clear();
    e.animate(100500);
    CHECK(rec.has("top1.txt=\"\""));
    rec.out.clear();
    e.animate(101000);
    CHECK(rec.has(alert));
    e.set_config(read("../shared/test/office.json"));
    e.on_message(loaded("home"));
  }

  {  // after a page loads its first texts are sent even when empty: what the field shows then is not
     // known (the display may have outlived a restart of the panel, its page not reloaded)
    PanelStatus up;
    up.wifi = true;
    e.set_status(up);
    rec.out.clear();
    e.on_message(loaded("home"));
    CHECK(rec.has("wifi.txt=\"\""));
    rec.out.clear();
    e.set_status(up);
    CHECK(!rec.has_prefix("wifi.txt="));   // unchanged: not again
  }

  {  // a value row's rules: another icon, colour, blinking and format while one matches
    cJSON *doc = cJSON_Parse(read("../shared/test/office.json").c_str());
    cJSON *row = cJSON_GetArrayItem(cJSON_GetObjectItem(cJSON_GetObjectItem(doc, "home"), "values"), 0);
    cJSON_AddItemToObject(row, "value_style", cJSON_Parse(R"([{"above": 30, "color": "red"},
        {"above": 20, "color": "yellow", "blink": 500, "icon": "fire", "icon_color": "red", "format": "~%.0f%unit%"}])"));
    char *json = cJSON_PrintUnformatted(doc);
    e.set_config(json);
    cJSON_free(json);
    cJSON_Delete(doc);
    rec.out.clear();
    e.on_message(loaded("home"));
    CHECK(rec.has("row1.txt=\"~23°C\""));   // the rule's format: the whole text, in the wide field
    CHECK(rec.has("row1.pco=65472"));
    CHECK(rec.has(std::string("row1_icon.txt=\"") + icon_glyph("fire") + "\""));
    CHECK(rec.has("row1_icon.pco=63488"));
    rec.out.clear();
    e.animate(100000);
    e.animate(100600);                                       // blinking
    CHECK(rec.has("row1.txt=\"\"") && rec.has("row1_icon.txt=\"\""));   // the icon with it
    rec.out.clear();
    set_state("Office_Temperature", "18.2 °C", "Quantity", nullptr, 18.2, true);
    e.on_state("Office_Temperature");    // none matches: as before, the page's colour
    CHECK(rec.has("row1_n4.txt=\"18\"") && rec.has("vis row1,0"));
    CHECK(rec.has(std::string("row1_icon.txt=\"") + icon_glyph("home-thermometer-outline") + "\""));
    rec.out.clear();
    e.animate(101200);
    CHECK(!rec.has_prefix("row1.txt"));              // its blinking stopped
    set_state("Office_Temperature", "23.2 °C", "Quantity", nullptr, 23.2, true);
    g_states["Office_Temperature"].unit = "°C";
    e.set_config(read("../shared/test/office.json"));
    e.on_message(loaded("home"));
  }

  {  // the media page with a favourites page and a cover; the favourites; the volume page
    cJSON *doc = cJSON_Parse(read("../shared/test/office.json").c_str());
    for (cJSON *pg = cJSON_GetObjectItem(doc, "pages")->child; pg; pg = pg->next)
      if (std::string(cJSON_GetStringValue(cJSON_GetObjectItem(pg, "id"))) == "speaker") {
        cJSON_AddStringToObject(pg, "favorites", "stations");
        cJSON_AddItemToObject(pg, "art", cJSON_Parse(R"({"item": "officeSpeakerArt"})"));
        cJSON_AddItemToObject(pg, "play", cJSON_Parse(R"({"item": "officeSpeakerPlayUri"})"));
        cJSON_AddItemToObject(pg, "uri", cJSON_Parse(R"({"item": "officeSpeakerTrackUri"})"));
      }
    cJSON_AddItemToArray(cJSON_GetObjectItem(doc, "pages"), cJSON_Parse(R"({"id": "stations", "type": "media_favorites",
        "title": "Radio", "stations": {"item": "RadioStations"}})"));
    char *json = cJSON_PrintUnformatted(doc);
    e.set_config(json);
    cJSON_free(json);
    cJSON_Delete(doc);
    e.on_message(loaded("home"));
    set_state("officeSpeakerState", "ON", "OnOff");
    e.on_state("officeSpeakerState");
    e.on_message(event("home", "short1", "release"));
    CHECK(e.current() == "speaker");
    set_state("officeSpeakerControl", "PAUSE", "Player");
    set_state("officeSpeakerCurrentTitle", "Nachrichten", "String");
    set_state("officeSpeakerCurrentArtist", "Studio One", "String");
    set_state("officeSpeakerVolume", "35", "Percent", nullptr, 35, true);
    rec.out.clear();
    covers.clear();
    e.on_message(loaded("media"));
    CHECK(rec.has("vis fav_pic,1") && rec.has("vis fav_hs,1"));
    CHECK(rec.has(std::string("fav_icon.txt=\"") + icon_glyph("star") + "\""));
    CHECK(rec.has("track.txt=\"Nachrichten\"") && rec.has("vis volume_pic,1") && !rec.has_prefix("m_vol.txt"));
    CHECK(covers.empty());                                  // no cover in the item
    // the star: the favourites, on the button pages' design
    rec.out.clear();
    e.on_message(event("media", "favorites", "release"));
    CHECK(e.current() == "stations" && rec.has(page_cmd("buttons")));
    rec.out.clear();
    asked.clear();
    e.on_message(loaded("buttons"));
    // the catalogue as known shows at once, and is asked for afresh (once, not with every sheet)
    CHECK(std::count(asked.begin(), asked.end(), std::make_pair(std::string("RadioStations"), true)) == 1);
    CHECK(rec.has("title.txt=\"Radio\"") && rec.has("tile1_text.txt=\"One\""));   // the short name
    CHECK(rec.has(std::string("tile1_center.txt=\"") + icon_glyph("radio") + "\"") && rec.has("vis tile1_center,1"));
    CHECK(rec.has(std::string("tile4_center.txt=\"") + icon_glyph("palm-tree") + "\""));
    CHECK(rec.has(std::string("tile2_center.txt=\"") + icon_glyph("newspaper") + "\""));
    CHECK(rec.has("vis tile1_icon,0") && rec.has("vis tile1_value,0"));
    CHECK(rec.has_prefix("dots.txt=\"") && !rec.has("dots.txt=\"\""));   // two sheets
    // Radio One' logo from idle(): the box cleared, the logo centred in it, the red laid on the dark tile
    CHECK(!rec.has_prefix("fill ") && e.pending());
    e.idle(1000);
    e.idle(1000 + 50);   // a part per idle(), a rest between them
    CHECK(rec.has("fill 18,65,84,62,10597") && rec.has("fill 59,95,2,1,65535") && rec.has("fill 59,96,2,1,37026"));
    // leaving the page while its logos come: nothing more drawn -- it would land on the next page
    e.on_message(event("buttons", "swipe", "left"));
    e.on_message(loaded("buttons"));
    // a touch that did not move (a swipe "none"): no sheet back -- the favourites go back on anything but left / up
    rec.out.clear();
    e.on_message(event("buttons", "swipe", "none"));
    CHECK(!rec.has(page_cmd("buttons")) && e.current() == "stations");
    e.on_message(event("buttons", "swipe", "right"));
    e.on_message(loaded("buttons"));
    CHECK(e.pending());
    rec.out.clear();
    e.on_message(event("buttons", "swipe", "left"));
    e.idle(1100);
    CHECK(!rec.has_prefix("fill "));
    e.on_message(loaded("buttons"));
    e.on_message(event("buttons", "swipe", "right"));
    e.on_message(loaded("buttons"));
    e.idle(1200);
    rec.out.clear();
    e.on_message(event("buttons", "swipe", "left"));        // the second sheet
    CHECK(rec.has(page_cmd("buttons")));
    e.on_message(loaded("buttons"));
    CHECK(rec.has("tile1_text.txt=\"X4\"") && rec.has("vis tile3_hs,0"));
    e.on_message(event("buttons", "swipe", "right"));
    e.on_message(loaded("buttons"));
    // a tap: the station to the play item, back to the player, which shows its long name until it tells its own
    commands.clear();
    e.on_message(event("buttons", "tile1", "release"));
    CHECK(!commands.empty() && commands.back() == std::make_pair(std::string("officeSpeakerPlayUri"), std::string("uri:eins")));
    CHECK(e.current() == "speaker");
    rec.out.clear();
    e.on_message(loaded("media"));
    CHECK(rec.has("track.txt=\"Radio One live\"") && rec.has("artist.txt=\"\""));
    // its logo in the art's box instead of the icon, twice its size (as the cover), in the box's middle, from idle()
    CHECK(rec.has("art_icon.txt=\"\"") && !rec.has("fill 92,128,4,2,65535") && e.pending());   // the page first
    e.idle(1300);
    CHECK(rec.has("fill 92,128,4,2,65535") && rec.has("fill 92,130,4,2,37026") && !rec.has_prefix("fill 24,60,"));
    rec.out.clear();
    e.on_state("officeSpeakerControl");                     // drawn: not again
    e.idle(1350);
    CHECK(!rec.has_prefix("fill ") && !rec.has("ref art_pic"));
    set_state("officeSpeakerTrackUri", "x-rincon-mp3radio://http://cdn.example/eins.mp3?token=1", "String");
    e.on_state("officeSpeakerTrackUri");
    // a stream telling only its address, later and long after: the station's name stays
    set_state("officeSpeakerCurrentTitle", "live.mp3?cid=123", "String");
    e.clock(9000000);
    e.on_state("officeSpeakerCurrentTitle");
    CHECK(!rec.has("track.txt=\"\"") && !rec.has_prefix("track.txt=\"live"));
    set_state("officeSpeakerCurrentTitle", "Die Sendung", "String");
    rec.out.clear();
    e.on_state("officeSpeakerCurrentTitle");
    CHECK(rec.has("track.txt=\"Die Sendung\"") && rec.has("artist.txt=\"Studio One\""));
    // a title of its own: no longer the station, the logo goes, the icon again
    CHECK(rec.has("ref art_pic") && rec.has(std::string("art_icon.txt=\"") + icon_glyph("music") + "\""));
    // learnt: the stream that came after the tap (its address without parameters) -- whenever it plays
    // without a title again, after a pause too, the station's name shows
    set_state("officeSpeakerCurrentTitle", "stream.mp3?cid=9", "String");
    set_state("officeSpeakerTrackUri", "x-rincon-mp3radio://http://cdn.example/eins.mp3?token=2", "String");
    set_state("officeSpeakerControl", "PAUSE", "Player");
    e.on_state("officeSpeakerControl");
    CHECK(rec.has("track.txt=\"Radio One live\""));
    set_state("officeSpeakerTrackUri", "x-sonos-spotify:spotify:track:abc?sid=9", "String");   // something else
    e.on_state("officeSpeakerTrackUri");
    CHECK(rec.has("track.txt=\"\""));
    // the same stream from another server: still that station
    set_state("officeSpeakerTrackUri", "x-rincon-mp3radio://http://other.example/eins.mp3?token=3", "String");
    e.on_state("officeSpeakerTrackUri");
    CHECK(rec.has("track.txt=\"Radio One live\""));
    e.on_message(event("media", "next", "release"));        // the player's own next
    CHECK(commands.back() == std::make_pair(std::string("officeSpeakerControl"), std::string("NEXT")));
    // a cover: asked for once, drawn over the art box from idle() -- from the middle outwards
    set_state("officeSpeakerArt", "https://i.example/cover.jpg", "String");
    e.on_state("officeSpeakerArt");
    CHECK(covers.size() == 1 && std::get<0>(covers[0]) == "https://i.example/cover.jpg" &&
          std::get<1>(covers[0]) == 70 && std::get<2>(covers[0]) == 2 && std::get<3>(covers[0]) == 18);
    e.on_state("officeSpeakerArt");
    CHECK(covers.size() == 1);
    std::vector<uint8_t> grey(70 * 70 * 3, 128);
    for (int i = 0; i < 3; i++)
      grey[(35 * 70 + 35) * 3 + i] = 255;                   // one white pixel in the middle
    rec.out.clear();
    e.on_cover("https://i.example/cover.jpg", std::make_shared<Cover>(cover_rects(grey.data(), 70, 2, 18)));
    CHECK(!rec.has_prefix("fill ") && e.pending());
    for (int t = 0; t < 20 && e.pending(); t++)
      e.idle(2000 + t * 50);
    CHECK(!e.pending());
    CHECK(rec.out.size() > 2 && rec.out.front() == "fill 94,130,2,2,65535");   // the middle first
    rec.out.clear();
    set_state("officeSpeakerControl", "PLAY", "Player");
    e.on_state("officeSpeakerControl");
    CHECK(!rec.has_prefix("art_icon.txt="));              // the icon under the cover stays as it is
    // playing: the disc again, two bars on it, exactly in its middle
    CHECK(rec.has_prefix("fill 183,246,85,13,") && rec.has("fill 212,236,9,32,4291") && rec.has("fill 229,236,9,32,4291"));
    // a picture the panel cannot read (a PNG, say): nothing drawn, the icon stays, not asked for again
    rec.out.clear();
    set_state("officeSpeakerArt", "https://i.example/logo.png", "String");
    e.on_state("officeSpeakerArt");
    CHECK(rec.has("ref art_pic") && rec.has("ref art_icon"));   // the old cover goes at once
    const size_t asked_before = covers.size();
    rec.out.clear();
    e.on_cover("https://i.example/logo.png", nullptr);
    for (int t = 0; t < 3; t++)
      e.idle(3000 + t * 50);
    CHECK(!rec.has_prefix("fill ") && !e.pending());
    e.on_state("officeSpeakerArt");
    CHECK(covers.size() == asked_before);
    set_state("officeSpeakerArt", "", "String");            // no cover at all: the icon, nothing to take away
    e.on_state("officeSpeakerArt");
    CHECK(!rec.has_prefix("fill "));
    // the volume: a page of its own over the media page
    rec.out.clear();
    e.on_message(event("media", "volume", "release"));
    CHECK(rec.has(page_cmd("volpage")) && e.current() == "speaker");
    rec.out.clear();
    e.on_message(loaded("volpage"));
    CHECK(rec.has("title.txt=\"Lautstärke\"") && rec.has("value.txt=\"35 %\"") && rec.has("slider.val=35"));
    CHECK(rec.has_prefix("mute.txt="));
    e.on_message(event("volpage", "plus", "release"));
    CHECK(commands.back() == std::make_pair(std::string("officeSpeakerVolume"), std::string("40")));
    nextion::Message slide;
    slide.kind = nextion::Message::Kind::Value;
    slide.name = "vols";                                    // moving: sent, every 300 ms at most
    slide.value = 47;
    e.clock(900000);
    e.on_message(slide);
    CHECK(commands.back() == std::make_pair(std::string("officeSpeakerVolume"), std::string("47")));
    const size_t before = commands.size();
    slide.value = 48;
    e.clock(900100);
    e.on_message(slide);
    CHECK(commands.size() == before);                      // too soon
    slide.name = "volu";                                    // let go: the last value
    slide.value = 50;
    e.on_message(slide);
    CHECK(commands.back() == std::make_pair(std::string("officeSpeakerVolume"), std::string("50")));
    e.on_message(event("volpage", "mute", "release"));
    CHECK(commands.back() == std::make_pair(std::string("officeSpeakerMute"), std::string("ON")));
    rec.out.clear();
    e.on_message(event("volpage", "close", "release"));     // back to the media page
    CHECK(rec.has(page_cmd("media")));
    e.on_message(loaded("media"));
    e.on_message(event("media", "close", "release"));
    e.on_message(loaded("home"));
    e.set_config(read("../shared/test/office.json"));
  }

  {  // two players sharing one favourites page: a tap plays on the player it came from -- opened from a
     // button page, on the page's "player"; the catalogues are fetched a while after openHAB connected
    cJSON *doc = cJSON_Parse(read("../shared/test/office.json").c_str());
    cJSON *pages = cJSON_GetObjectItem(doc, "pages");
    for (cJSON *pg = pages->child; pg; pg = pg->next) {
      const std::string id = cJSON_GetStringValue(cJSON_GetObjectItem(pg, "id"));
      if (id == "speaker") {
        cJSON_AddStringToObject(pg, "favorites", "stations");
        cJSON_AddItemToObject(pg, "play", cJSON_Parse(R"({"item": "officeSpeakerPlayUri"})"));
      }
      if (id == "radio")   // its first tile opens the favourites
        cJSON_ReplaceItemInArray(cJSON_GetObjectItem(pg, "buttons"), 0,
                                 cJSON_Parse(R"({"label": "Radio", "icon": "star", "open": "stations"})"));
    }
    cJSON_AddItemToArray(pages, cJSON_Parse(R"({"id": "kitchen", "type": "media", "title": "Küche",
        "control": {"item": "kitchenControl"}, "favorites": "stations", "play": {"item": "kitchenPlayUri"}})"));
    cJSON_AddItemToArray(pages, cJSON_Parse(R"({"id": "stations", "type": "media_favorites", "title": "Radio",
        "stations": {"item": "RadioStations"}, "player": "kitchen"})"));
    char *json = cJSON_PrintUnformatted(doc);
    e.set_config(json);
    cJSON_free(json);
    cJSON_Delete(doc);
    e.on_message(loaded("home"));
    for (int k = 0; k < 6 && e.current() != "radio"; k++) {
      e.on_message(event(e.current() == "home" ? "home" : "buttons", "swipe", "left"));
      e.idle(3000000 + k * 10000);   // the fade (if any) and the page
      e.on_message(loaded(e.current() == "home" ? "home" : "buttons"));
    }
    CHECK(e.current() == "radio");
    e.on_message(event("buttons", "tile1", "release"));
    CHECK(e.current() == "stations");
    e.on_message(loaded("buttons"));
    commands.clear();
    e.on_message(event("buttons", "tile2", "release"));
    CHECK(!commands.empty() && commands.back() == std::make_pair(std::string("kitchenPlayUri"), std::string("uri:info")));
    CHECK(e.current() == "kitchen");
    e.on_message(event("media", "close", "release"));       // closing the player: where the favourites came from
    CHECK(e.current() == "radio");
    // and from the other player: on that one
    e.on_message(event("buttons", "close", "release"));
    e.on_message(loaded("home"));
    set_state("officeSpeakerState", "ON", "OnOff");
    e.on_state("officeSpeakerState");
    e.on_message(event("home", "short1", "release"));
    CHECK(e.current() == "speaker");
    e.on_message(loaded("media"));
    e.on_message(event("media", "favorites", "release"));
    e.on_message(loaded("buttons"));
    e.on_message(event("buttons", "tile2", "release"));
    CHECK(commands.back() == std::make_pair(std::string("officeSpeakerPlayUri"), std::string("uri:info")));
    CHECK(e.current() == "speaker");
    // openHAB connecting: the catalogue fetched afresh a while later, not at once
    PanelStatus st;
    st.openhab = false;
    e.set_status(st);
    asked.clear();
    e.clock(5000000);
    st.openhab = true;
    e.set_status(st);
    e.idle(5000000);
    CHECK(asked.empty());
    e.idle(5006000);
    CHECK(asked.size() == 1 && asked[0] == std::make_pair(std::string("RadioStations"), true));
    e.set_config(read("../shared/test/office.json"));
    e.on_message(loaded("home"));
  }

  {  // without "uri": a station learnt by the file name its stream tells as title; one name heard for two
     // stations (a broadcaster's "stream.mp3") shows none
    cJSON *doc = cJSON_Parse(read("../shared/test/office.json").c_str());
    for (cJSON *pg = cJSON_GetObjectItem(doc, "pages")->child; pg; pg = pg->next)
      if (std::string(cJSON_GetStringValue(cJSON_GetObjectItem(pg, "id"))) == "speaker") {
        cJSON_AddStringToObject(pg, "favorites", "stations");
        cJSON_AddItemToObject(pg, "play", cJSON_Parse(R"({"item": "officeSpeakerPlayUri"})"));
      }
    cJSON_AddItemToArray(cJSON_GetObjectItem(doc, "pages"), cJSON_Parse(R"({"id": "stations", "type": "media_favorites",
        "title": "Radio", "stations": {"item": "RadioStations"}})"));
    char *json = cJSON_PrintUnformatted(doc);
    e.set_config(json);
    cJSON_free(json);
    cJSON_Delete(doc);
    for (int k = 0; k < 5 && e.current() != "home"; k++)
      e.on_message(event("buttons", "close", "release"));
    e.on_message(loaded("home"));
    set_state("officeSpeakerState", "ON", "OnOff");
    e.on_state("officeSpeakerState");
    set_state("officeSpeakerCurrentTitle", "Ein Lied", "String");
    const auto tap = [&](const char *button) {
      e.on_message(event("home", "short1", "release"));
      e.on_message(loaded("media"));
      e.on_message(event("media", "favorites", "release"));
      e.on_message(loaded("buttons"));
      e.on_message(event("buttons", button, "release"));
      e.on_message(loaded("media"));
    };
    tap("tile4");   // Radio Four
    set_state("officeSpeakerCurrentTitle", "paradiso-berlin_mp3-192?ref=1", "String");
    e.on_state("officeSpeakerCurrentTitle");
    set_state("officeSpeakerCurrentTitle", "Ein Titel", "String");   // a real title: the hint goes
    e.on_state("officeSpeakerCurrentTitle");
    rec.out.clear();
    set_state("officeSpeakerCurrentTitle", "paradiso-berlin_mp3-192?ref=2", "String");   // again without one
    e.on_state("officeSpeakerCurrentTitle");
    CHECK(rec.has("track.txt=\"Radio Four\""));
    e.on_message(event("media", "close", "release"));
    e.on_message(loaded("home"));
    tap("tile1");   // Radio One: stream.mp3
    set_state("officeSpeakerCurrentTitle", "stream.mp3?cid=1", "String");
    e.on_state("officeSpeakerCurrentTitle");
    e.on_message(event("media", "close", "release"));
    e.on_message(loaded("home"));
    tap("tile2");   // News Radio: stream.mp3 too
    set_state("officeSpeakerCurrentTitle", "stream.mp3?cid=2", "String");
    e.on_state("officeSpeakerCurrentTitle");
    set_state("officeSpeakerCurrentTitle", "Nachrichten", "String");
    e.on_state("officeSpeakerCurrentTitle");
    rec.out.clear();
    set_state("officeSpeakerCurrentTitle", "stream.mp3?cid=3", "String");
    e.on_state("officeSpeakerCurrentTitle");
    CHECK(rec.has("track.txt=\"\""));   // which of the two: not known
    e.set_config(read("../shared/test/office.json"));
    e.on_message(event("media", "close", "release"));
    e.on_message(loaded("home"));
  }

  {  // the media page's clock ("clock"): title and time drawn on the cross's line, the time again each minute
    const auto drawn = [&](const std::string &word) {
      return std::count_if(rec.out.begin(), rec.out.end(), [&](const std::string &c) {
        return c.rfind("xstr ", 0) == 0 && c.find(",8,") != std::string::npos && c.find("\"" + word + "\"") != std::string::npos; });
    };
    const auto configure = [&](bool clock, const char *format) {
      cJSON *doc = cJSON_Parse(read("../shared/test/office.json").c_str());
      cJSON *display = cJSON_GetObjectItem(doc, "display");
      if (!display)
        display = cJSON_AddObjectToObject(doc, "display");
      cJSON_DeleteItemFromObject(display, "time_format");
      cJSON_AddStringToObject(display, "time_format", format);
      cJSON_AddItemToObject(display, "notifications", cJSON_Parse(R"({"item": "Panel_Notify"})"));
      for (cJSON *pg = cJSON_GetObjectItem(doc, "pages")->child; pg; pg = pg->next)
        if (std::string(cJSON_GetStringValue(cJSON_GetObjectItem(pg, "id"))) == "speaker") {
          cJSON_DeleteItemFromObject(pg, "title");
          cJSON_AddStringToObject(pg, "title", "Kitchen speaker");
          if (clock)
            cJSON_AddBoolToObject(pg, "clock", true);
        }
      char *json = cJSON_PrintUnformatted(doc);
      e.set_config(json);
      cJSON_free(json);
      cJSON_Delete(doc);
      e.on_message(loaded("home"));
      e.on_message(event("home", "short1", "release"));
      CHECK(e.current() == "speaker");
      rec.out.clear();
      e.on_message(loaded("media"));
    };
    e.tick(1791196439);                              // 12:33
    configure(false, "%H:%M");                       // without: the title in its field, no time
    CHECK(rec.has("title.pco=50712"));               // grey, as every page's title
    CHECK(rec.has("title.txt=\"Kitchen speaker\"") && drawn("Kitchen speaker") == 0 && drawn("12:33") == 0);
    rec.out.clear();
    e.tick(1791196439 + 60);
    CHECK(drawn("12:34") == 0);

    e.tick(1791196439);
    configure(true, "%H:%M");
    CHECK(!rec.has_prefix("title.txt") && drawn("Kitchen speaker") == 1 && drawn("12:33") == 1);
    CHECK(rec.has("xstr 345,8,58,26,3,50712,48,2,0,0,\"12:33\""));   // cropped from the background, as a field is
    rec.out.clear();
    e.tick(1791196440);                              // the next minute: the time alone
    CHECK(drawn("12:34") == 1 && drawn("Kitchen speaker") == 0);
    rec.out.clear();
    e.tick(1791196441);                              // the same minute: nothing
    CHECK(rec.out.empty());

    // a card over the page: the minute passes under it, the page comes back with the time
    set_state("Panel_Notify", "NULL", "UnDef");
    e.on_state("Panel_Notify");
    set_state("Panel_Notify", "warning|Window|Open", "String");
    e.on_state("Panel_Notify");
    rec.out.clear();
    e.tick(1791196439 + 120);
    CHECK(drawn("12:35") == 0);
    nextion::Message touch;
    touch.kind = nextion::Message::Kind::Point;
    touch.press = false;
    e.on_message(touch);
    CHECK(rec.has(page_cmd("media")));
    rec.out.clear();
    e.on_message(loaded("media"));
    CHECK(drawn("12:35") == 1 && drawn("Kitchen speaker") == 1);

    configure(true, "%I:%M %p");                     // AM/PM on one line, in the same font
    CHECK(drawn("12:35 PM") == 1);
    e.on_message(event("media", "close", "release"));
    e.on_message(loaded("home"));
    rec.out.clear();
    e.tick(1791196439 + 180);                        // another page: no time drawn
    CHECK(drawn("12:36 PM") == 0);
    e.on_message(event("home", "short1", "release"));
    e.on_message(loaded("media"));
    set_state("Panel_Notify", "NULL", "UnDef");
    e.on_state("Panel_Notify");
    e.on_message(event("media", "close", "release"));
    e.on_message(loaded("home"));
  }

  {  // a light with colour temperature (in K) and colour: its tiles choose the view; the wheel picks a colour
    cJSON *doc = cJSON_Parse(read("../shared/test/office.json").c_str());
    for (cJSON *pg = cJSON_GetObjectItem(doc, "pages")->child; pg; pg = pg->next)
      if (std::string(cJSON_GetStringValue(cJSON_GetObjectItem(pg, "id"))) == "desk-lamp") {
        cJSON_AddItemToObject(pg, "color_temperature", cJSON_Parse(R"({"item": "DeskCt"})"));
        cJSON_AddItemToObject(pg, "color", cJSON_Parse(R"({"item": "DeskColor"})"));
      }
    char *json = cJSON_PrintUnformatted(doc);
    e.set_config(json);
    cJSON_free(json);
    cJSON_Delete(doc);
    set_state("DeskCt", "4250 K", "Quantity", "4250 K", 4250, true);
    g_states["DeskCt"].unit = "K";
    set_state("DeskColor", "0,100,80", "HSB");
    for (int k = 0; k < 5 && e.current() != "home"; k++)
      e.on_message(event("buttons", "close", "release"));
    e.on_message(loaded("home"));
    e.on_message(event("home", "swipe", "left"));             // lights
    e.on_message(loaded("buttons"));
    e.on_message(event("buttons", "tile2", "release"));
    CHECK(e.current() == "desk-lamp");
    rec.out.clear();
    e.on_message(loaded("light"));
    CHECK(rec.has("vis side1_pic,1") && rec.has("vis side3_pic,1") && rec.has("side2_text.txt=\"Farbtemp.\"") && rec.has_prefix("power_text.txt="));
    e.on_message(event("light", "side2", "release"));        // the colour temperature
    rec.out.clear();
    e.on_message(loaded("light"));
    CHECK(rec.has("vis temp_slider,1") && rec.has("vis slider,0") && rec.has("temp_slider.val=50"));   // 2000 .. 6500 K
    const auto value = [](const char *name, int v) {
      nextion::Message m;
      m.kind = nextion::Message::Kind::Value;
      m.name = name;
      m.value = v;
      return m;
    };
    e.on_message(value("ctpu", 100));
    CHECK(commands.back() == std::make_pair(std::string("DeskCt"), std::string("6500 K")));
    e.on_message(event("light", "side3", "release"));        // the colour wheel
    rec.out.clear();
    e.on_message(loaded("light"));
    CHECK(rec.has("vis wheel_pic,1") && rec.has("vis value,0"));
    CHECK(rec.has_prefix("cir ") && !rec.has_prefix("cirs "));   // the colour shown: a ring, and a disc (by rows)
    CHECK(rec.has("vis power_pic,0"));                               // in the on / off tile's place
    // a touch at the wheel's right edge: red, full saturation, the brightness kept
    set_state("DeskLamp_Brightness", "80", "Percent", nullptr, 80, true);   // on
    e.on_state("DeskLamp_Brightness");
    e.clock(20000000);
    e.on_message(value("cwhl", (100 + 250 - 1) * 1000 + (52 + 125)));
    CHECK(commands.back() == std::make_pair(std::string("DeskColor"), std::string("0,100,80")) ||
          commands.back().second.rfind("0,99,80", 0) == 0 || commands.back().second.rfind("359,", 0) == 0);
    e.clock(20000100);                                          // dragged on, 100 ms later: drawn, not sent yet
    e.on_message(value("cwhl", (100 + 125) * 1000 + (52 + 125 - 62)));   // straight up, half-way: 90 deg
    CHECK(commands.back().second != "90,50,80" && e.pending());
    e.clock(20000150);
    e.on_message(event("light", "wheel_hs", "press"));      // the finger still there: a touch
    e.idle(20000400);                                           // the last colour goes out once it may
    CHECK(commands.back().second == "90,50,80" && !e.pending());
    // a colour picked while the light is off: ON first, the colour once it is on, at the brightness it came with
    set_state("DeskLamp_Brightness", "0", "Percent", nullptr, 0, true);
    set_state("DeskColor", "90,50,0", "HSB");
    e.on_state("DeskColor");
    e.clock(20005000);
    e.on_message(value("cwhl", (100 + 250 - 1) * 1000 + (52 + 125)));
    CHECK(commands.back() == std::make_pair(std::string("DeskLamp_Brightness"), std::string("ON")));
    set_state("DeskLamp_Brightness", "54", "Percent", nullptr, 54, true);
    set_state("DeskColor", "90,50,54", "HSB");
    e.on_state("DeskColor");
    CHECK(commands.back().first == "DeskColor" && commands.back().second.rfind(",54") == commands.back().second.size() - 3 &&
          commands.back().second.rfind("0,", 0) == 0);
    // the on / off tile switches the light (no "switch": the brightness takes ON / OFF)
    set_state("DeskLamp_Brightness", "40", "Percent", nullptr, 40, true);
    e.on_state("DeskLamp_Brightness");
    e.on_message(event("light", "power", "release"));
    CHECK(commands.back() == std::make_pair(std::string("DeskLamp_Brightness"), std::string("OFF")));
    // and on again: ON (openHAB and the lamp keep the rest)
    set_state("DeskLamp_Brightness", "0", "Percent", nullptr, 0, true);
    e.on_state("DeskLamp_Brightness");
    e.on_message(event("light", "power", "release"));
    CHECK(commands.back() == std::make_pair(std::string("DeskLamp_Brightness"), std::string("ON")));
    // a colour temperature in percent, "reverse": 0 is cold, at the slider's top
    {
      cJSON *cfg = cJSON_Parse(read("../shared/test/office.json").c_str());
      for (cJSON *pg = cJSON_GetObjectItem(cfg, "pages")->child; pg; pg = pg->next)
        if (std::string(cJSON_GetStringValue(cJSON_GetObjectItem(pg, "id"))) == "desk-lamp") {
          cJSON_AddItemToObject(pg, "color_temperature", cJSON_Parse(R"({"item": "DeskCt"})"));
          cJSON_AddBoolToObject(pg, "reverse", true);
          cJSON_AddBoolToObject(pg, "live", false);   // sent only when let go
        }
      char *j = cJSON_PrintUnformatted(cfg);
      e.set_config(j);
      cJSON_free(j);
      cJSON_Delete(cfg);
    }
    set_state("DeskCt", "30", "Percent", nullptr, 30, true);
    g_states["DeskCt"].unit = "";
    e.on_message(event("light", "side2", "release"));
    rec.out.clear();
    e.on_message(loaded("light"));
    CHECK(rec.has("temp_slider.val=70") && rec.has("value.txt=\"30 %\""));
    const size_t before_live = commands.size();
    e.clock(9900000);
    e.on_message(value("ctps", 60));                          // moving: not sent ("live": false)
    CHECK(commands.size() == before_live);
    e.on_message(value("ctpu", 100));                         // the top: the coldest, 0 %
    CHECK(commands.back() == std::make_pair(std::string("DeskCt"), std::string("0")));
    // in mired (a Zigbee lamp: 250 .. 454, high is warm): the slider still warm at the bottom, Kelvin shown
    {
      cJSON *cfg = cJSON_Parse(read("../shared/test/office.json").c_str());
      for (cJSON *pg = cJSON_GetObjectItem(cfg, "pages")->child; pg; pg = pg->next)
        if (std::string(cJSON_GetStringValue(cJSON_GetObjectItem(pg, "id"))) == "desk-lamp") {
          cJSON_AddItemToObject(pg, "color_temperature", cJSON_Parse(R"({"item": "DeskCt"})"));
          cJSON_AddStringToObject(pg, "unit", "mired");
          cJSON_AddNumberToObject(pg, "min", 250);
          cJSON_AddNumberToObject(pg, "max", 454);
        }
      char *j = cJSON_PrintUnformatted(cfg);
      e.set_config(j);
      cJSON_free(j);
      cJSON_Delete(cfg);
    }
    set_state("DeskCt", "454", "Decimal", nullptr, 454, true);
    rec.out.clear();
    e.on_message(loaded("light"));
    CHECK(rec.has("temp_slider.val=0") && rec.has("value.txt=\"2200 K\""));   // the warmest: at the bottom
    e.on_message(value("ctpu", 100));
    CHECK(commands.back() == std::make_pair(std::string("DeskCt"), std::string("250")));
    // without ends in the page: the item's in openHAB (its stateDescription), the same lamp
    {
      cJSON *cfg = cJSON_Parse(read("../shared/test/office.json").c_str());
      for (cJSON *pg = cJSON_GetObjectItem(cfg, "pages")->child; pg; pg = pg->next)
        if (std::string(cJSON_GetStringValue(cJSON_GetObjectItem(pg, "id"))) == "desk-lamp") {
          cJSON_AddItemToObject(pg, "color_temperature", cJSON_Parse(R"({"item": "DeskCt"})"));
          cJSON_AddStringToObject(pg, "unit", "mired");
        }
      char *j = cJSON_PrintUnformatted(cfg);
      e.set_config(j);
      cJSON_free(j);
      cJSON_Delete(cfg);
    }
    limits["DeskCt"] = appoh::Limits{true, true, false, 250, 454};
    rec.out.clear();
    e.on_message(loaded("light"));
    CHECK(rec.has("temp_slider.val=0") && rec.has("value.txt=\"2200 K\""));
    e.on_message(value("ctpu", 100));
    CHECK(commands.back() == std::make_pair(std::string("DeskCt"), std::string("250")));
    limits.clear();   // none: the unit's usual ends (153 .. 500 mired)
    e.on_message(value("ctpu", 100));
    CHECK(commands.back() == std::make_pair(std::string("DeskCt"), std::string("153")));
    e.set_config(read("../shared/test/office.json"));
    e.on_message(event("light", "close", "release"));
    e.on_message(loaded("buttons"));
  }

  {  // a button with its icon in the middle: that field, no small line
    cJSON *doc = cJSON_Parse(read("../shared/test/office.json").c_str());
    for (cJSON *pg = cJSON_GetObjectItem(doc, "pages")->child; pg; pg = pg->next)
      if (std::string(cJSON_GetStringValue(cJSON_GetObjectItem(pg, "id"))) == "lights")
        cJSON_AddStringToObject(cJSON_GetArrayItem(cJSON_GetObjectItem(pg, "buttons"), 0), "layout", "center");
    char *json = cJSON_PrintUnformatted(doc);
    e.set_config(json);
    cJSON_free(json);
    cJSON_Delete(doc);
    for (int k = 0; k < 5 && e.current() != "home"; k++)
      e.on_message(event("buttons", "close", "release"));
    e.on_message(loaded("home"));
    e.on_message(event("home", "swipe", "left"));
    CHECK(e.current() == "lights");
    rec.out.clear();
    e.on_message(loaded("buttons"));
    CHECK(rec.has_prefix("tile1_center.txt=\"") && rec.has("vis tile1_center,1") && rec.has("vis tile1_icon,0") &&
          rec.has("vis tile1_value,0"));
    CHECK(rec.has_prefix("tile2_icon.txt=\"") && rec.has("vis tile2_center,0"));
    e.set_config(read("../shared/test/office.json"));
    e.on_message(event("buttons", "close", "release"));
    e.on_message(loaded("home"));
  }

  {  // a swipe's end releases what the finger is on: that does nothing (in either order); a tap does
    e.release_wait(60);
    e.on_message(event("home", "swipe", "left"));          // to the lights page
    e.on_message(loaded("buttons"));
    commands.clear();
    int64_t t = 500000;
    e.clock(t);
    e.on_message(event("buttons", "swipe", "left"));        // swipe first, then the release
    e.on_message(event("buttons", "tile1", "release"));
    e.idle(t + 100);
    CHECK(commands.empty());
    e.on_message(loaded("buttons"));
    t += 2000;
    e.clock(t);
    e.on_message(event("buttons", "tile1", "release"));  // the release first, then the swipe
    e.clock(t + 5);
    e.on_message(event("buttons", "swipe", "right"));
    e.idle(t + 100);
    CHECK(commands.empty());
    e.on_message(loaded("buttons"));
    t += 2000;
    e.clock(t);
    e.on_message(event("buttons", "tile1", "release"));  // a tap: acts once the wait is over
    e.idle(t + 30);
    CHECK(commands.empty());
    e.idle(t + 70);
    CHECK(!commands.empty());
    e.release_wait(0);
    e.on_message(event("buttons", "close", "release"));
    e.on_message(loaded("home"));
  }

  {  // notifications: a card over the page, the page frozen under it, a touch closes it
    cJSON *doc = cJSON_Parse(read("../shared/test/office.json").c_str());
    cJSON *display = cJSON_GetObjectItem(doc, "display");
    if (!display)
      display = cJSON_AddObjectToObject(doc, "display");
    cJSON_AddItemToObject(display, "notifications", cJSON_Parse(R"({"item": "Panel_Notify"})"));
    char *json = cJSON_PrintUnformatted(doc);
    e.set_config(json);
    cJSON_free(json);
    cJSON_Delete(doc);
    e.on_message(loaded("home"));
    set_state("Panel_Notify", "warning|Old|from before", "String");
    rec.out.clear();
    e.on_state("Panel_Notify");                     // the state at the start: an old one
    CHECK(!rec.has_prefix("xstr"));
    set_state("Panel_Notify", "warning|Window open|The bathroom window has been open for half an hour now", "String");
    e.on_state("Panel_Notify");
    CHECK(rec.has_prefix("fill "));
    CHECK(rec.has_prefix("xstr ") && rec.has("sendxy=1") && rec.has("tsw 255,0"));
    bool yellow_title = false;
    for (const auto &c : rec.out)
      yellow_title = yellow_title || (c.find("xstr") == 0 && c.find(",4,65472,") != std::string::npos &&
                                      c.find("Window open") != std::string::npos);
    CHECK(yellow_title);
    rec.out.clear();
    e.tick(1791196441 + 7200);                       // the clock moves: not drawn over the card
    for (const auto &c : rec.out)
      CHECK(c.rfind("dim=", 0) == 0 || c.rfind("th_", 0) == 0 || c.rfind("bg_", 0) == 0);
    nextion::Message touch;
    touch.kind = nextion::Message::Kind::Point;
    touch.press = true;
    e.on_message(touch);
    CHECK(!rec.has("sendxy=0"));
    touch.press = false;
    updates.clear();
    e.on_message(touch);                             // released: closed, the page again, the item to NULL (read)
    CHECK(rec.has("sendxy=0") && rec.has(page_cmd("home")));
    CHECK(updates.size() == 1 && updates.back() == std::make_pair(std::string("Panel_Notify"), std::string("NULL")));
    e.on_message(loaded("home"));
    rec.out.clear();
    e.on_state("Panel_Notify");                      // the same state again (no NULL came back): nothing
    CHECK(!rec.has_prefix("xstr"));
    set_state("Panel_Notify", "NULL", "UnDef");
    e.on_state("Panel_Notify");
    set_state("Panel_Notify", "warning|Window open|The bathroom window has been open for half an hour now", "String");
    e.on_state("Panel_Notify");                      // after NULL the same text shows again
    CHECK(rec.has_prefix("xstr "));
    bool cut = false;                                // a title too long for the card: shortened
    set_state("Panel_Notify", "alert|A title far too long for the card to hold in one line|Wörter", "String");
    e.on_state("Panel_Notify");
    e.on_message(loaded("home"));                    // (another card on screen: the page first)
    for (const auto &c : rec.out)
      cut = cut || (c.find(",4,63488,") != std::string::npos && c.find("...\"") != std::string::npos);
    CHECK(cut);
    rec.out.clear();
    updates.clear();
    set_state("Panel_Notify", "", "String");         // emptied: the card goes, nothing sent back
    e.on_state("Panel_Notify");
    CHECK(rec.has("sendxy=0") && rec.has(page_cmd("home")) && updates.empty());
    e.on_message(loaded("home"));
    e.set_config(read("../shared/test/office.json"));
  }

  {  // the hotspot opened by hand: the setup page comes, whatever was on, stays, and goes again
    PanelStatus setup;
    setup.hotspot = setup.setup = true;
    rec.out.clear();
    e.set_status(setup);
    CHECK(rec.has(page_cmd("boot")));
    rec.out.clear();
    e.on_message(loaded("boot"));
    CHECK(!rec.has(page_cmd("boot")));   // loaded, it stays: not asked for again (that flickered, over and over)
    e.hardware_button(0);       // a page change meanwhile: still the setup page
    e.tick(1791196441 + 3600);  // (back to home after a while too)
    CHECK(!rec.has(page_cmd("home")));
    rec.out.clear();
    e.set_status(PanelStatus{});  // joined again
    CHECK(rec.has(page_cmd("home")));
    e.on_message(loaded("home"));
  }

  {  // the NSPanel US on its side: the relays' labels upright beside its buttons -- the first's in the lower half,
     // read from the bottom up: its characters in the turned font (10) one over the other, each its advance in font 1
     // above the last
    Recorder r4;
    Engine g(r4, cb);
    CHECK(g.load_design(read("boards/nspanel/nextion/display-manifest-us-landscape.json").c_str(),
                        read("../shared/design/weather-icons.json").c_str()));
    g.set_config(read("../shared/test/office.json"));
    g.start();
    r4.out.clear();
    g.on_message(loaded("home"));
    std::vector<std::string> chars;
    for (const auto &c : r4.out)
      if (c.rfind("xstr ", 0) == 0 && c.find(",10,65535,") != std::string::npos)   // the first's, in white
        chars.push_back(c);
    CHECK(r4.has("vis relay1_text,0") && !r4.has_prefix("relay1_text.txt="));
    CHECK(chars.size() == 5 && chars[0].find("\"L\"") != std::string::npos && chars[4].find("\"t\"") != std::string::npos);
    const auto y = [](const std::string &c) { return std::stoi(c.substr(c.find(',') + 1)); };
    CHECK(chars.size() == 5 && y(chars[0]) + 16 < 172 + 132 && y(chars[1]) < y(chars[0]) && y(chars[4]) > 172);
  }

  {  // a date wider than its field (long names): a smaller font first, two sizes down at most, then "..."
    const auto date_with = [&](const char *format, std::string &font, std::string &text) {
      Recorder rd;
      Engine d(rd, cb);
      CHECK(d.load_design(read("boards/nspanel/nextion/display-manifest-eu.json").c_str(), read("../shared/design/weather-icons.json").c_str()));
      std::string cfg = read("../shared/test/office.json");
      const size_t at = cfg.find("\"date_format\"");
      const size_t open = cfg.find('"', cfg.find(':', at)) + 1;   // the value, a comma in it too
      cfg.replace(open, cfg.find('"', open) - open, format);
      d.set_config(cfg);
      d.tick(1791196439);  // Mon 5 Oct 2026
      d.start();
      d.on_message(loaded("home"));
      font = rd.with_prefix("date.font=");
      text = rd.with_prefix("date.txt=");
    };
    std::string font, text;
    date_with("%A, %e. %B", font, text);          // "Montag, 5. Oktober": too wide in 26 px, whole in a smaller one
    CHECK((font == "date.font=2" || font == "date.font=1") && text == "date.txt=\"Montag, 5. Oktober\"");
    date_with("%A, %e. %B %Y um Mitternacht", font, text);   // too wide even in 18 px: 18 px, cut
    CHECK(font == "date.font=1" && text.size() > 4 && text.compare(text.size() - 4, 4, "...\"") == 0);
    if (g_failures) printf("%s / %s\n", font.c_str(), text.c_str());
  }

  {  // switched on with the panel: the display's boot page reported before anyone listened -- not
     // started yet, the panel asks for it itself, and draws on it once it loads
    Recorder r3;
    Engine f(r3, cb);
    f.release_wait(0);   // releases act at once (the swipe check: its own test)
    CHECK(f.load_design(read("boards/nspanel/nextion/display-manifest-eu.json").c_str(), read("../shared/design/weather-icons.json").c_str()));
    f.set_config(read("../shared/test/office.json"));
    PanelStatus up;
    up.hotspot = true;
    up.hotspot_ssid = "ohpanel-a1b2c3";
    up.ip = "192.168.4.1";
    f.set_status(up);
    CHECK(r3.has(page_cmd("boot")));
    r3.out.clear();
    f.set_status(up);                       // asked for once
    CHECK(!r3.has(page_cmd("boot")));
    f.on_message(loaded("boot"));
    CHECK(r3.has("status.txt=\"Einrichtung\"") && r3.has("device_value.txt=\"ohpanel-a1b2c3\""));
    r3.out.clear();
    f.set_status(up);                       // known now: not asked for again
    CHECK(!r3.has(page_cmd("boot")));
  }

  // hotspot mode: the boot page tells how to reach the setup page, with a QR code
  PanelStatus st;
  st.version = "v1";
  st.device = "ohpanel-a1b2c3";
  st.ip = "192.168.4.1";
  st.hotspot = true;
  st.hotspot_ssid = "ohpanel-a1b2c3";
  e.set_status(st);
  e.on_message(loaded("home"));   // nothing asked for on its way (that would leave the boot page)
  rec.out.clear();
  e.on_message(loaded("boot"));
  CHECK(rec.has("status.txt=\"Einrichtung\""));                 // the example is German
  CHECK(rec.has_prefix("logo_pic.pic="));                          // the logo on the background in use
  CHECK(rec.has("device_text.txt=\"WLAN\"") && rec.has("device_value.txt=\"ohpanel-a1b2c3\""));
  CHECK(rec.has("ip_value.txt=\"http://192.168.4.1\""));
  {
    // the hotspot's code drawn by the firmware (Engine::draw_code): a white card first -- 25 modules of 4 px
    // and its margin, the open network's short text -- then the dots
    std::array<int, 5> card{};
    CHECK(std::sscanf(rec.with_prefix("fill ").c_str(), "fill %d,%d,%d,%d,%d", &card[0], &card[1], &card[2], &card[3],
                      &card[4]) == 5);
    CHECK(card[4] == 65535 && card[2] == 25 * 4 + 2 * 5 && card[0] >= 450 - 29 - 110);
    CHECK(std::count_if(rec.out.begin(), rec.out.end(), [](const std::string &l) { return l.rfind("fill ", 0) == 0; }) > 100);
  }
  rec.out.clear();
  st.hotspot = false;
  e.set_status(st);
  CHECK(rec.has_prefix("page "));   // the code gone with the hotspot: the boot page anew

  {  // without an outdoor temperature in the configuration it does not show
    cJSON *doc = cJSON_Parse(read("../shared/test/office.json").c_str());
    cJSON_DeleteItemFromObject(cJSON_GetObjectItem(doc, "home"), "outdoor_temperature");
    cJSON_DeleteItemFromObject(cJSON_GetObjectItem(doc, "home"), "outdoor_high");  // a low alone: in front
    // a second value row, and the first info line's left field as a red badge
    cJSON *home = cJSON_GetObjectItem(doc, "home");
    cJSON_AddItemToArray(cJSON_GetObjectItem(home, "values"),
                         cJSON_Parse("{\"item\":\"nextDepartureLine\",\"icon\":\"water-percent\"}"));
    cJSON_ReplaceItemInObject(cJSON_GetArrayItem(cJSON_GetObjectItem(home, "info"), 0), "left",
                              cJSON_Parse("{\"text\":\"92\",\"bg\":\"red\"}"));
    cJSON_ReplaceItemInObject(cJSON_GetArrayItem(cJSON_GetObjectItem(home, "info"), 1), "left",
                              cJSON_Parse("{\"text\":\"\",\"bg\":\"blue\"}"));  // empty: no badge
    char *text = cJSON_PrintUnformatted(doc);
    e.set_config(text);
    cJSON_free(text);
    cJSON_Delete(doc);
    e.on_message(event("boot", "close", "release"));
    rec.out.clear();
    e.on_message(loaded("home"));
    CHECK(rec.has("vis outdoor,0"));
    CHECK(rec.has("high0.txt=\"9°\"") && rec.has("vis high_arrow0,1") && rec.has("vis low_arrow,0"));
    CHECK(rec.has("high_arrow0.txt=\"\xEF\xA6\xB2\""));   // its arrow down
    CHECK(rec.has("vis row1_icon,1"));
    CHECK(rec.has("vis weather_pic,1"));
    CHECK(rec.has("vis row2,1"));
    CHECK(rec.has("row2.txt=\"92\""));
    // the red badge: the field on a picture of a rounded box, the text on it
    CHECK(rec.has("vis info1_tag,0"));
    CHECK(rec.has("vis info1_badge,1"));
    CHECK(rec.has(pic_cmd("info1_badge", "aurora", "badge1", "red")));
    CHECK(rec.has("info1_badge.txt=\"92\""));
    // the empty one with a background: no badge
    CHECK(rec.has("vis info2_badge,0"));
    CHECK(rec.has("vis info2_tag,1"));
  }

  {  // display.screen: brightness in use, idle, the night; numbers in step with openHAB items
    const auto with_screen = [](const char *screen) {
      cJSON *doc = cJSON_Parse(read("../shared/test/office.json").c_str());
      cJSON *display = cJSON_GetObjectItem(doc, "display");
      if (!display)
        display = cJSON_AddObjectToObject(doc, "display");
      cJSON_DeleteItemFromObject(display, "screen");
      cJSON_AddItemToObject(display, "screen", cJSON_Parse(screen));
      char *text = cJSON_PrintUnformatted(doc);
      std::string out = text;
      cJSON_free(text);
      cJSON_Delete(doc);
      return out;
    };
    set_state("Panel_Bri", "70", "Percent", nullptr, 70, true);
    commands.clear();
    remembered.clear();
    int64_t t = 5000000;
    e.idle(t);
    e.set_config(with_screen(R"({"brightness": {"value": 80, "item": "Panel_Bri"}, "idle_brightness": 20,
                                 "idle_after": 30, "night": {"from": "23:00", "to": "06:00"}})"));
    e.on_message(loaded("home"));
    e.on_message(event("home", "swipe", "none"));   // a touch
    rec.out.clear();
    e.idle(t += 1000);
    CHECK(rec.has("dim=70"));                         // openHAB wins over the stored 80
    CHECK(commands.empty());                          // and is not told back
    e.idle(t += 5000);
    CHECK(remembered.size() == 1 && remembered[0] == std::make_pair(std::string("brightness"), 70));
    e.idle(t += 24000);                               // 30 s without a touch: idle
    CHECK(rec.has("dim=20") && e.brightness() == 20 && !e.asleep());
    e.on_message(event("home", "swipe", "none"));
    e.idle(t += 100);
    CHECK(e.brightness() == 70);
    // a touch on a button that ends with a swipe "none" (the display may report both): the button still acts
    e.release_wait(200);
    e.idle(t += 31000);
    CHECK(e.brightness() == 20);
    e.on_message(event("home", "short1", "release"));
    e.on_message(event("home", "swipe", "none"));
    e.idle(t += 250);
    CHECK(e.current() != "home" && e.brightness() == 70);
    e.release_wait(0);
    e.on_message(event(e.current() == "settings" ? "settings" : "buttons", "close", "release"));
    e.on_message(loaded("home"));
    CHECK(e.current() == "home");
    // openHAB changes it
    set_state("Panel_Bri", "55", "Percent", nullptr, 55, true);
    e.on_state("Panel_Bri");
    e.idle(t += 100);
    CHECK(e.brightness() == 55);
    // the web interface changes it: it goes to the item
    e.set_config(with_screen(R"({"brightness": {"value": 90, "item": "Panel_Bri"}, "idle_brightness": 20,
                                 "idle_after": 30, "night": {"from": "23:00", "to": "06:00"}})"));
    CHECK(!commands.empty() && commands.back() == std::make_pair(std::string("Panel_Bri"), std::string("90")));
    e.idle(t += 100);
    CHECK(e.brightness() == 90);
    // idle at 0 %: off, as at night -- the black page; a touch on it presses nothing and opens home
    e.set_config(with_screen(R"({"idle_brightness": 0, "idle_after": 30})"));
    e.on_message(event("home", "swipe", "none"));
    e.idle(t += 100);
    rec.out.clear();
    e.idle(t += 30000);
    CHECK(e.asleep() && rec.has("dim=0") && rec.has(page_cmd("blank")));
    e.on_message(loaded("blank"));
    commands.clear();
    e.on_message(event("home", "short1", "release"));   // a press from the page before: nothing
    CHECK(commands.empty() && e.current() == "home");
    e.on_message(event("blank", "wake", "release"));
    rec.out.clear();
    e.idle(t += 100);
    CHECK(!e.asleep() && rec.has(page_cmd("home")) && rec.has("dim=85"));
    e.on_message(loaded("home"));
    // the night by the clock: off once idle, though idle_brightness is not 0
    e.set_config(with_screen(R"({"idle_after": 30, "night": {"from": "23:00", "to": "06:00"}})"));
    struct tm night = {};
    night.tm_year = 126; night.tm_mon = 9; night.tm_mday = 5; night.tm_hour = 23; night.tm_min = 30; night.tm_isdst = -1;
    e.tick(mktime(&night));
    e.on_message(event("home", "swipe", "none"));
    e.idle(t += 100);
    CHECK(!e.asleep() && e.brightness() == 85);        // in use: as bright as by day
    e.idle(t += 30000);
    CHECK(e.asleep() && e.brightness() == 0);
    e.on_message(loaded("blank"));
    e.idle(t += 100);
    CHECK(e.asleep());                                 // the black page loading is no touch: it stays off
    e.idle(t += 60000);
    CHECK(e.asleep());
    e.hardware_button(0);
    e.idle(t += 100);
    CHECK(e.asleep() && e.brightness() == 0);          // a front button switches, the screen stays off
    e.hardware_button(0);                              // (the relay back as it was)
    e.idle(t += 100);
    e.on_message(event("blank", "wake", "release"));
    e.idle(t += 100);
    CHECK(!e.asleep() && e.brightness() == 85);
    e.on_message(loaded("home"));
    struct tm day = night;
    day.tm_hour = 12;
    e.tick(mktime(&day));
    e.idle(t += 30000);
    CHECK(!e.asleep() && e.brightness() == 60);        // by day: the idle brightness (default 60)
    // the night by an item instead
    set_state("Panel_Night", "ON", "OnOff");
    e.set_config(with_screen(R"({"idle_after": 30, "night": {"item": "Panel_Night"}})"));
    e.on_message(event("home", "swipe", "none"));
    e.idle(t += 100);
    e.idle(t += 30000);
    CHECK(e.asleep());
    e.on_message(loaded("blank"));
    set_state("Panel_Night", "OFF", "OnOff");
    e.on_message(event("blank", "wake", "release"));
    e.idle(t += 100);
    e.on_message(loaded("home"));
    e.idle(t += 30000);
    CHECK(!e.asleep() && e.brightness() == 60);

    // display.screen.wake: the item ON (a motion sensor) wakes the screen and holds it on, at night too, as bright as
    // in use; idle_after counts from when it goes OFF
    set_state("Hall_Motion", "OFF", "OnOff");
    set_state("Panel_Night", "ON", "OnOff");
    e.set_config(with_screen(R"({"idle_after": 30, "night": {"item": "Panel_Night"}, "wake": {"item": "Hall_Motion"}})"));
    e.on_message(event("home", "swipe", "none"));
    e.idle(t += 100);
    e.idle(t += 30000);
    CHECK(e.asleep());
    e.on_message(loaded("blank"));
    rec.out.clear();
    set_state("Hall_Motion", "ON", "OnOff");
    e.on_state("Hall_Motion");
    e.idle(t += 100);
    CHECK(!e.asleep() && e.brightness() == 85 && rec.has(page_cmd("home")));
    e.on_message(loaded("home"));
    e.idle(t += 600000);
    CHECK(!e.asleep() && e.brightness() == 85);        // ten minutes of motion: on all the while
    set_state("Hall_Motion", "OFF", "OnOff");
    e.on_state("Hall_Motion");
    e.idle(t += 100);
    e.idle(t += 29000);
    CHECK(!e.asleep());                                // counted from the OFF
    e.idle(t += 1500);
    CHECK(e.asleep());
    e.on_message(loaded("blank"));
    set_state("Panel_Night", "OFF", "OnOff");
    set_state("Hall_Motion", "OPEN", "OpenClosed");    // a contact's OPEN wakes it as well
    e.idle(t += 100);
    CHECK(!e.asleep());
    e.on_message(loaded("home"));
    set_state("Hall_Motion", "CLOSED", "OpenClosed");
    e.idle(t += 100);
    e.set_config(with_screen(R"({"idle_after": 30})"));

    // display.notifications.wake_and_keep_on: a warning wakes nothing, an alert wakes the screen and keeps it on
    // until its card is closed
    {
      cJSON *doc = cJSON_Parse(with_screen(R"({"idle_brightness": 0, "idle_after": 30})").c_str());
      cJSON_AddItemToObject(cJSON_GetObjectItem(doc, "display"), "notifications",
                            cJSON_Parse(R"({"item": "Panel_Notify", "wake_and_keep_on": "alert"})"));
      char *text = cJSON_PrintUnformatted(doc);
      e.set_config(text);
      cJSON_free(text);
      cJSON_Delete(doc);
    }
    set_state("Panel_Notify", "", "String");
    e.on_state("Panel_Notify");                        // the state at the start
    e.on_message(event("home", "swipe", "none"));
    e.idle(t += 100);
    e.idle(t += 30000);
    CHECK(e.asleep());
    e.on_message(loaded("blank"));
    set_state("Panel_Notify", "warning|Fridge|The door is open", "String");
    e.on_state("Panel_Notify");
    e.idle(t += 100);
    CHECK(e.asleep());                                 // below the level: the screen stays off
    set_state("Panel_Notify", "alert|Water|A leak under the sink", "String");
    e.on_state("Panel_Notify");
    e.idle(t += 100);
    CHECK(!e.asleep() && e.brightness() == 85);        // woken
    e.on_message(loaded("home"));
    e.idle(t += 600000);
    CHECK(!e.asleep() && e.brightness() == 85);        // ten minutes on: still on, as bright as in use
    {
      nextion::Message touch;
      touch.kind = nextion::Message::Kind::Point;
      touch.press = true;
      e.on_message(touch);
      touch.press = false;
      e.on_message(touch);                             // closed
    }
    e.on_message(loaded("home"));
    e.idle(t += 30000);
    CHECK(e.asleep());                                 // off again as after a touch
    e.on_message(loaded("blank"));
    e.on_message(event("blank", "wake", "release"));
    e.idle(t += 100);
    e.on_message(loaded("home"));

    // display.open_page: a page id on the item opens that page, the item set to NULL after
    {
      cJSON *doc = cJSON_Parse(with_screen(R"({"idle_brightness": 0, "idle_after": 30})").c_str());
      cJSON_AddItemToObject(cJSON_GetObjectItem(doc, "display"), "open_page", cJSON_Parse(R"({"item": "Panel_Page"})"));
      char *json = cJSON_PrintUnformatted(doc);
      set_state("Panel_Page", "radio", "String");
      updates.clear();
      e.set_config(json);
      cJSON_free(json);
      cJSON_Delete(doc);
    }
    e.on_message(event("home", "swipe", "none"));
    e.idle(t += 100);
    e.on_state("Panel_Page");                          // the state at the start: missed, cleared and not opened
    CHECK(e.current() == "home" && updates.size() == 1 &&
          updates.back() == std::make_pair(std::string("Panel_Page"), std::string("NULL")));
    set_state("Panel_Page", "NULL", "UnDef");
    e.on_state("Panel_Page");                          // its own reset: nothing
    CHECK(updates.size() == 1);
    set_state("Panel_Page", "plants-covers", "String");
    rec.out.clear();
    e.on_state("Panel_Page");
    CHECK(e.current() == "plants-covers" && rec.has(page_cmd("buttons")) && updates.size() == 2 &&
          updates.back().second == "NULL");
    e.on_message(loaded("buttons"));
    e.on_message(event("buttons", "close", "release"));
    CHECK(e.current() == "home");                      // the close cross: the start page, not where it came from
    e.on_message(loaded("home"));
    set_state("Panel_Page", "no-such-page", "String");
    e.on_state("Panel_Page");                          // a page it does not know: nothing, and left as it is
    CHECK(e.current() == "home" && updates.size() == 2);
    set_state("Panel_Page", "@cover", "String");
    e.on_state("Panel_Page");
    CHECK(e.current() == "home" && updates.size() == 2);
    e.idle(t += 30000);                                // off: the page asked for wakes the screen on it
    CHECK(e.asleep());
    e.on_message(loaded("blank"));
    rec.out.clear();
    set_state("Panel_Page", "lights", "String");
    e.on_state("Panel_Page");
    e.idle(t += 100);
    CHECK(!e.asleep() && e.current() == "lights" && rec.has(page_cmd("buttons")) && e.brightness() == 85 &&
          updates.size() == 3);
    e.on_message(loaded("buttons"));
    set_state("Panel_Page", "NULL", "UnDef");
    e.on_state("Panel_Page");
    set_state("Panel_Page", "home", "String");
    e.on_state("Panel_Page");
    CHECK(e.current() == "home" && updates.size() == 4);
    e.on_message(loaded("home"));

    // display.current_page: each page that opens sent to the item as a command; drawn again or off, nothing
    {
      cJSON *doc = cJSON_Parse(with_screen(R"({"idle_brightness": 0, "idle_after": 30})").c_str());
      cJSON *d = cJSON_GetObjectItem(doc, "display");
      cJSON_AddItemToObject(d, "open_page", cJSON_Parse(R"({"item": "Panel_Page"})"));
      cJSON_AddItemToObject(d, "current_page", cJSON_Parse(R"({"item": "Panel_Shown"})"));
      char *json = cJSON_PrintUnformatted(doc);
      const std::string config = json;
      cJSON_free(json);
      cJSON_Delete(doc);
      const auto shown = [&] {
        std::vector<std::string> v;
        for (const auto &c : commands)
          if (c.first == "Panel_Shown")
            v.push_back(c.second);
        return v;
      };
      PanelStatus up = st;
      up.openhab = true;                               // commands only go out with openHAB there
      e.set_status(up);
      commands.clear();
      e.set_config(config);
      e.idle(t += 100);
      CHECK(shown().empty());                          // home drawn again for the configuration: not sent
      set_state("Panel_Page", "plants-covers", "String");
      e.on_state("Panel_Page");
      CHECK((shown() == std::vector<std::string>{"plants-covers"}));
      e.on_message(loaded("buttons"));
      e.on_message(event("buttons", "close", "release"));
      e.on_message(loaded("home"));
      CHECK((shown() == std::vector<std::string>{"plants-covers", "home"}));
      e.set_config(config);                            // saved again: the same page, not sent
      e.idle(t += 100);
      CHECK(shown().size() == 2);
      e.idle(t += 30000);                              // off: nothing
      CHECK(e.asleep() && shown().size() == 2);
      e.on_message(loaded("blank"));
      e.on_message(event("blank", "wake", "release"));
      e.idle(t += 100);
      CHECK(!e.asleep() && (shown() == std::vector<std::string>{"plants-covers", "home", "home"}));   // woken: again
      e.on_message(loaded("home"));
      e.set_status(st);
    }

    // a notification and the screen off (wake_and_keep_on not set: never): it stays off; woken, the card comes once
    // the page is there; only a touch on it (not the one that woke the screen) sends NULL
    {
      cJSON *doc = cJSON_Parse(with_screen(R"({"idle_brightness": 0, "idle_after": 30})").c_str());
      cJSON_AddItemToObject(cJSON_GetObjectItem(doc, "display"), "notifications", cJSON_Parse(R"({"item": "Panel_Note"})"));
      char *json = cJSON_PrintUnformatted(doc);
      e.set_config(json);
      cJSON_free(json);
      cJSON_Delete(doc);
      set_state("Panel_Note", "NULL", "UnDef");
      e.on_state("Panel_Note");                        // seen once: what comes now is new
      e.idle(t += 31000);
      CHECK(e.asleep());
      e.on_message(loaded("blank"));
      rec.out.clear();
      updates.clear();
      set_state("Panel_Note", "alert|Fridge|The fridge door is open", "String");
      e.on_state("Panel_Note");
      e.idle(t += 100);
      CHECK(e.asleep() && !rec.has_prefix("xstr"));   // not woken, nothing drawn on the black page
      rec.out.clear();
      // the touch that wakes, as the display reports it: the finger down (the screen wakes at once, the card comes
      // before the finger lifts), then up -- no dismissal
      nextion::Message tap;
      tap.kind = nextion::Message::Kind::Point;
      tap.press = true;
      e.on_message(tap);
      e.idle(t += 100);
      e.on_message(loaded("home"));
      CHECK(!e.asleep() && rec.has_prefix("xstr "));
      tap.press = false;
      e.on_message(tap);
      CHECK(updates.empty() && !rec.has("sendxy=0"));
      // off again; this time as the black page reports with sendxy off: only its own "wake" when the finger lifts
      e.idle(t += 31000);
      CHECK(e.asleep());
      e.on_message(loaded("blank"));
      rec.out.clear();
      e.on_message(event("blank", "wake", "release"));
      e.idle(t += 100);
      e.on_message(loaded("home"));
      CHECK(!e.asleep() && rec.has_prefix("xstr ") && updates.empty());
      tap.press = true;                                  // a touch of its own: closes it
      e.on_message(tap);
      tap.press = false;
      e.on_message(tap);
      CHECK(updates.size() == 1 && updates.back() == std::make_pair(std::string("Panel_Note"), std::string("NULL")));
      e.on_message(loaded("home"));
    }

    e.set_config(read("../shared/test/office.json"));
    e.on_message(event("home", "swipe", "none"));
    e.idle(t += 100);
  }

  {  // the boot page stays a few seconds once shown, even when the panel is ready sooner -- so it can be read
    Recorder r3;
    Engine b(r3, cb);
    CHECK(b.load_design(read("boards/nspanel/nextion/display-manifest-eu.json").c_str(), read("../shared/design/weather-icons.json").c_str()));
    b.set_config(read("../shared/test/office.json"));
    b.idle(10000);
    b.on_message(loaded("boot"));
    b.idle(11000);
    r3.out.clear();
    b.start();                              // ready after 1 s: home waits
    CHECK(!r3.has(page_cmd("home")));
    b.idle(12900);
    CHECK(!r3.has(page_cmd("home")));
    b.idle(13000);                          // 3 s since the boot page showed
    CHECK(r3.has(page_cmd("home")));
    if (g_failures) r3.dump();
  }

  {  // the settings page (the example is German): reached like any page; its sliders set display.screen
     // like the web interface
    static int restarts = 0;
    Callbacks cb2 = cb;
    cb2.restart = [] { restarts++; };
    std::vector<std::pair<std::string, int>> kept;
    cb2.remember = [&](const std::string &key, int value) { kept.push_back({key, value}); };
    std::vector<std::pair<std::string, std::string>> sent;
    cb2.command = [&](const std::string &item, const std::string &cmd) { sent.push_back({item, cmd}); };
    Recorder r2;
    Engine s(r2, cb2);
    s.release_wait(0);   // releases act at once (the swipe check: its own test)
    CHECK(s.load_design(read("boards/nspanel/nextion/display-manifest-eu.json").c_str(), read("../shared/design/weather-icons.json").c_str()));
    {  // the built-in settings page: not in the swipe row (no page dots) -- reached from home's first shortcut
      cJSON *doc = cJSON_Parse(read("../shared/test/office.json").c_str());
      cJSON_ReplaceItemInObject(doc, "swipe", cJSON_Parse(R"(["settings"])"));
      cJSON *shortcut = cJSON_GetArrayItem(cJSON_GetObjectItem(cJSON_GetObjectItem(doc, "home"), "shortcuts"), 0);
      cJSON_DeleteItemFromObject(shortcut, "open");
      cJSON_AddStringToObject(shortcut, "open", "settings");
      char *text = cJSON_PrintUnformatted(doc);
      s.set_config(text);
      cJSON_free(text);
      cJSON_Delete(doc);
    }
    s.start();
    s.on_message(loaded("home"));
    int64_t t = 1000;
    s.idle(t);
    s.on_message(event("home", "settings", "release"));   // home's gear does nothing (any more)
    CHECK(s.current() == "home");
    s.on_message(event("home", "swipe", "left"));   // "settings" in the row is skipped: no page to go to
    CHECK(s.current() == "home");
    s.on_message(event("home", "short1", "release"));
    CHECK(s.current() == "settings" && r2.has(page_cmd("settings")));
    r2.out.clear();
    s.on_message(loaded("settings"));
    CHECK(r2.has("title.txt=\"Einstellungen\"") && r2.has("set1_slider.val=85") && r2.has("set1_value.txt=\"85 %\""));
    CHECK(r2.has("set3_slider.val=3") && r2.has("set3_value.txt=\"1 min\"") && r2.has("restart.txt=\"Neu starten\""));
    nextion::Message v;
    v.kind = nextion::Message::Kind::Value;
    v.name = "set0";
    v.value = 40;
    s.on_message(v);
    s.idle(t += 100);
    CHECK(s.brightness() == 40 && r2.has("set1_value.txt=\"40 %\""));
    v.name = "set2"; v.value = 0;
    s.on_message(v);
    CHECK(r2.has("set3_value.txt=\"nie\""));
    s.idle(t += 5000);
    CHECK(kept.size() == 2 && sent.empty());   // kept; no items linked, nothing sent
    // restart: the first tap asks again, the second restarts
    s.on_message(event("settings", "restart", "release"));
    CHECK(restarts == 0 && r2.has("restart.txt=\"Zum Neustart nochmal tippen\""));
    s.idle(t += 1000);
    s.on_message(event("settings", "restart", "release"));
    CHECK(restarts == 1);
    // while the display is away (an upload), nothing is sent: a command in the data breaks it
    s.display_away();
    r2.out.clear();
    s.idle(t += 600000);
    CHECK(!r2.has_prefix("dim="));
  }

  {  // a swipe to the next page with fading (page_fade): the light down in steps, the page, then up again
    Recorder r5;
    Engine g(r5, cb);
    g.release_wait(0);
    CHECK(g.load_design(read("boards/nspanel/nextion/display-manifest-eu.json").c_str(),
                        read("../shared/design/weather-icons.json").c_str()));
    std::string fading = read("../shared/test/office.json");
    fading.replace(fading.find("\"display\": {"), 12, "\"display\": {\"page_fade\": 80, ");   // 4 steps of 20 ms
    g.set_config(fading);
    g.tick(1791196439);
    g.start();
    g.on_message(loaded("home"));
    int64_t t = 100000;
    g.idle(t);                           // the brightness in use
    const int full = g.brightness();
    CHECK(full > 0);
    r5.out.clear();
    g.clock(t);
    g.on_message(event("home", "swipe", "left"));
    CHECK(r5.has("dim=" + std::to_string(full * 3 / 4)) && !r5.has_prefix("page "));   // the first step at once
    for (int k = 0; k < 3; k++)
      g.idle(t += 20);
    CHECK(r5.has("dim=0") && r5.has_prefix("page ") && g.pending());   // dark: the page
    const std::string page = r5.with_prefix("page ");
    r5.out.clear();
    std::string loaded_name;   // the design page that command shows
    for (const char *name : {"buttons", "entities", "cover", "light", "media", "weather", "qr", "home"})
      if (page_cmd(name) == page)
        loaded_name = name;
    CHECK(!loaded_name.empty());
    g.on_message(loaded(loaded_name));
    for (int k = 0; k < 4; k++)
      g.idle(t += 20);
    // up again to the brightness in use (the swipe was a touch: no longer the idle one), done
    CHECK(r5.has("dim=" + std::to_string(g.brightness())) && g.brightness() >= full && !g.pending());
  }

  {  // the thermostat page: the temperature, the target, heating; minus / plus, the ring and a mode send commands
    cJSON *doc = cJSON_Parse(read("../shared/test/office.json").c_str());
    cJSON_AddItemToArray(cJSON_GetObjectItem(doc, "pages"), cJSON_Parse(R"({"id": "thermo", "type": "thermostat",
        "title": "Kitchen", "item": "Kitchen_Setpoint", "current": {"item": "Kitchen_Temperature"},
        "heating": {"item": "Kitchen_Heating"},
        "mode": {"item": "Kitchen_Mode", "value_style": [{"equals": "auto", "locked": true}]},
        "modes": [{"label": "Auto", "value": "auto"}, {"label": "Manual", "value": "manual"},
                  {"label": "Off", "value": "off"}]})"));
    cJSON *lights = nullptr;   // its first tile opens it
    for (cJSON *pg = cJSON_GetObjectItem(doc, "pages")->child; pg; pg = pg->next)
      if (std::string(cJSON_GetStringValue(cJSON_GetObjectItem(pg, "id"))) == "lights")
        lights = pg;
    cJSON_ReplaceItemInArray(cJSON_GetObjectItem(lights, "buttons"), 0,
                             cJSON_Parse(R"({"label": "Heat", "icon": "thermostat", "open": "thermo"})"));
    char *text = cJSON_PrintUnformatted(doc);
    e.set_config(text);
    cJSON_free(text);
    cJSON_Delete(doc);
    set_state("Kitchen_Setpoint", "21 °C", "Quantity", nullptr, 21, true);
    g_states["Kitchen_Setpoint"].unit = "°C";
    set_state("Kitchen_Temperature", "20.54 °C", "Quantity", nullptr, 20.54, true);
    set_state("Kitchen_Heating", "ON", "OnOff");
    set_state("Kitchen_Mode", "manual", "String");
    limits["Kitchen_Setpoint"] = appoh::Limits{true, true, true, 10, 30, 0.5};
    e.on_message(loaded("home"));
    e.on_message(event("home", "swipe", "left"));
    e.on_message(loaded("buttons"));
    e.on_message(event("buttons", "tile1", "release"));
    CHECK(e.current() == "thermo");
    rec.out.clear();
    e.on_message(loaded("thermostat"));
    CHECK(rec.has("title.txt=\"Kitchen\"") && rec.has("now.txt=\" 20,5°\"") && rec.has("target.txt=\"Ziel 21,0 °C\""));
    CHECK(!rec.has_prefix("now.font="));   // the page's own font
    const bool heats = std::any_of(rec.out.begin(), rec.out.end(), [](const std::string &c) {
      return c.rfind("xstr ", 0) == 0 && c.find("\"heizt\"") != std::string::npos; });
    CHECK(heats && rec.has("vis m31_hs,1") && !rec.has("vis m41_hs,1"));   // heating: its icon and word drawn
    CHECK(rec.has_prefix("cirs ") && rec.has_prefix("xstr "));   // the ring, the pills
    e.on_message(event("thermostat", "plus", "release"));
    CHECK(commands.back() == std::make_pair(std::string("Kitchen_Setpoint"), std::string("21.5 °C")));
    CHECK(rec.has("target.txt=\"Ziel 21,5 °C\""));                                 // shown at once
    e.on_message(value("tdrw", 225 * 1000 + 160));                                     // inside the ring: nothing
    CHECK(commands.back().second == "21.5 °C");
    e.on_message(value("tdrw", 225 * 1000 + 48));                                      // its top: the middle, 20
    CHECK(rec.has("target.txt=\"Ziel 20,0 °C\"") && commands.back().second == "21.5 °C");
    e.on_message(value("tdru", 225 * 1000 + 48));
    CHECK(commands.back().second == "20 °C");
    // a swipe over the ring: along its top first (still the ring), then on sideways off it -- the target as it was,
    // nothing sent
    const size_t sent = commands.size();
    e.on_message(value("tdrw", 225 * 1000 + 48));
    e.on_message(value("tdrw", 245 * 1000 + 50));
    rec.out.clear();
    e.on_message(value("tdrw", 330 * 1000 + 52));
    e.on_message(value("tdru", 335 * 1000 + 52));
    CHECK(commands.size() == sent && rec.has("target.txt=\"Ziel 20,0 °C\""));
    e.on_message(event("thermostat", "mode3", "release"));
    CHECK(commands.back() == std::make_pair(std::string("Kitchen_Mode"), std::string("off")));
    // a mode whose rule locks the target: no minus and plus, the ring not to be dragged and without its knob (a disc
    // of 11 px, its beads 7)
    const auto knob = [&] {
      return std::any_of(rec.out.begin(), rec.out.end(), [](const std::string &c) {
        int x = 0, y = 0, r = 0;
        return std::sscanf(c.c_str(), "cirs %d,%d,%d,", &x, &y, &r) == 3 && r == 11; });
    };
    set_state("Kitchen_Mode", "auto", "String");
    rec.out.clear();
    e.on_state("Kitchen_Mode");
    CHECK(rec.has("vis minus,0") && rec.has("vis plus_hs,0") && rec.has_prefix("picq ") && !knob());
    const size_t before = commands.size();
    e.on_message(event("thermostat", "plus", "release"));
    e.on_message(value("tdru", 225 * 1000 + 48));
    CHECK(commands.size() == before);
    set_state("Kitchen_Mode", "manual", "String");
    rec.out.clear();
    e.on_state("Kitchen_Mode");
    CHECK(rec.has("vis minus,1") && rec.has("vis plus_hs,1") && knob());
    e.on_message(event("thermostat", "close", "release"));
    e.set_config(read("../shared/test/office.json"));
  }

  {  // a thermostat's on / off ("switch"): a pill; off, "off" for the target, no minus and plus, the ring not dragged
    cJSON *doc = cJSON_Parse(read("../shared/test/office.json").c_str());
    cJSON_AddItemToArray(cJSON_GetObjectItem(doc, "pages"), cJSON_Parse(R"({"id": "thermo", "type": "thermostat",
        "title": "Heat pump", "item": "Hp_Setpoint", "heating": {"item": "Hp_Heating"},
        "switch": {"item": "Hp_Power", "locked": true}})"));
    cJSON *lights = nullptr;
    for (cJSON *pg = cJSON_GetObjectItem(doc, "pages")->child; pg; pg = pg->next)
      if (std::string(cJSON_GetStringValue(cJSON_GetObjectItem(pg, "id"))) == "lights")
        lights = pg;
    cJSON_ReplaceItemInArray(cJSON_GetObjectItem(lights, "buttons"), 0,
                             cJSON_Parse(R"({"label": "Heat", "icon": "thermostat", "open": "thermo"})"));
    char *text = cJSON_PrintUnformatted(doc);
    e.set_config(text);
    cJSON_free(text);
    cJSON_Delete(doc);
    set_state("Hp_Setpoint", "21", "Decimal", nullptr, 21, true);
    set_state("Hp_Heating", "ON", "OnOff");
    set_state("Hp_Power", "ON", "OnOff");
    e.on_message(loaded("home"));
    e.on_message(event("home", "swipe", "left"));
    e.on_message(loaded("buttons"));
    e.on_message(event("buttons", "tile1", "release"));
    rec.out.clear();
    e.on_message(loaded("thermostat"));
    const auto drawn = [&](const std::string &word) {
      return std::any_of(rec.out.begin(), rec.out.end(), [&](const std::string &c) {
        return c.rfind("xstr ", 0) == 0 && c.find("\"" + word + "\"") != std::string::npos; });
    };
    CHECK(rec.has("vis power_hs,1") && drawn("An") && drawn("heizt"));   // its pill, on
    e.on_message(event("thermostat", "power", "release"));
    CHECK(commands.back() == std::make_pair(std::string("Hp_Power"), std::string("OFF")));
    set_state("Hp_Power", "OFF", "OnOff");
    rec.out.clear();
    e.on_state("Hp_Power");
    CHECK(drawn("Aus") && rec.has("target.txt=\"Aus\"") && rec.has("vis minus,0") && !drawn("heizt"));
    const size_t before = commands.size();
    e.on_message(event("thermostat", "plus", "release"));
    e.on_message(value("tdru", 225 * 1000 + 48));
    CHECK(commands.size() == before);                              // the target not set while off
    e.on_message(event("thermostat", "power", "release"));
    CHECK(commands.back() == std::make_pair(std::string("Hp_Power"), std::string("ON")));
    e.on_message(event("thermostat", "close", "release"));
    // without "locked": off is only its pill -- the target, minus and plus stay
    cJSON *doc2 = cJSON_Parse(read("../shared/test/office.json").c_str());
    cJSON_AddItemToArray(cJSON_GetObjectItem(doc2, "pages"), cJSON_Parse(R"({"id": "thermo", "type": "thermostat",
        "title": "Heat pump", "item": "Hp_Setpoint", "switch": {"item": "Hp_Power", "label": "Boost", "icon": "fire"}})"));
    for (cJSON *pg = cJSON_GetObjectItem(doc2, "pages")->child; pg; pg = pg->next)
      if (std::string(cJSON_GetStringValue(cJSON_GetObjectItem(pg, "id"))) == "lights")
        cJSON_ReplaceItemInArray(cJSON_GetObjectItem(pg, "buttons"), 0,
                                 cJSON_Parse(R"({"label": "Heat", "icon": "thermostat", "open": "thermo"})"));
    text = cJSON_PrintUnformatted(doc2);
    e.set_config(text);
    cJSON_free(text);
    cJSON_Delete(doc2);
    e.on_message(loaded("home"));
    e.on_message(event("home", "swipe", "left"));
    e.on_message(loaded("buttons"));
    e.on_message(event("buttons", "tile1", "release"));
    rec.out.clear();
    e.on_message(loaded("thermostat"));
    CHECK(drawn("Boost") && !drawn("Aus") && rec.has_prefix("target.txt=\"Ziel") && !rec.has("vis minus,0"));   // its label
    const size_t sent2 = commands.size();
    e.on_message(event("thermostat", "plus", "release"));
    CHECK(commands.size() == sent2 + 1 && commands.back().first == "Hp_Setpoint");
    e.on_message(event("thermostat", "close", "release"));
    e.set_config(read("../shared/test/office.json"));
  }

  {  // a thermostat's "unit": instead of the degree sign and the item's; too wide for the large font, in the next one
    cJSON *doc = cJSON_Parse(read("../shared/test/office.json").c_str());
    cJSON_AddItemToArray(cJSON_GetObjectItem(doc, "pages"), cJSON_Parse(R"({"id": "thermo", "type": "thermostat",
        "title": "Humidity", "item": "Dry_Setpoint", "current": {"item": "Dry_Now"}, "unit": "%"})"));
    for (cJSON *pg = cJSON_GetObjectItem(doc, "pages")->child; pg; pg = pg->next)
      if (std::string(cJSON_GetStringValue(cJSON_GetObjectItem(pg, "id"))) == "lights")
        cJSON_ReplaceItemInArray(cJSON_GetObjectItem(pg, "buttons"), 0,
                                 cJSON_Parse(R"({"label": "Dry", "icon": "thermostat", "open": "thermo"})"));
    char *text = cJSON_PrintUnformatted(doc);
    e.set_config(text);
    cJSON_free(text);
    cJSON_Delete(doc);
    set_state("Dry_Setpoint", "55", "Decimal", nullptr, 55, true);
    set_state("Dry_Now", "56.7", "Decimal", nullptr, 56.7, true);
    limits["Dry_Setpoint"] = appoh::Limits{true, true, true, 30, 80, 1};
    e.on_message(loaded("home"));
    e.on_message(event("home", "swipe", "left"));
    e.on_message(loaded("buttons"));
    e.on_message(event("buttons", "tile1", "release"));
    rec.out.clear();
    e.on_message(loaded("thermostat"));
    CHECK(rec.has("now.font=5") && rec.has("now.txt=\"56,7%\"") && rec.has("target.txt=\"Ziel 55 %\""));
    rec.out.clear();
    set_state("Dry_Now", "5.2", "Decimal", nullptr, 5.2, true);
    e.on_state("Dry_Now");
    CHECK(rec.has("now.font=6") && rec.has("now.txt=\"5,2%\""));   // it fits again: back in the page's font
    e.on_message(event("thermostat", "close", "release"));
    e.set_config(read("../shared/test/office.json"));
  }

  {  // the keypad page: the state over the code, the buttons; a button sends the code typed in its command, one
     // wanting a code says so without, a state that does not follow is "not accepted", a result item's new state shows
    cJSON *doc = cJSON_Parse(read("../shared/test/office.json").c_str());
    cJSON_AddItemToArray(cJSON_GetObjectItem(doc, "pages"), cJSON_Parse(R"({"id": "alarm", "type": "keypad",
        "title": "Alarm", "item": "Alarm_Command", "length": 4, "result": {"item": "Alarm_Message"},
        "state": {"item": "Alarm_State", "value_style": [
            {"equals": "DISARMED", "format": "Disarmed", "icon": "shield-off", "color": "green"},
            {"equals": "ARMED_AWAY", "format": "Armed away", "icon": "shield-lock", "color": "red"}]},
        "buttons": [{"label": "Away", "icon": "shield-lock", "command": "ARM_AWAY {code}", "when": "ARMED_AWAY"},
                    {"label": "Off", "icon": "shield-off", "command": "DISARM {code}", "when": "DISARMED"},
                    {"label": "Home", "item": "Alarm_Home", "command": "ON", "code": false}]})"));
    cJSON *lights = nullptr;   // its first tile opens it
    for (cJSON *pg = cJSON_GetObjectItem(doc, "pages")->child; pg; pg = pg->next)
      if (std::string(cJSON_GetStringValue(cJSON_GetObjectItem(pg, "id"))) == "lights")
        lights = pg;
    cJSON_ReplaceItemInArray(cJSON_GetObjectItem(lights, "buttons"), 0,
                             cJSON_Parse(R"({"label": "Alarm", "icon": "shield", "open": "alarm"})"));
    char *text = cJSON_PrintUnformatted(doc);
    e.set_config(text);
    cJSON_free(text);
    cJSON_Delete(doc);
    set_state("Alarm_State", "DISARMED", "String");
    set_state("Alarm_Message", "", "String");
    e.idle(30000000);
    e.on_message(loaded("home"));
    e.on_message(event("home", "swipe", "left"));
    e.on_message(loaded("buttons"));
    e.on_message(event("buttons", "tile1", "release"));
    CHECK(e.current() == "alarm");
    rec.out.clear();
    e.on_message(loaded("keypad"));
    CHECK(rec.has("title.txt=\"Alarm\"") && rec.has("places.val=4") && rec.has("longest.val=4"));
    CHECK(rec.has("vis b31_hs,1") && rec.has("vis b33_hs,1") && !rec.has("vis b41_hs,1"));   // the set of three
    CHECK(rec.has("vis k10i,1") && rec.has("k12.txt=\"C\""));                             // backspace, 0, C
    const auto drawn = [&](const std::string &word, int colour) {
      return std::any_of(rec.out.begin(), rec.out.end(), [&](const std::string &c) {
        return c.rfind("xstr ", 0) == 0 && c.find("\"" + word + "\"") != std::string::npos &&
               c.find("," + std::to_string(colour) + ",") != std::string::npos; });
    };
    CHECK(drawn("Disarmed", 21920) && drawn("Away", 52857));   // the state in green; a pill not lit
    e.on_message(event("keypad", "key", "press"));
    e.on_message(event("keypad", "button1", "1234"));
    CHECK(commands.back() == std::make_pair(std::string("Alarm_Command"), std::string("ARM_AWAY 1234")));
    CHECK(rec.has("message.txt=\"Gesendet\"") && rec.has("vis message,1"));
    const size_t sent = commands.size();
    e.on_message(event("keypad", "button2", ""));                 // no code: it asks for one
    CHECK(commands.size() == sent && rec.has("message.txt=\"Code eingeben\""));
    e.on_message(event("keypad", "button3", ""));                 // one without a code, to its own item
    CHECK(commands.back() == std::make_pair(std::string("Alarm_Home"), std::string("ON")));
    e.on_message(event("keypad", "button1", "1111"));
    rec.out.clear();
    e.idle(30000000 + 7000);                                      // the state is still DISARMED: not accepted
    CHECK(rec.has("message.txt=\"Nicht angenommen\""));
    e.on_message(event("keypad", "button1", "1234"));
    set_state("Alarm_State", "ARMED_AWAY", "String");
    rec.out.clear();
    e.on_state("Alarm_State");
    CHECK(drawn("Armed away", 63488));                            // red now
    e.idle(30000000 + 8000);
    CHECK(!rec.has("message.txt=\"Nicht angenommen\""));          // it followed
    e.on_message(event("keypad", "button2", "4321"));
    set_state("Alarm_Message", "Window open", "String");
    rec.out.clear();
    e.idle(30000000 + 9000);
    CHECK(rec.has("message.txt=\"Window open\""));                // the result item's word
    CHECK(rec.has_suffix_of("fill ", ",10597"));                  // ... and the button no longer lit
    e.on_message(event("keypad", "key", "release"));             // a key at 39 s, then none
    rec.out.clear();
    e.idle(30000000 + 9000 + 19000);
    CHECK(!rec.has("code.txt=\"\""));
    e.idle(30000000 + 9000 + 20000);                              // 20 s without one: the code goes
    CHECK(rec.has("code.txt=\"\""));
    e.on_message(event("keypad", "close", "release"));
    e.set_config(read("../shared/test/office.json"));
  }

  {  // a keypad with "stay": no going back to the start page, neither after home_after nor when the screen wakes
    cJSON *doc = cJSON_Parse(read("../shared/test/office.json").c_str());
    cJSON_AddItemToArray(cJSON_GetObjectItem(doc, "pages"), cJSON_Parse(R"({"id": "alarm", "type": "keypad",
        "title": "Alarm", "item": "Alarm_Command", "stay": true, "buttons": [{"label": "Off", "command": "DISARM {code}"}]})"));
    cJSON_AddItemToObject(cJSON_GetObjectItem(doc, "display"), "screen", cJSON_Parse(R"({"idle_brightness": 0, "idle_after": 120})"));
    for (cJSON *pg = cJSON_GetObjectItem(doc, "pages")->child; pg; pg = pg->next)
      if (std::string(cJSON_GetStringValue(cJSON_GetObjectItem(pg, "id"))) == "lights")
        cJSON_ReplaceItemInArray(cJSON_GetObjectItem(pg, "buttons"), 0,
                                 cJSON_Parse(R"({"label": "Alarm", "icon": "shield", "open": "alarm"})"));
    char *text = cJSON_PrintUnformatted(doc);
    e.set_config(text);
    cJSON_free(text);
    cJSON_Delete(doc);
    int64_t t = 40000000;
    e.idle(t);
    e.on_message(event("blank", "wake", "release"));              // (idle at 0 % long since: off)
    e.idle(t += 100);
    e.on_message(loaded("home"));
    e.on_message(event("home", "swipe", "left"));
    e.on_message(loaded("buttons"));
    e.on_message(event("buttons", "tile1", "release"));
    e.on_message(loaded("keypad"));
    CHECK(e.current() == "alarm");
    e.idle(t += 61000);                                           // past home_after (60 s): it stays
    CHECK(e.current() == "alarm" && !e.asleep());
    e.idle(t += 60000);                                           // off once idle
    CHECK(e.asleep());
    e.on_message(loaded("blank"));
    rec.out.clear();
    e.on_message(event("blank", "wake", "release"));
    e.idle(t += 100);
    CHECK(!e.asleep() && e.current() == "alarm" && rec.has(page_cmd("keypad")));   // woken on it
    e.on_message(loaded("keypad"));
    e.on_message(event("keypad", "close", "release"));            // the close cross still leaves it
    CHECK(e.current() == "lights");
    e.on_message(loaded("buttons"));
    e.set_config(read("../shared/test/office.json"));
    e.on_message(event("buttons", "close", "release"));
    e.on_message(loaded("home"));
  }

  {  // keypad buttons by the state ("show_when"): disarmed the two to arm, armed only "Off" -- the page anew when the
     // set changes, a button's event then meaning the buttons that show
    cJSON *doc = cJSON_Parse(read("../shared/test/office.json").c_str());
    cJSON_AddItemToArray(cJSON_GetObjectItem(doc, "pages"), cJSON_Parse(R"({"id": "alarm", "type": "keypad",
        "title": "Alarm", "item": "Alarm_Command", "state": {"item": "Alarm_State"},
        "buttons": [{"label": "Away", "command": "ARM_AWAY {code}", "show_when": "DISARMED"},
                    {"label": "Home", "command": "ARM_HOME {code}", "show_when": "DISARMED"},
                    {"label": "Off", "command": "DISARM {code}", "show_when": ["ARMED_AWAY", "ARMED_HOME"]}]})"));
    cJSON *lights = nullptr;
    for (cJSON *pg = cJSON_GetObjectItem(doc, "pages")->child; pg; pg = pg->next)
      if (std::string(cJSON_GetStringValue(cJSON_GetObjectItem(pg, "id"))) == "lights")
        lights = pg;
    cJSON_ReplaceItemInArray(cJSON_GetObjectItem(lights, "buttons"), 0,
                             cJSON_Parse(R"({"label": "Alarm", "icon": "shield", "open": "alarm"})"));
    char *text = cJSON_PrintUnformatted(doc);
    e.set_config(text);
    cJSON_free(text);
    cJSON_Delete(doc);
    set_state("Alarm_State", "DISARMED", "String");
    e.idle(40000000);
    e.on_message(loaded("home"));
    e.on_message(event("home", "swipe", "left"));
    e.on_message(loaded("buttons"));
    e.on_message(event("buttons", "tile1", "release"));
    rec.out.clear();
    e.on_message(loaded("keypad"));
    CHECK(rec.has("vis b21_hs,1") && rec.has("vis b22_hs,1") && !rec.has("vis b11_hs,1"));
    e.on_message(event("keypad", "button2", "1234"));
    CHECK(commands.back() == std::make_pair(std::string("Alarm_Command"), std::string("ARM_HOME 1234")));
    set_state("Alarm_State", "ARMED_HOME", "String");
    rec.out.clear();
    e.on_state("Alarm_State");                                    // another set: swapped in place, no page anew
    CHECK(!rec.has_prefix("page ") && rec.has("vis b21_hs,0") && rec.has("vis b22_hs,0") && rec.has("vis b11_hs,1"));
    CHECK(rec.has_prefix("picq ") && rec.has_prefix("fill "));    // the buttons' place back, the new pill
    e.on_message(event("keypad", "button1", "1234"));             // the one that shows: "Off"
    CHECK(commands.back() == std::make_pair(std::string("Alarm_Command"), std::string("DISARM 1234")));
    e.on_message(event("keypad", "close", "release"));
    e.set_config(read("../shared/test/office.json"));
  }

  {  // a keypad toggle button: its own item switched without a code (ON / OFF by its state), lit while that is on
    cJSON *doc = cJSON_Parse(read("../shared/test/office.json").c_str());
    cJSON_AddItemToArray(cJSON_GetObjectItem(doc, "pages"), cJSON_Parse(R"({"id": "alarm", "type": "keypad",
        "title": "Alarm", "item": "Alarm_Command",
        "buttons": [{"label": "Away", "command": "ARM_AWAY {code}"},
                    {"label": "Light", "icon": "lightbulb", "action": "toggle", "item": "Hall_Light"}]})"));
    cJSON *lights = nullptr;
    for (cJSON *pg = cJSON_GetObjectItem(doc, "pages")->child; pg; pg = pg->next)
      if (std::string(cJSON_GetStringValue(cJSON_GetObjectItem(pg, "id"))) == "lights")
        lights = pg;
    cJSON_ReplaceItemInArray(cJSON_GetObjectItem(lights, "buttons"), 0,
                             cJSON_Parse(R"({"label": "Alarm", "icon": "shield", "open": "alarm"})"));
    char *text = cJSON_PrintUnformatted(doc);
    e.set_config(text);
    cJSON_free(text);
    cJSON_Delete(doc);
    set_state("Hall_Light", "OFF", "OnOff");
    e.idle(50000000);
    e.on_message(loaded("home"));
    e.on_message(event("home", "swipe", "left"));
    e.on_message(loaded("buttons"));
    e.on_message(event("buttons", "tile1", "release"));
    rec.out.clear();
    e.on_message(loaded("keypad"));
    const auto lit = [&](const std::string &word) {   // its label drawn white: on the accent
      return std::any_of(rec.out.begin(), rec.out.end(), [&](const std::string &c) {
        return c.rfind("xstr ", 0) == 0 && c.find("\"" + word + "\"") != std::string::npos && c.find(",65535,") != std::string::npos; });
    };
    CHECK(!lit("Light"));
    const size_t sent = commands.size();
    e.on_message(event("keypad", "button2", ""));                 // no code needed
    CHECK(commands.size() == sent + 1 && commands.back() == std::make_pair(std::string("Hall_Light"), std::string("ON")));
    CHECK(!rec.has("message.txt=\"Code eingeben\""));
    set_state("Hall_Light", "ON", "OnOff");
    rec.out.clear();
    e.on_state("Hall_Light");
    CHECK(lit("Light"));                                          // lit by its item
    e.on_message(event("keypad", "button2", "12"));               // a code typed: not sent, the item switched
    CHECK(commands.back() == std::make_pair(std::string("Hall_Light"), std::string("OFF")));
    e.on_message(event("keypad", "close", "release"));
    e.set_config(read("../shared/test/office.json"));
  }

  {  // a swipe row without home: its first page is the start page (no close cross there, "back" goes to it); a list's
     // sheets come before the next page, and swiping back lands on the list's last sheet
    cJSON *doc = cJSON_Parse(read("../shared/test/office.json").c_str());
    cJSON_ReplaceItemInObject(doc, "swipe", cJSON_Parse(R"(["lights", "schedule", "guest-wifi"])"));
    char *text = cJSON_PrintUnformatted(doc);
    rec.out.clear();
    e.set_config(text);
    cJSON_free(text);
    cJSON_Delete(doc);
    CHECK(e.current() == "lights");                               // home was shown: the start page now
    CHECK(rec.has("no_close=1"));                                 // its cross hidden as it loads
    e.on_message(loaded("buttons"));
    CHECK(rec.has("vis close,0") && rec.has("vis close_hs,0"));   // nothing to go back to
    e.on_message(event("buttons", "swipe", "left"));
    CHECK(e.current() == "schedule");
    e.on_message(loaded("entities"));
    // its sheets first (16 rows: more than one), then the next page
    int sheets = 1;
    for (; sheets < 10; sheets++) {
      e.on_message(event("entities", "swipe", "left"));
      if (e.current() != "schedule")
        break;
      e.on_message(loaded("entities"));
    }
    CHECK(sheets > 1 && e.current() == "guest-wifi");
    e.on_message(loaded("qr"));
    e.on_message(event("qr", "swipe", "right"));                  // back: on the list's last sheet, so as many to go
    for (int k = 1; k < sheets; k++) {
      CHECK(e.current() == "schedule");
      e.on_message(loaded("entities"));
      e.on_message(event("entities", "swipe", "right"));
    }
    CHECK(e.current() == "schedule");
    e.on_message(loaded("entities"));
    e.on_message(event("entities", "swipe", "right"));
    CHECK(e.current() == "lights");
    rec.out.clear();
    e.on_message(loaded("buttons"));
    {   // a dot for every sheet of the row's pages: this one first, the list's, the QR code's
      std::string want = icon_glyph("circle-medium");
      for (int k = 0; k < sheets + 1; k++)
        want += icon_glyph("circle-small");
      CHECK(rec.has("dots.txt=\"" + want + "\""));
    }
    e.on_message(event("buttons", "swipe", "right"));             // round to the last
    CHECK(e.current() == "guest-wifi");
    e.on_message(loaded("qr"));
    rec.out.clear();
    e.on_message(event("qr", "close", "release"));                // the cross: to the start page
    CHECK(e.current() == "lights" && !rec.has("no_close=0"));
    e.on_message(loaded("buttons"));
    {   // home in the row but not first, shown: a configuration saved keeps it
      cJSON *d2 = cJSON_Parse(read("../shared/test/office.json").c_str());
      cJSON_ReplaceItemInObject(d2, "swipe", cJSON_Parse(R"(["lights", "home"])"));
      char *t2 = cJSON_PrintUnformatted(d2);
      e.set_config(t2);
      e.on_message(event("buttons", "swipe", "left"));
      CHECK(e.current() == "home");
      e.on_message(loaded("home"));
      e.set_config(t2);
      CHECK(e.current() == "home");
      cJSON_free(t2);
      cJSON_Delete(d2);
    }
    e.set_config(read("../shared/test/office.json"));
    CHECK(e.current() == "home");                                 // home in the row: it stays
  }

  {  // a cover group page with presets (the group's metadata): the pills in the first row's place, three members a
     // sheet under them; a preset's position goes to the whole group, a member's row still opens it
    cJSON *doc = cJSON_Parse(read("../shared/test/office.json").c_str());
    cJSON_AddItemToArray(cJSON_GetObjectItem(doc, "pages"),
                         cJSON_Parse(R"({"id": "front", "type": "cover", "title": "Front", "group": "gFront"})"));
    cJSON *lights = nullptr;   // its first tile opens it
    for (cJSON *pg = cJSON_GetObjectItem(doc, "pages")->child; pg; pg = pg->next)
      if (std::string(cJSON_GetStringValue(cJSON_GetObjectItem(pg, "id"))) == "lights")
        lights = pg;
    cJSON_ReplaceItemInArray(cJSON_GetObjectItem(lights, "buttons"), 0,
                             cJSON_Parse(R"({"label": "Front", "icon": "roller-shade", "open": "front"})"));
    char *text = cJSON_PrintUnformatted(doc);
    e.set_config(text);
    cJSON_free(text);
    cJSON_Delete(doc);
    members["gFront"] = {{"Blind_1", "Blind 1", {}}, {"Blind_2", "Blind 2", {}}, {"Blind_3", "Blind 3", {}},
                         {"Blind_4", "Blind 4", {}}, {"Blind_5", "Blind 5", {}}};
    metadata["gFront"] = {{"cover", appoh::Metadata{" ", {{"presets", "50 %=50, 75 %=75"}}}}};
    e.on_message(loaded("home"));
    e.on_message(event("home", "swipe", "left"));
    e.on_message(loaded("buttons"));
    e.on_message(event("buttons", "tile1", "release"));
    CHECK(e.current() == "front");
    rec.out.clear();
    e.on_message(loaded("covers"));
    CHECK(rec.has("vis row1_hs,0") && rec.has("vis row2_hs,1") && rec.has("row2_text.txt=\"Blind 1\"") &&
          rec.has("row4_text.txt=\"Blind 3\""));                       // three members a sheet, from the second row
    CHECK(rec.has("vis preset1_hs,1") && rec.has("vis preset2_hs,1") && rec.has("vis preset3_hs,0"));
    CHECK(rec.has("vis dots,1"));                                        // five members, three a sheet: two sheets
    const auto last_dots = [&] {   // what the dots say last: the sheets, not the swipe row's (none: not in it)
      std::string last;
      for (const std::string &c : rec.out)
        if (c.rfind("dots.txt=", 0) == 0)
          last = c;
      return last;
    };
    CHECK(!last_dots().empty() && last_dots() != "dots.txt=\"\"");
    const bool pill = std::any_of(rec.out.begin(), rec.out.end(), [](const std::string &c) {
      return c.rfind("xstr ", 0) == 0 && c.find("\"75 %\"") != std::string::npos; });
    CHECK(pill);                                                         // the label drawn on its pill
    e.on_message(event("covers", "preset2", "release"));
    CHECK(!commands.empty() && commands.back() == std::make_pair(std::string("gFront"), std::string("75")));
    e.on_message(event("covers", "swipe", "left"));                      // the next sheet: members 4 and 5
    rec.out.clear();
    e.on_message(loaded("covers"));
    CHECK(rec.has("row2_text.txt=\"Blind 4\"") && rec.has("vis row4_hs,0"));
    e.on_message(event("covers", "row2", "release"));
    CHECK(e.current() == "@cover");                                      // Blind 4 as a cover page of its own
    // the metadata only after the page opened: first four a sheet (two sheets), then the page anew with the presets
    e.on_message(event("cover", "close", "release"));                    // back to the group page
    e.on_message(loaded("covers"));
    e.on_message(event("covers", "close", "release"));
    metadata.erase("gFront");
    e.on_message(loaded("buttons"));
    e.on_message(event("buttons", "tile1", "release"));
    rec.out.clear();
    e.on_message(loaded("covers"));
    CHECK(rec.has("vis row1_hs,1") && rec.has("vis dots,1"));
    metadata["gFront"] = {{"cover", appoh::Metadata{" ", {{"presets", "50 %=50, 75 %=75"}}}}};
    rec.out.clear();
    e.on_options("gFront");
    CHECK(rec.has(page_cmd("covers")));
    rec.out.clear();
    e.on_message(loaded("covers"));
    CHECK(rec.has("vis row1_hs,0") && rec.has("vis preset1_hs,1") && rec.has("vis dots,1"));
    metadata.erase("gFront");
    e.set_config(read("../shared/test/office.json"));
  }

  {  // two covers side by side ("pair"): the pills choose what up / stop / down move (both as the page opens), a
     // finger on a drawing sets that cover -- the one it came down on
    cJSON *doc = cJSON_Parse(read("../shared/test/office.json").c_str());
    cJSON_AddItemToArray(cJSON_GetObjectItem(doc, "pages"), cJSON_Parse(R"({"id": "pair", "type": "cover",
        "title": "Living", "pair": [{"item": "Blind_L", "label": "Left"}, {"item": "Blind_R"}]})"));
    cJSON *lights = nullptr;
    for (cJSON *pg = cJSON_GetObjectItem(doc, "pages")->child; pg; pg = pg->next)
      if (std::string(cJSON_GetStringValue(cJSON_GetObjectItem(pg, "id"))) == "lights")
        lights = pg;
    cJSON_ReplaceItemInArray(cJSON_GetObjectItem(lights, "buttons"), 0,
                             cJSON_Parse(R"({"label": "Living", "icon": "blinds", "open": "pair"})"));
    char *text = cJSON_PrintUnformatted(doc);
    e.set_config(text);
    cJSON_free(text);
    cJSON_Delete(doc);
    set_state("Blind_L", "30", "Percent", nullptr, 30, true);
    set_state("Blind_R", "70", "Percent", nullptr, 70, true);
    e.on_message(loaded("home"));
    e.on_message(event("home", "swipe", "left"));
    e.on_message(loaded("buttons"));
    rec.out.clear();
    e.on_message(event("buttons", "tile1", "release"));
    CHECK(e.current() == "pair");
    CHECK(rec.has(page_cmd("cover2")));                                  // the design's page of two
    e.on_message(loaded("cover2"));
    CHECK(rec.has("value1.txt=\"30 %\"") && rec.has("value2.txt=\"70 %\""));
    commands.clear();
    e.on_message(event("cover2", "close_cover", "release"));          // both
    CHECK(commands.size() == 2 && commands[0] == std::make_pair(std::string("Blind_L"), std::string("DOWN")) &&
          commands[1] == std::make_pair(std::string("Blind_R"), std::string("DOWN")));
    e.on_message(event("cover2", "pick3", "release"));               // the right one only
    commands.clear();
    e.on_message(event("cover2", "open_cover", "release"));
    CHECK(commands.size() == 1 && commands[0] == std::make_pair(std::string("Blind_R"), std::string("UP")));
    commands.clear();
    e.on_message(value("cdrw", 80 * 1000 + 219));                    // a finger on the left drawing, half way down
    CHECK(commands.empty());                                         // shown only
    e.on_message(value("cdrw", 200 * 1000 + 219));                   // moving off it: still the left one
    e.on_message(value("cdru", 200 * 1000 + 219));
    CHECK(commands.size() == 1 && commands[0].first == "Blind_L");
    e.on_message(event("cover2", "close", "release"));
    e.on_message(loaded("buttons"));
    e.on_message(event("buttons", "tile1", "release"));               // opened again: both chosen
    e.on_message(loaded("cover2"));
    commands.clear();
    e.on_message(event("cover2", "stop_cover", "release"));
    CHECK(commands.size() == 2);
    e.on_message(event("cover2", "close", "release"));
    e.on_message(loaded("buttons"));
    e.set_config(read("../shared/test/office.json"));
  }

  {  // a separate command item ("commands": "item"): up / stop / down go there, its words as they read (also
     // reversed), the position to the item; on a group page each member's metadata names its own
    cJSON *doc = cJSON_Parse(read("../shared/test/office.json").c_str());
    cJSON_AddItemToArray(cJSON_GetObjectItem(doc, "pages"), cJSON_Parse(R"({"id": "curtain", "type": "cover",
        "item": "Curtain_Dimmer", "style": "curtain", "reverse": true,
        "commands": {"item": "Curtain_Cmd", "open": "open", "stop": "stop", "close": "close"}})"));
    cJSON_AddItemToArray(cJSON_GetObjectItem(doc, "pages"), cJSON_Parse(R"({"id": "curtains", "type": "cover",
        "title": "Curtains", "group": "gCurtains", "commands": {"open": "open", "stop": "stop", "close": "close"}})"));
    cJSON *lights = nullptr;
    for (cJSON *pg = cJSON_GetObjectItem(doc, "pages")->child; pg; pg = pg->next)
      if (std::string(cJSON_GetStringValue(cJSON_GetObjectItem(pg, "id"))) == "lights")
        lights = pg;
    cJSON_ReplaceItemInArray(cJSON_GetObjectItem(lights, "buttons"), 0,
                             cJSON_Parse(R"({"label": "Curtain", "icon": "curtains", "open": "curtain"})"));
    cJSON_ReplaceItemInArray(cJSON_GetObjectItem(lights, "buttons"), 1,
                             cJSON_Parse(R"({"label": "Curtains", "icon": "curtains", "open": "curtains"})"));
    char *text = cJSON_PrintUnformatted(doc);
    e.set_config(text);
    cJSON_free(text);
    cJSON_Delete(doc);
    set_state("Curtain_Dimmer", "40", "Percent", nullptr, 40, true);
    e.on_message(loaded("home"));
    e.on_message(event("home", "swipe", "left"));
    e.on_message(loaded("buttons"));
    e.on_message(event("buttons", "tile1", "release"));
    CHECK(e.current() == "curtain");
    e.on_message(loaded("cover"));
    e.on_message(event("cover", "open_cover", "release"));
    CHECK(commands.back() == std::make_pair(std::string("Curtain_Cmd"), std::string("open")));   // not swapped
    e.on_message(event("cover", "stop_cover", "release"));
    CHECK(commands.back() == std::make_pair(std::string("Curtain_Cmd"), std::string("stop")));
    e.on_message(event("cover", "close_cover", "release"));
    CHECK(commands.back() == std::make_pair(std::string("Curtain_Cmd"), std::string("close")));
    e.on_message(value("cdru", 80 * 1000 + 106));            // the drawing: the position, to the item
    CHECK(commands.back().first == "Curtain_Dimmer");
    e.on_message(event("cover", "close", "release"));
    e.on_message(loaded("buttons"));

    members["gCurtains"] = {{"Curtain_A", "Curtain A", {{"cover", appoh::Metadata{" ", {{"command_item", "Curtain_A_Cmd"}}}}}},
                            {"Curtain_B", "Curtain B", {}}};
    e.on_message(event("buttons", "tile2", "release"));
    CHECK(e.current() == "curtains");
    e.on_message(loaded("covers"));
    commands.clear();
    e.on_message(event("covers", "all_up", "release"));       // the whole group: each member on its own
    CHECK(commands.size() == 2 && commands[0] == std::make_pair(std::string("Curtain_A_Cmd"), std::string("open")) &&
          commands[1] == std::make_pair(std::string("Curtain_B"), std::string("open")));
    e.on_message(event("covers", "row1_down", "release"));
    CHECK(commands.back() == std::make_pair(std::string("Curtain_A_Cmd"), std::string("close")));
    e.on_message(event("covers", "row1", "release"));         // Curtain A as a page of its own: its command item
    CHECK(e.current() == "@cover");
    e.on_message(loaded("cover"));
    e.on_message(event("cover", "stop_cover", "release"));
    CHECK(commands.back() == std::make_pair(std::string("Curtain_A_Cmd"), std::string("stop")));
    members.erase("gCurtains");
    e.set_config(read("../shared/test/office.json"));
  }

  {  // a group's members as a button page's tiles, in the swipe row, eight a sheet: those on as the page opens (one
     // without a state yet too)
    cJSON *doc = cJSON_Parse(read("../shared/test/office.json").c_str());
    cJSON_AddItemToArray(cJSON_GetObjectItem(doc, "pages"), cJSON_Parse(R"({"id": "on-now", "type": "buttons",
        "title": "Lights on", "group": "gLights", "icon": "lightbulb", "only_on": true})"));
    cJSON_InsertItemInArray(cJSON_GetObjectItem(doc, "swipe"), 1, cJSON_CreateString("on-now"));
    char *text = cJSON_PrintUnformatted(doc);
    e.set_config(text);
    cJSON_free(text);
    cJSON_Delete(doc);
    members["gLights"] = {};
    for (int i = 1; i <= 9; i++) {
      const std::string name = "L" + std::to_string(i);
      members["gLights"].push_back({name, name, {}});
      set_state(name.c_str(), i == 9 ? "OFF" : "ON", "OnOff");
    }
    members["gLights"].push_back({"L_new", "New", {}});
    e.on_message(loaded("home"));
    e.on_message(event("home", "swipe", "left"));
    CHECK(e.current() == "on-now");
    rec.out.clear();
    e.on_message(loaded("buttons"));
    CHECK(rec.has("tile1_name.txt=\"L1\"") && rec.has("tile8_name.txt=\"L8\""));
    commands.clear();
    e.on_message(event("buttons", "tile1", "release"));
    CHECK(commands.size() == 1 && commands.back() == std::make_pair(std::string("L1"), std::string("OFF")));
    rec.out.clear();
    set_state("L1", "OFF", "OnOff");
    e.on_state("L1");
    CHECK(rec.has(pic_cmd("tile1_pic", "aurora", "button1", "off")) && !rec.has("vis tile1_pic,0"));   // it stays, grey
    e.on_message(event("buttons", "swipe", "left"));   // the next sheet: same page, the rest
    CHECK(e.current() == "on-now");
    rec.out.clear();
    e.on_message(loaded("buttons"));
    CHECK(rec.has("tile1_name.txt=\"New\"") && rec.has("vis tile2_pic,0") && !rec.has("tile1_name.txt=\"L9\""));   // L9 is off
    e.on_message(event("buttons", "swipe", "left"));   // past the last sheet: the next page in the row
    CHECK(e.current() == "lights");
    e.on_message(loaded("buttons"));
    e.on_message(event("buttons", "swipe", "right"));  // back -- as it is now, L1 gone: one sheet
    CHECK(e.current() == "on-now");
    rec.out.clear();
    e.on_message(loaded("buttons"));
    CHECK(rec.has("tile1_name.txt=\"L2\"") && rec.has("tile8_name.txt=\"New\""));
    {  // without "only_on": every member a tap can switch; with metadata its name and icon, the page's without
      cJSON *plain = cJSON_Parse(read("../shared/test/office.json").c_str());
      cJSON_AddItemToArray(cJSON_GetObjectItem(plain, "pages"), cJSON_Parse(R"({"id": "on-now", "type": "buttons",
          "title": "Lights", "group": "gLights", "icon": "lightbulb", "metadata": "light"})"));
      cJSON_InsertItemInArray(cJSON_GetObjectItem(plain, "swipe"), 1, cJSON_CreateString("on-now"));
      char *plain_text = cJSON_PrintUnformatted(plain);
      e.set_config(plain_text);
      cJSON_free(plain_text);
      cJSON_Delete(plain);
      std::vector<appoh::Member> known = members["gLights"];
      known[0].metadata["light"] = appoh::Metadata{"Hall", {{"icon", "ceiling-light"}}};
      known.push_back({"Door", "Door", {}, "Contact"});
      known[1].type = "Dimmer";
      members.erase("gLights");   // not known yet as the page opens: asked for, drawn when they come
      e.on_message(loaded("home"));
      e.on_message(event("home", "swipe", "left"));
      e.on_message(loaded("buttons"));
      members["gLights"] = known;
      rec.out.clear();
      e.on_options("gLights");
      CHECK(rec.has("tile1_name.txt=\"Hall\"") && rec.has("tile8_name.txt=\"L8\"") && rec.has("vis tile1_pic,1"));
      CHECK(rec.has(std::string("tile1_icon.txt=\"") + icon_glyph("ceiling-light") + "\""));
      CHECK(rec.has(std::string("tile2_icon.txt=\"") + icon_glyph("lightbulb") + "\""));
      e.on_message(event("buttons", "swipe", "left"));
      rec.out.clear();
      e.on_message(loaded("buttons"));
      CHECK(rec.has("tile1_name.txt=\"L9\"") && rec.has("tile2_name.txt=\"New\"") && !rec.has("tile3_name.txt=\"Door\""));
    }
    members.erase("gLights");
    e.set_config(read("../shared/test/office.json"));
  }

  {  // a field's room in bytes (the manifest's third number): a text that fits its width but not its bytes -- ü,
     // ł take two -- is cut at a character, with "...", not by the display in the middle of a letter
    cJSON *doc = cJSON_Parse(read("../shared/test/office.json").c_str());
    cJSON *lights = nullptr;
    for (cJSON *pg = cJSON_GetObjectItem(doc, "pages")->child; pg; pg = pg->next)
      if (std::string(cJSON_GetStringValue(cJSON_GetObjectItem(pg, "id"))) == "lights")
        lights = pg;
    cJSON_ReplaceItemInArray(cJSON_GetObjectItem(lights, "buttons"), 0,
        cJSON_Parse(R"({"label": "Frühstück", "icon": "coffee", "layout": "center", "always_active": true})"));
    cJSON_ReplaceItemInArray(cJSON_GetObjectItem(lights, "buttons"), 1,
        cJSON_Parse(R"({"label": "ŁóżkoŚćŹżŃą", "icon": "bed", "layout": "center", "always_active": true})"));
    char *text = cJSON_PrintUnformatted(doc);
    e.set_config(text);
    cJSON_free(text);
    cJSON_Delete(doc);
    e.on_message(loaded("home"));
    e.on_message(event("home", "swipe", "left"));
    rec.out.clear();
    e.on_message(loaded("buttons"));
    CHECK(rec.has("tile1_text.txt=\"Frühstück\""));                    // 11 bytes: fits (the field: 20)
    std::string second;
    for (const std::string &c : rec.out)
      if (c.rfind("tile2_text.txt=\"", 0) == 0)
        second = c.substr(16, c.size() - 17);
    CHECK(second.size() <= 20 && second.size() >= 3 && second.compare(second.size() - 3, 3, "...") == 0);
    CHECK(second.rfind("Łóżko", 0) == 0);                               // whole letters before the dots
    e.set_config(read("../shared/test/office.json"));
  }

  {  // Cyrillic by its own widths (the manifest's "ranges"), not "?"'s: seven Ш are 14 bytes, within the field's
     // 20, but 98 px of the 80 -- as "?" they would be 42 and pass uncut
    cJSON *doc = cJSON_Parse(read("../shared/test/office.json").c_str());
    cJSON *lights = nullptr;
    for (cJSON *pg = cJSON_GetObjectItem(doc, "pages")->child; pg; pg = pg->next)
      if (std::string(cJSON_GetStringValue(cJSON_GetObjectItem(pg, "id"))) == "lights")
        lights = pg;
    cJSON_ReplaceItemInArray(cJSON_GetObjectItem(lights, "buttons"), 0,
        cJSON_Parse(R"({"label": "ШШШШШШШ", "icon": "coffee", "layout": "center", "always_active": true})"));
    char *text = cJSON_PrintUnformatted(doc);
    e.set_config(text);
    cJSON_free(text);
    cJSON_Delete(doc);
    e.on_message(loaded("home"));
    e.on_message(event("home", "swipe", "left"));
    rec.out.clear();
    e.on_message(loaded("buttons"));
    CHECK(!rec.has("tile1_text.txt=\"ШШШШШШШ\""));
    CHECK(rec.has("tile1_text.txt=\"ШШШШ...\"") || rec.has("tile1_text.txt=\"ШШШШШ...\""));
    e.set_config(read("../shared/test/office.json"));
  }

  {  // a date rule with a time of day turns at that time, without a new state: a bin shortcut yellow from 17:00 the
     // evening before (Engine::tick redraws what shows a date each minute)
    cJSON *doc = cJSON_Parse(read("../shared/test/office.json").c_str());
    cJSON_ReplaceItemInArray(cJSON_GetObjectItem(cJSON_GetObjectItem(doc, "home"), "shortcuts"), 1, cJSON_Parse(
        R"({"item": "BinDate", "icon": "delete", "show": "always", "value_style": [{"within_days": 1, "from": "17:00",
            "color": "yellow"}]})"));
    char *text = cJSON_PrintUnformatted(doc);
    e.set_config(text);
    cJSON_free(text);
    cJSON_Delete(doc);
    const time_t monday_1659 = 1791212340;   // Mon 5 Oct 2026, 16:59:00 local; the bin goes on Tuesday
    set_state("BinDate", "1791298800", "Decimal", nullptr, 1791298800, true);
    e.tick(monday_1659);
    e.on_message(loaded("home"));
    CHECK(rec.has_prefix("short2_icon.txt=") && !rec.has("short2_icon.pco=65472"));   // not yet
    rec.out.clear();
    e.tick(monday_1659 + 60);                                                                  // 17:00
    CHECK(rec.has("short2_icon.pco=65472"));                                                // yellow now
    rec.out.clear();
    e.tick(monday_1659 + 120);                                                                 // 17:01: unchanged
    CHECK(!rec.has_prefix("short2_icon"));
    e.set_config(read("../shared/test/office.json"));
  }

  {  // display.sound: a touch sounds once (its press, or its release), a notification by its level, the play item's
     // tone (at a volume of its own too); the touch's volume from its item
    cJSON *doc = cJSON_Parse(read("../shared/test/office.json").c_str());
    cJSON *display = cJSON_GetObjectItem(doc, "display");
    if (!display)
      display = cJSON_AddObjectToObject(doc, "display");
    cJSON_DeleteItemFromObject(display, "notifications");
    cJSON_AddItemToObject(display, "notifications", cJSON_Parse(R"({"item": "Panel_Note"})"));
    cJSON_AddItemToObject(display, "sound", cJSON_Parse(
        R"({"touch_volume": {"value": 40, "item": "Panel_Vol"}, "touch": "click", "notification_volume": 90,
            "notifications": {"info": "none", "warning": "chime"}, "play": {"item": "Panel_Sound"},
            "melodies": {"chime": "chime:d=8,o=6,b=180:e,c,4g"}})"));
    char *text = cJSON_PrintUnformatted(doc);
    set_state("Panel_Sound", "beep", "String");   // set while the panel was away
    set_state("Panel_Note", "", "String");
    g_states.erase("Panel_Vol");
    e.set_config(text);
    cJSON_free(text);
    cJSON_Delete(doc);
    int64_t t = 900000000;
    e.on_message(event("home", "swipe", "none"));
    e.idle(t);
    e.on_message(loaded("home"));
    e.on_state("Panel_Note");
    sounds.clear();
    updates.clear();
    e.on_message(event("home", "short12", "release"));   // a release alone: it sounds
    CHECK(sounds.size() == 1 && sounds.back() == std::make_pair(std::string("click"), 40));
    e.on_message(event("home", "weather", "press"));     // a press sounds, its release then not
    e.on_message(event("home", "weather", "release"));
    e.on_message(loaded("home"));
    CHECK(sounds.size() == 2);
    e.on_message(event("home", "swipe", "left"));        // a swipe, the page's own touch: quiet
    e.on_message(event("home", "touch", "press"));
    CHECK(sounds.size() == 2);
    e.on_message(event("home", "swipe", "right"));
    e.on_message(loaded("home"));
    e.on_state("Panel_Sound");                           // the state from before the start: cleared, not played
    CHECK(sounds.size() == 2 && updates.size() == 1 &&
          updates.back() == std::make_pair(std::string("Panel_Sound"), std::string("NULL")));
    set_state("Panel_Sound", "NULL", "UnDef");
    e.on_state("Panel_Sound");
    set_state("Panel_Sound", "ding-dong", "String");
    e.on_state("Panel_Sound");
    CHECK(sounds.size() == 3 && sounds.back() == std::make_pair(std::string("ding-dong"), 90) && updates.size() == 2);
    set_state("Panel_Sound", "bang", "String");          // no tone: stays, nothing played
    e.on_state("Panel_Sound");
    set_state("Panel_Sound", "beep|loud", "String");     // nor a volume that is none
    e.on_state("Panel_Sound");
    set_state("Panel_Sound", "beep|101", "String");
    e.on_state("Panel_Sound");
    CHECK(sounds.size() == 3 && updates.size() == 2);
    set_state("Panel_Sound", "beep|25", "String");       // a volume of its own
    e.on_state("Panel_Sound");
    CHECK(sounds.size() == 4 && sounds.back() == std::make_pair(std::string("beep"), 25) && updates.size() == 3);
    sounds.pop_back();
    set_state("Panel_Sound", "tune:d=8,o=6,b=120:c,e,g|30", "String");   // a melody, its volume
    e.on_state("Panel_Sound");
    CHECK(sounds.size() == 4 && sounds.back() == std::make_pair(std::string("tune:d=8,o=6,b=120:c,e,g"), 30) &&
          updates.size() == 4);
    sounds.pop_back();
    set_state("Panel_Sound", "tune:d=8:c,x", "String");   // no melody: stays, nothing played
    e.on_state("Panel_Sound");
    CHECK(sounds.size() == 3 && updates.size() == 4);
    set_state("Panel_Sound", "chime|20", "String");   // a melody of one's own by its name: its RTTTL plays
    e.on_state("Panel_Sound");
    CHECK(sounds.size() == 4 && sounds.back() == std::make_pair(std::string("chime:d=8,o=6,b=180:e,c,4g"), 20) &&
          updates.size() == 5);
    sounds.pop_back();
    set_state("Panel_Note", "info|Hello", "String");      // info set to none
    e.on_state("Panel_Note");
    CHECK(sounds.size() == 3);
    nextion::Message touch;                              // the card closed by a touch: it sounds
    touch.kind = nextion::Message::Kind::Point;
    touch.press = true;
    e.on_message(touch);
    touch.press = false;
    e.on_message(touch);
    CHECK(sounds.size() == 4 && sounds.back().first == "click");
    e.on_message(loaded("home"));
    set_state("Panel_Note", "alert|Smoke", "String");
    e.on_state("Panel_Note");
    CHECK(sounds.size() == 5 && sounds.back() == std::make_pair(std::string("alarm"), 90));
    e.on_message(touch);                                 // closed: a click
    e.on_message(loaded("home"));
    CHECK(sounds.size() == 6);
    set_state("Panel_Vol", "0", "Percent", nullptr, 0, true);   // openHAB mutes it, the panel keeps that
    e.on_state("Panel_Vol");
    e.on_message(event("home", "short12", "release"));
    CHECK(sounds.size() == 6);
    remembered.clear();
    e.idle(t += 6000);
    CHECK(remembered.size() == 1 && remembered[0] == std::make_pair(std::string("touch_volume"), 0));
    set_state("Panel_Vol", "70", "Percent", nullptr, 70, true);
    e.on_state("Panel_Vol");
    e.on_message(event("home", "short12", "release"));
    CHECK(sounds.size() == 7 && sounds.back() == std::make_pair(std::string("click"), 70));
    set_state("Panel_Sound", "beep | 25", "String");    // blanks around the bar
    e.on_state("Panel_Sound");
    CHECK(sounds.size() == 8 && sounds.back() == std::make_pair(std::string("beep"), 25));

    // the screen off (idle at 0 %): a notification that waits for a touch is quiet, one that wakes it sounds
    doc = cJSON_Parse(read("../shared/test/office.json").c_str());
    display = cJSON_GetObjectItem(doc, "display");
    if (!display)
      display = cJSON_AddObjectToObject(doc, "display");
    cJSON_DeleteItemFromObject(display, "notifications");
    cJSON_DeleteItemFromObject(display, "screen");
    cJSON_AddItemToObject(display, "notifications", cJSON_Parse(R"({"item": "Panel_Note", "wake_and_keep_on": "alert"})"));
    cJSON_AddItemToObject(display, "screen", cJSON_Parse(R"({"idle_brightness": 0, "idle_after": 30})"));
    text = cJSON_PrintUnformatted(doc);
    e.set_config(text);
    cJSON_free(text);
    cJSON_Delete(doc);
    e.on_message(event("home", "swipe", "none"));
    e.idle(t += 100);
    e.idle(t += 31000);
    CHECK(e.asleep());
    sounds.clear();
    set_state("Panel_Note", "warning|Window open", "String");
    e.on_state("Panel_Note");
    CHECK(sounds.empty());
    set_state("Panel_Note", "alert|Smoke", "String");
    e.on_state("Panel_Note");
    CHECK(sounds.size() == 1 && sounds.back().first == "alarm");
    e.set_config(read("../shared/test/office.json"));
  }

  {  // an entity page's feed: the list one String item holds as JSON, asked for with "refresh" as the page opens
    Callbacks cb2 = cb;
    std::vector<std::pair<std::string, std::string>> sent;
    cb2.command = [&](const std::string &item, const std::string &cmd) { sent.push_back({item, cmd}); };
    cb2.request = cb2.command;   // asked without a predicted state (appoh::send_request)
    Recorder r;
    Engine f(r, cb2);
    f.release_wait(0);
    CHECK(f.load_design(read("boards/nspanel/nextion/display-manifest-eu.json").c_str(),
                        read("../shared/design/weather-icons.json").c_str()));
    g_states.erase("Bus_Departures");
    const std::string feed_cfg = R"({"version": 1, "swipe": ["buses", "home"], "pages": [
      {"id": "buses", "type": "entities", "title": "Departures", "icon": "bus", "style": "list",
       "feed": {"item": "Bus_Departures", "refresh": 60, "timeout": 15}},
      {"id": "push", "type": "entities", "title": "Pushed", "feed": {"item": "Bus_Push", "ask": false}}]})";
    f.set_config(feed_cfg);
    int64_t t = 1000;
    f.idle(t);
    f.start();
    f.idle(t += 5000);
    f.on_message(loaded("entities"));
    CHECK(f.current() == "buses");
    // openHAB not there yet: nothing asked, "Loading..." (no list known)
    CHECK(sent.empty());
    CHECK(r.has("row1_wide.txt=\"Loading...\"") && r.has("vis row2_icon,0"));
    // openHAB there: asked at once
    PanelStatus online;
    online.openhab = true;
    f.set_status(online);
    f.idle(t += 100);
    CHECK(sent.size() == 1 && sent.back() == std::make_pair(std::string("Bus_Departures"), std::string("refresh")));
    // autoupdate: the item says "refresh" -- nothing changes
    set_state("Bus_Departures", "refresh", "String");
    r.out.clear();
    f.on_state("Bus_Departures");
    CHECK(r.out.empty());
    // the list: drawn, the page's icon on rows without one, the value as it is
    set_state("Bus_Departures",
              R"([{"label": "12 Main station", "value": "3 min"}, {"label": "34 Fair", "value": 7, "value_color": "red",
                  "icon": "tram"}, null, {"label": "Line 5", "value": "cancelled", "wide": true}])",
              "String");
    r.out.clear();
    f.on_state("Bus_Departures");
    CHECK(r.has("row1_longtext.txt=\"12 Main station\"") && r.has("row1_shortval.txt=\"3 min\""));
    CHECK(r.has(std::string("row1_icon.txt=\"") + icon_glyph("bus") + "\""));
    CHECK(r.has(std::string("row2_icon.txt=\"") + icon_glyph("tram") + "\"") && r.has("row2_shortval.txt=\"7\""));
    CHECK(r.has("row2_shortval.pco=63488"));
    CHECK(!r.has("vis row3_icon,1") && r.has("row4_wide.txt=\"cancelled\"") && !r.has("vis row5_icon,1"));
    // a state lost on the way (the display queue full): the page drawn again from the states takes the list too
    set_state("Bus_Departures", R"([{"label": "Lost", "value": "1 min"}])", "String");
    r.out.clear();
    f.redraw_states();
    CHECK(r.has("row1_longtext.txt=\"Lost\""));
    set_state("Bus_Departures",
              R"([{"label": "12 Main station", "value": "3 min"}, {"label": "34 Fair", "value": 7, "value_color": "red",
                  "icon": "tram"}, null, {"label": "Line 5", "value": "cancelled", "wide": true}])",
              "String");
    f.on_state("Bus_Departures");
    // another panel asks, the same list comes back: nothing drawn anew
    set_state("Bus_Departures", "refresh", "String");
    f.on_state("Bus_Departures");
    set_state("Bus_Departures",
              R"([{"label": "12 Main station", "value": "3 min"}, {"label": "34 Fair", "value": 7, "value_color": "red",
                  "icon": "tram"}, null, {"label": "Line 5", "value": "cancelled", "wide": true}])",
              "String");
    r.out.clear();
    f.on_state("Bus_Departures");
    CHECK(r.out.empty());
    // one value changed: only it is sent
    set_state("Bus_Departures",
              R"([{"label": "12 Main station", "value": "2 min"}, {"label": "34 Fair", "value": 7, "value_color": "red",
                  "icon": "tram"}, null, {"label": "Line 5", "value": "cancelled", "wide": true}])",
              "String");
    r.out.clear();
    f.on_state("Bus_Departures");
    CHECK(r.has("row1_shortval.txt=\"2 min\"") && !r.has("row1_longtext.txt=\"12 Main station\"") &&
          !r.has_prefix("row2_"));
    // "refresh": 60 -- counted from the last list (another panel's answer too); the list stays while asked
    sent.clear();
    f.idle(t += 59000);
    CHECK(sent.empty());
    f.idle(t += 1500);
    CHECK(sent.size() == 1 && sent.back().second == "refresh");
    CHECK(!r.has("row1_wide.txt=\"Loading...\""));
    // no answer within 15 s: said alone, the list before it gone (departures that look current would mislead)
    r.out.clear();
    f.idle(t += 14000);
    CHECK(r.out.empty());
    f.idle(t += 1500);
    CHECK(r.has("row1_wide.txt=\"No answer from openHAB\"") && !r.has("row2_longtext.txt=\"12 Main station\"") &&
          r.has("vis row2_icon,0"));
    // the answer after all: the note goes
    set_state("Bus_Departures", R"({"rows": [{"label": "12 Main station", "value": "1 min"}], "note": "Line 34 cancelled"})",
              "String");
    r.out.clear();
    f.on_state("Bus_Departures");
    CHECK(r.has("row1_wide.txt=\"Line 34 cancelled\"") && r.has("row2_shortval.txt=\"1 min\""));
    CHECK(!r.has_prefix("title."));   // no title of its own: the page's stays
    // a title of its own: in place of the page's, kept while the list is asked for anew, the page's again without
    set_state("Bus_Departures",
              R"({"title": "Departures 14:02", "rows": [{"label": "12 Main station", "value": "1 min"}]})", "String");
    r.out.clear();
    f.on_state("Bus_Departures");
    CHECK(r.has("title.txt=\"Departures 14:02\"") && r.has("row1_shortval.txt=\"1 min\""));
    sent.clear();
    f.idle(t += 61000);
    CHECK(sent.size() == 1);
    set_state("Bus_Departures", "refresh", "String");
    r.out.clear();
    f.on_state("Bus_Departures");
    CHECK(!r.has_prefix("title."));   // asked anew: the title stays with the list
    f.idle(t += 16000);   // no answer: said alone, the page's title (the list's went with it)
    CHECK(r.has("row1_wide.txt=\"No answer from openHAB\"") && r.has("title.txt=\"Departures\""));
    set_state("Bus_Departures", R"({"rows": [{"label": "12 Main station", "value": "1 min"}], "note": "Line 34 cancelled"})",
              "String");
    r.out.clear();
    f.on_state("Bus_Departures");
    CHECK(r.has("row1_wide.txt=\"Line 34 cancelled\""));
    // a text instead of a list: shown as it is
    set_state("Bus_Departures", "No connection to the transit API", "String");
    r.out.clear();
    f.on_state("Bus_Departures");
    CHECK(r.has("row1_wide.txt=\"No connection to the transit API\"") && r.has("vis row2_icon,0"));
    // broken JSON, or JSON that is no list of rows: said so (where it broke in the log), not shown as text; too
    // long a list is refused
    set_state("Bus_Departures", "[\n  {\"label\": \"12\", }\n]", "String");
    r.out.clear();
    f.on_state("Bus_Departures");
    CHECK(r.has("row1_wide.txt=\"Invalid list (JSON)\"") && !r.has_prefix("row1_wide.txt=\"["));
    set_state("Bus_Departures", R"({"title": "Departures 14:02", "rows": [{"label": "12", "value": "1 min"}]})", "String");
    f.on_state("Bus_Departures");
    set_state("Bus_Departures", R"({"title": "Departures 14:02", "row": []})", "String");
    r.out.clear();
    f.on_state("Bus_Departures");
    CHECK(r.has("title.txt=\"Departures\"") && r.has("vis row1_wide,1") && r.has("vis row1_longtext,0"));
    std::string big = "[";
    for (int k = 0; k < 200; k++)
      big += std::string(k ? "," : "") + R"({"label": "Line )" + std::to_string(k) + R"(", "value": "in some minutes"})";
    big += "]";
    CHECK(big.size() > 4096);
    set_state("Bus_Departures", big.c_str(), "String");
    r.out.clear();
    f.on_state("Bus_Departures");
    CHECK(r.has("row1_wide.txt=\"List too long\"") && !r.has("vis row2_icon,1"));
    // at most 40 rows: 6 sheets of 7
    big = "[";
    for (int k = 0; k < 60; k++)
      big += std::string(k ? "," : "") + R"({"label": "L)" + std::to_string(k) + R"(", "value": "1"})";
    big += "]";
    CHECK(big.size() <= 4096);
    set_state("Bus_Departures", big.c_str(), "String");
    f.on_state("Bus_Departures");
    for (int k = 0; k < 5; k++) {
      f.on_message(event("entities", "swipe", "left"));
      f.on_message(loaded("entities"));
    }
    CHECK(r.has("row1_longtext.txt=\"L35\"") && r.has("row5_longtext.txt=\"L39\"") && r.has("vis row6_icon,0"));
    // the screen off (idle at 0 %) and woken: asked again, "Loading..." until the list comes
    cJSON *doc = cJSON_Parse(feed_cfg.c_str());
    cJSON_AddItemToObject(doc, "display", cJSON_Parse(R"({"screen": {"idle_brightness": 0, "idle_after": 30}})"));
    char *text = cJSON_PrintUnformatted(doc);
    f.set_config(text);
    cJSON_free(text);
    cJSON_Delete(doc);
    f.on_message(loaded("entities"));
    set_state("Bus_Departures", big.c_str(), "String");   // the 40 rows again: asleep on the third sheet
    f.on_state("Bus_Departures");
    for (int k = 0; k < 2; k++) {
      f.on_message(event("entities", "swipe", "left"));
      f.on_message(loaded("entities"));
    }
    CHECK(r.has("row1_longtext.txt=\"L14\""));
    f.on_message(event("entities", "swipe", "none"));
    f.idle(t += 100);
    f.idle(t += 31000);
    CHECK(f.asleep());
    f.on_message(loaded("blank"));
    sent.clear();
    f.idle(t += 100000);   // asleep: not asked ("refresh" counts while the page shows)
    CHECK(sent.empty());
    f.on_message(event("blank", "wake", "release"));
    f.idle(t += 100);
    r.out.clear();
    f.on_message(loaded("entities"));
    // woken on the third sheet: "Loading..." on the first, the list from its start once it comes
    CHECK(f.current() == "buses" && sent.size() == 1 && r.has("row1_wide.txt=\"Loading...\""));
    set_state("Bus_Departures", "refresh", "String");
    f.on_state("Bus_Departures");
    set_state("Bus_Departures", big.c_str(), "String");
    r.out.clear();
    f.on_state("Bus_Departures");
    CHECK(r.has("row1_longtext.txt=\"L0\""));
    // "ask": false -- never asked: what a rule sets shows as it comes
    sent.clear();
    set_state("Bus_Push", R"([{"label": "Pushed", "value": "yes"}])", "String");
    f.set_config(R"({"version": 1, "display": {"language": "de"}, "swipe": ["push"], "pages": [
      {"id": "push", "type": "entities", "title": "Pushed", "feed": {"item": "Bus_Push", "ask": false}}]})");
    r.out.clear();
    f.on_message(loaded("entities"));
    CHECK(f.current() == "push" && sent.empty());
    CHECK(r.has("row1_longtext.txt=\"Pushed\"") && r.has("row1_shortval.txt=\"yes\""));
    f.idle(t += 100000);
    CHECK(sent.empty());
    // a number as the value: in the display language's decimal separator, never as an exponent
    set_state("Bus_Push", R"([{"label": "Pushed", "value": 2.5}, {"label": "Counter", "value": 1234567}])", "String");
    r.out.clear();
    f.on_state("Bus_Push");
    CHECK(r.has("row1_shortval.txt=\"2,5\"") && r.has_suffix_of("row2_", "\"1234567\""));
    if (g_failures) r.dump();
  }

  {  // fixed rows without a label of their own: their items' labels in openHAB (Callbacks::label) -- asked for at
     // the start, and again as the page opens when older than a minute; until known, the item's name
    Callbacks cb3 = cb;
    static std::map<std::string, std::string> labels;   // the items' labels in openHAB, once known
    static std::vector<std::pair<std::string, int>> label_asks;   // item, max_age_s
    cb3.label = [](const std::string &item, std::string &out, int max_age_s) {
      label_asks.push_back({item, max_age_s});
      const auto it = labels.find(item);
      if (it != labels.end())
        out = it->second;
      return it != labels.end();
    };
    Recorder r;
    Engine l(r, cb3);
    l.release_wait(0);
    CHECK(l.load_design(read("boards/nspanel/nextion/display-manifest-eu.json").c_str(),
                        read("../shared/design/weather-icons.json").c_str()));
    set_state("Lbl_A", "1", "Decimal", "1", 1, true);
    set_state("Lbl_B", "2", "Decimal", "2", 2, true);
    l.set_config(R"({"version": 1, "swipe": ["labels", "home"], "pages": [
      {"id": "labels", "type": "entities", "title": "Labels", "style": "list",
       "rows": [{"item": "Lbl_A"}, {"item": "Lbl_B", "label": "Own"}, {"item": "Lbl_W", "wide": true},
                {"item": "Lbl_1"}, {"item": "Lbl_2"}, {"item": "Lbl_3"}, {"item": "Lbl_4"}, {"item": "Lbl_Late"}]}]})");
    int64_t t = 1000;
    l.idle(t);
    l.start();
    PanelStatus up;
    up.openhab = true;
    l.set_status(up);
    l.idle(t += 5000);
    l.idle(t += 5000);   // the prefetch: the label asked for, as it is cached (no age)
    CHECK(std::count(label_asks.begin(), label_asks.end(), std::make_pair(std::string("Lbl_A"), -1)) >= 1);
    // not a row with a label of its own, nor a wide one (it shows none)
    CHECK(std::none_of(label_asks.begin(), label_asks.end(), [](const auto &a) { return a.first == "Lbl_B" || a.first == "Lbl_W"; }));
    label_asks.clear();
    l.on_message(loaded("entities"));
    CHECK(l.current() == "labels");
    CHECK(r.has("row1_longtext.txt=\"Lbl_A\"") && r.has("row2_longtext.txt=\"Own\""));   // not known yet: the name
    // opening: every row's label if old -- the one on the second sheet too --, drawn from what is known
    const auto asked_aged = [&](const char *item) {
      return std::count(label_asks.begin(), label_asks.end(), std::make_pair(std::string(item), 60)) == 1;
    };
    CHECK(asked_aged("Lbl_A") && asked_aged("Lbl_Late") && !asked_aged("Lbl_B") && !asked_aged("Lbl_W"));
    // the label came: the page drawn again with it, not asked for afresh while it shows
    labels["Lbl_A"] = "Alpha";
    label_asks.clear();
    r.out.clear();
    l.on_options("Lbl_A");
    CHECK(r.has("row1_longtext.txt=\"Alpha\"") && !r.has_prefix("row2_longtext"));
    CHECK(!label_asks.empty() && std::all_of(label_asks.begin(), label_asks.end(), [](const auto &a) { return a.second == -1; }));
    // another item's news: nothing drawn
    r.out.clear();
    l.on_options("Lbl_B");
    CHECK(!r.has_prefix("row1_longtext"));
    // the second sheet: drawn from what is known, nothing asked for anew
    label_asks.clear();
    l.on_message(event("entities", "swipe", "left"));
    l.on_message(loaded("entities"));
    CHECK(r.has("row1_longtext.txt=\"Lbl_Late\""));
    CHECK(std::none_of(label_asks.begin(), label_asks.end(), [](const auto &a) { return a.second != -1; }));
    // opened again (from home, on its last sheet): every row's label asked for again if old
    l.on_message(event("entities", "swipe", "left"));   // past the last sheet -> home
    l.on_message(loaded("home"));
    l.on_message(event("home", "swipe", "right"));      // -> labels
    label_asks.clear();
    l.on_message(loaded("entities"));
    CHECK(asked_aged("Lbl_A") && asked_aged("Lbl_Late"));
    if (g_failures) r.dump();
  }

  {  // a line badge in place of a row's icon, in its field: its pieces side by side (start, letters and digits, end)
     // -- a fixed row's, a feed's, a group member's from its metadata; a rule's icon still comes first; three
     // letters and digits at most, others left out
    const auto badge = [](const std::string &text) {
      std::string out = icon_glyph("ohpanel-badge-start");
      for (const char c : text)
        out += icon_glyph((std::string("ohpanel-badge-") + c).c_str());
      return out + icon_glyph("ohpanel-badge-end");
    };
    CHECK(!icon_glyph("ohpanel-badge-start").empty() && !icon_glyph("ohpanel-badge-z").empty());
    Recorder r;
    Engine b(r, cb);
    b.release_wait(0);
    CHECK(b.load_design(read("boards/nspanel/nextion/display-manifest-eu.json").c_str(),
                        read("../shared/design/weather-icons.json").c_str()));
    set_state("Bdg_A", "ON", "OnOff");
    set_state("Bdg_Feed", R"([{"label": "Main station", "value": "3 min", "badge": "S12"},
                              {"label": "Fair", "value": "7 min", "badge": "re-5 x", "icon": "bus"},
                              {"label": "Old town", "value": "9 min", "icon": "tram"}])", "String");
    b.set_config(R"({"version": 1, "swipe": ["fixed", "feed", "home"], "pages": [
      {"id": "fixed", "type": "entities", "title": "Fixed", "style": "rows",
       "rows": [{"item": "Bdg_A", "label": "A", "badge": "5", "color": "yellow"},
                {"item": "Bdg_A", "label": "B", "badge": "7", "value_style": [{"equals": "ON", "icon": "alert"}]}]},
      {"id": "feed", "type": "entities", "title": "Feed", "style": "cards", "icon": "bus",
       "feed": {"item": "Bdg_Feed", "ask": false}}]})");
    int64_t t = 1000;
    b.idle(t);
    b.start();
    b.idle(t += 5000);
    r.out.clear();
    b.on_message(loaded("entities_rows"));
    CHECK(b.current() == "fixed");
    // in a field of its own (a design since 0.27.0), in the row's colour, the icon hidden
    CHECK(r.has("row1_badge.txt=\"" + badge("5") + "\"") && r.has("row1_badge.pco=65472") && r.has("vis row1_icon,0"));
    CHECK(r.has(std::string("row2_icon.txt=\"") + icon_glyph("alert") + "\"") && r.has("vis row2_badge,0"));   // a rule's icon first
    b.on_message(event("entities_rows", "swipe", "left"));
    r.out.clear();
    b.on_message(loaded("entities_cards"));
    CHECK(b.current() == "feed");
    // capitals as their pieces; "re-5 x": three, the rest out -- each filled out to the widest of the page (the
    // manifest's widths of the badge font): as wide as each other, the characters in the middle
    const auto sent = [&r](const std::string &obj) {
      for (const std::string &l : r.out)
        if (l.rfind(obj + ".txt=\"", 0) == 0)
          return l.substr(obj.size() + 6, l.size() - obj.size() - 7);
      return std::string();
    };
    cJSON *man = cJSON_Parse(read("boards/nspanel/nextion/display-manifest-eu.json").c_str());
    const cJSON *widths = cJSON_GetObjectItem(cJSON_GetObjectItem(man, "badges"), "13");
    const auto px = [widths](std::string text) {   // the pieces back by their glyphs, their widths added
      int w = 0;
      for (const cJSON *p = widths ? widths->child : nullptr; p; p = p->next) {
        const std::string g = icon_glyph((std::string("ohpanel-badge-") + p->string).c_str());
        for (size_t at; (at = text.find(g)) != std::string::npos;) {
          text.erase(at, g.size());
          w += p->valueint;
        }
      }
      return text.empty() ? w : -1;
    };
    const std::string s12 = sent("card1_badge"), re5 = sent("card2_badge");
    CHECK(!s12.empty() && px(s12) > 0 && px(s12) == px(re5));
    CHECK(s12.find(icon_glyph("ohpanel-badge-s") + icon_glyph("ohpanel-badge-1") + icon_glyph("ohpanel-badge-2")) !=
          std::string::npos);
    CHECK(re5.find(icon_glyph("ohpanel-badge-r") + icon_glyph("ohpanel-badge-e") + icon_glyph("ohpanel-badge-5")) !=
          std::string::npos);
    cJSON_Delete(man);
    CHECK(r.has(std::string("card3_icon.txt=\"") + icon_glyph("tram") + "\""));       // no badge: the icon
    if (g_failures) r.dump();
  }

  {  // a weather code the set has as a whole number only: a Number item's "3.0" is WMO code 3 (GitHub #5: Open-Meteo
     // showed N/A); a code that is no whole number keeps the set's default
    Recorder r;
    Engine w(r, cb);
    CHECK(w.load_design(read("boards/nspanel/nextion/display-manifest-eu.json").c_str(),
                        read("../shared/design/weather-icons.json").c_str()));
    std::string cfg = read("../shared/test/office.json");
    const std::string owm = "\"codes\": \"openweathermap\"";
    cfg.replace(cfg.find(owm), owm.size(), "\"codes\": \"wmo\"");
    w.set_config(cfg);
    w.start();
    w.idle(5000);
    for (const auto &[state, type, icon] : {std::tuple{"3.0", "Decimal", "overcast"}, std::tuple{"3", "Decimal", "overcast"},
                                            std::tuple{" 45.00 ", "String", "fog"}, std::tuple{"3.5", "Decimal", "not-available"}}) {
      set_state("weatherCurrentConditionIconId", state, type, nullptr, std::atof(state), true);
      r.out.clear();
      w.on_message(loaded("home"));
      CHECK(r.has(pic_cmd("weather_pic", "aurora", "weather_home", icon)));
      if (!r.has(pic_cmd("weather_pic", "aurora", "weather_home", icon)))
        std::fprintf(stderr, "    state \"%s\": not %s\n", state, icon);
    }
    set_state("weatherCurrentConditionIconId", "10d", "String");
  }

  {  // a hardware button that opens a page ("open"): the page, the screen woken for it; no relay switched -- one with
     // an item of its own follows that
    Callbacks cb4 = cb;
    std::vector<std::pair<int, bool>> switched;
    cb4.relay = [&](int i, bool on) { switched.push_back({i, on}); };
    std::vector<std::pair<std::string, std::string>> sent;
    cb4.command = [&](const std::string &item, const std::string &cmd) { sent.push_back({item, cmd}); };
    Recorder r;
    Engine h(r, cb4);
    h.release_wait(0);
    CHECK(h.load_design(read("boards/nspanel/nextion/display-manifest-eu.json").c_str(),
                        read("../shared/design/weather-icons.json").c_str()));
    cJSON *doc = cJSON_Parse(read("../shared/test/office.json").c_str());
    cJSON *home = cJSON_GetObjectItem(doc, "home");
    cJSON_ReplaceItemInObject(home, "relays", cJSON_Parse(R"([{"label": "Lights", "open": "lights",
                                                               "relay": {"item": "Hall_Light"}}])"));
    cJSON *display = cJSON_GetObjectItem(doc, "display");
    if (!display)
      display = cJSON_AddObjectToObject(doc, "display");
    cJSON_DeleteItemFromObject(display, "screen");
    cJSON_AddItemToObject(display, "screen", cJSON_Parse(R"({"idle_brightness": 0, "idle_after": 30})"));
    char *text = cJSON_PrintUnformatted(doc);
    h.set_config(text);
    cJSON_free(text);
    cJSON_Delete(doc);
    PanelStatus up;
    up.openhab = true;
    h.set_status(up);
    int64_t t = 1000;
    h.idle(t);
    h.start();
    h.idle(t += 5000);
    h.on_message(loaded("home"));
    CHECK(h.current() == "home");
    h.hardware_button(0);
    CHECK(h.current() == "lights" && switched.empty() && sent.empty());
    h.on_message(loaded("buttons"));
    // asleep (the screen off when idle): a press wakes it on that page
    h.on_message(event("buttons", "close", "release"));
    h.on_message(loaded("home"));
    h.on_message(event("home", "swipe", "none"));
    h.idle(t += 100);
    h.idle(t += 31000);
    CHECK(h.asleep());
    h.on_message(loaded("blank"));
    r.out.clear();
    h.hardware_button(0);
    h.idle(t += 100);
    CHECK(!h.asleep() && h.current() == "lights" && r.has(page_cmd("buttons")) && switched.empty());
    if (g_failures) r.dump();
  }

  {  // home in its clock style (home.style "clock"): the design's page home_clock -- the clock in its own field and font,
     // the weather as an icon with the temperature in one field, the shortcuts in a row, centred; its events as home's
    Recorder r;
    Engine c(r, cb);
    c.release_wait(0);
    CHECK(c.load_design(read("boards/nspanel/nextion/display-manifest-eu.json").c_str(),
                        read("../shared/design/weather-icons.json").c_str()));
    set_state("Clk_Outdoor", "8.4 °C", "Number:Temperature");
    set_state("Clk_Weather", "03d", "String");
    c.set_config(R"({"version": 1, "display": {"time_format": "%I:%M %p"},
      "home": {"style": "clock", "outdoor_temperature": {"item": "Clk_Outdoor"},
               "weather_icon": {"item": "Clk_Weather", "codes": "openweathermap"},
               "values": [{"item": "Clk_Outdoor", "icon": "thermometer"}],
               "shortcuts": [{"icon": "lightbulb", "open": "a"}, null, {"icon": "bus", "open": "b"},
                             {"icon": "music", "open": "a"}]},
      "pages": [{"id": "a", "type": "entities", "title": "A", "rows": [{"item": "A1"}]},
                {"id": "b", "type": "entities", "title": "B", "rows": [{"item": "B1"}]}]})");
    int64_t t = 1000;
    c.idle(t);
    c.tick(1794830000);
    c.start();
    c.idle(t += 5000);
    CHECK(r.has(page_cmd("home_clock")));
    r.out.clear();
    c.on_message(loaded("home_clock"));
    CHECK(c.current() == "home");
    /* the large clock with AM/PM drawn by the firmware, its fields hidden: the time in the clock's font, AM/PM in
       font 2 after it -- once the page's refresh is on again (the next idle) */
    CHECK(r.has("vis clock,0") && r.has("vis ampm,0") && !r.has_prefix("clock.txt=\""));
    c.idle(t += 10);
    const auto drawn = [&](const char *font, bool meridiem) {
      for (const auto &x : r.out)
        if (x.rfind("xstr ", 0) == 0 && x.find(font) != std::string::npos &&
            (!meridiem || x.find("\"AM\"") != std::string::npos || x.find("\"PM\"") != std::string::npos))
          return true;
      return false;
    };
    CHECK(drawn(",11,", false) && drawn(",2,", true));
    CHECK(r.has("outdoor.txt=\"8°\"") || r.has("outdoor.txt=\"8,4°\"") || r.has_prefix("outdoor.txt=\"8"));
    CHECK(r.has(std::string("weather_icon.txt=\"") + icon_glyph("weather-cloudy") + "\""));
    CHECK(!r.has_prefix("row1") && !r.has_prefix("info1") && !r.has_prefix("short"));   // not on this page
    // each shortcut at a place of its own, every second of the 13: the first, third and fourth at 1, 5 and 7; the
    // second's place empty, as the ones between, hidden with their touch areas
    CHECK(r.has(std::string("slot1_icon.txt=\"") + icon_glyph("lightbulb") + "\""));
    CHECK(r.has(std::string("slot5_icon.txt=\"") + icon_glyph("bus") + "\""));
    CHECK(r.has(std::string("slot7_icon.txt=\"") + icon_glyph("music") + "\""));
    CHECK(r.has("vis slot3_hs,0") && r.has("vis slot4_icon,0") && r.has("vis slot9_hs,0") && r.has("vis slot5_hs,1"));
    c.on_message(event("home_clock", "slot5", "release"));
    c.idle(t += 10);
    CHECK(c.current() == "b");
    c.on_message(loaded("entities"));
    c.on_message(event("entities", "close", "release"));
    c.idle(t += 10);
    CHECK(r.has(page_cmd("home_clock")));
    // back to the normal style: home's page again
    r.out.clear();
    c.set_config(R"({"version": 1, "home": {}})");
    c.idle(t += 10);
    CHECK(r.has(page_cmd("home")));
    if (g_failures) r.dump();
  }

  {  // openHAB's icons (an item's category) as the panel's, by the item's state (OhIcons.cpp)
    const auto st = [](const char *state, const char *type, double numeric = 0, bool has = false) {
      appoh::ItemState s;
      s.state = state;
      s.type = type;
      s.numeric = numeric;
      s.has_numeric = has;
      return s;
    };
    const auto open = st("OPEN", "OpenClosed"), closed = st("CLOSED", "OpenClosed"), on = st("ON", "OnOff");
    const auto dim0 = st("0", "Percent", 0, true), dim55 = st("55", "Percent", 55, true), bat45 = st("45", "Decimal", 45, true);
    const auto shut70 = st("70", "Percent", 70, true), undef = st("NULL", "UnDef"), wash = st("2", "Decimal", 2, true);
    CHECK(oh_icon("door", &open) == "door-open" && oh_icon("door", &closed) == "door-closed");
    CHECK(oh_icon("Door", nullptr) == "door" && oh_icon("door", &undef) == "door");   // no state: the plain one
    CHECK(oh_icon("oh:classic:light", &dim0) == "lightbulb-outline" && oh_icon("light", &dim55) == "lightbulb-on");
    CHECK(oh_icon("light", &on) == "lightbulb-on");
    CHECK(oh_icon("battery", &bat45) == "battery-40");                 // the largest step not above it
    CHECK(oh_icon("rollershutter", &shut70) == "window-shutter");
    CHECK(oh_icon("washingmachine_2", &wash) == "washing-machine");
    CHECK(oh_icon("iconify:mdi:fan-off", nullptr) == "fan-off");       // an MDI icon as it is
    CHECK(oh_icon("baby_3", nullptr) == "baby-face-outline");          // baby_1 .. _6: one for all
    CHECK(oh_icon("nosuchicon", &on).empty() && oh_icon("", nullptr).empty());
    // only steps: a switch ON the top one, OFF the bottom one (an armed alarm is not shown disarmed)
    const auto off = st("OFF", "OnOff");
    CHECK(oh_icon("shield", &on) == "shield-check" && oh_icon("shield", &off) == "shield-off-outline");
    CHECK(oh_icon("dryer", &on) == "tumble-dryer" && oh_icon("batterylevel", &bat45) == "battery-40");   // an alias
    // a colour's brightness as its number
    const auto hsb_off = st("120,100,0", "HSB", 0, true);
    CHECK(oh_icon("light", &hsb_off) == "lightbulb-outline");
    // "_": only openHAB's families (baby_1 ..); an unknown name stays unknown (the page's icon)
    CHECK(oh_icon("garden_light", nullptr).empty() && !oh_icon("parents_2_3", nullptr).empty());
    // MDI: openHAB 4's short form too, only icons the font has
    CHECK(oh_icon("if:mdi:door-open", nullptr) == "door-open" && oh_icon("iconify:mdi:no-such-icon-x", nullptr).empty());

    // a group's members: their metadata's icon, else their icon in openHAB (by state), else the page's; a fixed row
    // "icon": "openhab" takes its item's category
    Callbacks cbo = cb;
    cbo.members = [](const std::string &group, std::vector<appoh::Member> &out, bool) {
      if (group != "gOhDoors")
        return false;
      appoh::Member a{"Oh_Front", "Front", {}, "Contact", "frontdoor"};
      appoh::Member b{"Oh_Garage", "Garage", {}, "Contact", "garagedoor"};
      appoh::Member c{"Oh_Odd", "Odd", {}, "Contact", "myownicon"};
      appoh::Member d{"Oh_Meta", "Meta", {{"ohpanel", {"", {{"icon", "star"}}}}}, "Contact", "door"};
      out = {a, b, c, d};
      return true;
    };
    static bool lamp_known = false;   // the lamp's category: fetched (on_options) after the page first shows
    cbo.category = [](const std::string &item, std::string &out) {
      if (item != "Oh_Lamp" || !lamp_known)
        return false;
      out = "light";
      return true;
    };
    Recorder r;
    Engine o(r, cbo);
    o.release_wait(0);
    CHECK(o.load_design(read("boards/nspanel/nextion/display-manifest-eu.json").c_str(),
                        read("../shared/design/weather-icons.json").c_str()));
    set_state("Oh_Front", "OPEN", "OpenClosed");
    set_state("Oh_Garage", "CLOSED", "OpenClosed");
    set_state("Oh_Meta", "CLOSED", "OpenClosed");
    set_state("Oh_Odd", "CLOSED", "OpenClosed");
    set_state("Oh_Lamp", "ON", "OnOff");
    o.set_config(R"({"version": 1, "swipe": ["doors", "fixed"], "pages": [
      {"id": "doors", "type": "entities", "title": "Doors", "group": "gOhDoors", "metadata": "ohpanel", "icon": "lock"},
      {"id": "fixed", "type": "entities", "title": "Fixed", "rows": [{"item": "Oh_Lamp", "icon": "openhab"}]}]})");
    int64_t t = 1000;
    o.idle(t);
    o.start();
    o.idle(t += 5000);
    r.out.clear();
    o.on_message(loaded("entities"));
    CHECK(o.current() == "doors");
    // the members as the group lists them (openHAB's sorted by label): Front, Garage, Odd, Meta
    CHECK(r.has(std::string("row1_icon.txt=\"") + icon_glyph("door-open") + "\""));   // frontdoor, open
    CHECK(r.has(std::string("row2_icon.txt=\"") + icon_glyph("garage") + "\""));      // garagedoor, closed
    CHECK(r.has(std::string("row3_icon.txt=\"") + icon_glyph("lock") + "\""));        // not in the table: the page's
    CHECK(r.has(std::string("row4_icon.txt=\"") + icon_glyph("star") + "\""));        // its metadata's first
    set_state("Oh_Front", "CLOSED", "OpenClosed");
    r.out.clear();
    o.on_state("Oh_Front");
    CHECK(r.has(std::string("row1_icon.txt=\"") + icon_glyph("door-closed") + "\""));   // dynamic, as openHAB's
    o.on_message(event("entities", "swipe", "left"));
    r.out.clear();
    o.on_message(loaded("entities"));
    CHECK(o.current() == "fixed" && !r.has(std::string("row1_icon.txt=\"") + icon_glyph("lightbulb-on") + "\""));
    lamp_known = true;
    r.out.clear();
    o.on_options("Oh_Lamp");   // it has come: the page drawn anew
    o.on_message(loaded("entities"));
    CHECK(r.has(std::string("row1_icon.txt=\"") + icon_glyph("lightbulb-on") + "\""));
    if (g_failures) r.dump();
  }

  {  // another item's state (forum #161): "visible" shows a shortcut, a status icon, a tile only while that item is on
     // (or its condition holds), a rule with an "item" of its own colours by that item's state; a change of it draws
     // anew
    Recorder r;
    Engine v(r, cb);
    v.release_wait(0);
    CHECK(v.load_design(read("boards/nspanel/nextion/display-manifest-eu.json").c_str(),
                        read("../shared/design/weather-icons.json").c_str()));
    set_state("Vis_Burner", "OFF", "OnOff");
    set_state("Vis_Mode", "ON", "OnOff");
    v.set_config(R"({"version": 1, "swipe": ["home", "tiles"],
      "home": {"shortcuts": [{"icon": "fire", "visible": {"item": "Vis_Burner"}},
                             {"icon": "water", "item": "Vis_Mode", "show": "always",
                              "value_style": [{"item": "Vis_Burner", "equals": "OFF", "color": "#808080"}]}]},
      "pages": [{"id": "tiles", "type": "buttons", "title": "Tiles", "buttons": [
        {"label": "Heat", "icon": "fire", "item": "Vis_Mode", "visible": {"item": "Vis_Burner", "equals": "ON"}}]}]})");
    int64_t t = 1000;
    v.idle(t);
    v.start();
    v.idle(t += 5000);
    r.out.clear();
    v.on_message(loaded("home"));
    CHECK(r.has("short1_icon.txt=\"\""));                                   // the burner off: hidden
    CHECK(r.has("short2_icon.pco=33808"));                                    // the rule by the burner's state: grey
    set_state("Vis_Burner", "ON", "OnOff");
    r.out.clear();
    v.on_state("Vis_Burner");
    CHECK(r.has(std::string("short1_icon.txt=\"") + icon_glyph("fire") + "\""));   // on: shown
    CHECK(!r.has("short2_icon.pco=33808"));                                         // the rule no longer
    // a tile: an empty place while hidden, the page drawn anew as it shows
    set_state("Vis_Burner", "OFF", "OnOff");
    v.on_state("Vis_Burner");
    v.on_message(event("home", "swipe", "left"));
    r.out.clear();
    v.on_message(loaded("buttons"));
    CHECK(v.current() == "tiles" && r.has("vis tile1_hs,0"));
    set_state("Vis_Burner", "ON", "OnOff");
    r.out.clear();
    v.on_state("Vis_Burner");
    CHECK(r.has("vis tile1_hs,1"));
    if (g_failures) r.dump();
  }

  {  // a tile's confirmation: the question over its page (the QR page's design), "Yes" switches, "Cancel", the close
     // cross and the timeout do not; a question of its own ("confirm": {...}), {label} and {to} in its texts
    Callbacks cb7 = cb;
    std::vector<std::pair<std::string, std::string>> sent;
    cb7.command = [&](const std::string &item, const std::string &cmd) { sent.push_back({item, cmd}); };
    Recorder r;
    Engine c(r, cb7);
    c.release_wait(0);
    CHECK(c.load_design(read("boards/nspanel/nextion/display-manifest-eu.json").c_str(),
                        read("../shared/design/weather-icons.json").c_str()));
    set_state("Garage_Door", "OFF", "OnOff");
    set_state("Hall_Lamp", "OFF", "OnOff");
    c.set_config(R"({"version": 1, "swipe": ["tiles"], "pages": [
      {"id": "tiles", "type": "buttons", "title": "Tiles", "buttons": [
        {"label": "Hall", "icon": "lightbulb", "item": "Hall_Lamp", "confirm": true},
        {"label": "Garage", "icon": "garage", "item": "Garage_Door", "confirm": {"title": "{label}",
         "text": "Switch the garage {to}?", "icon": "garage-open", "yes": {"label": "Do it", "color": "red"},
         "timeout": 10}},
        {"label": "Plain", "icon": "lightbulb", "item": "Plain_Lamp"}]}]})");
    PanelStatus up;
    up.openhab = true;
    c.set_status(up);
    int64_t t = 1000;
    c.idle(t);
    c.start();
    c.idle(t += 5000);
    c.on_message(loaded("buttons"));
    CHECK(c.current() == "tiles");
    const auto point = [&](int x, int y) {
      nextion::Message m;
      m.kind = nextion::Message::Kind::Point;
      m.x = x;
      m.y = y;
      m.press = true;
      c.on_message(m);
      m.press = false;
      c.on_message(m);
    };
    // without "confirm": at once
    c.on_message(event("buttons", "tile3", "release"));
    c.idle(t += 10);
    CHECK(sent.size() == 1 && sent.back().first == "Plain_Lamp");
    // the standard question: the tile's label, "Switch on?", Yes / Cancel
    sent.clear();
    r.out.clear();
    c.on_message(event("buttons", "tile1", "release"));
    c.idle(t += 10);
    CHECK(sent.empty() && r.has(page_cmd("qr")) && c.current() == "tiles");
    r.out.clear();
    c.on_message(loaded("qr"));
    CHECK(r.has("title.txt=\"Hall\"") && r.has_prefix("xstr ") && r.has("sendxy=1") && r.has("tsw 255,0"));
    bool asked = false, yes = false, no = false;
    for (const std::string &l : r.out) {
      asked = asked || l.find("\"Switch on?\"") != std::string::npos;
      yes = yes || l.find("\"Yes\"") != std::string::npos;
      no = no || l.find("\"Cancel\"") != std::string::npos;
    }
    CHECK(asked && yes && no);
    point(10, 10);   // beside the buttons: nothing
    CHECK(sent.empty() && !r.has("sendxy=0"));
    // Cancel (left of the middle, at the bottom): nothing sent, the tiles again
    r.out.clear();
    point(450 / 2 - 60, 320 - 16 - 26);
    CHECK(sent.empty() && r.has("sendxy=0") && r.has(page_cmd("buttons")));
    c.on_message(loaded("buttons"));
    // asked again, Yes (right of the middle): sent
    c.on_message(event("buttons", "tile1", "release"));
    c.idle(t += 10);
    c.on_message(loaded("qr"));
    point(450 / 2 + 60, 320 - 16 - 26);
    CHECK(sent.size() == 1 && sent.back() == std::make_pair(std::string("Hall_Lamp"), std::string("ON")));
    c.on_message(loaded("buttons"));
    // a question of its own: its texts with {label} and {to}, its button's label
    sent.clear();
    r.out.clear();
    c.on_message(event("buttons", "tile2", "release"));
    c.idle(t += 10);
    c.on_message(loaded("qr"));
    bool own_text = false, own_yes = false;
    for (const std::string &l : r.out) {
      own_text = own_text || l.find("\"Switch the garage On?\"") != std::string::npos;
      own_yes = own_yes || l.find("\"Do it\"") != std::string::npos;
    }
    CHECK(r.has("title.txt=\"Garage\"") && own_text && own_yes);
    // no answer within its 10 s: let go
    c.idle(t += 9000);
    CHECK(sent.empty() && c.current() == "tiles");
    r.out.clear();
    c.idle(t += 1500);
    CHECK(sent.empty() && r.has(page_cmd("buttons")));
    c.on_message(loaded("buttons"));
    // the close cross (top right)
    c.on_message(event("buttons", "tile2", "release"));
    c.idle(t += 10);
    c.on_message(loaded("qr"));
    r.out.clear();
    point(440, 10);
    CHECK(sent.empty() && r.has(page_cmd("buttons")));
    if (g_failures) r.dump();
  }

  {  // the media page's stop item: while something plays the play button stops (ON to the item) instead of pausing,
     // drawn as a square; not playing, it plays as before
    Callbacks cb6 = cb;
    std::vector<std::pair<std::string, std::string>> sent;
    cb6.command = [&](const std::string &item, const std::string &cmd) { sent.push_back({item, cmd}); };
    Recorder r;
    Engine m(r, cb6);
    m.release_wait(0);
    CHECK(m.load_design(read("boards/nspanel/nextion/display-manifest-eu.json").c_str(),
                        read("../shared/design/weather-icons.json").c_str()));
    set_state("Stop_Player", "PLAY", "Player");
    set_state("Stop_Page", "NULL", "UnDef");
    m.set_config(R"({"version": 1, "display": {"open_page": {"item": "Stop_Page"}}, "pages": [{"id": "player", "type": "media", "title": "Kitchen",
      "control": {"item": "Stop_Player"}, "stop": {"item": "Stop_Stop"}}]})");
    PanelStatus up;
    up.openhab = true;
    m.set_status(up);
    int64_t t = 1000;
    m.idle(t);
    m.start();
    m.idle(t += 5000);
    m.on_message(loaded("home"));
    m.on_state("Stop_Page");
    set_state("Stop_Page", "player", "String");
    m.on_state("Stop_Page");
    m.on_message(loaded("media"));
    CHECK(m.current() == "player");
    const auto square = [&] {   // the stop symbol: one fill as wide as high on the disc's middle
      for (const std::string &l : r.out) {
        int x, y, w, h, c;
        if (std::sscanf(l.c_str(), "fill %d,%d,%d,%d,%d", &x, &y, &w, &h, &c) == 5 && w == h && w > 20)
          return true;
      }
      return false;
    };
    CHECK(square());
    m.on_message(event("media", "play", "release"));
    CHECK(sent.size() == 1 && sent.back() == std::make_pair(std::string("Stop_Stop"), std::string("ON")));
    set_state("Stop_Player", "PAUSE", "Player");
    r.out.clear();
    m.on_state("Stop_Player");
    CHECK(!square());   // the triangle again
    m.on_message(event("media", "play", "release"));
    CHECK(sent.size() == 2 && sent.back() == std::make_pair(std::string("Stop_Player"), std::string("PLAY")));
    if (g_failures) r.dump();
  }

  {  // hardware buttons with "open": "next" / "previous": the swipe row a page on or back, around its ends; from a page
     // not in the row its first (last) page; a screen that is off only woken, on the start page
    Callbacks cb5 = cb;
    std::vector<std::pair<int, bool>> switched;
    cb5.relay = [&](int i, bool on) { switched.push_back({i, on}); };
    Recorder r;
    Engine h(r, cb5);
    h.release_wait(0);
    set_state("Step_Page", "NULL", "UnDef");
    CHECK(h.load_design(read("boards/nspanel/nextion/display-manifest-eu.json").c_str(),
                        read("../shared/design/weather-icons.json").c_str()));
    h.set_config(R"({"version": 1, "swipe": ["home", "a", "b"],
      "display": {"screen": {"idle_brightness": 0, "idle_after": 30}, "open_page": {"item": "Step_Page"}},
      "home": {"relays": [{"label": "Back", "open": "previous"}, {"label": "Next", "open": "next"}]},
      "pages": [{"id": "a", "type": "entities", "title": "A", "rows": [{"item": "A1"}]},
                {"id": "b", "type": "entities", "title": "B", "rows": [{"item": "B1"}]},
                {"id": "c", "type": "entities", "title": "C", "rows": [{"item": "C1"}]}]})");
    int64_t t = 1000;
    h.idle(t);
    h.start();
    h.idle(t += 5000);
    h.on_message(loaded("home"));
    CHECK(h.current() == "home");
    h.hardware_button(1);
    CHECK(h.current() == "a");
    h.on_message(loaded("entities"));
    h.hardware_button(1);
    CHECK(h.current() == "b");
    h.on_message(loaded("entities"));
    h.hardware_button(1);   // past the end: around to the first
    CHECK(h.current() == "home");
    h.on_message(loaded("home"));
    h.hardware_button(0);   // back past the start: the last
    CHECK(h.current() == "b");
    h.on_message(loaded("entities"));
    h.hardware_button(0);
    CHECK(h.current() == "a" && switched.empty());
    h.on_message(loaded("entities"));
    h.on_state("Step_Page");   // its state known (NULL): a page id after it opens that page
    set_state("Step_Page", "c", "String");   // not in the row: next brings its first page, previous its last
    h.on_state("Step_Page");
    CHECK(h.current() == "c");
    h.on_message(loaded("entities"));
    h.hardware_button(1);
    CHECK(h.current() == "home");
    h.on_message(loaded("home"));
    set_state("Step_Page", "NULL", "UnDef");
    h.on_state("Step_Page");
    set_state("Step_Page", "c", "String");
    h.on_state("Step_Page");
    CHECK(h.current() == "c");
    h.on_message(loaded("entities"));
    h.hardware_button(0);
    CHECK(h.current() == "b");
    h.on_message(loaded("entities"));
    // asleep: the press only wakes it, on the start page
    h.on_message(event("entities", "swipe", "none"));
    h.idle(t += 100);
    h.idle(t += 31000);
    CHECK(h.asleep());
    h.on_message(loaded("blank"));
    h.hardware_button(1);
    h.idle(t += 100);
    CHECK(!h.asleep() && h.current() == "home" && switched.empty());
    if (g_failures) r.dump();
  }

  {  // a panel started before openHAB answers: home drawn without the weather item's state, which comes later (and
     // the time later still, or before it) -- the weather shows once the state comes
    for (int clock_first = 0; clock_first < 2; clock_first++) {
      Recorder r;
      Engine w(r, cb);
      w.release_wait(0);
      CHECK(w.load_design(read("boards/nspanel/nextion/display-manifest-eu.json").c_str(),
                          read("../shared/design/weather-icons.json").c_str()));
      g_states.erase("Wx");
      w.set_config(R"({"version": 1, "home": {"weather_feed": {"item": "Wx", "codes": "bom"}}})");
      int64_t t = 1000;
      w.idle(t);
      w.start();
      w.idle(t += 5000);
      w.on_message(loaded("home"));
      CHECK(w.current() == "home" && !r.has("outdoor.txt=\"17°\""));
      if (clock_first) {
        w.tick(1791196439);
        w.idle(t += 100);
      }
      set_state("Wx", R"({"now": {"temp": 17}, "days": [{"date": "2026-10-05", "max": 19, "min": 9, "icon": "shower"}]})",
                "String");
      r.out.clear();
      w.on_state("Wx");
      if (!clock_first) {
        w.tick(1791196439);
        w.idle(t += 100);
      }
      // only the weather block drawn again, not the page (home's "vis 255,1" would show what its hiding, not sent
      // again, hid: empty fields over the values and the relays' labels)
      CHECK(!r.has_prefix("page ") && !r.has("vis 255,1") && r.has("vis weather_pic,1"));
      CHECK(r.has("outdoor.txt=\"17°\"") && r.has_suffix_of("low", "\"19°\""));   // the high first, in the field named low
      CHECK(r.has(pic_cmd("weather_pic", "aurora", "weather_home", "partly-cloudy-day-rain")));
      if (g_failures) r.dump();
    }
  }
  {  // a relay's label from an item's state ("text", forum #181), the fixed one while it has none
    Recorder r;
    Engine w(r, cb);
    w.release_wait(0);
    CHECK(w.load_design(read("boards/nspanel/nextion/display-manifest-eu.json").c_str(),
                        read("../shared/design/weather-icons.json").c_str()));
    w.set_config(R"({"version": 1, "home": {"relays": [
      {"label": "Light", "item": "Lamp", "relay": false, "text": {"item": "Lamp_Name"}}, {"label": "Fan"}]}})");
    set_state("Lamp_Name", "NULL", "UnDef");
    int64_t t = 1000;
    w.tick(1791196439);
    w.idle(t);
    w.start();
    w.idle(t += 5000);
    r.out.clear();
    w.on_message(loaded("home"));
    CHECK(r.has("relay1_text.txt=\"Light\"") && r.has("relay2_text.txt=\"Fan\""));   // no state yet: the label
    r.out.clear();
    set_state("Lamp_Name", "Reading lamp", "String");
    w.on_state("Lamp_Name");
    w.idle(t += 100);
    CHECK(r.has("relay1_text.txt=\"Reading lamp\"") && !r.has_prefix("relay2_text.txt="));
    if (g_failures) r.dump();
  }
  {  // the start page from an item (display.start_page): a page it names is the start page while it names one
    Recorder r;
    Engine w(r, cb);
    w.release_wait(0);
    CHECK(w.load_design(read("boards/nspanel/nextion/display-manifest-eu.json").c_str(),
                        read("../shared/design/weather-icons.json").c_str()));
    set_state("Start_Page", "NULL", "UnDef");
    w.set_config(R"({"version": 1, "swipe": ["home", "a"], "display": {"start_page": {"item": "Start_Page"}},
      "pages": [{"id": "a", "type": "entities", "title": "A", "entities": []},
                {"id": "cellar", "type": "entities", "title": "Cellar", "entities": []}]})");
    int64_t t = 1000;
    w.tick(1791196439);
    w.idle(t);
    w.start();
    w.idle(t += 5000);
    CHECK(w.current() == "home");
    set_state("Start_Page", "a", "String");        // on the start page: the new one at once
    w.on_state("Start_Page");
    CHECK(w.current() == "a");
    set_state("Start_Page", "nope", "String");     // not a page: the row's first again
    w.on_state("Start_Page");
    CHECK(w.current() == "home");
    set_state("Start_Page", "cellar", "String");   // a page, but not in the row: none either
    w.on_state("Start_Page");
    CHECK(w.current() == "home");
    set_state("Start_Page", "a", "String");
    w.on_state("Start_Page");
    CHECK(w.current() == "a");
    set_state("Start_Page", "", "String");         // empty: the row's first
    w.on_state("Start_Page");
    CHECK(w.current() == "home");
    if (g_failures) r.dump();
  }
  {  // more than a press (forum #179): a double press opens a page, a hold toggles an item, a triple press switches
     // the relay; every one told to the "events" item as Tasmota names them
    Recorder r;
    Engine w(r, cb);
    w.release_wait(0);
    CHECK(w.load_design(read("boards/nspanel/nextion/display-manifest-eu.json").c_str(),
                        read("../shared/design/weather-icons.json").c_str()));
    w.set_config(R"({"version": 1, "home": {"relays": [
      {"label": "Light", "events": "Btn1_Event", "double": {"open": "p2"}, "hold": {"item": "All_Off"},
       "triple": {"relay": true}},
      {"label": "Fan", "double": {"relay": true}}]},
      "pages": [{"id": "p2", "type": "entities", "title": "Two", "entities": []}]})");
    PanelStatus online;
    online.openhab = true;
    w.set_status(online);
    int64_t t = 1000;
    w.tick(1791196439);
    w.idle(t);
    w.start();
    w.idle(t += 5000);
    w.on_message(loaded("home"));
    // what each button listens for: the first all (events), the second a double press, no hold
    CHECK(w.button_wants(0).presses == 3 && w.button_wants(0).hold);
    CHECK(w.button_wants(1).presses == 2 && !w.button_wants(1).hold);
    commands.clear();
    relays.clear();
    w.hardware_gesture(0, Gesture::Double);
    CHECK(commands.size() == 1 && commands[0] == std::make_pair(std::string("Btn1_Event"), std::string("DOUBLE")));
    CHECK(w.current() == "p2");
    commands.clear();
    w.hardware_gesture(0, Gesture::Hold);
    CHECK(commands.size() == 2 && commands[0].second == "HOLD" && commands[1].first == "All_Off");
    commands.clear();
    w.hardware_gesture(0, Gesture::Clear);   // only told
    CHECK(commands.size() == 1 && commands[0].second == "CLEAR" && relays.empty());
    w.hardware_gesture(0, Gesture::Triple);
    CHECK(!relays.empty() && relays.back() == std::make_pair(0, true));
    w.hardware_gesture(0, Gesture::Single);   // a single press as before: the relay (no item)
    CHECK(relays.back() == std::make_pair(0, false));
    commands.clear();
    w.hardware_gesture(1, Gesture::Hold);     // nothing for it, no events item
    CHECK(commands.empty() && relays.back() == std::make_pair(0, false));
    w.hardware_gesture(1, Gesture::Double);
    CHECK(relays.back() == std::make_pair(1, true));
    relays.clear();
    w.hardware_gesture(1, Gesture::Triple);   // nothing for it: three presses, as before
    CHECK(relays.size() == 3 && relays.back() == std::make_pair(1, false));
    if (g_failures) r.dump();
  }
  {  // the presses told apart: a press acts on release, at once with nothing more wanted; else after the gap, or
     // at once once as many as wanted came; a hold while down, its end on release; both buttons: nothing
    ButtonGesture b;
    const GestureWants one{1, false}, all{3, true};
    int64_t t = 0;
    auto press = [&](GestureWants w, int64_t ms, bool other = false) {
      Gesture g = b.step(true, other, t += 1000, w);
      for (int64_t at = 20; at < ms; at += 20)
        if (const Gesture x = b.step(true, other, t += 20000, w); x != Gesture::None) g = x;
      const Gesture up = b.step(false, false, t += 20000, w);
      return up != Gesture::None ? up : g;
    };
    auto wait = [&](GestureWants w, int64_t ms) {
      Gesture g = Gesture::None;
      for (int64_t at = 0; at < ms; at += 20)
        if (const Gesture x = b.step(false, false, t += 20000, w); x != Gesture::None) g = x;
      return g;
    };
    CHECK(press(one, 100) == Gesture::Single);
    CHECK(press(one, 1500) == Gesture::Single);       // no hold wanted: up to 2 s a press
    CHECK(press(one, 2500) == Gesture::None);         // longer: nothing
    CHECK(press(one, 100, true) == Gesture::None);    // the other one down too: the recovery's
    CHECK(press(all, 100) == Gesture::None && wait(all, 500) == Gesture::Single);
    CHECK(press(all, 100) == Gesture::None && wait(all, 100) == Gesture::None && press(all, 100) == Gesture::None &&
          wait(all, 500) == Gesture::Double);
    CHECK(press(all, 100) == Gesture::None && press(all, 100) == Gesture::None && press(all, 100) == Gesture::Triple);
    CHECK(press({2, false}, 100) == Gesture::None && press({2, false}, 100) == Gesture::Double);   // no wait for a third
    // a bounce between: the press before still waits for its next one
    CHECK(press(all, 100) == Gesture::None && press(all, 20) == Gesture::None && wait(all, 500) == Gesture::Single);
    // held: HOLD while down, CLEAR on release, no press
    bool held = false;
    b.step(true, false, t += 1000, all);
    for (int i = 0; i < 50; i++)
      held = held || b.step(true, false, t += 20000, all) == Gesture::Hold;
    CHECK(held && b.step(false, false, t += 20000, all) == Gesture::Clear && wait(all, 500) == Gesture::None);
  }
  {  // the weather from one item: the days a rule writes as JSON ("feed"), home's weather block from today's
     // ("weather_feed"); the days before today left out; drawn anew when the item changes and when a day begins
    Recorder r;
    Engine w(r, cb);
    w.release_wait(0);
    CHECK(w.load_design(read("boards/nspanel/nextion/display-manifest-eu.json").c_str(),
                        read("../shared/design/weather-icons.json").c_str()));
    w.set_config(R"({"version": 1, "home": {"weather_feed": {"item": "Wx", "codes": "bom"}, "weather_page": "wx"},
      "pages": [{"id": "wx", "type": "weather", "title": "Weather", "feed": {"item": "Wx", "codes": "bom"}}]})");
    // Mon 5 Oct 2026: the 4th gone, the 5th today, the 6th tomorrow
    set_state("Wx", R"({"now": {"temp": 17.25}, "days": [
      {"date": "2026-10-04", "max": 1, "min": 0, "icon": "rain"},
      {"date": "2026-10-05", "max": 19.46, "min": 9, "icon": "shower", "condition": "Shower or two.",
       "extras": [{"icon": "weather-rainy", "value": 80, "label": "Rain"}, {"icon": "weather-sunny", "value": "11", "label": "UV"}]},
      {"date": "2026-10-06", "max": 21, "min": 12, "icon": "sunny"}]})", "String");
    int64_t t = 1000;
    w.tick(1791196439);
    w.idle(t);
    w.start();
    w.idle(t += 5000);
    r.out.clear();
    w.on_message(loaded("home"));
    CHECK(r.has("outdoor.txt=\"17°\""));                                  // "now"
    CHECK(r.has_suffix_of("low", "\"19°\"") && r.has_suffix_of("high", "\"9°\""));   // today's, in whole degrees: the high first
    CHECK(r.has(pic_cmd("weather_pic", "aurora", "weather_home", "partly-cloudy-day-rain")));   // bom "shower"
    w.on_message(event("home", "weather", "release"));
    CHECK(w.current() == "wx");
    r.out.clear();
    w.on_message(loaded("weather"));
    CHECK(r.has_prefix("title.txt=\"Today · "));
    CHECK(r.has("high_line.txt=\"19°\"") && r.has("condition.txt=\"Shower or two.\""));
    CHECK(r.has(pic_cmd("weather_pic", "aurora", "weather_page", "partly-cloudy-day-rain")));
    CHECK(r.has("chip1_text.txt=\"Rain\"") && r.has("chip1_value.txt=\"80\"") && r.has("chip2_value.txt=\"11\""));
    CHECK(r.has("vis chip3_pic,0"));
    const std::string full = icon_glyph("circle-medium"), small = icon_glyph("circle-small");
    CHECK(r.has("dots.txt=\"" + full + small + "\""));   // two days: the 4th gone
    w.on_message(event("weather", "swipe", "left"));
    r.out.clear();
    w.on_message(loaded("weather"));
    CHECK(r.has_prefix("title.txt=\"Tomorrow · ") && r.has("high.txt=\"21°\""));
    CHECK(r.has(pic_cmd("weather_pic", "aurora", "weather_page", "clear-day")));
    // the item changes: the page shown drawn anew from it
    set_state("Wx", R"({"days": [{"date": "2026-10-05", "max": 18, "min": 8, "icon": "storm"},
      {"date": "2026-10-06", "max": 23, "min": 13, "icon": "cloudy"}]})", "String");
    r.out.clear();
    w.on_state("Wx");
    CHECK(!r.has_prefix("page "));   // the day drawn again where it is
    CHECK(r.has("high.txt=\"23°\"") && r.has(pic_cmd("weather_pic", "aurora", "weather_page", "cloudy")));
    // midnight: the 5th gone, the 6th today -- on home too
    w.on_message(event("weather", "close", "release"));
    w.on_message(loaded("home"));
    w.tick(1791237600);   // Tue 6 Oct 2026 00:00 local
    r.out.clear();
    w.idle(t += 1000);
    CHECK(!r.has_prefix("page ") && !r.has("vis 255,1"));
    CHECK(r.has_suffix_of("low", "\"23°\"") && r.has(pic_cmd("weather_pic", "aurora", "weather_home", "cloudy")));
    CHECK(!r.has("outdoor.txt=\"17°\""));   // no "now": no temperature
    // no icon set given: the default one (OpenWeatherMap's ids); below zero rounded as C rounds
    w.set_config(R"({"version": 1, "home": {"weather_feed": {"item": "Wx"}, "weather_page": "wx"},
      "pages": [{"id": "wx", "type": "weather", "title": "Weather", "feed": {"item": "Wx"}}]})");
    set_state("Wx", R"({"days": [{"date": "2026-10-06", "max": -0.4, "min": -2.5, "icon": "10d"}]})", "String");
    r.out.clear();
    w.on_message(loaded("home"));
    CHECK(r.has(pic_cmd("weather_pic", "aurora", "weather_home", "rain")));
    CHECK(r.has_suffix_of("low", "\"0°\"") && r.has_suffix_of("high", "\"-3°\""));   // the high first
    // no state, or a text: the page says so in one day; home shows no weather
    set_state("Wx", "No connection to the BOM", "String");
    w.on_state("Wx");
    w.on_message(event("home", "weather", "release"));
    r.out.clear();
    w.on_message(loaded("weather"));
    CHECK(r.has("condition.txt=\"No connection to the BOM\"") && !r.has("vis dots,1"));
    // drawn again over itself: a day with an icon shows it, the one after without (a text) hides it again
    set_state("Wx", R"({"days": [{"date": "2026-10-06", "max": 5, "icon": "sunny"}]})", "String");
    r.out.clear();
    w.on_state("Wx");
    CHECK(r.has("vis weather_pic,1") && r.has("high.txt=\"5°\""));
    set_state("Wx", "No connection to the BOM", "String");
    r.out.clear();
    w.on_state("Wx");
    CHECK(r.has("vis weather_pic,0") && r.has("vis condition,1"));   // its text as before: not sent again
    // no day from today on -- an empty list, or one of days gone: "–" as for no state
    for (const char *none : {R"({"days": []})", R"({"days": [{"date": "2026-10-05", "max": 1}]})"}) {
      set_state("Wx", none, "String");
      r.out.clear();
      w.on_state("Wx");
      CHECK(r.has("condition.txt=\"–\"") || !r.has_prefix("condition.txt="));   // the second: "–" already
      CHECK(!r.has("vis weather_pic,1") && !r.has_prefix("high.txt="));
    }
    // days without a date count by the days of the list: what is no day (null) does not count
    set_state("Wx", R"({"days": [null, {"max": 4}, {"max": 6}]})", "String");
    r.out.clear();
    w.on_state("Wx");
    CHECK(r.has("high.txt=\"4°\"") && !r.has_prefix("title.txt=\"Tomorrow"));
    // midnight on the third day: the day shown stays the one shown, a sheet nearer now, the dots as many as days
    set_state("Wx", R"({"days": [{"date": "2026-10-06", "max": 6}, {"date": "2026-10-07", "max": 7},
      {"date": "2026-10-08", "max": 8}]})", "String");
    w.on_state("Wx");
    for (int k = 0; k < 2; k++) {
      w.on_message(event("weather", "swipe", "left"));
      w.on_message(loaded("weather"));
    }
    CHECK(r.has("high.txt=\"8°\""));
    w.tick(1791324000);   // Wed 7 Oct 2026 00:00 local
    r.out.clear();
    w.idle(t += 1000);
    CHECK(!r.has_prefix("page ") && r.has("dots.txt=\"" + small + full + "\""));
    CHECK(!r.has_prefix("high.txt=") || r.has("high.txt=\"8°\""));   // still the 8th (unchanged: not sent again)
    CHECK(r.has_prefix("title.txt=\"Tomorrow · "));
    if (g_failures) r.dump();
  }

  {  // a tap on the clock or the date (home.clock_page) opens a page (forum #117)
    Recorder r;
    Engine h(r, cb);
    h.release_wait(0);
    CHECK(h.load_design(read("boards/nspanel/nextion/display-manifest-eu.json").c_str(),
                        read("../shared/design/weather-icons.json").c_str()));
    const auto with_clock = [&](const char *to) {
      cJSON *doc = cJSON_Parse(read("../shared/test/office.json").c_str());
      cJSON *home = cJSON_GetObjectItem(doc, "home");
      cJSON_DeleteItemFromObject(home, "clock_page");
      if (to)
        cJSON_AddItemToObject(home, "clock_page", cJSON_Parse(to));
      char *text = cJSON_PrintUnformatted(doc);
      h.set_config(text);
      cJSON_free(text);
      cJSON_Delete(doc);
    };
    const auto back_home = [&] {
      h.on_message(loaded("buttons"));
      h.on_message(event("buttons", "close", "release"));
      h.on_message(loaded("home"));
    };
    int64_t t = 1000;
    with_clock(nullptr);
    h.idle(t);
    h.start();
    h.idle(t += 5000);
    h.on_message(loaded("home"));
    h.on_message(event("home", "clock", "release"));   // none: nothing
    CHECK(h.current() == "home");
    with_clock(R"("lights")");
    h.on_message(event("home", "clock", "press"));
    CHECK(h.current() == "home");
    h.on_message(event("home", "clock", "release"));
    CHECK(h.current() == "lights");
    back_home();
    CHECK(h.current() == "home");
    if (g_failures) r.dump();
  }

  {  // background White: its fixed colours sent as variables, yellow as orange, white as black, a ring in the accent
     // round a tile that is on -- drawn after the display has drawn the tile (ref_star)
    Recorder rx;
    Engine x(rx, cb);
    x.release_wait(0);
    CHECK(x.load_design(read("boards/nspanel/nextion/display-manifest-eu.json").c_str(),
                        read("../shared/design/weather-icons.json").c_str()));
    std::string cfg = read("../shared/test/office.json");
    cfg.replace(cfg.find("\"display\": {"), 12, "\"display\": {\"background\": \"white\", ");
    x.set_config(cfg);
    x.tick(1791196439);
    x.start();
    x.on_message(loaded("home"));
    CHECK(rx.has("th_tile=59164"));    // #e0e0e0
    CHECK(rx.has("th_title=0"));       // a light background's title: its text, black
    CHECK(rx.has("th_text=0") && rx.has("th_accent=532"));   // black, #0040a0
    CHECK(color565("yellow") == 64800 && color565("white") == 0);   // #ffa500; black
    set_state("DeskLamp_Switch", "ON", "OnOff");
    x.on_message(event("home", "swipe", "left"));
    rx.out.clear();
    x.on_message(loaded("buttons"));
    const auto ring_fill = [&rx](size_t from) {   // a fill in the accent at or after `from`
      for (size_t i = from; i < rx.out.size(); i++)
        if (rx.out[i].rfind("fill ", 0) == 0 && rx.out[i].size() > 4 && rx.out[i].compare(rx.out[i].size() - 4, 4, ",532") == 0)
          return static_cast<int>(i);
      return -1;
    };
    CHECK(rx.pos("ref_star") >= 0 && ring_fill(0) > rx.pos("ref_star"));
    CHECK(rx.has("tile1_name.pco=0"));   // the text on a tile that is on: black (no colours turned round)
    // off: no ring (the tile's picture drawn anew takes it away); on again: drawn after the tile
    rx.out.clear();
    set_state("DeskLamp_Switch", "OFF", "OnOff");
    x.on_state("DeskLamp_Switch");
    CHECK(ring_fill(0) < 0);
    // the ring painted over in the tile's colour: the tile's pictures on and off are one with a ring, the display
    // draws nothing anew when it goes off
    const auto erased = [&rx] {
      for (const std::string &c : rx.out)
        if (c.rfind("fill ", 0) == 0 && c.size() > 6 && c.compare(c.size() - 6, 6, ",59164") == 0)
          return true;
      return false;
    };
    CHECK(erased() && rx.pos("ref_star") >= 0);
    rx.out.clear();
    set_state("DeskLamp_Switch", "ON", "OnOff");
    x.on_state("DeskLamp_Switch");
    CHECK(ring_fill(0) > rx.pos("ref_star") && rx.pos("ref_star") >= 0);
    // a colour of the configuration's theme read as it shows on the background: "yellow" as orange on White
    std::string yellow = cfg;
    yellow.replace(yellow.find("\"display\": {"), 12, "\"display\": {\"theme\": {\"accent\": \"yellow\"}, ");
    rx.out.clear();
    x.set_config(yellow);
    CHECK(rx.has("th_accent=64800"));
    set_palette_overrides({});   // the palette as it is for what follows
    if (g_failures) rx.dump();
  }

  if (g_failures) {
    std::fprintf(stderr, "%d engine check(s) failed\n", g_failures);
    return 1;
  }
  std::printf("engine: all checks passed\n");
  return 0;
}
