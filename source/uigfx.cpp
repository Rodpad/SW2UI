// SW2 front ends (SW2NES, SW2SNES, SW2PS2): OpenGL ES 3 drawing (rects, text, images, the game picture).
// SW2_NES_PICTURE: the NES picture (colour numbers, decoded by the NTSC shader) in place of an RGB one.
#include "uigfx.h"

#include <algorithm>
#include <math.h>
#include <EGL/egl.h>
#include <GLES3/gl3.h>
#include <GLES2/gl2ext.h>
#include <png.h>
#include <ft2build.h>
#include FT_FREETYPE_H
#include FT_MULTIPLE_MASTERS_H
#include <switch.h>
#include <atomic>
#include <functional>
#include <switch2/services/vi2.h>

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <algorithm>
#include <map>
#include <vector>

namespace gfx {
#ifdef SW2_GL_DESKTOP
// Desktop OpenGL 4.6 core (Mesa/zink on the Switch 2): unlike its OpenGL ES, it has texture
// barriers, which the PS2 renderer's accurate blending needs. The UI's ES 3.0 shaders run there
// as they are (ARB_ES3_compatibility).
#define GL_API EGL_OPENGL_API
#define GL_API_BIT EGL_OPENGL_BIT
static const EGLint CTX_ATTR[] = {EGL_CONTEXT_MAJOR_VERSION, 4, EGL_CONTEXT_MINOR_VERSION, 6, EGL_CONTEXT_OPENGL_PROFILE_MASK, EGL_CONTEXT_OPENGL_CORE_PROFILE_BIT, EGL_NONE};
#else
#define GL_API EGL_OPENGL_ES_API
#define GL_API_BIT EGL_OPENGL_ES3_BIT
static const EGLint CTX_ATTR[] = {EGL_CONTEXT_MAJOR_VERSION, 3, EGL_NONE};
#endif

static EGLDisplay display = EGL_NO_DISPLAY;
static EGLContext context = EGL_NO_CONTEXT;
static EGLSurface surface = EGL_NO_SURFACE;
static EGLConfig eglConfig;
static bool windowReleased = false;  // the Vulkan game display has the NWindow (releaseWindow)
// Core context (see uigfx.h): coreTex/coreDepth are shared objects; coreFbo
// lives in the core's context, copyRead/copyDraw in the interface's.
static EGLContext coreCtx = EGL_NO_CONTEXT;
static GLuint coreTex, coreDepth, coreFbo, copyRead, copyDraw;
static int coreW, coreH;
static bool coreSurfaceless;
static GLuint vao = 0, vbo = 0;
static GLuint rectProg = 0, texProg = 0;
static void timerInit(); static void timerBegin(); static void timerEnd();  // GPU timing (below)
static GLint rRect, rRadius, rBorder, rFill, rBorderColor, rScreen;
static GLint tScreen, tTex, tMode, tColor;
// Picture shaders (romfs:/shaders/prelude.glsl + one file each).
struct PicProg { GLuint prog; GLint screen, tex, rows, cols, origin, size, texSize, srcOff, src, crt, dim, corner, vignette, curve, frameCount, rgbTex, nesOff, nesSrc, boost, beam, upscale; };
enum { MAX_SHADERS = 24 };
static PicProg progs[MAX_SHADERS];
static int progCount = 0;
static float frameCounter = 0;

Color rgb(uint32_t hex, float alpha) {
  return Color{((hex >> 16) & 255) / 255.0f, ((hex >> 8) & 255) / 255.0f, (hex & 255) / 255.0f, alpha};
}

static GLuint compile(GLenum type, const char* src, std::string& error) {
  GLuint s = glCreateShader(type);
  glShaderSource(s, 1, &src, NULL);
  glCompileShader(s);
  GLint ok = 0;
  glGetShaderiv(s, GL_COMPILE_STATUS, &ok);
  if (!ok) { char log[512]; glGetShaderInfoLog(s, sizeof log, NULL, log); error = std::string("Shader: ") + log; }
  return s;
}
static GLuint program(const char* vs, const char* fs, std::string& error) {
  GLuint p = glCreateProgram();
  glAttachShader(p, compile(GL_VERTEX_SHADER, vs, error));
  glAttachShader(p, compile(GL_FRAGMENT_SHADER, fs, error));
  glBindAttribLocation(p, 0, "pos");
  glBindAttribLocation(p, 1, "uv");
  glLinkProgram(p);
  GLint ok = 0;
  glGetProgramiv(p, GL_LINK_STATUS, &ok);
  if (!ok) { char log[512]; glGetProgramInfoLog(p, sizeof log, NULL, log); error = std::string("Link: ") + log; }
  return p;
}

// Vertices: x, y (screen px), u, v.
static const char* VS =
    "#version 300 es\n"
    "layout(location=0) in vec2 pos; layout(location=1) in vec2 uv;\n"
    "uniform vec2 screen; out vec2 vuv; out vec2 vpos;\n"
    "void main(){ vuv = uv; vpos = pos; gl_Position = vec4(pos.x / screen.x * 2.0 - 1.0, 1.0 - pos.y / screen.y * 2.0, 0.0, 1.0); }\n";
// Rounded rectangle by signed distance, with an inner border. highp: mediump is 16-bit on this GPU,
// which resolves only whole pixels beyond x 1024, so edges on the right of the screen came out dashed.
static const char* RECT_FS =
    "#version 300 es\nprecision highp float;\n"
    "in vec2 vpos; uniform vec4 rect; uniform float radius; uniform float border; uniform vec4 fill; uniform vec4 bcolor; out vec4 o;\n"
    "void main(){ vec2 c = rect.xy + rect.zw * 0.5; vec2 h = rect.zw * 0.5;\n"
    "  vec2 q = abs(vpos - c) - h + vec2(radius); float d = length(max(q, 0.0)) + min(max(q.x, q.y), 0.0) - radius;\n"
    "  float a = clamp(0.5 - d, 0.0, 1.0); vec4 col = fill;\n"
    "  if (border > 0.0) { float bi = clamp(0.5 - (d + border), 0.0, 1.0); col = mix(bcolor, fill, bi); }\n"
    "  o = vec4(col.rgb, col.a * a); }\n";
// Textures: mode 0 = RGBA image (alpha scaled), 1 = text atlas (R = coverage, tinted).
static const char* TEX_FS =  // (highp: atlas coordinates need more than 16-bit floats near the far edge)
    "#version 300 es\nprecision highp float;\n"
    "in vec2 vuv; uniform sampler2D tex; uniform int mode; uniform vec4 color; out vec4 o;\n"
    "void main(){ vec4 t = texture(tex, vuv); if (mode == 1) o = vec4(color.rgb, color.a * t.r); else o = vec4(t.rgb, t.a * color.a); }\n";
// Game picture: nearest texels; CRT strips give each screen row / column's
// darkening (exactly as the JS overlays: two black layers, multiplied).
/* ---------------- Fonts ---------------- */
static FT_Library ft = NULL;
static FT_Face faces[3] = {NULL, NULL, NULL};
static std::vector<uint8_t> fontData[3];
// UI FONT (a theme's own, or a test font): a font in place of the regular and bold ones (MONO stays), at a size
// factor. A pixel font (its outlines on a grid) is drawn without smoothing and, with pixel-perfect on, at whole
// multiples of its grid. A character the test font lacks comes from the usual font.
static FT_Face altFaces[2] = {NULL, NULL};
static FT_Face fallbackFace = NULL;
static std::vector<uint8_t> fallbackData;
static std::vector<uint8_t> altData[2];
static int altGridPx = 0;  // a pixel font: px per em at which one of its pixels is one screen pixel (0: not one)
float fontScale = 1;
bool fontSnap = true;
static FT_Face faceFor(int font, uint32_t cp, int& slot) {  // slot: 0-2 the usual fonts, 3-4 the test font's
  if (font < 2 && altFaces[font] && (cp == 0 || FT_Get_Char_Index(altFaces[font], cp))) { slot = font + 3; return altFaces[font]; }
  if (fallbackFace && cp && !FT_Get_Char_Index(faces[font], cp) && FT_Get_Char_Index(fallbackFace, cp)) { slot = 5; return fallbackFace; }
  slot = font; return faces[font];
}
static int sizePx(int slot, int px) {
  if (slot == 2) return px;  // (MONO: as asked)
  int p = (int)(px * fontScale + 0.5f);
  if (slot >= 3 && slot <= 4 && altGridPx > 0 && fontSnap) p = std::max(altGridPx, (int)((float)p / altGridPx + 0.5f) * altGridPx);
  return p;
}
static GLuint atlas = 0;
enum { ATLAS = 2048 };
static int shelfX = 0, shelfY = 0, shelfH = 0;
struct Glyph { float u0, v0, u1, v1; int w, h, left, top; float advance; };
static std::map<uint64_t, Glyph> glyphs;

static bool readFile(const char* path, std::vector<uint8_t>& out) {
  FILE* f = fopen(path, "rb");
  if (!f) return false;
  fseek(f, 0, SEEK_END); long n = ftell(f); fseek(f, 0, SEEK_SET);
  out.resize(n);
  bool ok = fread(out.data(), 1, n, f) == (size_t)n;
  fclose(f);
  return ok;
}

bool italic = false;
bool iconItalic = false;  // a theme's button icon letters slanted too (Retro Purple)
static const Glyph& glyph(int font, int px, uint32_t cp) {
  uint64_t key = ((uint64_t)font << 40) | ((uint64_t)px << 24) | cp | (italic ? (1ull << 56) : 0);  // (slanted glyphs kept apart)
  auto it = glyphs.find(key);
  if (it != glyphs.end()) return it->second;
  {  // the slant (an italic made from the upright font): a shear, or none
    static FT_Matrix shear = {0x10000, (FT_Fixed)(0.2126 * 0x10000), 0, 0x10000};  // tan 12 degrees
    int s0; FT_Set_Transform(faceFor(font, cp, s0), italic ? &shear : nullptr, nullptr);
  }
  int slot; FT_Face const tf = faceFor(font, cp, slot); const int spx = sizePx(slot, px);
  const bool mono = slot >= 3 && slot <= 4 && altGridPx > 0;  // (a pixel font: crisp)
  Glyph g = {0, 0, 0, 0, 0, 0, 0, 0, 0};
  if (windowReleased) {  // no GL: measure only, and keep it out of the atlas cache
    static Glyph m; m = g;
    FT_Set_Pixel_Sizes(tf, 0, spx);
    if (FT_Load_Char(tf, cp, FT_LOAD_DEFAULT) == 0) m.advance = tf->glyph->advance.x / 64.0f;
    return m;
  }
  FT_Face face = tf;
  FT_Set_Pixel_Sizes(face, 0, spx);
  if (FT_Load_Char(face, cp, mono ? (FT_LOAD_RENDER | FT_LOAD_TARGET_MONO | FT_LOAD_MONOCHROME) : FT_LOAD_RENDER) == 0) {
    FT_Bitmap& b = face->glyph->bitmap;
    g.w = b.width; g.h = b.rows; g.left = face->glyph->bitmap_left; g.top = face->glyph->bitmap_top;
    g.advance = face->glyph->advance.x / 64.0f;
    if (g.w > 0 && g.h > 0) {
      if (shelfX + g.w + 1 > ATLAS) { shelfX = 0; shelfY += shelfH + 1; shelfH = 0; }
      if (shelfY + g.h + 1 > ATLAS) {  // atlas full: start over (rare: few sizes are used)
        glyphs.clear(); shelfX = shelfY = shelfH = 0;
        std::vector<uint8_t> zero(ATLAS * ATLAS, 0);
        glBindTexture(GL_TEXTURE_2D, atlas);
        glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, ATLAS, ATLAS, GL_RED, GL_UNSIGNED_BYTE, zero.data());
      }
      std::vector<uint8_t> pixels(g.w * g.h);
      if (b.pixel_mode == FT_PIXEL_MODE_MONO)  // (a pixel font: one bit a pixel)
        for (int y = 0; y < g.h; y++) for (int x = 0; x < g.w; x++) pixels[y * g.w + x] = (b.buffer[y * b.pitch + x / 8] >> (7 - x % 8)) & 1 ? 255 : 0;
      else for (int y = 0; y < g.h; y++) memcpy(&pixels[y * g.w], b.buffer + y * b.pitch, g.w);
      glBindTexture(GL_TEXTURE_2D, atlas);
      glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
      glTexSubImage2D(GL_TEXTURE_2D, 0, shelfX, shelfY, g.w, g.h, GL_RED, GL_UNSIGNED_BYTE, pixels.data());
      glPixelStorei(GL_UNPACK_ALIGNMENT, 4);
      g.u0 = shelfX / (float)ATLAS; g.v0 = shelfY / (float)ATLAS;
      g.u1 = (shelfX + g.w) / (float)ATLAS; g.v1 = (shelfY + g.h) / (float)ATLAS;
      shelfX += g.w + 1; if (g.h > shelfH) shelfH = g.h;
    }
  }
  return glyphs.emplace(key, g).first->second;
}

static uint32_t nextCodepoint(const std::string& s, size_t& i) {
  unsigned char c = s[i++];
  if (c < 0x80) return c;
  int extra = c >= 0xF0 ? 3 : c >= 0xE0 ? 2 : c >= 0xC0 ? 1 : 0;
  uint32_t cp = c & (0x3F >> extra);
  while (extra-- > 0 && i < s.size()) cp = (cp << 6) | (s[i++] & 0x3F);
  return cp;
}

float textWidth(const std::string& s, float size, Font f) {
  int px = (int)(size * UI_SCALE + 0.5f); float w = 0;
  for (size_t i = 0; i < s.size();) w += glyph(f, px, nextCodepoint(s, i)).advance;
  return w / UI_SCALE;
}

void textInk(const std::string& s, float size, Font f, float& x0, float& y0, float& x1, float& y1) {
  const float S = size * UI_SCALE;
  const int px = (int)(S + 0.5f);
  int slot; FT_Face face = faceFor(f, 0, slot);
  FT_Set_Pixel_Sizes(face, 0, sizePx(slot, px));
  const float ascender = face->size->metrics.ascender / 64.0f, descender = -face->size->metrics.descender / 64.0f;
  const float baseline = (S * 1.25f - (ascender + descender)) / 2 + ascender;  // as text() puts it (before rounding)
  float pen = 0, ax0 = 1e9f, ay0 = 1e9f, ax1 = -1e9f, ay1 = -1e9f;
  for (size_t i = 0; i < s.size();) {
    const Glyph& g = glyph(f, px, nextCodepoint(s, i));
    if (g.w > 0) {
      ax0 = std::min(ax0, pen + g.left); ax1 = std::max(ax1, pen + g.left + g.w);
      ay0 = std::min(ay0, baseline - g.top); ay1 = std::max(ay1, baseline - g.top + g.h);
    }
    pen += g.advance;
  }
  if (ax0 > ax1) { ax0 = ax1 = pen / 2; ay0 = ay1 = baseline; }  // (nothing drawn: a point in the middle)
  x0 = ax0 / UI_SCALE; y0 = ay0 / UI_SCALE; x1 = ax1 / UI_SCALE; y1 = ay1 / UI_SCALE;
}
std::string ellipsize(const std::string& s, float width, float size, Font f) {
  if (textWidth(s, size, f) <= width) return s;
  std::string t = s;
  while (!t.empty()) {
    do t.pop_back(); while (!t.empty() && ((unsigned char)t.back() & 0xC0) == 0x80);
    if (textWidth(t + "...", size, f) <= width) return t + "...";
  }
  return "...";
}

static std::vector<float> verts;

static void setScreen(GLint loc) { glUniform2f(loc, SCREEN_W, SCREEN_H); }
bool textShadow = true;
// Draws the glyph quads built in verts: first the shadow (a copy 1 screen pixel down and right; dark behind light
// text, faintly light behind dark text, as strong as the text is opaque), then the text.
static void drawTextVerts(Color c) {
  if (verts.empty()) return;
  glUseProgram(texProg); setScreen(tScreen);
  glUniform1i(tMode, 1);
  glActiveTexture(GL_TEXTURE0); glBindTexture(GL_TEXTURE_2D, atlas); glUniform1i(tTex, 0);
  glBindBuffer(GL_ARRAY_BUFFER, vbo);
  if (textShadow && c.a > 0.05f) {  // two layers, 2 then 1 screen pixels down and right: soft, but clearly there
    static std::vector<float> sv;
    const float lum = 0.299f * c.r + 0.587f * c.g + 0.114f * c.b;
    const bool dark = lum > 0.45f;  // light text: a dark shadow; dark text: a light one
    for (int off = 2; off >= 1; off--) {
      sv = verts;
      for (size_t i = 0; i < sv.size(); i += 4) { sv[i] += off; sv[i + 1] += off; }
      const float a = dark ? (off == 2 ? 0.55f : 0.7f) : (off == 2 ? 0.35f : 0.45f);
      if (dark) glUniform4f(tColor, 0, 0, 0, a * c.a * opacity); else glUniform4f(tColor, 1, 1, 1, a * c.a * opacity);
      glBufferData(GL_ARRAY_BUFFER, sv.size() * sizeof(float), sv.data(), GL_STREAM_DRAW);
      glDrawArrays(GL_TRIANGLES, 0, (GLsizei)(sv.size() / 4));
    }
  }
  glUniform4f(tColor, c.r, c.g, c.b, c.a * opacity);
  glBufferData(GL_ARRAY_BUFFER, verts.size() * sizeof(float), verts.data(), GL_STREAM_DRAW);
  glDrawArrays(GL_TRIANGLES, 0, (GLsizei)(verts.size() / 4));
}
// The ink box in screen pixels, relative to a whole-pixel pen and baseline (whole numbers: glyphs are bitmaps).
static void inkPx(const std::string& s, int px, Font f, float& x0, float& y0, float& x1, float& y1) {
  float pen = 0; x0 = y0 = 1e9f; x1 = y1 = -1e9f;
  for (size_t i = 0; i < s.size();) {
    const Glyph& g = glyph(f, px, nextCodepoint(s, i));
    if (g.w > 0) { x0 = std::min(x0, pen + g.left); x1 = std::max(x1, pen + g.left + g.w); y0 = std::min(y0, (float)-g.top); y1 = std::max(y1, (float)(g.h - g.top)); }
    pen += g.advance;
  }
  if (x0 > x1) { x0 = x1 = pen / 2; y0 = y1 = 0; }
}
// Draws s with its pen and baseline at these whole screen pixels.
static void textAtPx(const std::string& s, float pen, float baseline, int px, Color c, Font f) {
  verts.clear();
  for (size_t i = 0; i < s.size();) {
    const Glyph& g = glyph(f, px, nextCodepoint(s, i));
    if (g.w > 0) {
      float x0 = pen + g.left, y0 = baseline - g.top, x1 = x0 + g.w, y1 = y0 + g.h;
      float q[] = {x0, y0, g.u0, g.v0, x1, y0, g.u1, g.v0, x0, y1, g.u0, g.v1,
                   x1, y0, g.u1, g.v0, x1, y1, g.u1, g.v1, x0, y1, g.u0, g.v1};
      verts.insert(verts.end(), q, q + 24);
    }
    pen += g.advance;
  }
  drawTextVerts(c);
}
void textCentered(const std::string& s, float mx, float my, float size, Color c, Font f) {
  struct Upright { bool was = italic, sh = textShadow; Upright() { italic = italic && iconItalic; textShadow = false; } ~Upright() { italic = was; textShadow = sh; } } upright;  // (a button icon's letters: upright, no shadow)
  if (windowReleased) return;
  const int px = (int)(size * UI_SCALE + 0.5f);
  float x0, y0, x1, y1; inkPx(s, px, f, x0, y0, x1, y1);
  textAtPx(s, roundf(mx * UI_SCALE - (x0 + x1) / 2), roundf(my * UI_SCALE - (y0 + y1) / 2), px, c, f);
}
void badge(const std::string& label, float x, float y, float w, float h, float radius, Color fill, float size, Color ink, Font f, float border, Color borderColor) {
  struct Upright { bool was = italic, sh = textShadow; Upright() { italic = italic && iconItalic; textShadow = false; } ~Upright() { italic = was; textShadow = sh; } } upright;  // (a button icon's letters: upright, no shadow)
  if (windowReleased) return;
  const int px = (int)(size * UI_SCALE + 0.5f);
  float x0, y0, x1, y1; inkPx(label, px, f, x0, y0, x1, y1);
  const int iw = (int)(x1 - x0), ih = (int)(y1 - y0);
  float X = roundf(x * UI_SCALE), Y = roundf(y * UI_SCALE), W = roundf(w * UI_SCALE), H = roundf(h * UI_SCALE);
  if (((int)W - iw) & 1) W -= 1;  // the same parity as the ink: an exact middle
  if (((int)H - ih) & 1) H -= 1;
  const float r = std::min(radius * UI_SCALE, std::min(W, H) / 2);
  rect(X / UI_SCALE, Y / UI_SCALE, W / UI_SCALE, H / UI_SCALE, fill, r / UI_SCALE, border, borderColor);
  textAtPx(label, X + (W - iw) / 2 - x0, Y + (H - ih) / 2 - y0, px, ink, f);
}

float text(const std::string& s, float x, float y, float size, Color c, Font f) {
  if (windowReleased) return x;
  x *= UI_SCALE; y *= UI_SCALE; size *= UI_SCALE;
  int px = (int)(size + 0.5f);
  int slot; FT_Face face = faceFor(f, 0, slot);
  FT_Set_Pixel_Sizes(face, 0, sizePx(slot, px));
  float ascender = face->size->metrics.ascender / 64.0f, descender = -face->size->metrics.descender / 64.0f;
  float baseline = (float)(int)(y + (size * 1.25f - (ascender + descender)) / 2 + ascender + 0.5f);
  float pen = (float)(int)(x + 0.5f);
  verts.clear();
  for (size_t i = 0; i < s.size();) {
    const Glyph& g = glyph(f, px, nextCodepoint(s, i));
    if (g.w > 0) {
      float x0 = pen + g.left, y0 = baseline - g.top, x1 = x0 + g.w, y1 = y0 + g.h;
      float q[] = {x0, y0, g.u0, g.v0, x1, y0, g.u1, g.v0, x0, y1, g.u0, g.v1,
                   x1, y0, g.u1, g.v0, x1, y1, g.u1, g.v1, x0, y1, g.u0, g.v1};
      verts.insert(verts.end(), q, q + 24);
    }
    pen += g.advance;
  }
  drawTextVerts(c);
  return (pen - x) / UI_SCALE;
}

static void quad(float x, float y, float w, float h, float u0, float v0, float u1, float v1) {
  float q[] = {x, y, u0, v0, x + w, y, u1, v0, x, y + h, u0, v1,
               x + w, y, u1, v0, x + w, y + h, u1, v1, x, y + h, u0, v1};
  glBindBuffer(GL_ARRAY_BUFFER, vbo);
  glBufferData(GL_ARRAY_BUFFER, sizeof q, q, GL_STREAM_DRAW);
  glDrawArrays(GL_TRIANGLES, 0, 6);
}

float borderScale = 1;
float opacity = 1;
bool squareCorners = false;
void rect(float x, float y, float w, float h, Color fill, float radius, float border, Color bc) {
  if (windowReleased) return;
  if (w <= 0 || h <= 0) return;
  // To whole screen pixels (the UI is drawn 1.25x): edges and borders that land between pixels
  // come out soft or uneven, so every side is snapped and a border is a whole number of pixels.
  const float x2 = roundf((x + w) * UI_SCALE), y2 = roundf((y + h) * UI_SCALE);
  x = roundf(x * UI_SCALE); y = roundf(y * UI_SCALE); w = x2 - x; h = y2 - y;
  if (w <= 0 || h <= 0) return;
  radius *= UI_SCALE; border = border > 0 ? fmaxf(1.0f, roundf(border * UI_SCALE * borderScale)) : 0;
  glUseProgram(rectProg); setScreen(rScreen);
  glUniform4f(rRect, x, y, w, h);
  float r = radius; if (r > w / 2) r = w / 2; if (r > h / 2) r = h / 2;
  if (squareCorners && r < std::min(w, h) / 2 - 0.5f) r = 0;  // (a theme's square corners; circles and pills stay round)
  glUniform1f(rRadius, r); glUniform1f(rBorder, border);
  glUniform4f(rFill, fill.r, fill.g, fill.b, fill.a * opacity);
  glUniform4f(rBorderColor, bc.r, bc.g, bc.b, bc.a * opacity);
  quad(x - 1, y - 1, w + 2, h + 2, 0, 0, 0, 0);
}

void clip(int x, int y, int w, int h) {
  if (windowReleased) return;
  if (w <= 0 || h <= 0) { noClip(); return; }
  x = (int)(x * UI_SCALE); y = (int)(y * UI_SCALE); w = (int)(w * UI_SCALE + 0.5f); h = (int)(h * UI_SCALE + 0.5f);
  glEnable(GL_SCISSOR_TEST);
  glScissor(x, SCREEN_H - (y + h), w, h);
}
void noClip() { if (!windowReleased) glDisable(GL_SCISSOR_TEST); }

/* ---------------- Picture ---------------- */
struct Picture {
  GLuint tex, rows, cols; int w, h, crtRows, crtCols, shader; bool crt; float cornerR, cornerSoft, vigStrength, vigStart, curve;
  // NTSC signal: colour numbers (R16UI) -> decoded picture 3 columns per pixel.
  GLuint colorTex, ntscTex, fbo; int signal; float decode[4], gammaOut, emuFrame;
#ifndef SW2_NES_PICTURE
  int fw, fh;  // size of the current frame within the texture
#endif
  float boost, beamN, beamSub;
  bool beamLcd;  // LCD: the scan drifts slowly (no image retention); OLED: it stays put
  bool beamBfi;  // black frame insertion in place of the scan: the frame for the first refresh, then black
  GLuint beamTex[2], beamFbo[2]; int beamCur;  // CRT beam simulation: this frame's and the previous frame's finished picture
  float upscale;  // picture rows per console line (SW2PS2 internal resolution); 1 = the same
#ifndef SW2_NES_PICTURE
  // SMAA (pictureSetAa): the frame is anti-aliased into aaOut before the picture shader reads it.
  // Targets at the frame's size, made when first needed and again when the frame size changes.
  int aa, aaW, aaH;
  GLuint aaColor, aaEdges, aaBlend, aaOut, aaRead, aaFbo[4];  // aaFbo: colour copy, edges, weights, result
#endif
  // Framegen: the previous picture, the motion of each 8x8 block from it to this one, the made frame,
  // a copy of this picture (the next one's previous), and (SW2NES with an NTSC signal) the same for
  // its colour numbers; made when first needed. fgPending: a new picture, its motion still to measure;
  // fgPhase: the time the next draw shows (pictureSetFramegen). ipValid / ipValidC: ipPrev / ipPrevC
  // and the motion describe the way to this picture; ipLastOk / ipLastCOk: ipLast / ipLastC hold it.
  bool interp, fgPending, ipValid, ipValidC, ipMidCOk, ipLastOk, ipLastCOk; float fgPhase; int ipW, ipH;
  GLuint ipPrev, ipMv, ipMid, ipPrevC, ipMidC, ipLast, ipLastC, ipFbo[9];  // ipFbo: motion, made frame, previous, current, previous / made / current colour numbers, last, last colour numbers
};
static GLuint ntscProg = 0;
static GLint nScreen, nColors, nInSize, nFrame, nDotCrawl, nLumaWin, nChromaWin, nSvideo, nDecode, nGamma;

static GLuint makeTexture(GLint filter) {
  GLuint t; glGenTextures(1, &t);
  glBindTexture(GL_TEXTURE_2D, t);
  glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, filter);
  glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, filter);
  glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
  glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
  return t;
}

static std::vector<Picture*> livePictures;  // rebuilt after a GL shutdown (releaseWindow)
static void pictureAllocGL(Picture* p) {
  p->tex = makeTexture(GL_LINEAR);
  glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, p->w, p->h, 0, GL_RGBA, GL_UNSIGNED_BYTE, NULL);
  p->rows = makeTexture(GL_NEAREST);
  p->cols = makeTexture(GL_NEAREST);
  p->colorTex = p->ntscTex = p->fbo = 0; p->crt = false; p->crtRows = p->crtCols = 0; p->signal = 0;
  p->beamTex[0] = p->beamTex[1] = p->beamFbo[0] = p->beamFbo[1] = 0;  // (made again when next needed)
#ifndef SW2_NES_PICTURE
  p->aaW = p->aaH = 0; p->aaColor = p->aaEdges = p->aaBlend = p->aaOut = p->aaRead = 0;  // (the old GL objects went with GL)
  for (GLuint& f : p->aaFbo) f = 0;
#endif
  p->ipValid = p->ipValidC = p->ipMidCOk = p->ipLastOk = p->ipLastCOk = p->fgPending = false; p->ipW = p->ipH = 0;
  p->ipPrev = p->ipMv = p->ipMid = p->ipPrevC = p->ipMidC = p->ipLast = p->ipLastC = 0;
  for (GLuint& f : p->ipFbo) f = 0;
}
Picture* pictureCreate(int w, int h) {
  Picture* p = new Picture();
  livePictures.push_back(p);
  p->w = w; p->h = h; p->crt = false; p->crtRows = p->crtCols = 0;
  p->cornerR = 0; p->cornerSoft = 1; p->vigStrength = 0; p->vigStart = 0.5f; p->curve = 0; p->shader = 0;
  p->tex = makeTexture(GL_LINEAR);  // shaders read exact texels with texelFetch, bilinear with texture()
  p->beamLcd = true; p->beamBfi = false; p->beamCur = 0; p->beamTex[0] = p->beamTex[1] = p->beamFbo[0] = p->beamFbo[1] = 0;
  p->interp = p->ipValid = p->ipValidC = p->ipMidCOk = p->ipLastOk = p->ipLastCOk = p->fgPending = false; p->fgPhase = 1; p->ipW = p->ipH = 0;
  p->ipPrev = p->ipMv = p->ipMid = p->ipPrevC = p->ipMidC = p->ipLast = p->ipLastC = 0; for (GLuint& f : p->ipFbo) f = 0;
#ifdef SW2_NES_PICTURE
  p->signal = 0; p->colorTex = p->ntscTex = p->fbo = 0; p->gammaOut = 1; p->emuFrame = 0; p->boost = 1; p->beamN = 1; p->beamSub = 0; p->upscale = 1;
#else
  p->fw = w; p->fh = h; p->signal = 0; p->colorTex = p->ntscTex = p->fbo = 0; p->gammaOut = 1; p->emuFrame = 0; p->boost = 1; p->beamN = 1; p->beamSub = 0; p->upscale = 1;
  p->aa = 0; p->aaW = p->aaH = 0; p->aaColor = p->aaEdges = p->aaBlend = p->aaOut = p->aaRead = 0;
  for (GLuint& f : p->aaFbo) f = 0;
#endif
  glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, w, h, 0, GL_RGBA, GL_UNSIGNED_BYTE, NULL);
  p->rows = makeTexture(GL_NEAREST);
  p->cols = makeTexture(GL_NEAREST);
  return p;
}
#ifndef SW2_NES_PICTURE
// NTSC signal (SW2SNES): the RGB picture is encoded as a composite signal and
// decoded like a TV into an NTSC_W-wide texture.
enum { NTSC_W = 768 };
#endif
void pictureSetSignal(Picture* p, int signal, const float decode[4], float gammaOut) {
  p->signal = ntscProg ? signal : 0;
  for (int i = 0; i < 4; i++) p->decode[i] = decode[i];
  p->gammaOut = gammaOut;
  if (windowReleased) { p->signal = 0; return; }
#ifdef SW2_NES_PICTURE
  if (p->signal && !p->colorTex) {
    p->colorTex = makeTexture(GL_NEAREST);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_R16UI, p->w, p->h, 0, GL_RED_INTEGER, GL_UNSIGNED_SHORT, NULL);
#else
  if (p->signal && !p->fbo) {
#endif
    p->ntscTex = makeTexture(GL_LINEAR);
#ifdef SW2_NES_PICTURE
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, p->w * 3, p->h, 0, GL_RGBA, GL_UNSIGNED_BYTE, NULL);
#else
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, NTSC_W, p->h, 0, GL_RGBA, GL_UNSIGNED_BYTE, NULL);
#endif
    glGenFramebuffers(1, &p->fbo);
    glBindFramebuffer(GL_FRAMEBUFFER, p->fbo);
    glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, p->ntscTex, 0);
    if (glCheckFramebufferStatus(GL_FRAMEBUFFER) != GL_FRAMEBUFFER_COMPLETE) p->signal = 0;
    glBindFramebuffer(GL_FRAMEBUFFER, 0);
  }
}
#ifdef SW2_NES_PICTURE
void pictureUploadColors(Picture* p, const uint16_t* colors, float emuFrame) {
  if (windowReleased) return;
  if (!p->colorTex) return;
  p->emuFrame = emuFrame;
  glBindTexture(GL_TEXTURE_2D, p->colorTex);
  glPixelStorei(GL_UNPACK_ALIGNMENT, 2);
  glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, p->w, p->h, GL_RED_INTEGER, GL_UNSIGNED_SHORT, colors);
  glPixelStorei(GL_UNPACK_ALIGNMENT, 4);
}
#else
void pictureSetFrameCount(Picture* p, float emuFrame) { p->emuFrame = emuFrame; }
void pictureUpload(Picture* p, const uint32_t* rgba, int w, int h, int pitch) {
  if (windowReleased) return;
  p->fw = w < 1 ? 1 : w > p->w ? p->w : w; p->fh = h < 1 ? 1 : h > p->h ? p->h : h;
  glBindTexture(GL_TEXTURE_2D, p->tex);
  glPixelStorei(GL_UNPACK_ROW_LENGTH, pitch);
  glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, p->fw, p->fh, GL_RGBA, GL_UNSIGNED_BYTE, rgba);
  glPixelStorei(GL_UNPACK_ROW_LENGTH, 0);
}
#endif
#ifdef SW2_NES_PICTURE
void pictureUpload(Picture* p, const uint32_t* rgba) {
#else
void pictureUploadFull(Picture* p, const uint32_t* rgba) {
#endif
  glBindTexture(GL_TEXTURE_2D, p->tex);
  glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, p->w, p->h, GL_RGBA, GL_UNSIGNED_BYTE, rgba);
}
void pictureSetCrt(Picture* p, const uint8_t* rowAlpha, int rows, const uint8_t* colAlpha, int cols) {
  if (windowReleased) return;
  p->crt = rowAlpha && colAlpha && rows > 0 && cols > 0;
  if (!p->crt) return;
  glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
  glBindTexture(GL_TEXTURE_2D, p->rows);
  glTexImage2D(GL_TEXTURE_2D, 0, GL_R8, 1, rows, 0, GL_RED, GL_UNSIGNED_BYTE, rowAlpha);
  glBindTexture(GL_TEXTURE_2D, p->cols);
  glTexImage2D(GL_TEXTURE_2D, 0, GL_R8, cols, 1, 0, GL_RED, GL_UNSIGNED_BYTE, colAlpha);
  glPixelStorei(GL_UNPACK_ALIGNMENT, 4);
  p->crtRows = rows; p->crtCols = cols;
}
#ifndef SW2_NES_PICTURE
/* SMAA (Jimenez et al., https://github.com/iryoku/smaa, MIT) on the frame: luma edge detection, blending
   weights, neighbourhood blending, preset High. The app's romfs holds shaders/smaa/SMAA.hlsl, passes.glsl and
   the area / search lookup textures (area.bin RG8 160x560, search.bin R8 64x16); without them, no SMAA. */
static GLuint smaaProg[3] = {0, 0, 0}, smaaArea = 0, smaaSearch = 0;
static GLint smaaScreen[3], smaaMetrics[3], smaaTex[3][3];
static void loadSmaa(std::string& log) {
  smaaProg[0] = smaaProg[1] = smaaProg[2] = 0;
  std::vector<uint8_t> lib, passes, area, search;
  if (!readFile("romfs:/shaders/smaa/SMAA.hlsl", lib) || !readFile("romfs:/shaders/smaa/passes.glsl", passes) ||
      !readFile("romfs:/shaders/smaa/area.bin", area) || !readFile("romfs:/shaders/smaa/search.bin", search)) return;  // not in this app
  if (area.size() != 160 * 560 * 2 || search.size() != 64 * 16) { log += "smaa: lookup textures have the wrong size; "; return; }
  const std::string body = std::string(lib.begin(), lib.end()) + "\n" + std::string(passes.begin(), passes.end());
  for (int i = 0; i < 3; i++) {
    const std::string head = "#version 300 es\nprecision highp float;\nprecision highp int;\n#define SMAA_GLSL_3\n#define SMAA_PRESET_HIGH\n"
                             "uniform vec4 rtMetrics;\n#define SMAA_RT_METRICS rtMetrics\n#define SMAA_PASS " + std::to_string(i + 1) + "\n";
    const std::string vs = head + "#define SMAA_INCLUDE_VS 1\n#define SMAA_INCLUDE_PS 0\n#define SMAA_STAGE_VS 1\n" + body;
    const std::string fs = head + "#define SMAA_INCLUDE_VS 0\n#define SMAA_INCLUDE_PS 1\n" + body;
    std::string err;
    GLuint pr = program(vs.c_str(), fs.c_str(), err);
    if (!err.empty()) { log += "smaa pass " + std::to_string(i + 1) + ": " + err.substr(0, 300) + "; "; glDeleteProgram(pr); smaaProg[0] = smaaProg[1] = smaaProg[2] = 0; return; }
    smaaProg[i] = pr;
    smaaScreen[i] = glGetUniformLocation(pr, "screen"); smaaMetrics[i] = glGetUniformLocation(pr, "rtMetrics");
    for (int t = 0; t < 3; t++) smaaTex[i][t] = glGetUniformLocation(pr, ("tex" + std::to_string(t)).c_str());
  }
  glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
  smaaArea = makeTexture(GL_LINEAR);
  glTexImage2D(GL_TEXTURE_2D, 0, GL_RG8, 160, 560, 0, GL_RG, GL_UNSIGNED_BYTE, area.data());
  smaaSearch = makeTexture(GL_LINEAR);
  glTexImage2D(GL_TEXTURE_2D, 0, GL_R8, 64, 16, 0, GL_RED, GL_UNSIGNED_BYTE, search.data());
  glPixelStorei(GL_UNPACK_ALIGNMENT, 4);
}
bool smaaAvailable() { return smaaProg[2] != 0; }
void pictureSetAa(Picture* p, int mode) { p->aa = mode; }
static void smaaFreeTargets(Picture* p) {
  GLuint t[4] = {p->aaColor, p->aaEdges, p->aaBlend, p->aaOut};
  for (GLuint x : t) if (x) glDeleteTextures(1, &x);
  for (GLuint& f : p->aaFbo) if (f) { glDeleteFramebuffers(1, &f); f = 0; }
  if (p->aaRead) glDeleteFramebuffers(1, &p->aaRead);
  p->aaColor = p->aaEdges = p->aaBlend = p->aaOut = p->aaRead = 0; p->aaW = p->aaH = 0;
}
static bool smaaTargets(Picture* p) {
  if (p->aaOut && p->aaW == p->fw && p->aaH == p->fh) return true;
  smaaFreeTargets(p);
  GLuint* tex[4] = {&p->aaColor, &p->aaEdges, &p->aaBlend, &p->aaOut};
  for (int i = 0; i < 4; i++) {
    *tex[i] = makeTexture(GL_LINEAR);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, p->fw, p->fh, 0, GL_RGBA, GL_UNSIGNED_BYTE, NULL);
    glGenFramebuffers(1, &p->aaFbo[i]); glBindFramebuffer(GL_FRAMEBUFFER, p->aaFbo[i]);
    glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, *tex[i], 0);
    if (glCheckFramebufferStatus(GL_FRAMEBUFFER) != GL_FRAMEBUFFER_COMPLETE) { glBindFramebuffer(GL_FRAMEBUFFER, 0); smaaFreeTargets(p); return false; }
  }
  glGenFramebuffers(1, &p->aaRead); glBindFramebuffer(GL_FRAMEBUFFER, p->aaRead);
  glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, p->tex, 0);
  const bool ok = glCheckFramebufferStatus(GL_FRAMEBUFFER) == GL_FRAMEBUFFER_COMPLETE;
  glBindFramebuffer(GL_FRAMEBUFFER, 0);
  if (!ok) { smaaFreeTargets(p); return false; }
  p->aaW = p->fw; p->aaH = p->fh;
  return true;
}
// Runs SMAA on the current frame; true when aaOut holds the result.
static bool smaaRun(Picture* p) {
  if (!smaaProg[2] || !smaaTargets(p)) return false;
  const int w = p->fw, h = p->fh;
  glDisable(GL_BLEND); glDisable(GL_SCISSOR_TEST);
  glBindFramebuffer(GL_READ_FRAMEBUFFER, p->aaRead); glBindFramebuffer(GL_DRAW_FRAMEBUFFER, p->aaFbo[0]);
  glBlitFramebuffer(0, 0, w, h, 0, 0, w, h, GL_COLOR_BUFFER_BIT, GL_NEAREST);  // the frame alone, at its size
  glViewport(0, 0, w, h);
  glClearColor(0, 0, 0, 0);
  const GLuint inputs[3][3] = {{p->aaColor, 0, 0}, {p->aaEdges, smaaArea, smaaSearch}, {p->aaColor, p->aaBlend, 0}};
  for (int i = 0; i < 3; i++) {
    glBindFramebuffer(GL_FRAMEBUFFER, p->aaFbo[i + 1]);
    if (i < 2) glClear(GL_COLOR_BUFFER_BIT);  // edges and weights must start empty (edge detection discards)
    glUseProgram(smaaProg[i]);
    glUniform2f(smaaScreen[i], (float)w, (float)h);
    glUniform4f(smaaMetrics[i], 1.0f / w, 1.0f / h, (float)w, (float)h);
    for (int t = 0; t < 3; t++) if (inputs[i][t]) { glActiveTexture(GL_TEXTURE0 + t); glBindTexture(GL_TEXTURE_2D, inputs[i][t]); glUniform1i(smaaTex[i][t], t); }
    quad(0, 0, (float)w, (float)h, 0, 0, 1, 1);
  }
  glActiveTexture(GL_TEXTURE0);
  glBindFramebuffer(GL_FRAMEBUFFER, 0);
  glViewport(0, 0, SCREEN_W, SCREEN_H);
  return true;
}
#endif
/* CRT beam simulation (after Blur Busters' and Timothy Lottes' CRT beam simulator, MIT): the screen
 * refreshes N times per game frame (2 at 120 Hz), and each refresh shows the picture as a CRT's
 * rolling scan would light it during that part of the frame. A row starts glowing when the beam
 * reaches it (top to bottom over the frame) and stays lit for as long as its brightness needs: in
 * linear light, a colour c is lit at full brightness for c of a frame, so its average over the frame
 * is c (the same brightness as without the simulation) and dim and mid-tone pixels are pulsed, which
 * sharpens motion as on a CRT. A row near the bottom whose glow outlasts the frame carries on into
 * the next frame's first refresh with its own (the previous frame's) colour, so the scan has no seam.
 * It is the last step: it reads the finished picture (shader, signal, curvature, vignette, corners,
 * boost) from a screen-sized target. LCD: the scan's starting point drifts by 0.1% of the height a
 * frame, so a still picture's bright rows are not always lit in the same (even or odd) refresh; with
 * a fixed pattern an LCD's alternating pixel drive can build up image retention. OLED: no drift. */
static const char* BEAM_FS =
    "#version 300 es\nprecision highp float;\n"
    "in vec2 vpos; uniform sampler2D cur, prev; uniform vec2 span; uniform vec2 beam; uniform float phase, bfi; out vec4 fragColor;\n"
    "void main() {\n"
    "  ivec2 px = ivec2(gl_FragCoord.xy);\n"
    "  if (bfi > 0.5) { fragColor = vec4(beam.y < 0.5 ? texelFetch(cur, px, 0).rgb : vec3(0.0), 1.0); return; }\n"  // BFI
    "  vec3 c = pow(texelFetch(cur, px, 0).rgb, vec3(2.2)), o = pow(texelFetch(prev, px, 0).rgb, vec3(2.2));\n"
    "  float y = fract(clamp((vpos.y - span.x) / span.y, 0.0, 0.9999) + phase);\n"   // where the beam is: 0 at the picture's top
    "  float n = beam.x, a = beam.y / n, b = (beam.y + 1.0) / n;\n"                    // this refresh: [a, b) of the frame
    "  vec3 lit = clamp(min(vec3(b), y + c) - max(a, y), 0.0, 1.0 / n)\n"               // this frame's glow [y, y + c)
    "           + clamp(min(vec3(b), y + o - 1.0) - a, 0.0, 1.0 / n);\n"                // the previous frame's, past the frame's end
    "  fragColor = vec4(pow(clamp(lit * n, 0.0, 1.0), vec3(1.0 / 2.2)), 1.0);\n"
    "}\n";
static GLuint beamProg = 0;
static GLint bScreen, bCur, bPrev, bSpan, bBeam, bPhase, bBfi;
static void loadBeam(std::string& log) {
  std::string err;
  GLuint pr = program(VS, BEAM_FS, err);
  if (!err.empty()) { log += "beam: " + err.substr(0, 300) + "; "; glDeleteProgram(pr); beamProg = 0; return; }
  beamProg = pr;
  bScreen = glGetUniformLocation(pr, "screen"); bCur = glGetUniformLocation(pr, "cur"); bPrev = glGetUniformLocation(pr, "prev");
  bSpan = glGetUniformLocation(pr, "span"); bBeam = glGetUniformLocation(pr, "beam"); bPhase = glGetUniformLocation(pr, "phase"); bBfi = glGetUniformLocation(pr, "bfi");
}
static void beamFree(Picture* p) {
  for (int i = 0; i < 2; i++) {
    if (p->beamFbo[i]) glDeleteFramebuffers(1, &p->beamFbo[i]);
    if (p->beamTex[i]) glDeleteTextures(1, &p->beamTex[i]);
    p->beamFbo[i] = p->beamTex[i] = 0;
  }
}
static bool beamTargets(Picture* p) {
  if (p->beamFbo[0] && p->beamFbo[1]) return true;
  for (int i = 0; i < 2; i++) {
    p->beamTex[i] = makeTexture(GL_NEAREST);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, SCREEN_W, SCREEN_H, 0, GL_RGBA, GL_UNSIGNED_BYTE, NULL);
    glGenFramebuffers(1, &p->beamFbo[i]); glBindFramebuffer(GL_FRAMEBUFFER, p->beamFbo[i]);
    glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, p->beamTex[i], 0);
    bool ok = glCheckFramebufferStatus(GL_FRAMEBUFFER) == GL_FRAMEBUFFER_COMPLETE;
    glClearColor(0, 0, 0, 1); glClear(GL_COLOR_BUFFER_BIT);
    glBindFramebuffer(GL_FRAMEBUFFER, 0);
    if (!ok) { beamFree(p); return false; }
  }
  return true;
}
/* Framegen: frames made between or after the game's pictures, from how parts of the picture moved.
 * When a new picture arrives, pass 1 finds the motion of each 8x8 block from the previous picture
 * (every step up to 4 pixels each way, every other step up to 16 and then the steps around the best
 * of those; short moves preferred so flat areas stay still). A frame at time t (0 the previous
 * picture, 1 this one; between them: interpolation, after: extrapolation) is made by pass 2: each
 * pixel takes the motion of its block, a neighbour's, the block its own motion leads to, or none,
 * whichever has its two ends (the previous picture at time 0, this one at time 1, along that motion)
 * matching best around it, and shows the picture along it at time t. Where nothing matches
 * (something appeared, changed or moved too far), it shows the nearer picture as it is. Pixels move
 * by whole pixels, so pixel art stays sharp. Works on the frame before the shader and every effect,
 * so the made frame gets them too. At a higher internal resolution (SW2PS2 at 2x or more) the search
 * steps by that many pixels, so it reaches as far on screen for the same work. SW2NES with an NTSC
 * signal: the colour numbers the signal is made from get the same frame (pass 3: the same choice,
 * each pixel's number taken from the nearer picture along its motion). */
static int picFW(const Picture* p) {
#ifdef SW2_NES_PICTURE
  return p->w;
#else
  return p->fw;
#endif
}
static int picFH(const Picture* p) {
#ifdef SW2_NES_PICTURE
  return p->h;
#else
  return p->fh;
#endif
}
#define IP_R "16"  // the motion's reach, in steps (and its offset in the motion texture)
static const char* IP_ME_FS =
    "#version 300 es\nprecision highp float; precision highp int;\n"
    "uniform sampler2D cur, prev; uniform ivec2 size; uniform int k; out vec4 o;\n"
    "float d3(vec3 a, vec3 b) { vec3 t = abs(a - b); return t.r + t.g + t.b; }\n"
    "ivec2 b;\n"
    "float cost(ivec2 d) {\n"
    "  float sad = 0.02 * float(abs(d.x) + abs(d.y));\n"                              // short moves preferred
    "  for (int y = 0; y < 8; y += 2) for (int x = 0; x < 8; x += 2) {\n"            // 16 of the 64 pixels, staggered
    "    ivec2 q = min(b + ivec2(x + (y & 2) / 2, y) * k, size - 1);\n"
    "    sad += d3(texelFetch(cur, q, 0).rgb, texelFetch(prev, clamp(q - d * k, ivec2(0), size - 1), 0).rgb);\n"
    "  }\n"
    "  return sad;\n"
    "}\n"
    "void main() {\n"
    "  b = ivec2(gl_FragCoord.xy) * 8 * k;\n"
    "  float best = 1e9; ivec2 bv = ivec2(0);\n"
    "  for (int dy = -4; dy <= 4; dy++) for (int dx = -4; dx <= 4; dx++) {\n"          // near: every step
    "    float c = cost(ivec2(dx, dy)); if (c < best) { best = c; bv = ivec2(dx, dy); }\n"
    "  }\n"
    "  for (int dy = -16; dy <= 16; dy += 2) for (int dx = -16; dx <= 16; dx += 2) {\n"  // far: every other step
    "    if (abs(dx) <= 4 && abs(dy) <= 4) continue;\n"
    "    float c = cost(ivec2(dx, dy)); if (c < best) { best = c; bv = ivec2(dx, dy); }\n"
    "  }\n"
    "  if (abs(bv.x) > 4 || abs(bv.y) > 4) {\n"                                       // and the steps around a far one
    "    ivec2 f = bv;\n"
    "    for (int dy = -1; dy <= 1; dy++) for (int dx = -1; dx <= 1; dx++) {\n"
    "      ivec2 d = clamp(f + ivec2(dx, dy), ivec2(-16), ivec2(16));\n"
    "      float c = cost(d); if (c < best) { best = c; bv = d; }\n"
    "    }\n"
    "  }\n"
    "  o = vec4(vec2(bv + 16) / 255.0, 0.0, 1.0);\n"
    "}\n";
// Pass 2 (and 3, with INDEX: the colour numbers): the choice of motion per pixel, the frame at time t.
static const char* IP_MID_BODY =
    "uniform sampler2D cur, prev, mv; uniform ivec2 size, msize; uniform int k; uniform float t;\n"
    "float d3(vec3 a, vec3 b) { vec3 u = abs(a - b); return u.r + u.g + u.b; }\n"
    "vec3 C(ivec2 p) { return texelFetch(cur, clamp(p, ivec2(0), size - 1), 0).rgb; }\n"
    "vec3 P(ivec2 p) { return texelFetch(prev, clamp(p, ivec2(0), size - 1), 0).rgb; }\n"
    "ivec2 V(ivec2 nb) { return (ivec2(texelFetch(mv, clamp(nb, ivec2(0), msize - 1), 0).rg * 255.0 + 0.5) - R) * k; }\n"
    "void main() {\n"
    "  ivec2 x = ivec2(gl_FragCoord.xy); int bs = 8 * k; ivec2 bk = x / bs;\n"
    "  ivec2 v0 = V(bk);\n"
    "  ivec2 fb = max(x + v0 - ivec2(round(vec2(v0) * t)), ivec2(0)) / bs;\n"            // the block its own motion leads to
    "  float best = 1e9; ivec2 bh = ivec2(0), bg = ivec2(0);\n"
    "  for (int c = 0; c < 7; c++) {\n"                                                 // its block, the 4 around it, none, the one it leads to
    "    ivec2 v = c == 0 ? v0 : c == 5 ? ivec2(0) : c == 6 ? V(fb) : V(bk + (c == 1 ? ivec2(-1, 0) : c == 2 ? ivec2(1, 0) : c == 3 ? ivec2(0, -1) : ivec2(0, 1)));\n"
    "    ivec2 h = ivec2(round(vec2(v) * t)), g = v - h;\n"                              // previous picture at x - h, this one at x + g
    "    float e = 0.01 * float(abs(v.x) + abs(v.y)) / float(k);\n"
    "    for (int j = -1; j <= 1; j++) for (int i = -1; i <= 1; i++) e += d3(P(x - h + ivec2(i, j) * k), C(x + g + ivec2(i, j) * k));\n"
    "    if (e < best) { best = e; bh = h; bg = g; }\n"
    "  }\n"
    "  bool matched = best <= 1.5;\n"                                                    // no good match: the nearer picture
    "#ifdef INDEX\n"
    "  ivec2 q = clamp(matched ? (t < 0.5 ? x - bh : x + bg) : x, ivec2(0), size - 1);\n"
    "  o = t < 0.5 ? texelFetch(pc, q, 0) : texelFetch(cc, q, 0);\n"
    "#else\n"
    "  o = vec4(matched ? (t < 1.0 ? mix(P(x - bh), C(x + bg), t) : C(x + bg)) : (t < 0.5 ? P(x) : C(x)), 1.0);\n"
    "#endif\n"
    "}\n";
static GLuint ipMeProg = 0, ipMidProg = 0, ipMidCProg = 0;
static GLint ipMeScreen, ipMeCur, ipMePrev, ipMeSize, ipMeK;
struct IpMidLoc { GLint screen, cur, prev, mv, size, msize, pc, cc, k, t; };
static IpMidLoc ipMidLoc, ipMidCLoc;
static void ipMidLocs(GLuint pr, IpMidLoc& l) {
  l.screen = glGetUniformLocation(pr, "screen"); l.cur = glGetUniformLocation(pr, "cur"); l.prev = glGetUniformLocation(pr, "prev");
  l.mv = glGetUniformLocation(pr, "mv"); l.size = glGetUniformLocation(pr, "size"); l.msize = glGetUniformLocation(pr, "msize");
  l.pc = glGetUniformLocation(pr, "pc"); l.cc = glGetUniformLocation(pr, "cc"); l.k = glGetUniformLocation(pr, "k"); l.t = glGetUniformLocation(pr, "t");
}
static void loadInterp(std::string& log) {
  static const std::string head = "#version 300 es\nprecision highp float; precision highp int;\n#define R " IP_R "\n";
  const std::string mid = head + "out vec4 o;\n" + IP_MID_BODY;
  const std::string midC = head + "#define INDEX\nuniform highp usampler2D pc, cc; out uvec4 o;\n" + IP_MID_BODY;
  std::string err;
  GLuint a = program(VS, IP_ME_FS, err);
  if (!err.empty()) { log += "framegen: " + err.substr(0, 300) + "; "; glDeleteProgram(a); return; }
  GLuint b = program(VS, mid.c_str(), err);
  if (!err.empty()) { log += "framegen: " + err.substr(0, 300) + "; "; glDeleteProgram(a); glDeleteProgram(b); return; }
  ipMeProg = a; ipMidProg = b;
  ipMeScreen = glGetUniformLocation(a, "screen"); ipMeCur = glGetUniformLocation(a, "cur"); ipMePrev = glGetUniformLocation(a, "prev"); ipMeSize = glGetUniformLocation(a, "size"); ipMeK = glGetUniformLocation(a, "k");
  ipMidLocs(b, ipMidLoc);
#ifdef SW2_NES_PICTURE
  GLuint c = program(VS, midC.c_str(), err);
  if (!err.empty()) { log += "framegen (NTSC): " + err.substr(0, 300) + "; "; glDeleteProgram(c); }
  else { ipMidCProg = c; ipMidLocs(c, ipMidCLoc); }
#endif
}
static void interpFree(Picture* p) {
  for (GLuint& f : p->ipFbo) { if (f) glDeleteFramebuffers(1, &f); f = 0; }
  for (GLuint* t : {&p->ipPrev, &p->ipMv, &p->ipMid, &p->ipPrevC, &p->ipMidC, &p->ipLast, &p->ipLastC}) { if (*t) glDeleteTextures(1, t); *t = 0; }
  p->ipValid = p->ipValidC = p->ipMidCOk = p->ipLastOk = p->ipLastCOk = false; p->ipW = p->ipH = 0;
}
static bool fboFor(GLuint& fbo, GLuint tex) {
  glGenFramebuffers(1, &fbo); glBindFramebuffer(GL_FRAMEBUFFER, fbo);
  glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, tex, 0);
  const bool ok = glCheckFramebufferStatus(GL_FRAMEBUFFER) == GL_FRAMEBUFFER_COMPLETE;
  glBindFramebuffer(GL_FRAMEBUFFER, 0);
  return ok;
}
static bool interpTargets(Picture* p) {
  if (!p->ipFbo[0]) {
    const int mw = (p->w + 7) / 8, mh = (p->h + 7) / 8;
    p->ipPrev = makeTexture(GL_NEAREST); glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, p->w, p->h, 0, GL_RGBA, GL_UNSIGNED_BYTE, NULL);
    p->ipMv = makeTexture(GL_NEAREST); glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, mw, mh, 0, GL_RGBA, GL_UNSIGNED_BYTE, NULL);
    p->ipMid = makeTexture(GL_LINEAR); glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, p->w, p->h, 0, GL_RGBA, GL_UNSIGNED_BYTE, NULL);
    p->ipLast = makeTexture(GL_NEAREST); glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, p->w, p->h, 0, GL_RGBA, GL_UNSIGNED_BYTE, NULL);
    bool ok = fboFor(p->ipFbo[0], p->ipMv);
    ok = fboFor(p->ipFbo[1], p->ipMid) && ok;
    ok = fboFor(p->ipFbo[2], p->ipPrev) && ok;
    ok = fboFor(p->ipFbo[3], p->tex) && ok;
    ok = fboFor(p->ipFbo[7], p->ipLast) && ok;
    if (!ok) { interpFree(p); return false; }
  }
#ifdef SW2_NES_PICTURE
  if (p->colorTex && !p->ipFbo[4] && ipMidCProg) {  // the colour numbers' too (once the NTSC signal has been on)
    p->ipPrevC = makeTexture(GL_NEAREST); glTexImage2D(GL_TEXTURE_2D, 0, GL_R16UI, p->w, p->h, 0, GL_RED_INTEGER, GL_UNSIGNED_SHORT, NULL);
    p->ipMidC = makeTexture(GL_NEAREST); glTexImage2D(GL_TEXTURE_2D, 0, GL_R16UI, p->w, p->h, 0, GL_RED_INTEGER, GL_UNSIGNED_SHORT, NULL);
    p->ipLastC = makeTexture(GL_NEAREST); glTexImage2D(GL_TEXTURE_2D, 0, GL_R16UI, p->w, p->h, 0, GL_RED_INTEGER, GL_UNSIGNED_SHORT, NULL);
    bool ok = fboFor(p->ipFbo[4], p->ipPrevC);
    ok = fboFor(p->ipFbo[5], p->ipMidC) && ok;
    ok = fboFor(p->ipFbo[6], p->colorTex) && ok;
    ok = fboFor(p->ipFbo[8], p->ipLastC) && ok;
    if (!ok) {
      for (int i = 4; i < 9; i++) if (i != 7) { if (p->ipFbo[i]) glDeleteFramebuffers(1, &p->ipFbo[i]); p->ipFbo[i] = 0; }
      for (GLuint* t : {&p->ipPrevC, &p->ipMidC, &p->ipLastC}) { if (*t) glDeleteTextures(1, t); *t = 0; }
      p->ipLastCOk = false;
    }
  }
#endif
  return true;
}
// k: pixels per step at a higher internal resolution (SW2PS2 at 2x, 3x: the same reach on screen);
// the motion texture's blocks.
static int fgStep(int fh) { return std::max(1, (int)lround(fh / 480.0)); }
static void blitFbo(GLuint from, GLuint to, int w, int h) {
  glBindFramebuffer(GL_READ_FRAMEBUFFER, from);
  glBindFramebuffer(GL_DRAW_FRAMEBUFFER, to);
  glBlitFramebuffer(0, 0, w, h, 0, 0, w, h, GL_COLOR_BUFFER_BIT, GL_NEAREST);
}
// A new picture is in the frame: the last one becomes the previous, the motion between them is
// measured (pass 1), and this one is kept for the next.
static void framegenAdvance(Picture* p) {
  p->ipValid = p->ipValidC = false;
  if (!ipMeProg || !interpTargets(p)) return;
  const int fw = picFW(p), fh = picFH(p);
  glDisable(GL_SCISSOR_TEST);
  if (p->ipLastOk && p->ipW == fw && p->ipH == fh) {
    std::swap(p->ipPrev, p->ipLast); std::swap(p->ipFbo[2], p->ipFbo[7]);
    const int k = fgStep(fh), mw = (fw + 8 * k - 1) / (8 * k), mh = (fh + 8 * k - 1) / (8 * k);
    glDisable(GL_BLEND);
    glActiveTexture(GL_TEXTURE1); glBindTexture(GL_TEXTURE_2D, p->ipPrev);
    glActiveTexture(GL_TEXTURE0); glBindTexture(GL_TEXTURE_2D, p->tex);
    glBindFramebuffer(GL_FRAMEBUFFER, p->ipFbo[0]); glViewport(0, 0, mw, mh);
    glUseProgram(ipMeProg);
    glUniform2f(ipMeScreen, (float)mw, (float)mh); glUniform1i(ipMeCur, 0); glUniform1i(ipMePrev, 1); glUniform2i(ipMeSize, fw, fh); glUniform1i(ipMeK, k);
    quad(0, 0, (float)mw, (float)mh, 0, 0, 1, 1);
    glEnable(GL_BLEND);
    p->ipValid = true;
  }
  blitFbo(p->ipFbo[3], p->ipFbo[7], fw, fh);
  p->ipLastOk = true; p->ipW = fw; p->ipH = fh;
#ifdef SW2_NES_PICTURE
  if (p->signal && p->colorTex && p->ipFbo[4]) {
    if (p->ipValid && p->ipLastCOk) { std::swap(p->ipPrevC, p->ipLastC); std::swap(p->ipFbo[4], p->ipFbo[8]); p->ipValidC = true; }
    blitFbo(p->ipFbo[6], p->ipFbo[8], fw, fh);
    p->ipLastCOk = true;
  } else p->ipLastCOk = false;
#endif
  glBindFramebuffer(GL_FRAMEBUFFER, 0); glViewport(0, 0, SCREEN_W, SCREEN_H);
}
// The frame at time t into ipMid (and ipMidC: ipMidCOk); false: none, show the picture as it is.
static bool framegenMake(Picture* p, float t) {
  p->ipMidCOk = false;
  if (!p->ipValid) return false;
  const int fw = picFW(p), fh = picFH(p);
  const int k = fgStep(fh), mw = (fw + 8 * k - 1) / (8 * k), mh = (fh + 8 * k - 1) / (8 * k);
  glDisable(GL_BLEND); glDisable(GL_SCISSOR_TEST);
  glActiveTexture(GL_TEXTURE1); glBindTexture(GL_TEXTURE_2D, p->ipPrev);
  glActiveTexture(GL_TEXTURE0); glBindTexture(GL_TEXTURE_2D, p->tex);
  glActiveTexture(GL_TEXTURE2); glBindTexture(GL_TEXTURE_2D, p->ipMv);
  auto midPass = [&](GLuint prog, const IpMidLoc& l, GLuint fbo) {
    glBindFramebuffer(GL_FRAMEBUFFER, fbo); glViewport(0, 0, fw, fh);
    glUseProgram(prog);
    glUniform2f(l.screen, (float)fw, (float)fh); glUniform1i(l.cur, 0); glUniform1i(l.prev, 1); glUniform1i(l.mv, 2);
    glUniform2i(l.size, fw, fh); glUniform2i(l.msize, mw, mh); glUniform1i(l.k, k); glUniform1f(l.t, t);
    if (l.pc >= 0) glUniform1i(l.pc, 3);
    if (l.cc >= 0) glUniform1i(l.cc, 4);
    quad(0, 0, (float)fw, (float)fh, 0, 0, 1, 1);
  };
  midPass(ipMidProg, ipMidLoc, p->ipFbo[1]);
#ifdef SW2_NES_PICTURE
  if (p->signal && p->colorTex && p->ipFbo[4] && p->ipValidC) {
    glActiveTexture(GL_TEXTURE3); glBindTexture(GL_TEXTURE_2D, p->ipPrevC);
    glActiveTexture(GL_TEXTURE4); glBindTexture(GL_TEXTURE_2D, p->colorTex);
    midPass(ipMidCProg, ipMidCLoc, p->ipFbo[5]);
    p->ipMidCOk = true;
  }
#endif
  glActiveTexture(GL_TEXTURE0);
  glBindFramebuffer(GL_FRAMEBUFFER, 0); glViewport(0, 0, SCREEN_W, SCREEN_H);
  glEnable(GL_BLEND);
  return true;
}
static void pictureDrawInto(Picture* p, int x, int y, int dw, int dh, int sx, int sy, int sw, int sh, float dim, GLuint target);
void pictureDraw(Picture* p, int x, int y, int dw, int dh, int sx, int sy, int sw, int sh, float dim) {
  if (windowReleased) return;
  if (p->interp) {
    if (p->fgPending) { p->fgPending = false; framegenAdvance(p); }
    if (fabsf(p->fgPhase - 1) > 0.001f && framegenMake(p, p->fgPhase)) {  // a made frame (time 1: the picture itself)
      std::swap(p->tex, p->ipMid);
#ifdef SW2_NES_PICTURE
      if (p->ipMidCOk) std::swap(p->colorTex, p->ipMidC);
#endif
      pictureDrawInto(p, x, y, dw, dh, sx, sy, sw, sh, dim, 0);
      std::swap(p->tex, p->ipMid);
#ifdef SW2_NES_PICTURE
      if (p->ipMidCOk) std::swap(p->colorTex, p->ipMidC);
#endif
    } else pictureDrawInto(p, x, y, dw, dh, sx, sy, sw, sh, dim, 0);
    return;
  }
  p->ipValid = p->ipValidC = p->ipLastOk = p->ipLastCOk = p->fgPending = false;  // (no framegen: it starts again from the next picture)
  const bool beam = p->beamN > 1.5f && beamProg && beamTargets(p);
  if (!beam) { pictureDrawInto(p, x, y, dw, dh, sx, sy, sw, sh, dim, 0); return; }
  if (p->beamSub < 0.5f) {  // a new frame: finish it into the other target (the last one becomes the previous frame)
    p->beamCur ^= 1;
    pictureDrawInto(p, x, y, dw, dh, sx, sy, sw, sh, dim, p->beamFbo[p->beamCur]);
  }
  glUseProgram(beamProg);
  glUniform2f(bScreen, SCREEN_W, SCREEN_H);
  glActiveTexture(GL_TEXTURE0); glBindTexture(GL_TEXTURE_2D, p->beamTex[p->beamCur]); glUniform1i(bCur, 0);
  glActiveTexture(GL_TEXTURE1); glBindTexture(GL_TEXTURE_2D, p->beamTex[p->beamCur ^ 1]); glUniform1i(bPrev, 1);
  glActiveTexture(GL_TEXTURE0);
  const float top = (float)std::max(0, y), bottom = (float)std::min((int)SCREEN_H, y + dh);  // the picture's rows
  glUniform2f(bSpan, top, std::max(1.0f, bottom - top));
  glUniform2f(bBeam, p->beamN, p->beamSub);
  glUniform1f(bBfi, p->beamBfi ? 1.0f : 0.0f);
  glUniform1f(bPhase, p->beamLcd ? (float)fmod(p->emuFrame * 0.001, 1.0) : 0.0f);
  glDisable(GL_BLEND);
  quad((float)x, (float)y, (float)dw, (float)dh, 0, 0, 1, 1);
  glEnable(GL_BLEND);
}
static void pictureDrawInto(Picture* p, int x, int y, int dw, int dh, int sx, int sy, int sw, int sh, float dim, GLuint target) {
  int idx = p->shader >= 0 && p->shader < progCount && progs[p->shader].prog ? p->shader : 0;
  const PicProg& g = progs[idx];
  if (!g.prog) return;
  bool ntsc = p->signal > 0 && p->fbo;
  if (ntsc) {
    // Pass 1: decode the composite signal into the (3W x H) texture.
    glBindFramebuffer(GL_FRAMEBUFFER, p->fbo);
#ifdef SW2_NES_PICTURE
    glViewport(0, 0, p->w * 3, p->h);
#else
    glViewport(0, 0, NTSC_W, p->fh);
#endif
    glDisable(GL_BLEND); glDisable(GL_SCISSOR_TEST);
    glUseProgram(ntscProg);
#ifdef SW2_NES_PICTURE
    glUniform2f(nScreen, (float)(p->w * 3), (float)p->h);
    glActiveTexture(GL_TEXTURE0); glBindTexture(GL_TEXTURE_2D, p->colorTex); glUniform1i(nColors, 0);
    glUniform2f(nInSize, (float)p->w, (float)p->h);
#else
    glUniform2f(nScreen, (float)NTSC_W, (float)p->fh);
    glActiveTexture(GL_TEXTURE0); glBindTexture(GL_TEXTURE_2D, p->tex); glUniform1i(nColors, 0);
    glUniform2f(nInSize, (float)p->fw, (float)p->fh);
#endif
    glUniform1f(nFrame, p->emuFrame);
    glUniform1i(nDotCrawl, p->signal == 2 ? 1 : 0);
    glUniform1i(nSvideo, p->signal == 3 ? 1 : 0);
    glUniform1f(nLumaWin, p->signal == 3 ? 6.0f : 12.0f);
    glUniform1f(nChromaWin, p->signal == 3 ? 18.0f : 24.0f);
    glUniform4f(nDecode, p->decode[0], p->decode[1], p->decode[2], p->decode[3]);
    glUniform1f(nGamma, p->gammaOut);
#ifdef SW2_NES_PICTURE
    quad(0, 0, (float)(p->w * 3), (float)p->h, 0, 0, 1, 1);
#else
    quad(0, 0, (float)NTSC_W, (float)p->fh, 0, 0, 1, 1);
#endif
    glBindFramebuffer(GL_FRAMEBUFFER, 0);
    glViewport(0, 0, SCREEN_W, SCREEN_H);
  }
#ifdef SW2_NES_PICTURE
  int cx = ntsc ? 3 : 1;
#else
  float cx = ntsc ? (float)NTSC_W / p->fw : 1.0f;  // NTSC texture columns per source pixel
  // SMAA: the shader reads the anti-aliased frame (a texture of the frame's own size) instead.
  const bool aa = !ntsc && p->aa == 1 && smaaRun(p);
  GLuint srcTex = aa ? p->aaOut : p->tex;
  const float texW = aa ? (float)p->fw : (float)p->w, texH = aa ? (float)p->fh : (float)p->h;
#endif
  if (target) { glBindFramebuffer(GL_FRAMEBUFFER, target); glViewport(0, 0, SCREEN_W, SCREEN_H); }
  glUseProgram(g.prog);
  glUniform2f(g.screen, SCREEN_W, SCREEN_H);
#ifdef SW2_NES_PICTURE
  GLuint srcTex = p->tex;
#endif
  glActiveTexture(GL_TEXTURE0); glBindTexture(GL_TEXTURE_2D, ntsc ? p->ntscTex : srcTex); glUniform1i(g.tex, 0);
  glActiveTexture(GL_TEXTURE1); glBindTexture(GL_TEXTURE_2D, p->rows); glUniform1i(g.rows, 1);
  glActiveTexture(GL_TEXTURE2); glBindTexture(GL_TEXTURE_2D, p->cols); glUniform1i(g.cols, 2);
  glActiveTexture(GL_TEXTURE3); glBindTexture(GL_TEXTURE_2D, srcTex); glUniform1i(g.rgbTex, 3);
  glActiveTexture(GL_TEXTURE0);
  glUniform2f(g.nesOff, (float)sx, (float)sy);
  glUniform2f(g.nesSrc, (float)sw, (float)sh);
  glUniform1f(g.boost, p->boost);
  glUniform2f(g.beam, p->beamN, p->beamSub);
  glUniform1f(g.upscale, p->upscale);  // (no such uniform in a prelude without it: ignored)
  glUniform2f(g.origin, (float)x, (float)y);
  glUniform2f(g.size, (float)dw, (float)dh);
#ifdef SW2_NES_PICTURE
  glUniform2f(g.texSize, (float)(p->w * cx), (float)p->h);
#else
  glUniform2f(g.texSize, ntsc ? (float)NTSC_W : texW, ntsc ? (float)p->h : texH);
#endif
  glUniform2f(g.srcOff, (float)(sx * cx), (float)sy);
  glUniform2f(g.src, (float)(sw * cx), (float)sh);
  glUniform2f(g.corner, p->cornerR, p->cornerSoft > 0.5f ? p->cornerSoft : 0.5f);
  glUniform2f(g.vignette, p->vigStrength, p->vigStart);
  glUniform2f(g.curve, p->curve * 0.75f, p->curve);  // barrel per axis (wider than tall, as a 4:3 tube)
  glUniform1i(g.crt, p->crt && idx == 0 ? 1 : 0);   // CRT strip styles: plain pixels only
  glUniform1f(g.dim, dim);
  glUniform1f(g.frameCount, frameCounter);
  glDisable(GL_BLEND);
  quad((float)x, (float)y, (float)dw, (float)dh, 0, 0, 1, 1);
  glEnable(GL_BLEND);
  if (target) glBindFramebuffer(GL_FRAMEBUFFER, 0);
}
void pictureDrawClean(Picture* p, int x, int y, int dw, int dh, int sx, int sy, int sw, int sh) {
  if (!p) return;
  Picture clean = *p;
  clean.shader = 0; clean.signal = 0; clean.crt = false;
  clean.cornerR = 0; clean.cornerSoft = 1; clean.vigStrength = 0; clean.curve = 0;
  clean.boost = 1; clean.beamN = 1; clean.beamSub = 0; clean.upscale = 1;
#ifndef SW2_NES_PICTURE
  clean.aa = 0;
#endif
  pictureDraw(&clean, x, y, dw, dh, sx, sy, sw, sh);
}
void pictureSetShader(Picture* p, int shader) { p->shader = shader; }
void pictureSetBoost(Picture* p, float exponent) { p->boost = exponent; }
void pictureSetBeam(Picture* p, int subframes, int current, bool lcd, bool bfi) { p->beamN = (float)subframes; p->beamSub = (float)current; p->beamLcd = lcd; p->beamBfi = bfi; p->interp = false; }
void pictureSetInterp(Picture* p, int current) {
  p->beamN = 2; p->beamSub = (float)current; p->interp = true;
  if (current == 0) p->fgPending = true;
  p->fgPhase = current == 0 ? 0.5f : 1;
}
void pictureFramegenNext(Picture* p) { p->fgPending = true; p->interp = true; p->beamN = 2; }
void pictureSetFramegen(Picture* p, float t) { p->fgPhase = t; p->interp = true; p->beamN = 2; }
void pictureSetUpscale(Picture* p, float rowsPerLine) { p->upscale = rowsPerLine >= 1 ? rowsPerLine : 1; }
int shaderCount() { return progCount; }
bool shaderOk(int i) { return i >= 0 && i < progCount && progs[i].prog; }
static std::vector<std::string> shaderFiles;  // loaded again after a GL shutdown
int loadShaders(const std::vector<std::string>& files, std::string& log) {
  shaderFiles = files;
  std::vector<uint8_t> pre;
  if (!readFile("romfs:/shaders/prelude.glsl", pre)) { log = "shader prelude missing"; return 0; }
  std::string prelude(pre.begin(), pre.end());
  int ok = 0;
  progCount = 0;
  for (size_t i = 0; i < files.size() && i < MAX_SHADERS; i++) {
    PicProg& g = progs[progCount++];
    memset(&g, 0, sizeof g);
    std::vector<uint8_t> body;
    if (!readFile(("romfs:/shaders/" + files[i]).c_str(), body)) { log += files[i] + ": missing; "; continue; }
    std::string src = prelude + "\n" + std::string(body.begin(), body.end()), err;
    GLuint pr = program(VS, src.c_str(), err);
    if (!err.empty()) { log += files[i] + ": " + err.substr(0, 300) + "; "; glDeleteProgram(pr); continue; }
    g.prog = pr;
    g.screen = glGetUniformLocation(pr, "screen"); g.tex = glGetUniformLocation(pr, "tex");
    g.rows = glGetUniformLocation(pr, "rows"); g.cols = glGetUniformLocation(pr, "cols");
    g.origin = glGetUniformLocation(pr, "origin"); g.size = glGetUniformLocation(pr, "size");
    g.texSize = glGetUniformLocation(pr, "texSize"); g.srcOff = glGetUniformLocation(pr, "srcOff"); g.src = glGetUniformLocation(pr, "src");
    g.crt = glGetUniformLocation(pr, "crt"); g.dim = glGetUniformLocation(pr, "dim");
    g.corner = glGetUniformLocation(pr, "corner"); g.vignette = glGetUniformLocation(pr, "vignette");
    g.curve = glGetUniformLocation(pr, "curve"); g.frameCount = glGetUniformLocation(pr, "frameCount");
    g.rgbTex = glGetUniformLocation(pr, "rgbTex"); g.nesOff = glGetUniformLocation(pr, "nesOff"); g.nesSrc = glGetUniformLocation(pr, "nesSrc");
    g.boost = glGetUniformLocation(pr, "boost"); g.beam = glGetUniformLocation(pr, "beam"); g.upscale = glGetUniformLocation(pr, "upscale");
    ok++;
  }
  // NTSC decoder (stand-alone shader).
  std::vector<uint8_t> nb;
#ifdef SW2_NES_PICTURE
  if (readFile("romfs:/shaders/ntsc.glsl", nb)) {
#else
  if (readFile("romfs:/shaders/ntsc_rgb.glsl", nb)) {
#endif
    std::string err, src(nb.begin(), nb.end());
    GLuint pr = program(VS, src.c_str(), err);
    if (err.empty()) {
      ntscProg = pr;
      nScreen = glGetUniformLocation(pr, "screen"); nColors = glGetUniformLocation(pr, "colors"); nInSize = glGetUniformLocation(pr, "inSize");
      nFrame = glGetUniformLocation(pr, "frameCount"); nDotCrawl = glGetUniformLocation(pr, "dotCrawl"); nLumaWin = glGetUniformLocation(pr, "lumaWin");
      nChromaWin = glGetUniformLocation(pr, "chromaWin"); nSvideo = glGetUniformLocation(pr, "svideo"); nDecode = glGetUniformLocation(pr, "decode");
      nGamma = glGetUniformLocation(pr, "gammaOut");
#ifdef SW2_NES_PICTURE
    } else { log += "ntsc.glsl: " + err.substr(0, 300) + "; "; glDeleteProgram(pr); }
  } else log += "ntsc.glsl: missing; ";
#else
    } else { log += "ntsc_rgb.glsl: " + err.substr(0, 300) + "; "; glDeleteProgram(pr); }
  } else log += "ntsc_rgb.glsl: missing; ";
  loadSmaa(log);
#endif
  loadBeam(log);
  loadInterp(log);
  return ok;
}
void pictureSetEffects(Picture* p, float cornerRadius, float cornerSoftness, float vignetteStrength, float vignetteStart, float curvature) {
  p->curve = curvature; p->cornerR = cornerRadius; p->cornerSoft = cornerSoftness; p->vigStrength = vignetteStrength; p->vigStart = vignetteStart;
}
void pictureDestroy(Picture* p) {
  if (!p) return;
  livePictures.erase(std::remove(livePictures.begin(), livePictures.end(), p), livePictures.end());
  glDeleteTextures(1, &p->tex); glDeleteTextures(1, &p->rows); glDeleteTextures(1, &p->cols);
  beamFree(p);
  interpFree(p);
#ifdef SW2_NES_PICTURE
  if (p->colorTex) { glDeleteTextures(1, &p->colorTex); glDeleteTextures(1, &p->ntscTex); glDeleteFramebuffers(1, &p->fbo); }
#else
  if (p->fbo) { glDeleteTextures(1, &p->ntscTex); glDeleteFramebuffers(1, &p->fbo); }
#endif
  delete p;
}

/* ---------------- Images ---------------- */
struct Image { GLuint tex; int w, h; };
static std::vector<Image*> liveImages;
Image* imageCreate(int w, int h) {
  Image* im = new Image();
  liveImages.push_back(im);
  im->w = w; im->h = h; im->tex = makeTexture(GL_NEAREST);
  glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, w, h, 0, GL_RGBA, GL_UNSIGNED_BYTE, NULL);
  return im;
}
void imageUpload(Image* im, const uint32_t* rgba) {
  if (windowReleased) return;
  glBindTexture(GL_TEXTURE_2D, im->tex);
  glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, im->w, im->h, GL_RGBA, GL_UNSIGNED_BYTE, rgba);
}
void imageDraw(Image* im, float x, float y, float w, float h, float alpha) {
  if (windowReleased) return;
  x *= UI_SCALE; y *= UI_SCALE; w *= UI_SCALE; h *= UI_SCALE;
  glUseProgram(texProg); setScreen(tScreen);
  glUniform1i(tMode, 0); glUniform4f(tColor, 1, 1, 1, alpha * opacity);
  glActiveTexture(GL_TEXTURE0); glBindTexture(GL_TEXTURE_2D, im->tex); glUniform1i(tTex, 0);
  quad(x, y, w, h, 0, 0, 1, 1);
}
void imageDrawPart(Image* im, float x, float y, float w, float h, float u0, float v0, float u1, float v1) {
  if (windowReleased) return;
  x *= UI_SCALE; y *= UI_SCALE; w *= UI_SCALE; h *= UI_SCALE;
  glUseProgram(texProg); setScreen(tScreen);
  glUniform1i(tMode, 0); glUniform4f(tColor, 1, 1, 1, opacity);
  glActiveTexture(GL_TEXTURE0); glBindTexture(GL_TEXTURE_2D, im->tex); glUniform1i(tTex, 0);
  quad(x, y, w, h, u0, v0, u1, v1);
}
void imageDestroy(Image* im) {
  if (!im) return;
  liveImages.erase(std::remove(liveImages.begin(), liveImages.end(), im), liveImages.end());
  glDeleteTextures(1, &im->tex); delete im;
}
// Anisotropic filtering (EXT_texture_filter_anisotropic) for smooth images: box art drawn at an
// angle or squeezed (the rotating box, the spine) stays sharp along its long side. 16x, or the
// most the GPU offers; 0 where the extension is missing (then not set).
static float anisotropy() {
  static float a = -1;
  if (a < 0) {
    a = 0;
    const char* ext = (const char*)glGetString(GL_EXTENSIONS);
    if (ext && strstr(ext, "texture_filter_anisotropic")) {
      GLfloat mx = 0; glGetFloatv(0x84FF /* MAX_TEXTURE_MAX_ANISOTROPY */, &mx);
      a = mx >= 2 ? std::min(16.0f, (float)mx) : 0;
    }
  }
  return a;
}
float textureAnisotropy() { return anisotropy(); }
Image* imageCreateSmooth(int w, int h, const uint32_t* rgba) {
  Image* im = new Image();
  im->w = w; im->h = h; glGenTextures(1, &im->tex);
  glBindTexture(GL_TEXTURE_2D, im->tex);
  glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, w, h, 0, GL_RGBA, GL_UNSIGNED_BYTE, rgba);
  glGenerateMipmap(GL_TEXTURE_2D);
  glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR_MIPMAP_LINEAR);
  glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
  if (anisotropy() > 0) glTexParameterf(GL_TEXTURE_2D, 0x84FE /* TEXTURE_MAX_ANISOTROPY */, anisotropy());
  glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
  glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
  return im;
}
int imageWidth(Image* im) { return im ? im->w : 0; }
int imageHeight(Image* im) { return im ? im->h : 0; }

/* ---------------- 3D box ---------------- */
// Vertices in clip space (x, y, z, w) worked out here, so the GPU interpolates the art with true
// perspective; only the faces turned towards the viewer are drawn (no depth buffer needed).
static GLuint boxProg = 0, boxVao = 0, boxVbo = 0;
static GLint bTex, bUseTex, bColor, bShade;
static const char* BOX_VS =
    "#version 300 es\n"
    "layout(location=0) in vec4 pos; layout(location=1) in vec2 uv; out vec2 vUv;\n"
    "void main() { vUv = uv; gl_Position = pos; }\n";
static const char* BOX_FS =
    "#version 300 es\nprecision highp float;\n"
    "in vec2 vUv; uniform sampler2D tex; uniform int useTex; uniform vec4 color; uniform float shade; out vec4 o;\n"
    "void main() { vec4 c = useTex == 1 ? texture(tex, vUv) : color; o = vec4(c.rgb * shade, c.a); }\n";
static void boxInit() {
  std::string err;
  boxProg = program(BOX_VS, BOX_FS, err);
  bTex = glGetUniformLocation(boxProg, "tex"); bUseTex = glGetUniformLocation(boxProg, "useTex");
  bColor = glGetUniformLocation(boxProg, "color"); bShade = glGetUniformLocation(boxProg, "shade");
  glGenVertexArrays(1, &boxVao); glBindVertexArray(boxVao);
  glGenBuffers(1, &boxVbo); glBindBuffer(GL_ARRAY_BUFFER, boxVbo);
  glVertexAttribPointer(0, 4, GL_FLOAT, GL_FALSE, 24, (void*)0);
  glVertexAttribPointer(1, 2, GL_FLOAT, GL_FALSE, 24, (void*)16);
  glEnableVertexAttribArray(0); glEnableVertexAttribArray(1);
  glBindVertexArray(vao);
}
void box3D(Image* front, Image* back, Image* spine, float cx, float cy, float frontW, float frontH, float depth, float yawDeg, float pitchDeg, Color side) {
  if (!boxProg) boxInit();
  const float W = frontW / 2, H = frontH / 2, D = depth / 2;
  const float yaw = yawDeg * 3.14159265f / 180, pitch = pitchDeg * 3.14159265f / 180;
  const float cyw = cosf(yaw), syw = sinf(yaw), cp = cosf(pitch), sp = sinf(pitch);
  const float dist = std::max(frontW, frontH) * 3.2f;  // the eye: a mild perspective
  struct V { float x, y, z; };
  auto turn = [&](V v) {  // yaw around y, then pitch around x
    V a{v.x * cyw + v.z * syw, v.y, -v.x * syw + v.z * cyw};
    return V{a.x, a.y * cp - a.z * sp, a.y * sp + a.z * cp};
  };
  auto clipOf = [&](V v, float* out) {  // UI units around (cx, cy), y down -> clip space
    const float k = dist / (dist - v.z);
    const float sx = (cx + v.x * k) * UI_SCALE, sy = (cy + v.y * k) * UI_SCALE;
    const float w = (dist - v.z) / dist;
    out[0] = (sx / SCREEN_W * 2 - 1) * w; out[1] = (1 - sy / SCREEN_H * 2) * w; out[2] = 0; out[3] = w;
  };
  // faces: corners (counter-clockwise seen from outside), normal, textured?
  struct Face { V c[4]; V n; Image* img; float dim; bool spine; };
  // The side image goes on the two edges along the box's length: top and bottom of a landscape box
  // (SNES), left and right of a portrait one (NES, PS2). The other two edges are plain (`side`).
  const bool wide = frontW > frontH;
  Image* const lr = wide ? nullptr : spine;
  Image* const tb = wide ? spine : nullptr;
  const Face faces[6] = {
      {{{-W, -H, D}, {W, -H, D}, {W, H, D}, {-W, H, D}}, {0, 0, 1}, front, 1.0f, false},      // front (y down)
      {{{W, -H, -D}, {-W, -H, -D}, {-W, H, -D}, {W, H, -D}}, {0, 0, -1}, back, 0.95f, false},  // back (read from behind)
      {{{W, -H, D}, {W, -H, -D}, {W, H, -D}, {W, H, D}}, {1, 0, 0}, lr, 1.0f, true},          // right
      {{{-W, -H, -D}, {-W, -H, D}, {-W, H, D}, {-W, H, -D}}, {-1, 0, 0}, lr, 1.0f, true},      // left
      {{{-W, -H, -D}, {W, -H, -D}, {W, -H, D}, {-W, -H, D}}, {0, -1, 0}, tb, 1.0f, true},      // top
      {{{-W, H, D}, {W, H, D}, {W, H, -D}, {-W, H, -D}}, {0, 1, 0}, tb, 0.9f, true}};          // bottom
  V light{-0.45f, -0.55f, 0.70f};
  { const float l = sqrtf(light.x * light.x + light.y * light.y + light.z * light.z); light = V{light.x / l, light.y / l, light.z / l}; }
  glUseProgram(boxProg); glBindVertexArray(boxVao); glBindBuffer(GL_ARRAY_BUFFER, boxVbo);
  glActiveTexture(GL_TEXTURE0); glUniform1i(bTex, 0);
  for (const Face& f : faces) {
    const V n = turn(f.n);
    V c0 = turn(f.c[0]);
    // facing the eye (at z = dist): the vector from the face to the eye against its normal
    if ((0 - c0.x) * n.x + (0 - c0.y) * n.y + (dist - c0.z) * n.z <= 0) continue;
    const float lit = 0.5f + 0.5f * std::max(0.0f, n.x * light.x + n.y * light.y + n.z * light.z);
    float q[4][6];
    static const float UV[4][2] = {{0, 0}, {1, 0}, {1, 1}, {0, 1}};
    // a side image whose long edge lies across the face's: turned a quarter
    static const float UV_TURNED[4][2] = {{0, 1}, {0, 0}, {1, 0}, {1, 1}};
    auto len = [](V a, V b) { return sqrtf((a.x - b.x) * (a.x - b.x) + (a.y - b.y) * (a.y - b.y) + (a.z - b.z) * (a.z - b.z)); };
    const bool faceWide = len(f.c[0], f.c[1]) > len(f.c[0], f.c[3]);
    const bool turned = f.spine && f.img && (f.img->w > f.img->h) != faceWide;
    for (int k = 0; k < 4; k++) { clipOf(turn(f.c[k]), q[k]); q[k][4] = turned ? UV_TURNED[k][0] : UV[k][0]; q[k][5] = turned ? UV_TURNED[k][1] : UV[k][1]; }
    const float tri[6][6] = {{q[0][0], q[0][1], q[0][2], q[0][3], q[0][4], q[0][5]}, {q[1][0], q[1][1], q[1][2], q[1][3], q[1][4], q[1][5]},
                             {q[2][0], q[2][1], q[2][2], q[2][3], q[2][4], q[2][5]}, {q[0][0], q[0][1], q[0][2], q[0][3], q[0][4], q[0][5]},
                             {q[2][0], q[2][1], q[2][2], q[2][3], q[2][4], q[2][5]}, {q[3][0], q[3][1], q[3][2], q[3][3], q[3][4], q[3][5]}};
    const bool useTex = f.img != nullptr;
    glUniform1i(bUseTex, useTex ? 1 : 0);
    glUniform4f(bColor, side.r, side.g, side.b, side.a);
    glUniform1f(bShade, lit * f.dim);
    if (useTex) glBindTexture(GL_TEXTURE_2D, f.img->tex);
    glBufferData(GL_ARRAY_BUFFER, sizeof tri, tri, GL_STREAM_DRAW);
    glDrawArrays(GL_TRIANGLES, 0, 6);
  }
  glBindVertexArray(vao); glBindBuffer(GL_ARRAY_BUFFER, vbo);
}

/* ---------------- Core context ---------------- */
bool coreCreate(int w, int h, std::string& error) {
  coreDestroy();
  const EGLint* ctxAttr = CTX_ATTR;
  coreCtx = eglCreateContext(display, eglConfig, context, ctxAttr);
  if (coreCtx == EGL_NO_CONTEXT) { error = "core context: eglCreateContext failed"; return false; }
  coreW = w; coreH = h;
  glGenTextures(1, &coreTex); glBindTexture(GL_TEXTURE_2D, coreTex);
  glTexStorage2D(GL_TEXTURE_2D, 1, GL_RGBA8, w, h);
  glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST); glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
  glGenRenderbuffers(1, &coreDepth); glBindRenderbuffer(GL_RENDERBUFFER, coreDepth);
  glRenderbufferStorage(GL_RENDERBUFFER, GL_DEPTH24_STENCIL8, w, h);
  glBindRenderbuffer(GL_RENDERBUFFER, 0);
  glGenFramebuffers(1, &copyRead); glGenFramebuffers(1, &copyDraw);
  glBindFramebuffer(GL_FRAMEBUFFER, copyRead);
  glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, coreTex, 0);
  glBindFramebuffer(GL_FRAMEBUFFER, 0);
  glFlush();
  // The core context draws only to its framebuffer object: without a surface
  // where the driver allows it, so switching never touches the window's buffers.
  coreSurfaceless = eglMakeCurrent(display, EGL_NO_SURFACE, EGL_NO_SURFACE, coreCtx);
  if (!coreSurfaceless && !eglMakeCurrent(display, surface, surface, coreCtx)) { eglMakeCurrent(display, surface, surface, context); error = "core context: eglMakeCurrent failed"; coreDestroy(); return false; }
  glGenFramebuffers(1, &coreFbo); glBindFramebuffer(GL_FRAMEBUFFER, coreFbo);
  glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, coreTex, 0);
  glFramebufferRenderbuffer(GL_FRAMEBUFFER, GL_DEPTH_STENCIL_ATTACHMENT, GL_RENDERBUFFER, coreDepth);
  bool ok = glCheckFramebufferStatus(GL_FRAMEBUFFER) == GL_FRAMEBUFFER_COMPLETE;
  glClearColor(0, 0, 0, 1); glClear(GL_COLOR_BUFFER_BIT);
  glBindFramebuffer(GL_FRAMEBUFFER, 0);
  glFlush();
  eglMakeCurrent(display, surface, surface, context);
  if (!ok) { error = "core context: framebuffer incomplete"; coreDestroy(); return false; }
  return true;
}
void coreDestroy() {
  if (coreCtx == EGL_NO_CONTEXT) return;
  if (coreFbo) { if (coreSurfaceless) eglMakeCurrent(display, EGL_NO_SURFACE, EGL_NO_SURFACE, coreCtx); else eglMakeCurrent(display, surface, surface, coreCtx); glDeleteFramebuffers(1, &coreFbo); eglMakeCurrent(display, surface, surface, context); }
  if (copyRead) glDeleteFramebuffers(1, &copyRead);
  if (copyDraw) glDeleteFramebuffers(1, &copyDraw);
  if (coreTex) glDeleteTextures(1, &coreTex);
  if (coreDepth) glDeleteRenderbuffers(1, &coreDepth);
  eglDestroyContext(display, coreCtx);
  coreCtx = EGL_NO_CONTEXT; coreTex = coreDepth = coreFbo = copyRead = copyDraw = 0;
}
void coreEnter() { if (coreCtx != EGL_NO_CONTEXT) { glFlush(); if (coreSurfaceless) eglMakeCurrent(display, EGL_NO_SURFACE, EGL_NO_SURFACE, coreCtx); else eglMakeCurrent(display, surface, surface, coreCtx); } }
bool coreIsSurfaceless() { return coreSurfaceless; }
bool coreActive() { return coreCtx != EGL_NO_CONTEXT; }
void coreLeave() { if (coreCtx != EGL_NO_CONTEXT) { glFlush(); eglMakeCurrent(display, surface, surface, context); } }
unsigned coreFramebuffer() { return coreFbo; }
void* coreProc(const char* name) { return (void*)eglGetProcAddress(name); }
#ifndef SW2_NES_PICTURE  // (a GPU-rendered core: SW2PS2)
void pictureFromCore(Picture* p, int w, int h) {
  if (windowReleased) return;
  if (!coreTex) return;
  if (w > coreW) w = coreW; if (h > coreH) h = coreH; if (w > p->w) w = p->w; if (h > p->h) h = p->h;
  if (w < 1 || h < 1) return;
  p->fw = w; p->fh = h;
  glBindFramebuffer(GL_READ_FRAMEBUFFER, copyRead);
  glBindFramebuffer(GL_DRAW_FRAMEBUFFER, copyDraw);
  glFramebufferTexture2D(GL_DRAW_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, p->tex, 0);
  glDisable(GL_SCISSOR_TEST);
  glBlitFramebuffer(0, 0, w, h, 0, h, w, 0, GL_COLOR_BUFFER_BIT, GL_NEAREST);  // flipped: the core's origin is bottom left
  glBindFramebuffer(GL_FRAMEBUFFER, 0);
}
#endif

/* ---------------- Setup ---------------- */
static bool initGL(std::string& error);
static bool initEGL(std::string& error) {
  NWindow* win = nwindowGetDefault();
  nwindowSetDimensions(win, SCREEN_W, SCREEN_H);
  display = eglGetDisplay(EGL_DEFAULT_DISPLAY);
  if (!eglInitialize(display, NULL, NULL)) { error = "eglInitialize failed"; return false; }
  eglBindAPI(GL_API);
  const EGLint cfgAttr[] = {EGL_RENDERABLE_TYPE, GL_API_BIT, EGL_RED_SIZE, 8, EGL_GREEN_SIZE, 8, EGL_BLUE_SIZE, 8, EGL_NONE};
  EGLConfig config; EGLint n = 0;
  if (!eglChooseConfig(display, cfgAttr, &config, 1, &n) || n == 0) { error = "eglChooseConfig failed"; return false; }
  eglConfig = config;
  surface = eglCreateWindowSurface(display, config, win, NULL);
  if (surface == EGL_NO_SURFACE) { error = "eglCreateWindowSurface failed"; return false; }
  const EGLint* ctxAttr = CTX_ATTR;
  context = eglCreateContext(display, config, EGL_NO_CONTEXT, ctxAttr);
  if (context == EGL_NO_CONTEXT) { error = "eglCreateContext failed"; return false; }
  eglMakeCurrent(display, surface, surface, context);
  eglSwapInterval(display, 1);
  return true;
}
static void clearGlyphs() { glyphs.clear(); shelfX = shelfY = shelfH = 0; }
static void setWeight(FT_Face f, int weight) {  // a variable font's weight axis (wght), if it has one
  FT_MM_Var* mm = nullptr;
  if (!weight || FT_Get_MM_Var(f, &mm)) return;
  std::vector<FT_Fixed> co(mm->num_axis);
  for (FT_UInt i = 0; i < mm->num_axis; i++) {
    co[i] = mm->axis[i].def;
    if (mm->axis[i].tag == FT_MAKE_TAG('w', 'g', 'h', 't')) co[i] = std::min(mm->axis[i].maximum, std::max(mm->axis[i].minimum, (FT_Fixed)weight << 16));
  }
  FT_Set_Var_Design_Coordinates(f, mm->num_axis, co.data());
  FT_Done_MM_Var(ft, mm);
}
static long gcdL(long a, long b) { while (b) { long t = a % b; a = b; b = t; } return a; }
static int pixelGrid(FT_Face f) {  // a pixel font's grid in px per em (its outline points all on it), else 0
  long g = 0;
  for (const char* p = "HOgamQ8"; *p; p++) {
    if (FT_Load_Char(f, *p, FT_LOAD_NO_SCALE)) continue;
    const FT_Outline& o = f->glyph->outline;
    for (int i = 0; i < o.n_points; i++) { g = gcdL(g, labs(o.points[i].x)); g = gcdL(g, labs(o.points[i].y)); }
  }
  if (g <= 0 || f->units_per_EM % g) return 0;
  const int n = (int)(f->units_per_EM / g);
  return n >= 5 && n <= 32 ? n : 0;
}
bool setUiFont(const char* regular, const char* bold, int regularWeight, int boldWeight) {
  for (int i = 0; i < 2; i++) { if (altFaces[i]) FT_Done_Face(altFaces[i]); altFaces[i] = NULL; altData[i].clear(); }
  altGridPx = 0;
  clearGlyphs();
  if (!regular || !ft) return true;
  const char* files[2] = {regular, bold ? bold : regular};
  const int weights[2] = {regularWeight, boldWeight};
  for (int i = 0; i < 2; i++) {
    if (!readFile(files[i], altData[i]) || FT_New_Memory_Face(ft, altData[i].data(), (FT_Long)altData[i].size(), 0, &altFaces[i])) {
      for (int k = 0; k < 2; k++) { if (altFaces[k]) FT_Done_Face(altFaces[k]); altFaces[k] = NULL; altData[k].clear(); }
      return false;
    }
    setWeight(altFaces[i], weights[i]);
  }
  altGridPx = pixelGrid(altFaces[0]);
  return true;
}
void setFontScale(float scale, bool snap) { if (scale != fontScale || snap != fontSnap) { fontScale = scale; fontSnap = snap; clearGlyphs(); } }
bool loadFallbackFont(const char* path) {
  if (fallbackFace) return true;
  if (!ft || !readFile(path, fallbackData) || FT_New_Memory_Face(ft, fallbackData.data(), (FT_Long)fallbackData.size(), 0, &fallbackFace)) {
    fallbackData.clear(); fallbackFace = NULL; return false;
  }
  clearGlyphs(); return true;
}

bool init(std::string& error) {
  if (!initEGL(error) || !initGL(error)) return false;
  if (FT_Init_FreeType(&ft)) { error = "FreeType init failed"; return false; }
  const char* files[3] = {"romfs:/Roboto-Regular.ttf", "romfs:/Roboto-Bold.ttf", "romfs:/SourceCodePro-Regular.ttf"};
  for (int i = 0; i < 3; i++) {
    if (!readFile(files[i], fontData[i]) || FT_New_Memory_Face(ft, fontData[i].data(), (FT_Long)fontData[i].size(), 0, &faces[i])) {
      error = std::string("Font missing: ") + files[i]; return false;
    }
  }
  return true;
}
static bool initGL(std::string& error) {
  rectProg = program(VS, RECT_FS, error);
  texProg = program(VS, TEX_FS, error);
  if (!error.empty()) return false;
  rScreen = glGetUniformLocation(rectProg, "screen"); rRect = glGetUniformLocation(rectProg, "rect");
  rRadius = glGetUniformLocation(rectProg, "radius"); rBorder = glGetUniformLocation(rectProg, "border");
  rFill = glGetUniformLocation(rectProg, "fill"); rBorderColor = glGetUniformLocation(rectProg, "bcolor");
  tScreen = glGetUniformLocation(texProg, "screen"); tTex = glGetUniformLocation(texProg, "tex");
  tMode = glGetUniformLocation(texProg, "mode"); tColor = glGetUniformLocation(texProg, "color");

  glGenVertexArrays(1, &vao); glBindVertexArray(vao);
  glGenBuffers(1, &vbo); glBindBuffer(GL_ARRAY_BUFFER, vbo);
  glVertexAttribPointer(0, 2, GL_FLOAT, GL_FALSE, 16, (void*)0);
  glVertexAttribPointer(1, 2, GL_FLOAT, GL_FALSE, 16, (void*)8);
  glEnableVertexAttribArray(0); glEnableVertexAttribArray(1);
  glEnable(GL_BLEND);
  glBlendFuncSeparate(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA, GL_ONE, GL_ONE_MINUS_SRC_ALPHA);
  glViewport(0, 0, SCREEN_W, SCREEN_H);
  timerInit();
  atlas = makeTexture(GL_LINEAR);
  glTexImage2D(GL_TEXTURE_2D, 0, GL_R8, ATLAS, ATLAS, 0, GL_RED, GL_UNSIGNED_BYTE, NULL);
  return true;
}

static void shotJoin();
void shutdown() {
  shotJoin();  // (a screenshot being written is finished first)
  for (int i = 0; i < 3; i++) if (faces[i]) FT_Done_Face(faces[i]);
  for (int i = 0; i < 2; i++) if (altFaces[i]) FT_Done_Face(altFaces[i]);
  if (fallbackFace) { FT_Done_Face(fallbackFace); fallbackFace = NULL; fallbackData.clear(); }
  if (ft) FT_Done_FreeType(ft);
  if (display != EGL_NO_DISPLAY) {
    eglMakeCurrent(display, EGL_NO_SURFACE, EGL_NO_SURFACE, EGL_NO_CONTEXT);
    if (context != EGL_NO_CONTEXT) eglDestroyContext(display, context);
    if (surface != EGL_NO_SURFACE) eglDestroySurface(display, surface);
    eglTerminate(display);
  }
  display = EGL_NO_DISPLAY;
}

void beginFrame(Color c) {
  if (windowReleased) return;
  timerBegin();
  noClip();
  glClearColor(c.r, c.g, c.b, 1);
  glClear(GL_COLOR_BUFFER_BIT);
}
double swapMs = 0, waitMs = 0;
// GPU time per frame from GL_EXT_disjoint_timer_query (ring of queries read
// a few frames later); -1 when the driver does not offer it.
static PFNGLGENQUERIESEXTPROC qGen = 0; static PFNGLBEGINQUERYEXTPROC qBegin = 0; static PFNGLENDQUERYEXTPROC qEnd = 0;
static PFNGLGETQUERYOBJECTUIVEXTPROC qGetU = 0; static PFNGLGETQUERYOBJECTUI64VEXTPROC qGet64 = 0;
enum { NQ = 4 };
static GLuint queries[NQ]; static bool qActive[NQ]; static int qHead = 0; static bool timerOk = false, qOpen = false;
static double gpuEma = -1;
static void timerInit() {
  const char* ext = (const char*)glGetString(GL_EXTENSIONS);
  if (!ext || !strstr(ext, "GL_EXT_disjoint_timer_query")) return;
  qGen = (PFNGLGENQUERIESEXTPROC)eglGetProcAddress("glGenQueriesEXT"); qBegin = (PFNGLBEGINQUERYEXTPROC)eglGetProcAddress("glBeginQueryEXT");
  qEnd = (PFNGLENDQUERYEXTPROC)eglGetProcAddress("glEndQueryEXT"); qGetU = (PFNGLGETQUERYOBJECTUIVEXTPROC)eglGetProcAddress("glGetQueryObjectuivEXT");
  qGet64 = (PFNGLGETQUERYOBJECTUI64VEXTPROC)eglGetProcAddress("glGetQueryObjectui64vEXT");
  if (!qGen || !qBegin || !qEnd || !qGetU || !qGet64) return;
  qGen(NQ, queries); timerOk = true;
}
static void timerBegin() {
  if (!timerOk || qOpen) return;
  if (qActive[qHead]) {  // the oldest query: read it if done, else skip this frame
    GLuint avail = 0; qGetU(queries[qHead], GL_QUERY_RESULT_AVAILABLE_EXT, &avail);
    if (!avail) return;
    GLuint64 ns = 0; qGet64(queries[qHead], GL_QUERY_RESULT_EXT, &ns);
    double ms = ns / 1e6;
    gpuEma = gpuEma < 0 ? ms : gpuEma + (ms - gpuEma) * 0.1;
    qActive[qHead] = false;
  }
  qBegin(GL_TIME_ELAPSED_EXT, queries[qHead]); qOpen = true;
}
static void timerEnd() {
  if (!qOpen) return;
  qEnd(GL_TIME_ELAPSED_EXT); qOpen = false; qActive[qHead] = true; qHead = (qHead + 1) % NQ;
}
double gpuMs() { return gpuEma; }
bool gpuTimerAvailable() { return timerOk; }
static GLsync lastFence = 0;
static double msNow() { return armTicksToNs(armGetSystemTick()) / 1e6; }
// Saves what has been drawn so far this frame (the back buffer) as a PNG.
// The read-back is quick, but encoding and writing a 1920x1080 PNG to the SD card takes a few hundred
// milliseconds: done on the main thread it froze the picture, so a worker thread does it (one at a time).
static Thread shotThread;
static bool shotThreadMade = false;
static std::atomic<bool> shotBusy{false};
static std::vector<uint8_t> shotPixels;
static std::string shotPath;
static void shotMain(void*) {
  std::vector<uint8_t> flip((size_t)SCREEN_W * SCREEN_H * 4);
  for (int y = 0; y < SCREEN_H; y++) memcpy(&flip[(size_t)y * SCREEN_W * 4], &shotPixels[(size_t)(SCREEN_H - 1 - y) * SCREEN_W * 4], SCREEN_W * 4);
  for (size_t i = 3; i < flip.size(); i += 4) flip[i] = 255;
  std::vector<uint8_t>().swap(shotPixels);
  png_image img; memset(&img, 0, sizeof img);
  img.version = PNG_IMAGE_VERSION; img.width = SCREEN_W; img.height = SCREEN_H; img.format = PNG_FORMAT_RGBA;
  const std::string part = shotPath + ".part";  // (complete files only under the real name)
  if (png_image_write_to_file(&img, part.c_str(), 0, flip.data(), SCREEN_W * 4, NULL)) { remove(shotPath.c_str()); rename(part.c_str(), shotPath.c_str()); }
  else remove(part.c_str());
  shotBusy.store(false);
}
static void shotJoin() {
  if (!shotThreadMade) return;
  threadWaitForExit(&shotThread); threadClose(&shotThread); shotThreadMade = false;
}
bool screenshotBusy() { return shotBusy.load(); }
bool screenshot(const char* path, bool background) {
  if (windowReleased) return false;
  if (shotBusy.load() && !background) shotJoin();  // (waits for the one being written)
  if (shotBusy.load()) return false;
  shotJoin();  // (the last one, finished)
  shotPixels.assign((size_t)SCREEN_W * SCREEN_H * 4, 0);
  glGetError();
  glPixelStorei(GL_PACK_ALIGNMENT, 1);
  glReadPixels(0, 0, SCREEN_W, SCREEN_H, GL_RGBA, GL_UNSIGNED_BYTE, shotPixels.data());
  if (glGetError() != GL_NO_ERROR) { std::vector<uint8_t>().swap(shotPixels); return false; }
  shotPath = path; shotBusy.store(true);
  if (background && R_SUCCEEDED(threadCreate(&shotThread, shotMain, nullptr, nullptr, 0x10000, 0x3B, -2))) {
    if (R_SUCCEEDED(threadStart(&shotThread))) { shotThreadMade = true; return true; }
    threadClose(&shotThread);
  }
  shotMain(nullptr);  // (no thread, or asked to wait: here, as before)
  FILE* f = fopen(path, "rb"); if (f) fclose(f);
  return f != nullptr;
}
// Called only after saving a state, while the game picture is on the back buffer.
bool screenshotThumbnail(const char* path) {
  if (windowReleased) return false;
  constexpr int W = 320, H = 180;
  std::vector<uint8_t> pixels((size_t)SCREEN_W * SCREEN_H * 4), thumb((size_t)W * H * 4);
  glGetError();  // Discard a prior drawing error before checking the read itself.
  glPixelStorei(GL_PACK_ALIGNMENT, 1);
  glReadPixels(0, 0, SCREEN_W, SCREEN_H, GL_RGBA, GL_UNSIGNED_BYTE, pixels.data());
  if (glGetError() != GL_NO_ERROR) return false;
  for (int y = 0; y < H; y++) for (int x = 0; x < W; x++) {
    const size_t src = ((size_t)(SCREEN_H - 1 - (y * SCREEN_H / H)) * SCREEN_W + x * SCREEN_W / W) * 4;
    const size_t dst = ((size_t)y * W + x) * 4;
    memcpy(&thumb[dst], &pixels[src], 3); thumb[dst + 3] = 255;
  }
  png_image img; memset(&img, 0, sizeof img);
  img.version = PNG_IMAGE_VERSION; img.width = W; img.height = H; img.format = PNG_FORMAT_RGBA;
  return png_image_write_to_file(&img, path, 0, thumb.data(), W * 4, NULL) != 0;
}
void endFrame(int queueMode) {
  frameCounter += 1;
  if (windowReleased) { swapMs = waitMs = 0; return; }
  timerEnd();
  double t0 = msNow();
  eglSwapBuffers(display, surface);
  double t1 = msNow();
  swapMs = t1 - t0; waitMs = 0;
  if (lastFence) { glDeleteSync(lastFence); lastFence = 0; }
  if (queueMode == 1) lastFence = glFenceSync(GL_SYNC_GPU_COMMANDS_COMPLETE, 0);
  else if (queueMode == 2) { glFinish(); waitMs = msNow() - t1; }
}
// The NWindow takes one producer at a time: the Vulkan game display (vkpresent) borrows it.
// The context stays (current without a surface), so textures and programs survive.
static int glGeneration = 0;
// The Vulkan game display needs the NWindow, and zink lets go of it only when its screen goes:
// GL is shut down completely (EGL terminated) and built again afterwards. Pictures, images and
// shaders keep their handles; their GL objects are made again (empty) - the caller redraws them.
void releaseWindow() {
  if (windowReleased) return;
  if (lastFence) { glDeleteSync(lastFence); lastFence = 0; }
  coreDestroy();
  glFinish();
  eglMakeCurrent(display, EGL_NO_SURFACE, EGL_NO_SURFACE, EGL_NO_CONTEXT);
  if (context != EGL_NO_CONTEXT) eglDestroyContext(display, context);
  if (surface != EGL_NO_SURFACE) eglDestroySurface(display, surface);
  eglTerminate(display);
  display = EGL_NO_DISPLAY; context = EGL_NO_CONTEXT; surface = EGL_NO_SURFACE;
  atlas = 0; glyphs.clear(); shelfX = shelfY = shelfH = 0;
  rectProg = texProg = ntscProg = 0; vao = vbo = 0; progCount = 0;
#ifndef SW2_NES_PICTURE
  smaaProg[0] = smaaProg[1] = smaaProg[2] = 0; smaaArea = smaaSearch = 0;
#endif
  timerOk = false; qOpen = false; for (int i = 0; i < NQ; i++) qActive[i] = false; qHead = 0; gpuEma = -1;
  windowReleased = true;
}
bool acquireWindow() {
  if (!windowReleased) return true;
  std::string error;
  if (!initEGL(error) || !initGL(error)) { windowReleased = true; return false; }
  windowReleased = false;
  if (!shaderFiles.empty()) { std::string log; loadShaders(shaderFiles, log); }
  for (Picture* p : livePictures) pictureAllocGL(p);
  for (Image* im : liveImages) {
    im->tex = makeTexture(GL_NEAREST);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, im->w, im->h, 0, GL_RGBA, GL_UNSIGNED_BYTE, NULL);
  }
  glGeneration++;
  return true;
}
int generation() { return glGeneration; }
// A blurred, darkened copy of everything drawn so far this frame, drawn over it (the game list behind Settings).
// The screen is copied into a quarter-size texture and blurred there (two rounds of a 9-tap Gaussian each way),
// which is cheap and blurs strongly; drawn back scaled up, it stays smooth.
static const char* BLUR_FS =
    "#version 300 es\n"
    "precision mediump float;\n"
    "uniform sampler2D tex; uniform vec2 dir; uniform float gain; uniform float alpha;\n"
    "in vec2 vuv; out vec4 o;\n"
    "void main(){\n"
    "  vec3 c = texture(tex, vuv).rgb * 0.227027;\n"
    "  c += (texture(tex, vuv + dir * 1.384615).rgb + texture(tex, vuv - dir * 1.384615).rgb) * 0.316216;\n"
    "  c += (texture(tex, vuv + dir * 3.230769).rgb + texture(tex, vuv - dir * 3.230769).rgb) * 0.070270;\n"
    "  o = vec4(c * gain, alpha);\n"
    "}\n";
static GLuint blurProg = 0, blurTex[2] = {0, 0}, blurFbo[2] = {0, 0};
static GLint blurScreenLoc = -1, blurTexLoc = -1, blurDirLoc = -1, blurGainLoc = -1, blurAlphaLoc = -1;
static int blurGen = -1;
static const int BLUR_W = 480, BLUR_H = 270;
static bool blurReady() {
  if (blurGen != glGeneration) { blurProg = 0; blurTex[0] = blurTex[1] = blurFbo[0] = blurFbo[1] = 0; blurGen = glGeneration; }  // (gone with the old GL)
  if (!blurProg) {
    std::string err;
    GLuint pr = program(VS, BLUR_FS, err);
    if (!err.empty()) { glDeleteProgram(pr); return false; }
    blurProg = pr;
    blurScreenLoc = glGetUniformLocation(pr, "screen"); blurTexLoc = glGetUniformLocation(pr, "tex");
    blurDirLoc = glGetUniformLocation(pr, "dir"); blurGainLoc = glGetUniformLocation(pr, "gain");
    blurAlphaLoc = glGetUniformLocation(pr, "alpha");
    for (int i = 0; i < 2; i++) {
      blurTex[i] = makeTexture(GL_LINEAR);
      glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, BLUR_W, BLUR_H, 0, GL_RGBA, GL_UNSIGNED_BYTE, NULL);
      glGenFramebuffers(1, &blurFbo[i]); glBindFramebuffer(GL_FRAMEBUFFER, blurFbo[i]);
      glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, blurTex[i], 0);
    }
    glBindFramebuffer(GL_FRAMEBUFFER, 0);
  }
  return true;
}
void blurBackdrop(float dim) {
  if (windowReleased) return;
  if (!blurReady()) { rect(0, 0, UI_W, UI_H, Color{0, 0, 0, 1 - dim}); return; }  // (plain dimming)
  const GLboolean scissor = glIsEnabled(GL_SCISSOR_TEST);
  glDisable(GL_BLEND); glDisable(GL_SCISSOR_TEST);
  // the screen so far -> blurTex[0], at a quarter of its size
  glBindFramebuffer(GL_READ_FRAMEBUFFER, 0); glBindFramebuffer(GL_DRAW_FRAMEBUFFER, blurFbo[0]);
  glBlitFramebuffer(0, 0, SCREEN_W, SCREEN_H, 0, 0, BLUR_W, BLUR_H, GL_COLOR_BUFFER_BIT, GL_LINEAR);
  glUseProgram(blurProg);
  glUniform1i(blurTexLoc, 0); glActiveTexture(GL_TEXTURE0);
  glViewport(0, 0, BLUR_W, BLUR_H);
  glUniform2f(blurScreenLoc, (float)BLUR_W, (float)BLUR_H); glUniform1f(blurGainLoc, 1.0f); glUniform1f(blurAlphaLoc, 1.0f);
  for (int pass = 0; pass < 4; pass++) {  // across, down, across, down (an even number: each pass flips it)
    const int from = pass & 1, to = from ^ 1;
    glBindFramebuffer(GL_FRAMEBUFFER, blurFbo[to]);
    glBindTexture(GL_TEXTURE_2D, blurTex[from]);
    glUniform2f(blurDirLoc, pass & 1 ? 0.0f : 1.0f / BLUR_W, pass & 1 ? 1.0f / BLUR_H : 0.0f);
    quad(0, 0, (float)BLUR_W, (float)BLUR_H, 0, 0, 1, 1);
  }
  // back over the screen, scaled up and darkened
  glBindFramebuffer(GL_FRAMEBUFFER, 0);
  glViewport(0, 0, SCREEN_W, SCREEN_H);
  glBindTexture(GL_TEXTURE_2D, blurTex[0]);
  glUniform2f(blurScreenLoc, (float)SCREEN_W, (float)SCREEN_H); glUniform2f(blurDirLoc, 0, 0); glUniform1f(blurGainLoc, dim);
  glUniform1f(blurAlphaLoc, opacity);
  if (opacity < 1) glEnable(GL_BLEND);  // (fading in or out: over the screen as it was)
  quad(0, 0, (float)SCREEN_W, (float)SCREEN_H, 0, 1, 1, 0);
  glEnable(GL_BLEND);
  if (scissor) glEnable(GL_SCISSOR_TEST);
}
// A full-size copy of the frame drawn so far, drawn again in later frames (the screen kept while a game starts
// behind it). Drawn with the blur programme, unblurred.
static GLuint snapTex = 0, snapFbo = 0;
static int snapGen = -1;
void snapshotFree() {
  if (snapTex && snapGen == glGeneration) { glDeleteFramebuffers(1, &snapFbo); glDeleteTextures(1, &snapTex); }
  snapTex = snapFbo = 0;
}
bool snapshotTake() {
  snapshotFree();
  if (windowReleased || !blurReady()) return false;
  snapTex = makeTexture(GL_NEAREST);
  glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, SCREEN_W, SCREEN_H, 0, GL_RGBA, GL_UNSIGNED_BYTE, NULL);
  glGenFramebuffers(1, &snapFbo); glBindFramebuffer(GL_FRAMEBUFFER, snapFbo);
  glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, snapTex, 0);
  const GLboolean scissor = glIsEnabled(GL_SCISSOR_TEST);
  glDisable(GL_SCISSOR_TEST);
  glBindFramebuffer(GL_READ_FRAMEBUFFER, 0); glBindFramebuffer(GL_DRAW_FRAMEBUFFER, snapFbo);
  glBlitFramebuffer(0, 0, SCREEN_W, SCREEN_H, 0, 0, SCREEN_W, SCREEN_H, GL_COLOR_BUFFER_BIT, GL_NEAREST);
  glBindFramebuffer(GL_FRAMEBUFFER, 0);
  if (scissor) glEnable(GL_SCISSOR_TEST);
  snapGen = glGeneration;
  return true;
}
bool snapshotDraw() {
  if (!snapTex || snapGen != glGeneration || windowReleased || !blurReady()) return false;
  const GLboolean scissor = glIsEnabled(GL_SCISSOR_TEST);
  glDisable(GL_BLEND); glDisable(GL_SCISSOR_TEST);
  glUseProgram(blurProg);
  glUniform1i(blurTexLoc, 0); glActiveTexture(GL_TEXTURE0);
  glBindFramebuffer(GL_FRAMEBUFFER, 0);
  glViewport(0, 0, SCREEN_W, SCREEN_H);
  glBindTexture(GL_TEXTURE_2D, snapTex);
  glUniform2f(blurScreenLoc, (float)SCREEN_W, (float)SCREEN_H); glUniform2f(blurDirLoc, 0, 0); glUniform1f(blurGainLoc, 1.0f); glUniform1f(blurAlphaLoc, 1.0f);
  quad(0, 0, (float)SCREEN_W, (float)SCREEN_H, 0, 1, 1, 0);
  glEnable(GL_BLEND);
  if (scissor) glEnable(GL_SCISSOR_TEST);
  return true;
}
// Frames drawn by a second thread while this one is held up (a game's display opening): the GL context moves to
// it until presenterStop, so this thread must make no GL calls meanwhile (nor may anything else use the window).
static Thread presThread;
static std::atomic<bool> presStop{false};
static std::function<void()> presDraw;
static bool presOn = false;
static void presenterMain(void*) {
  eglMakeCurrent(display, surface, surface, context);
  while (!presStop.load(std::memory_order_acquire)) { beginFrame(Color{0, 0, 0, 1}); presDraw(); endFrame(0); }
  glFlush();
  eglMakeCurrent(display, EGL_NO_SURFACE, EGL_NO_SURFACE, EGL_NO_CONTEXT);
}
bool presenterStart(std::function<void()> draw, int core, int priority) {
  if (windowReleased || presOn) return false;
  glFlush();
  if (!eglMakeCurrent(display, EGL_NO_SURFACE, EGL_NO_SURFACE, EGL_NO_CONTEXT)) return false;
  presDraw = std::move(draw); presStop = false;
  if (R_FAILED(threadCreate(&presThread, presenterMain, nullptr, nullptr, 0x40000, priority, core))) { eglMakeCurrent(display, surface, surface, context); return false; }
  if (R_FAILED(threadStart(&presThread))) { threadClose(&presThread); eglMakeCurrent(display, surface, surface, context); return false; }
  presOn = true;
  return true;
}
void presenterStop() {
  if (!presOn) return;
  presStop.store(true, std::memory_order_release);
  threadWaitForExit(&presThread); threadClose(&presThread);
  presOn = false; presDraw = nullptr;
  eglMakeCurrent(display, surface, surface, context);
}
bool windowHeld() { return !windowReleased; }
void setHighRefresh(bool on) {
  NWindow* win = nwindowGetDefault();
  if (on) nwindowSetFrameRates(win, 0, 0, true);  // every refresh at the highest rate (120 Hz handheld), VRR allowed
  else { nwindowSetSwapInterval(win, 1); if (display != EGL_NO_DISPLAY) eglSwapInterval(display, 1); }
}
// The display's mode as VI2 reports it (current nominal refresh, VRR active,
// and whether its modes include 120 Hz). Returns false if it cannot be read.
bool displayInfo(unsigned& hz, bool& vrr, bool& can120) {
  Vi2Display* d = NULL;
  if (R_FAILED(nwindowGetVi2Display(nwindowGetDefault(), &d)) || !d) return false;
  u32 h = 0; bool v = false;
  if (R_FAILED(vi2QueryDisplayRefreshRate(d, &h, &v))) return false;
  Vi2DisplayModeCapability cap; memset(&cap, 0, sizeof cap);
  can120 = R_SUCCEEDED(vi2QueryDisplayModeCapability(d, &cap)) && (((cap.refresh_rates | cap.refresh_rates_secondary) & 2) != 0);
  hz = h; vrr = v;
  return true;
}
void finishDrawing() { if (!windowReleased) glFinish(); }
void waitPrevious() {
  if (!lastFence) return;
  double t0 = msNow();
  glClientWaitSync(lastFence, GL_SYNC_FLUSH_COMMANDS_BIT, 100000000ull);
  glDeleteSync(lastFence); lastFence = 0;
  waitMs += msNow() - t0;
}

// What desktop OpenGL the driver offers (the PS2 renderer could use texture barriers there,
// which OpenGL ES here lacks). Makes a desktop context current without a surface, reads the
// version and the extensions that matter, then puts the normal ES context back.
std::string probeDesktopGL() {
  std::string out;
  EGLContext prev = eglGetCurrentContext();
  if (!eglBindAPI(EGL_OPENGL_API)) { eglBindAPI(GL_API); return "eglBindAPI(OPENGL) failed"; }
  const EGLint cfgAttr[] = {EGL_RENDERABLE_TYPE, EGL_OPENGL_BIT, EGL_RED_SIZE, 8, EGL_GREEN_SIZE, 8, EGL_BLUE_SIZE, 8, EGL_NONE};
  EGLConfig cfg; EGLint n = 0;
  if (!eglChooseConfig(display, cfgAttr, &cfg, 1, &n) || n == 0) { eglBindAPI(GL_API); return "no desktop GL config"; }
  const int versions[][2] = {{4, 6}, {4, 5}, {4, 3}, {3, 3}};
  EGLContext ctx = EGL_NO_CONTEXT; int maj = 0, min = 0;
  for (auto& v : versions) {
    const EGLint attr[] = {EGL_CONTEXT_MAJOR_VERSION, v[0], EGL_CONTEXT_MINOR_VERSION, v[1], EGL_CONTEXT_OPENGL_PROFILE_MASK, EGL_CONTEXT_OPENGL_CORE_PROFILE_BIT, EGL_NONE};
    ctx = eglCreateContext(display, cfg, EGL_NO_CONTEXT, attr);
    if (ctx != EGL_NO_CONTEXT) { maj = v[0]; min = v[1]; break; }
  }
  if (ctx == EGL_NO_CONTEXT) { eglBindAPI(GL_API); return "no desktop GL core context (tried 4.6 .. 3.3)"; }
  if (!eglMakeCurrent(display, EGL_NO_SURFACE, EGL_NO_SURFACE, ctx)) out = "made " + std::to_string(maj) + "." + std::to_string(min) + " but could not make it current without a surface";
  else {
    out = std::string("desktop GL ") + std::to_string(maj) + "." + std::to_string(min) + ": " + (const char*)glGetString(GL_VERSION) + " / " + (const char*)glGetString(GL_RENDERER);
    typedef const GLubyte* (*GetStringi)(GLenum, GLuint);
    GetStringi gsi = (GetStringi)eglGetProcAddress("glGetStringi");
    GLint ne = 0; glGetIntegerv(0x821D /*GL_NUM_EXTENSIONS*/, &ne);
    out += "; " + std::to_string(ne) + " extensions; of interest:";
    const char* want[] = {"GL_ARB_texture_barrier", "GL_NV_texture_barrier", "GL_EXT_shader_framebuffer_fetch", "GL_ARB_fragment_shader_interlock", "GL_ARB_buffer_storage", "GL_ARB_clip_control", "GL_ARB_shader_image_load_store", "GL_ARB_gpu_shader5", "GL_ARB_ES3_compatibility"};
    for (GLint i = 0; gsi && i < ne; i++) { const char* e = (const char*)gsi(0x1F03 /*GL_EXTENSIONS*/, i); for (const char* w : want) if (e && !strcmp(e, w)) { out += " "; out += e; } }
  }
  eglBindAPI(GL_API);
  eglMakeCurrent(display, surface, surface, prev);
  eglDestroyContext(display, ctx);
  return out;
}

}  // namespace gfx
