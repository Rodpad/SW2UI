// SW2 front ends: self-update from the app's GitHub releases. See updater.h.
#include "updater.h"
#include "boxart.h"  // boxart::netUp(): sockets and curl, started once for the app
#include "json.h"

#include <switch.h>
#include <curl/curl.h>
#include <stdio.h>
#include <string.h>
#include <atomic>
#include <mutex>
#include <vector>

namespace updater {

static Config cfg;
static std::mutex mu;
static Status st;                       // guarded by mu
static std::string assetUrl;            // the checked release's file (thread -> download)
static uint64_t assetSize = 0;
static std::atomic<bool> cancel{false};
static Thread thread; static bool made = false;
static int job = 0;                     // 1 check, 2 download
static Channel channel = STABLE;

static void setPhase(Phase p, const std::string& msg = "") { std::lock_guard<std::mutex> g(mu); st.phase = p; st.message = msg; }
Status status() { std::lock_guard<std::mutex> g(mu); return st; }
void configure(const Config& c) { cfg = c; }
void reset() { if (made && (status().phase == CHECKING || status().phase == DOWNLOADING)) return; std::lock_guard<std::mutex> g(mu); st = Status(); }

// ---- versions ----
// "v1.7.0-experimental.6" and "1.7.0-exp.6" are the same; a release (no suffix) is newer than its previews.
struct Ver { int n[3] = {0, 0, 0}; int pre = -1; };  // pre: -1 a release, else the preview number
static Ver parse(std::string v) {
  Ver r;
  if (!v.empty() && (v[0] == 'v' || v[0] == 'V')) v.erase(0, 1);
  sscanf(v.c_str(), "%d.%d.%d", &r.n[0], &r.n[1], &r.n[2]);
  size_t dash = v.find('-');
  if (dash != std::string::npos) {
    size_t dot = v.rfind('.');
    r.pre = dot != std::string::npos && dot > dash ? atoi(v.c_str() + dot + 1) : 0;
  }
  return r;
}
int compareVersions(const std::string& a, const std::string& b) {
  const Ver x = parse(a), y = parse(b);
  for (int i = 0; i < 3; i++) if (x.n[i] != y.n[i]) return x.n[i] < y.n[i] ? -1 : 1;
  if (x.pre == y.pre) return 0;
  if (x.pre < 0) return 1;   // a release beats its previews
  if (y.pre < 0) return -1;
  return x.pre < y.pre ? -1 : 1;
}
std::string friendlyVersion(const std::string& v) {
  const Ver x = parse(v);
  std::string s = std::to_string(x.n[0]) + "." + std::to_string(x.n[1]) + "." + std::to_string(x.n[2]);
  return x.pre < 0 ? s : s + " Preview " + std::to_string(x.pre);
}
static std::string asAppVersion(const std::string& tag) {  // "v1.7.0-experimental.6" -> "1.7.0-exp.6"
  const Ver x = parse(tag);
  std::string s = std::to_string(x.n[0]) + "." + std::to_string(x.n[1]) + "." + std::to_string(x.n[2]);
  return x.pre < 0 ? s : s + "-exp." + std::to_string(x.pre);
}

// ---- HTTPS ----
static int abortIfCancelled(void*, curl_off_t, curl_off_t, curl_off_t, curl_off_t) { return cancel ? 1 : 0; }
static size_t toString(char* p, size_t sz, size_t n, void* ud) { ((std::string*)ud)->append(p, sz * n); return sz * n; }
struct Sink { FILE* f; };
static size_t toFile(char* p, size_t sz, size_t n, void* ud) {
  Sink* k = (Sink*)ud;
  const size_t w = fwrite(p, 1, sz * n, k->f);
  std::lock_guard<std::mutex> g(mu); st.got += w;
  return w;
}
static CURL* handle() {
  CURL* c = curl_easy_init();
  if (!c) return nullptr;
  curl_easy_setopt(c, CURLOPT_CAINFO, "romfs:/net/cacert.pem");
  curl_easy_setopt(c, CURLOPT_FOLLOWLOCATION, 1L);  // release files redirect to GitHub's file storage
  curl_easy_setopt(c, CURLOPT_USERAGENT, cfg.userAgent.c_str());
  curl_easy_setopt(c, CURLOPT_CONNECTTIMEOUT, 15L);
  curl_easy_setopt(c, CURLOPT_LOW_SPEED_LIMIT, 1024L);  // gives up when stalled (under 1 KB/s for 30 s)
  curl_easy_setopt(c, CURLOPT_LOW_SPEED_TIME, 30L);
  curl_easy_setopt(c, CURLOPT_XFERINFOFUNCTION, abortIfCancelled);
  curl_easy_setopt(c, CURLOPT_NOPROGRESS, 0L);
  return c;
}
static long getText(const std::string& url, std::string& out, std::string& err) {
  CURL* c = handle();
  if (!c) { err = "could not start a download"; return -1; }
  struct curl_slist* h = curl_slist_append(nullptr, "Accept: application/vnd.github+json");
  curl_easy_setopt(c, CURLOPT_HTTPHEADER, h);
  curl_easy_setopt(c, CURLOPT_URL, url.c_str());
  curl_easy_setopt(c, CURLOPT_WRITEFUNCTION, toString);
  curl_easy_setopt(c, CURLOPT_WRITEDATA, &out);
  curl_easy_setopt(c, CURLOPT_TIMEOUT, 60L);
  long code = -1;
  const CURLcode r = curl_easy_perform(c);
  if (r == CURLE_OK) curl_easy_getinfo(c, CURLINFO_RESPONSE_CODE, &code);
  else err = curl_easy_strerror(r);
  curl_slist_free_all(h); curl_easy_cleanup(c);
  return code;
}

// ---- the thread ----
static void doCheck() {
  std::string body, err;
  const std::string base = "https://api.github.com/repos/" + cfg.repo + "/releases";
  const long code = getText(channel == STABLE ? base + "/latest" : base + "?per_page=10", body, err);
  if (cancel) { setPhase(IDLE); return; }
  if (code == 404 && channel == STABLE) { setPhase(FAILED, "There is no stable version yet."); return; }
  if (code != 200) { setPhase(FAILED, code < 0 ? "Could not reach GitHub (" + err + "). Check the internet connection." : "GitHub answered " + std::to_string(code) + ". Try again later."); return; }
  Json j;
  if (!Json::parse(body, j)) { setPhase(FAILED, "GitHub's answer could not be read."); return; }
  const Json* rel = nullptr;
  if (channel == STABLE) rel = &j;
  else if (j.isArr()) for (auto& r : j.a) { const Json* d = r.get("draft"); if (!(d && d->isBool() && d->b)) { rel = &r; break; } }  // the newest of any kind
  const Json* tag = rel ? rel->get("tag_name") : nullptr;
  if (!tag || !tag->isStr()) { setPhase(FAILED, "No version was found."); return; }
  std::string url; uint64_t size = 0;
  if (const Json* as = rel->get("assets")) if (as->isArr())
    for (auto& a : as->a) {
      const Json* n = a.get("name"); const Json* u = a.get("browser_download_url"); const Json* s = a.get("size");
      if (n && n->isStr() && n->s == cfg.asset && u && u->isStr()) { url = u->s; size = s && s->isNum() ? (uint64_t)s->n : 0; break; }
    }
  assetUrl = url; assetSize = size;
  std::lock_guard<std::mutex> g(mu);
  st.latestVersion = asAppVersion(tag->s);
  st.compare = compareVersions(st.latestVersion, cfg.version);
  st.hasAsset = !url.empty() && size > 0;
  st.size = size; st.got = 0;
  st.phase = CHECKED; st.message.clear();
}
static bool looksLikeNro(const std::string& path, uint64_t size) {
  FILE* f = fopen(path.c_str(), "rb");
  if (!f) return false;
  char magic[4] = {0};
  const bool ok = fseek(f, 0x10, SEEK_SET) == 0 && fread(magic, 1, 4, f) == 4 && !memcmp(magic, "NRO0", 4) &&
                  fseek(f, 0, SEEK_END) == 0 && (uint64_t)ftell(f) == size;
  fclose(f);
  return ok;
}
static void doDownload() {
  const std::string part = cfg.selfPath + ".update.part", done = cfg.selfPath + ".update";
  remove(part.c_str());
  FILE* f = fopen(part.c_str(), "wb");
  if (!f) { setPhase(FAILED, "Could not write to the SD card."); return; }
  { std::lock_guard<std::mutex> g(mu); st.got = 0; st.size = assetSize; }
  CURL* c = handle();
  long code = -1; std::string err;
  if (c) {
    Sink k{f};
    curl_easy_setopt(c, CURLOPT_URL, assetUrl.c_str());
    curl_easy_setopt(c, CURLOPT_WRITEFUNCTION, toFile);
    curl_easy_setopt(c, CURLOPT_WRITEDATA, &k);
    const CURLcode r = curl_easy_perform(c);
    if (r == CURLE_OK) curl_easy_getinfo(c, CURLINFO_RESPONSE_CODE, &code); else err = curl_easy_strerror(r);
    curl_easy_cleanup(c);
  }
  const bool written = fclose(f) == 0;
  if (cancel) { remove(part.c_str()); setPhase(IDLE); return; }
  if (code != 200 || !written || !looksLikeNro(part, assetSize)) {
    remove(part.c_str());
    setPhase(FAILED, code == 200 ? "The download was incomplete. Try again." : code < 0 ? "The download failed (" + err + ")." : "GitHub answered " + std::to_string(code) + ".");
    return;
  }
  remove(done.c_str());
  if (rename(part.c_str(), done.c_str()) != 0) { remove(part.c_str()); setPhase(FAILED, "Could not save the download."); return; }
  setPhase(DOWNLOADED);
}
static void threadMain(void*) { if (job == 1) doCheck(); else doDownload(); }
static bool startJob(int j, Phase p) {
  if (made) {
    const Phase now = status().phase;
    if (now == CHECKING || now == DOWNLOADING) return false;
    threadWaitForExit(&thread); threadClose(&thread); made = false;
  }
  if (!boxart::netUp()) { setPhase(FAILED, "The network could not be started."); return true; }
  job = j; setPhase(p);
  Result rc = threadCreate(&thread, threadMain, nullptr, nullptr, 256 * 1024, 0x2C, -2);
  if (R_SUCCEEDED(rc)) rc = threadStart(&thread);
  if (R_FAILED(rc)) { setPhase(FAILED, "Could not start the update."); return true; }
  made = true;
  return true;
}
bool check(Channel ch) { channel = ch; return startJob(1, CHECKING); }
bool download() { if (assetUrl.empty()) return false; return startJob(2, DOWNLOADING); }
void abort() {  // the player cancelled: the transfer ends, its partial file goes
  if (made) { cancel = true; threadWaitForExit(&thread); threadClose(&thread); made = false; cancel = false; }
  std::lock_guard<std::mutex> g(mu); st = Status();
}
void stop() {
  if (!made) return;
  cancel = true;
  threadWaitForExit(&thread); threadClose(&thread); made = false;
  cancel = false;
}

// ---- install ----
bool install(std::string& error) {
  const std::string self = cfg.selfPath, update = self + ".update", old = self + ".old";
  if (!looksLikeNro(update, assetSize)) { error = "The downloaded file is missing or damaged."; return false; }
  remove(old.c_str());
  if (rename(self.c_str(), old.c_str()) != 0) { error = "The app's file could not be replaced."; return false; }
  if (rename(update.c_str(), self.c_str()) != 0) {
    rename(old.c_str(), self.c_str());  // put the running version back
    error = "The new version could not be put in place.";
    return false;
  }
  return true;
}
void cleanup() {
  if (cfg.selfPath.empty()) return;
  remove((cfg.selfPath + ".old").c_str());
  remove((cfg.selfPath + ".update.part").c_str());
}

}  // namespace updater
