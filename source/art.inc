// SW2 front ends (shared, included into each app's main.cpp): downloaded titles, box art covers (decoded in the background) and the details panel's images.
// The app gives: artSystem(), GRID_ASPECT, DATA_DIR, record(), stripNes(), nowMs().
// Downloaded titles, by file name ("" when a game has none), read once from its details file.
// All of them are kept in art/titles.json too, so a start reads one file instead of one a game (each a search of a
// folder of hundreds of files). Rebuilt after a download run.
static std::map<string, string> titleCache;
static bool titleIndexLoaded = false, titleIndexDirty = false;
static string titleIndexPath() { return string(DATA_DIR) + "/art/titles.json"; }
// The details folder's file names, read once (one pass over the folder, not a search of it a game).
static std::set<string> infoFiles; static bool infoFilesRead = false;
static bool hasInfoFile(const string& name) {
  const string p = boxart::infoPath(artSystem(), name);
  const size_t slash = p.rfind('/');
  if (!infoFilesRead) {
    infoFilesRead = true; infoFiles.clear();
    if (DIR* d = opendir(p.substr(0, slash).c_str())) { while (struct dirent* e = readdir(d)) infoFiles.insert(e->d_name); closedir(d); }
  }
  return infoFiles.count(p.substr(slash + 1)) > 0;
}
static void loadTitleIndex() {
  titleIndexLoaded = true;
  string t; Json j;
  if (readText(titleIndexPath(), t) && Json::parse(t, j) && j.type == Json::OBJ)
    for (auto& kv : j.o) if (kv.second.isStr()) titleCache.emplace(kv.first, kv.second.s);
}
static void saveTitleIndex() {
  titleIndexDirty = false;
  Json j = Json::object();
  for (auto& kv : titleCache) j.o.emplace_back(kv.first, Json::string(kv.second));
  writeText(titleIndexPath(), j.dump());
}
// After a download run: titles read again from the details files (and the index written anew).
static void resetTitles() { titleCache.clear(); titleIndexLoaded = true; infoFilesRead = false; remove(titleIndexPath().c_str()); }
static string displayName(const string& name) {
  if (gameTitles) {
    if (!titleIndexLoaded) loadTitleIndex();
    auto it = titleCache.find(name);
    if (it == titleCache.end()) {
      string t, title; Json j;
      if (hasInfoFile(name) && readText(boxart::infoPath(artSystem(), name), t) && Json::parse(t, j) && j.type == Json::OBJ)
        if (const Json* v = j.get("title")) if (v->isStr()) title = v->s;
      it = titleCache.emplace(name, title).first;
      titleIndexDirty = true;
    }
    if (!it->second.empty()) return it->second;
  }
  return stripNes(name);
}
static bool readRom(const Rom& rom, vector<uint8_t>& data, string& err);
// The box art run's progress: "3 / 10 · Sparkster"; the database step as a percentage.
static string boxArtProgress() {
  auto& b = boxart::status();
  if (b.phase == 1 || b.phase == 2) {
    const int pc = b.phase == 2 ? 100 : b.sizeMB > 0 ? std::min(99, b.gotMB * 100 / b.sizeMB) : 0;
    return "Preparing the game database: " + std::to_string(pc) + "%";
  }
  string t = std::to_string(std::min(b.total.load(), b.done.load() + 1)) + " / " + std::to_string(b.total.load());
  if (b.current[0]) t += string("  \u00b7  ") + b.current;  // the title being looked up
  return t;
}
static int boxArtRow = 0;  // which download row started the run (its row shows the progress): 0 missing, 1 all again, 2 test
static void startBoxArt(bool again, int limit = 0) {
  boxArtRow = limit ? 2 : again ? 1 : 0;
  vector<boxart::Game> games;
  for (auto& r : allRoms) games.push_back(boxart::Game{r.name, r.dir + "/" + r.name});
  std::stable_sort(games.begin(), games.end(), [](const boxart::Game& a, const boxart::Game& b) { return naturalLess(stripNes(a.name), stripNes(b.name)); });  // A-Z
  std::map<string, string> dirOf; for (auto& r : allRoms) dirOf[r.name] = r.dir;
  auto read = [dirOf](const boxart::Game& g, std::vector<uint8_t>& out) { auto it = dirOf.find(g.name); string err; return it != dirOf.end() && readRom(Rom{g.name, it->second}, out, err); };
  static bool logSet = false;
  if (!logSet) { boxart::setLog([](const char* l) { record("%s", l); }); logSet = true; }
  if (boxart::start(artSystem(), games, again, read, limit)) showToast("Looking for box art...", 2500);
  else if (!boxart::status().message.empty()) showToast(boxart::status().message, 4000);
}
struct ArtTex {
  gfx::Image* img = nullptr; gfx::Image* back = nullptr; gfx::Image* spineImg = nullptr;  // box front, back, spine
  gfx::Image* snap = nullptr;  // a gameplay screenshot
  Color spine{0.2f, 0.2f, 0.25f, 1}; bool tried = false;
  bool loading = false;  // its images are being decoded (in the background)
  Color sideColor{0, 0, 0, 1};  // the edges without an image: black, or the side image's average colour
  float sideRatio = 0;  // the side image's short edge against its long one (the box's depth against its length), 0 without one
  bool hasInfo = false; string title, line, line2, bio, source;  // details (boxart::infoPath): publisher; year and genre
};
static std::map<string, ArtTex> artCache;
static int artGeneration = 0;  // a decode asked for before the cache was cleared is thrown away
// The grid's covers: the front image only, a few loaded each frame (no stall on a first view), at most
// COVER_MAX kept (the longest unseen goes).
struct Cover { gfx::Image* img = nullptr; bool tried = false; double used = 0; };  // tried: decoded (img, or none: no art)
static std::map<string, Cover> coverCache;
static const size_t COVER_MAX = 200;  // (the screen, and two pages above and below it, several times over)
// New art downloaded: a cover is loaded again (all of them, or only those still without one), the old image kept
// on screen until its new one is in, so nothing flashes.
static void staleCovers(bool all) { for (auto& kv : coverCache) if (all || !kv.second.img) kv.second.tried = false; }
// The details panel's textures are freed with the cache (earlier builds lost them each time new art arrived).
static void clearArtCache() {
  for (auto& kv : artCache) for (gfx::Image* im : {kv.second.img, kv.second.back, kv.second.spineImg, kv.second.snap}) if (im) gfx::imageDestroy(im);
  artCache.clear();
  artGeneration++;
}
// An image of one flat colour (a placeholder some art sources have, e.g. a plain green box back): no art.
static bool plainImage(const uint32_t* px, size_t count) {
  if (count < 64) return true;
  double sum[3] = {0, 0, 0}, sq[3] = {0, 0, 0}; int n = 0;
  for (size_t i = 0; i < count; i += count / 997 + 1, n++)
    for (int k = 0; k < 3; k++) { const double v = (px[i] >> (8 * k)) & 255; sum[k] += v; sq[k] += v * v; }
  double var = 0;
  for (int k = 0; k < 3; k++) var += sq[k] / n - (sum[k] / n) * (sum[k] / n);
  return var < 3 * 6 * 6;  // under about 6 levels of spread in each channel
}
extern "C" unsigned char* stbi_load_from_memory(const unsigned char* buffer, int len, int* x, int* y, int* comp, int req_comp);
extern "C" int stbi_info_from_memory(const unsigned char* buffer, int len, int* x, int* y, int* comp);
typedef void stbi_write_func(void* context, void* data, int size);
extern "C" int stbi_write_jpg_to_func(stbi_write_func* func, void* context, int x, int y, int comp, const void* data, int quality);
// An image file (JPEG or PNG), decoded (RGBA): a damaged file is refused before decoding when its size is absurd
// (downloads are at most 640 px).
static unsigned char* decodeFile(const string& path, int& w, int& h) {
  int n = 0; w = h = 0;
  if (!stbi_info(path.c_str(), &w, &h, &n) || w <= 0 || h <= 0 || w > 4096 || h > 4096) return nullptr;
  return stbi_load(path.c_str(), &w, &h, &n, 4);
}

#include <atomic>
#include <unistd.h>
// OPTIMISED ARTWORK: each cover re-encoded once as a JPEG (it decodes several times faster than the downloaded PNG)
// and kept with the others in one file, art/covers.pack (reading a cover is then no search of a folder of
// thousands). Built in the background ("Optimising artwork 3 / 845"), again for a cover whose image changed; until
// then a cover comes from its own file as before. A record: "SW2C", the name's length, the JPEG's length, the
// image file's size and time (to see it changed), the name, the JPEG.
static Mutex coverMx; static CondVar coverCv;  // the decoding threads' lists, and the pack's index
struct PackEntry { uint64_t off = 0; uint32_t len = 0; uint64_t srcSize = 0, srcTime = 0; };
static std::map<string, PackEntry> packIndex;  // (coverMx)
static uint64_t packEnd = 0;
static string packPath() { return string(DATA_DIR) + "/art/covers.pack"; }
static const int PACK_HEAD = 4 + 4 + 4 + 8 + 8;
static uint32_t getU32(const uint8_t* p) { return p[0] | p[1] << 8 | p[2] << 16 | (uint32_t)p[3] << 24; }
static uint64_t getU64(const uint8_t* p) { return getU32(p) | (uint64_t)getU32(p + 4) << 32; }
static void putU32(vector<uint8_t>& v, uint32_t x) { for (int i = 0; i < 4; i++) v.push_back((x >> (8 * i)) & 255); }
static void putU64(vector<uint8_t>& v, uint64_t x) { putU32(v, (uint32_t)x); putU32(v, (uint32_t)(x >> 32)); }
// Reads the pack's index (its records' headers); a record cut short (the app stopped while writing it) is cut off.
// Rebuilt from nothing when most of it is images since replaced.
static void packLoad() {
  packIndex.clear(); packEnd = 0;
  FILE* f = fopen(packPath().c_str(), "rb");
  if (!f) return;
  uint64_t live = 0;
  for (;;) {
    uint8_t h[PACK_HEAD];
    if (fread(h, 1, PACK_HEAD, f) != (size_t)PACK_HEAD || memcmp(h, "SW2C", 4)) break;
    const uint32_t nl = getU32(h + 4), jl = getU32(h + 8);
    if (nl == 0 || nl > 1024 || jl == 0 || jl > 8 * 1024 * 1024) break;
    string name(nl, '\0');
    if (fread(&name[0], 1, nl, f) != nl) break;
    PackEntry e; e.off = packEnd + PACK_HEAD + nl; e.len = jl; e.srcSize = getU64(h + 12); e.srcTime = getU64(h + 20);
    if (fseek(f, jl, SEEK_CUR) != 0) break;
    if ((uint64_t)ftell(f) != e.off + jl) break;
    auto it = packIndex.find(name);
    if (it != packIndex.end()) live -= it->second.len;
    packIndex[name] = e; live += jl;
    packEnd = e.off + jl;
  }
  fseek(f, 0, SEEK_END); const uint64_t size = (uint64_t)ftell(f);
  fclose(f);
  if (size != packEnd) if (FILE* t = fopen(packPath().c_str(), "r+b")) { ftruncate(fileno(t), (off_t)packEnd); fclose(t); }  // (a record cut short)
  if (packEnd > 0 && packEnd - live > live) { packIndex.clear(); packEnd = 0; remove(packPath().c_str()); }  // mostly replaced images: anew
}
// A cover from the pack, decoded; nullptr if it is not there (or cannot be read).
static unsigned char* packDecode(const string& name, int& w, int& h) {
  PackEntry e;
  mutexLock(&coverMx);
  auto it = packIndex.find(name);
  const bool have = it != packIndex.end();
  if (have) e = it->second;
  mutexUnlock(&coverMx);
  if (!have) return nullptr;
  FILE* f = fopen(packPath().c_str(), "rb");
  if (!f) return nullptr;
  vector<uint8_t> jpg(e.len);
  const bool ok = fseek(f, (long)e.off, SEEK_SET) == 0 && fread(jpg.data(), 1, e.len, f) == e.len;
  fclose(f);
  int n = 0;
  return ok ? stbi_load_from_memory(jpg.data(), (int)jpg.size(), &w, &h, &n, 4) : nullptr;
}

// Covers are decoded (JPEG / PNG) on their own threads, the ones on screen first, then a page above and below;
// the main thread only makes textures of them (a few a frame), so paging fast does not stall or show empty slots
// for long. The details panel's images (front, back, side) are decoded there too, ahead of the covers.
struct CoverJob { string name, path; };
struct CoverDone { string name; int w = 0, h = 0; unsigned char* px = nullptr; };
struct PanelImg { int w = 0, h = 0; unsigned char* px = nullptr; };
struct PanelDone { string name; int gen = 0; PanelImg front, back, side; Color spine{0.2f, 0.2f, 0.25f, 1}, sideColor{0, 0, 0, 1}; float sideRatio = 0; };
static vector<CoverJob> coverWanted;  // what to decode next, most wanted first (set again every frame)
static vector<CoverDone> coverDone;   // decoded, waiting for their textures
static vector<std::pair<string, int>> panelWanted;  // the details panel's game (and the cache's generation then)
static vector<PanelDone> panelDone;
static std::set<string> coverBusy;    // being decoded now
static const int COVER_THREADS = 3;
static Thread coverThreads[COVER_THREADS]; static int coverThreadCount = 0; static bool coverThreadUp = false, coverStopping = false;
static vector<string> coverWantNow;   // this frame's wanted covers, in order
static void freePanel(PanelDone& d) { for (PanelImg* im : {&d.front, &d.back, &d.side}) if (im->px) { stbi_image_free(im->px); im->px = nullptr; } }
// The details panel's images, and what is worked out from them (all off the main thread).
static PanelDone decodePanel(const string& name, int gen) {
  PanelDone d; d.name = name; d.gen = gen;
  const boxart::System sys = artSystem();
  d.front.px = decodeFile(boxart::artPath(sys, name), d.front.w, d.front.h);
  if (!d.front.px) return d;
  d.back.px = decodeFile(boxart::backPath(sys, name), d.back.w, d.back.h);
  if (d.back.px && plainImage((const uint32_t*)d.back.px, (size_t)d.back.w * d.back.h)) { stbi_image_free(d.back.px); d.back.px = nullptr; }  // (a flat placeholder)
  d.side.px = decodeFile(boxart::spinePath(sys, name), d.side.w, d.side.h);
  if (d.side.px && plainImage((const uint32_t*)d.side.px, (size_t)d.side.w * d.side.h)) { stbi_image_free(d.side.px); d.side.px = nullptr; }
  if (d.side.px) {  // the side: its proportions give the box's depth, its average colour the two plain edges
    d.sideRatio = (float)std::min(d.side.w, d.side.h) / std::max(d.side.w, d.side.h);
    double r = 0, g = 0, b = 0; const uint32_t* q = (const uint32_t*)d.side.px; const size_t n = (size_t)d.side.w * d.side.h;
    for (size_t i = 0; i < n; i++) { r += q[i] & 255; g += (q[i] >> 8) & 255; b += (q[i] >> 16) & 255; }
    d.sideColor = Color{(float)(r / (n * 255.0)), (float)(g / (n * 255.0)), (float)(b / (n * 255.0)), 1};
  }
  {  // the top and bottom: the front's left edge, averaged and darkened
    double r = 0, g = 0, b = 0; const int w = d.front.w, h = d.front.h, edge = std::max(1, w / 30); const uint32_t* px = (const uint32_t*)d.front.px;
    for (int y = 0; y < h; y++) for (int x = 0; x < edge; x++) { const uint32_t p = px[y * w + x]; r += p & 255; g += (p >> 8) & 255; b += (p >> 16) & 255; }
    const double n = (double)h * edge * 255;
    d.spine = Color{(float)(r / n * 0.8), (float)(g / n * 0.8), (float)(b / n * 0.8), 1};
  }
  return d;
}
static void coverMain(void*) {
  for (;;) {
    mutexLock(&coverMx);
    while (!coverStopping && coverWanted.empty() && panelWanted.empty()) condvarWait(&coverCv, &coverMx);
    if (coverStopping) { mutexUnlock(&coverMx); return; }
    if (!panelWanted.empty()) {  // the panel first
      const auto job = panelWanted.front();
      panelWanted.erase(panelWanted.begin());
      mutexUnlock(&coverMx);
      PanelDone d = decodePanel(job.first, job.second);
      mutexLock(&coverMx); panelDone.push_back(d); mutexUnlock(&coverMx);
      continue;
    }
    const CoverJob job = coverWanted.front();
    coverWanted.erase(coverWanted.begin());
    coverBusy.insert(job.name);
    mutexUnlock(&coverMx);
    CoverDone d; d.name = job.name;
    d.px = packDecode(job.name, d.w, d.h);  // the optimised copy, else the image file
    if (!d.px) d.px = decodeFile(job.path, d.w, d.h);
    mutexLock(&coverMx);
    coverDone.push_back(d); coverBusy.erase(job.name);
    mutexUnlock(&coverMx);
  }
}

// The optimiser: one low-priority thread, after any box art download, through every game with art.
static Thread optThread; static bool optUp = false;
static std::atomic<bool> optStop{false}, optRunning{false};
static std::atomic<int> optTotal{0}, optDone{0};
static vector<string> optNames;  // the games to look at (handed over at the start)
static vector<string> optRedone;  // covers optimised again (their image changed): loaded again (coverMx)
static void jpgOut(void* ctx, void* data, int size) { auto* v = (vector<uint8_t>*)ctx; v->insert(v->end(), (uint8_t*)data, (uint8_t*)data + size); }
static void optMain(void*) {
  while (!optStop && boxart::status().running) svcSleepThread(500000000ULL);  // (after a download: its images are final)
  const boxart::System sys = artSystem();
  vector<std::pair<string, struct stat>> todo;
  for (const string& name : optNames) {  // what has no optimised copy, or an older one
    if (optStop) return;
    struct stat st;
    if (stat(boxart::artPath(sys, name).c_str(), &st) != 0) continue;  // (no art)
    mutexLock(&coverMx);
    auto it = packIndex.find(name);
    const bool fresh = it != packIndex.end() && it->second.srcSize == (uint64_t)st.st_size && it->second.srcTime == (uint64_t)st.st_mtime;
    mutexUnlock(&coverMx);
    if (!fresh) todo.push_back({name, st});
  }
  if (todo.empty()) return;
  optDone = 0; optTotal = (int)todo.size(); optRunning = true;
  FILE* f = fopen(packPath().c_str(), "r+b");
  if (!f) f = fopen(packPath().c_str(), "w+b");
  if (f) {
    for (auto& t : todo) {
      while (running && !optStop) svcSleepThread(200000000ULL);  // (never while a game runs: it gets every cycle)
      if (optStop || boxart::status().running) break;  // (a download started: again after it)
      int w = 0, h = 0;
      unsigned char* px = decodeFile(boxart::artPath(sys, t.first), w, h);
      if (px) {
        vector<uint8_t> jpg; jpg.reserve(128 * 1024);
        const bool ok = stbi_write_jpg_to_func(jpgOut, &jpg, w, h, 4, px, 90) && !jpg.empty();
        stbi_image_free(px);
        if (ok) {
          vector<uint8_t> rec; rec.reserve(PACK_HEAD + t.first.size() + jpg.size());
          rec.insert(rec.end(), {'S', 'W', '2', 'C'}); putU32(rec, (uint32_t)t.first.size()); putU32(rec, (uint32_t)jpg.size());
          putU64(rec, (uint64_t)t.second.st_size); putU64(rec, (uint64_t)t.second.st_mtime);
          rec.insert(rec.end(), t.first.begin(), t.first.end()); rec.insert(rec.end(), jpg.begin(), jpg.end());
          if (fseek(f, (long)packEnd, SEEK_SET) == 0 && fwrite(rec.data(), 1, rec.size(), f) == rec.size() && fflush(f) == 0) {
            PackEntry e; e.off = packEnd + PACK_HEAD + t.first.size(); e.len = (uint32_t)jpg.size(); e.srcSize = t.second.st_size; e.srcTime = t.second.st_mtime;
            mutexLock(&coverMx); packIndex[t.first] = e; packEnd += rec.size(); optRedone.push_back(t.first); mutexUnlock(&coverMx);
          } else break;  // (the card is full, or the file cannot be written: as it was)
        }
      }
      optDone++;
    }
    fclose(f);
  }
  optRunning = false;
}
static void optimiseStop() {
  if (!optUp) return;
  optStop = true; threadWaitForExit(&optThread); threadClose(&optThread); optUp = false; optRunning = false;
}
static void optimiseArt() {  // (again: after a download run)
  optimiseStop();
  optNames.clear(); for (auto& r : allRoms) optNames.push_back(r.name);
  optStop = false; optDone = 0; optTotal = 0;
  u64 mask = 0; svcGetInfo(&mask, InfoType_CoreMask, CUR_PROCESS_HANDLE, 0);
  const int own = (int)svcGetCurrentProcessorNumber(); int core = -2;
  for (int c = 63; c >= 0; c--) if ((mask >> c) & 1 && c != own) { core = c; break; }
  if (R_SUCCEEDED(threadCreate(&optThread, optMain, nullptr, nullptr, 512 * 1024, 0x3B, core)) && R_SUCCEEDED(threadStart(&optThread))) optUp = true;
}
// "Optimising artwork 3 / 845" while it runs, else "".
static string optimiseProgress() {
  if (!optRunning) return "";
  return "Optimising artwork " + std::to_string(std::min(optTotal.load(), optDone.load() + 1)) + " / " + std::to_string(optTotal.load());
}

static void coverLoaderStart() {
  if (coverThreadUp) return;
  mutexInit(&coverMx); condvarInit(&coverCv); coverStopping = false;
  packLoad();
  // on the process's other cores (not the menu's own), one each where there are enough
  u64 mask = 0; svcGetInfo(&mask, InfoType_CoreMask, CUR_PROCESS_HANDLE, 0);
  const int own = (int)svcGetCurrentProcessorNumber();
  vector<int> cores;
  for (int c = 0; c < 64; c++) if ((mask >> c) & 1 && c != own) cores.push_back(c);
  if (cores.empty()) cores.push_back(-2);
  for (int i = 0; i < COVER_THREADS; i++) {
    Thread& th = coverThreads[coverThreadCount];
    if (R_SUCCEEDED(threadCreate(&th, coverMain, nullptr, nullptr, 256 * 1024, 0x2E, cores[i % cores.size()])) && R_SUCCEEDED(threadStart(&th))) coverThreadCount++;
  }
  coverThreadUp = coverThreadCount > 0;
  if (coverThreadUp) optimiseArt();
}
// The app's exit: the threads end before the program does (hbloader runs the next one in this process).
static void coverLoaderStop() {
  optimiseStop();
  if (!coverThreadUp) return;
  mutexLock(&coverMx); coverStopping = true; coverWanted.clear(); panelWanted.clear(); condvarWakeAll(&coverCv); mutexUnlock(&coverMx);
  for (int i = 0; i < coverThreadCount; i++) { threadWaitForExit(&coverThreads[i]); threadClose(&coverThreads[i]); }
  coverThreadCount = 0; coverThreadUp = false;
  for (CoverDone& d : coverDone) if (d.px) stbi_image_free(d.px);
  coverDone.clear();
  for (PanelDone& d : panelDone) freePanel(d);
  panelDone.clear();
}
// The favourite mark: a yellow five-pointed star with a soft dark edge, drawn once into an image (4 x 4 samples
// a pixel, so its edges are smooth); made again if the graphics were (SW2PS2 after a Vulkan game).
static gfx::Image* starImg = nullptr;
static gfx::Image* starImage() {
  if (starImg) return starImg;
  const int S = 96;
  vector<uint32_t> px((size_t)S * S, 0);
  auto inStar = [](float x, float y, float cx, float cy, float R) {  // even-odd test against the star's outline
    float vx[10], vy[10];
    for (int k = 0; k < 10; k++) { const float a = (-90.0f + k * 36.0f) * 3.14159265f / 180, r = (k & 1) ? R * 0.42f : R; vx[k] = cx + r * cosf(a); vy[k] = cy + r * sinf(a); }
    bool in = false;
    for (int i = 0, j = 9; i < 10; j = i++)
      if (((vy[i] > y) != (vy[j] > y)) && (x < (vx[j] - vx[i]) * (y - vy[i]) / (vy[j] - vy[i]) + vx[i])) in = !in;
    return in;
  };
  const float cx = S / 2.0f, cy = S / 2.0f + S * 0.04f, R = S * 0.5f;
  for (int y = 0; y < S; y++) for (int x = 0; x < S; x++) {
    int edge = 0, fill = 0;
    for (int sy = 0; sy < 4; sy++) for (int sx = 0; sx < 4; sx++) {
      const float fx = x + (sx + 0.5f) / 4, fy = y + (sy + 0.5f) / 4;
      if (inStar(fx, fy, cx, cy, R * 0.86f)) fill++;
      else if (inStar(fx, fy, cx, cy, R)) edge++;
    }
    const float f = fill / 16.0f, e = edge / 16.0f;
    // yellow (f2c94c) over a dark edge (1a1300 at 60%)
    const float a = f + e * 0.6f;
    if (a <= 0) continue;
    const float r = (0xf2 * f + 0x1a * e * 0.6f) / a, g = (0xc9 * f + 0x13 * e * 0.6f) / a, b = (0x4c * f + 0x00 * e * 0.6f) / a;
    px[(size_t)y * S + x] = (uint32_t)r | ((uint32_t)g << 8) | ((uint32_t)b << 16) | ((uint32_t)(a * 255) << 24);
  }
  starImg = gfx::imageCreateSmooth(S, S, px.data());
  return starImg;
}
// A cover wanted now (drawn, or a page away): its texture if made; asked for if not decoded yet.
static gfx::Image* coverFor(const string& name) {
  Cover& c = coverCache[name];
  c.used = nowMs();
  if (!c.tried) coverWantNow.push_back(name);
  return c.img;
}
static bool coverMissing(const string& name) { auto it = coverCache.find(name); return it != coverCache.end() && it->second.tried && !it->second.img; }
// Once a frame: textures for what was decoded (a few), the wanted list handed over, the cache kept in size.
static void coverFrame() {
  if (!coverThreadUp) coverLoaderStart();
  static bool downloading = false;  // a box art download that ended: its new images optimised
  if (downloading && !boxart::status().running && coverThreadUp) optimiseArt();
  downloading = boxart::status().running;
  vector<CoverDone> got;
  mutexLock(&coverMx);
  const size_t take = std::min<size_t>(6, coverDone.size());
  got.assign(coverDone.begin(), coverDone.begin() + take);
  coverDone.erase(coverDone.begin(), coverDone.begin() + take);
  for (const string& n : optRedone) { auto it = coverCache.find(n); if (it != coverCache.end() && it->second.img) it->second.tried = false; }
  optRedone.clear();
  coverWanted.clear();
  std::set<string> queued;
  for (const string& n : coverWantNow)
    if (!queued.count(n) && !coverBusy.count(n)) { queued.insert(n); coverWanted.push_back(CoverJob{n, boxart::artPath(artSystem(), n)}); }
  if (!coverWanted.empty()) condvarWakeAll(&coverCv);
  mutexUnlock(&coverMx);
  coverWantNow.clear();
  for (CoverDone& d : got) {  // (a reload: the old image stays on screen until now)
    auto it = coverCache.find(d.name);
    if (it == coverCache.end()) { if (d.px) stbi_image_free(d.px); continue; }
    Cover& c = it->second;
    gfx::Image* fresh = d.px ? gfx::imageCreateSmooth(d.w, d.h, (const uint32_t*)d.px) : nullptr;
    if (d.px) stbi_image_free(d.px);
    if (c.img) gfx::imageDestroy(c.img);
    c.img = fresh; c.tried = true;
  }
  while (coverCache.size() > COVER_MAX) {  // the longest unseen go
    auto old = coverCache.begin();
    for (auto it = coverCache.begin(); it != coverCache.end(); ++it) if (it->second.used < old->second.used) old = it;
    if (old->second.img) gfx::imageDestroy(old->second.img);
    coverCache.erase(old);
  }
}
// The details panel's art: its details read at once (a small file), its images asked of the decoding threads and
// made into textures when they are in (the panel shows the details meanwhile; scrolling never waits on them).
static ArtTex& artFor(const string& name) {
  if (!coverThreadUp) coverLoaderStart();
  {  // decoded panels: textures (any game's still in the cache)
    vector<PanelDone> got;
    mutexLock(&coverMx); got.swap(panelDone); mutexUnlock(&coverMx);
    for (PanelDone& d : got) {
      auto it = artCache.find(d.name);
      if (it == artCache.end() || d.gen != artGeneration) { freePanel(d); continue; }
      ArtTex& t = it->second;
      t.loading = false;
      if (d.front.px) {
        t.img = gfx::imageCreateSmooth(d.front.w, d.front.h, (const uint32_t*)d.front.px);
        if (d.back.px) t.back = gfx::imageCreateSmooth(d.back.w, d.back.h, (const uint32_t*)d.back.px);
        if (d.side.px) t.spineImg = gfx::imageCreateSmooth(d.side.w, d.side.h, (const uint32_t*)d.side.px);
        t.spine = d.spine; t.sideColor = d.sideColor; t.sideRatio = d.sideRatio;
        record("art: %s: %dx%d front%s%s", d.name.c_str(), d.front.w, d.front.h, t.back ? ", back" : "", t.spineImg ? ", spine" : "");
      } else record("art: %s: no art", d.name.c_str());
      freePanel(d);
    }
  }
  ArtTex& a = artCache[name];
  if (a.tried) return a;
  a.tried = true;
  {  // details
    string t; Json j;
    if (readText(boxart::infoPath(artSystem(), name), t) && Json::parse(t, j) && j.type == Json::OBJ) {
      auto str = [&](const char* k) { const Json* v = j.get(k); return v && v->isStr() ? v->s : string(); };
      a.hasInfo = true; a.title = str("title"); a.bio = str("bio"); a.source = str("source");
      a.line = !str("publisher").empty() ? str("publisher") : str("developer");
      string tv = str("region"); if (tv.empty()) tv = boxart::tvSystem(name);  // (details downloaded before the region was saved: the file name's)
      for (const string& part : {str("year"), str("genre"), tv}) if (!part.empty()) a.line2 += (a.line2.empty() ? "" : "  ·  ") + part;
    }
  }
  if (coverThreadUp) {
    a.loading = true;
    mutexLock(&coverMx);
    for (auto& job : panelWanted) { auto it = artCache.find(job.first); if (it != artCache.end() && job.second == artGeneration) { it->second.tried = false; it->second.loading = false; } }
    panelWanted.clear();  // (only the game on the panel now: one scrolled past is decoded when it is shown again)
    panelWanted.push_back({name, artGeneration});
    condvarWakeAll(&coverCv);
    mutexUnlock(&coverMx);
  }
  return a;
}
// A box's depth against its front's height, by region (real boxes measured roughly).
