// SW2 front ends (SW2NES, SW2SNES, SW2PS2): drawing with OpenGL ES 3 on the default window.
// SW2_NES_PICTURE: the NES picture (colour numbers) in place of an RGB one.
// Coordinates are screen pixels, origin top left, on a fixed 1920x1080 surface.
#pragma once
#include <stdint.h>
#include <functional>
#include <string>
#include <vector>

namespace gfx {

enum { SCREEN_W = 1920, SCREEN_H = 1080 };
// The interface (rects, text, images, clips) is laid out on a UI_W x UI_H
// canvas and drawn scaled by UI_SCALE (1.25: everything 25% larger). The game
// picture is placed in real screen pixels.
#define UI_SCALE 1.25f
enum { UI_W = 1536, UI_H = 864 };

struct Color { float r, g, b, a; };
Color rgb(uint32_t hex, float alpha = 1.0f);  // 0xRRGGBB

bool init(std::string& error);
std::string probeDesktopGL();  // diagnostics: the desktop OpenGL on offer
void shutdown();
void beginFrame(Color clear);
// Swaps. Frame queue modes (input latency): 0 = driver default, 1 = at most one
// frame in flight (waitPrevious() before reading input), 2 = wait for the GPU
// to finish each frame right after the swap.
void endFrame(int queueMode = 0);
void waitPrevious();
// Waits until the GPU has finished this frame's drawing (to present it at an exact time).
void finishDrawing();
void releaseWindow();   // give the NWindow to the Vulkan game display (GL context stays, surfaceless)
bool acquireWindow();   // take it back
bool windowHeld();
void blurBackdrop(float dim);  // everything drawn so far this frame: blurred, times dim (behind a window)
bool snapshotTake();     // keep a copy of everything drawn so far this frame
bool snapshotDraw();     // draw the kept copy over the whole screen (false: none, or lost with the old GL)
void snapshotFree();
// While this thread is held up, a second thread (on core, at priority) draws frames: each a black screen and then
// draw(). This thread makes no GL calls until presenterStop (false: not started; nothing changed).
bool presenterStart(std::function<void()> draw, int core, int priority);
void presenterStop();
int generation();        // changes when GL was built again (pictures need their CRT set-up again)
bool screenshot(const char* path, bool background = true);  // background: written by a worker thread (no freeze)
bool screenshotBusy();                // a screenshot still being written
bool screenshotThumbnail(const char* path);
double gpuMs();             // GPU time per frame (smoothed), -1 if unknown
bool gpuTimerAvailable();  // the frame drawn so far, as PNG
void setHighRefresh(bool on);
bool displayInfo(unsigned& hz, bool& vrr, bool& can120);  // VI2: current refresh, VRR active, 120 Hz supported  // 120 Hz / VRR where the screen allows it; else every 60 Hz refresh  // mode 1: waits for the previous frame's GPU work
extern double swapMs, waitMs;  // last frame: time in eglSwapBuffers / in GPU waits

// Filled rounded rectangle with an optional border drawn inside its edge.
void rect(float x, float y, float w, float h, Color fill, float radius = 0, float border = 0, Color borderColor = Color{0, 0, 0, 0});
void clip(int x, int y, int w, int h);  // scissor; w<=0 clears
void noClip();

// Fonts: 0 = regular, 1 = bold, 2 = monospace.
enum Font { REGULAR = 0, BOLD = 1, MONO = 2 };
float textWidth(const std::string& s, float size, Font f = REGULAR);
// The ink of a string (the glyphs' own pixels, not their advance boxes), relative to where text() at (0, 0) puts
// it: for centring short labels exactly (a capital L's box has empty room on its right, and capitals none below).
// Borders (the border of rect) this much thicker: set by the theme (the Retro themes draw theirs bolder).
extern float borderScale;
extern float opacity;  // everything drawn (rects, text, images, the blurred backdrop) at this much of its own (a fade)
extern bool squareCorners;
// UI FONT: a font file (and its bold, or the same file) in place of the regular and bold fonts; weights: a variable
// font's wght (0: as it is); nullptr: the usual fonts. setFontScale: every regular / bold text's size, and whether a
// pixel font keeps to whole multiples of its grid.
bool setUiFont(const char* regular, const char* bold, int regularWeight, int boldWeight);
bool loadFallbackFont(const char* path);
void setFontScale(float scale, bool snap);  // a theme's square corners (circles and pill shapes stay round)
// A soft shadow behind all text, 1 screen pixel down and right (on by default): easier to read on any background.
extern bool textShadow;
// Text slanted as an italic (a 12 degree shear: the fonts have no italic); set by the theme (the Retro themes).
// Letters inside button icons (badge, textCentered) stay upright.
extern bool italic;
extern bool iconItalic;  // button icon letters slanted with the text (else upright)
void textInk(const std::string& s, float size, Font f, float& x0, float& y0, float& x1, float& y1);
// A label with its ink centred on (mx, my) exactly: placed in whole screen pixels (no rounding through UI units).
void textCentered(const std::string& s, float mx, float my, float size, Color c, Font f = REGULAR);
// A rounded shape with a label exactly in its middle: the shape's pixel size is matched to the label's ink (one
// pixel less where an even width would leave the label half a pixel off).
void badge(const std::string& label, float x, float y, float w, float h, float radius, Color fill, float size, Color ink, Font f = REGULAR,
           float border = 0, Color borderColor = Color{0, 0, 0, 0});
// Draws one line with its top at y (line box of 1.25 * size); returns its width.
float text(const std::string& s, float x, float y, float size, Color c, Font f = REGULAR);
// Fits text into width with "...", for list rows.
std::string ellipsize(const std::string& s, float width, float size, Font f = REGULAR);

// Game picture: RGBA texture of w x h shown at (x, y) as dw x dh (nearest),
// cropped to the source rectangle (sx, sy, sw, sh) in texels.
struct Picture;
Picture* pictureCreate(int w, int h);
#ifdef SW2_NES_PICTURE
void pictureUpload(Picture* p, const uint32_t* rgba);
#else
// Uploads a w x h frame (RGBA, `pitch` pixels per row) into the picture texture.
void pictureUpload(Picture* p, const uint32_t* rgba, int w, int h, int pitch);
void pictureUploadFull(Picture* p, const uint32_t* rgba);
#endif
void pictureDraw(Picture* p, int x, int y, int dw, int dh, int sx, int sy, int sw, int sh, float dim = 1.0f);
// Draw the same frame without shaders, signal simulation or picture effects.
void pictureDrawClean(Picture* p, int x, int y, int dw, int dh, int sx, int sy, int sw, int sh);
// CRT overlay strips: per screen row / column darkening (0..255), length dh / dw.
void pictureSetCrt(Picture* p, const uint8_t* rowAlpha, int rows, const uint8_t* colAlpha, int cols);
// Rounded corners (radius and edge softness in screen px; radius 0 = off),
// vignette (darkening at the corners 0..1, starting at 0..1 from the centre)
// and barrel curvature (0 = flat).
void pictureSetEffects(Picture* p, float cornerRadius, float cornerSoftness, float vignetteStrength, float vignetteStart, float curvature);
void pictureDestroy(Picture* p);
// Picture shaders: files in romfs:/shaders (each compiled with prelude.glsl).
// Returns how many compiled; failures are described in log. Index 0 must be
// the plain one ("none"); a shader that failed falls back to it.
int loadShaders(const std::vector<std::string>& files, std::string& log);
void pictureSetShader(Picture* p, int shader);
void pictureSetBoost(Picture* p, float exponent);            // 1 = off
// CRT beam simulation, the last step: the screen refreshes `subframes` times per game frame (1 = off)
// and this draw is refresh `current` (0 = a new frame). lcd: the scan drifts slowly (LCD screens).
void pictureSetBeam(Picture* p, int subframes, int current, bool lcd = true, bool bfi = false);  // bfi: lit for the first refresh, black for the rest
void pictureSetInterp(Picture* p, int current);  // 120 Hz: refresh 0 an in-between frame, refresh 1 the frame (pictureSetBeam ends it)
// Framegen for any picture rate (pictureSetBeam ends it): pictureFramegenNext when a new picture is in
// the frame (before drawing it); pictureSetFramegen: the time the next draws show, in pictures from the
// previous one (0) to this one (1): between them in-between frames (interpolation), above 1 the
// picture moved on along its motion (extrapolation).
void pictureFramegenNext(Picture* p);
void pictureSetFramegen(Picture* p, float t);
// Picture rows per console line, for shaders that draw the console's scanlines (SW2PS2 at 2x/4x internal
// resolution draws more rows than the PS2 sent lines); 1 = one row per line (the default).
void pictureSetUpscale(Picture* p, float rowsPerLine);
#ifndef SW2_NES_PICTURE
// Anti-aliasing on the frame before the picture shader: 0 off, 1 SMAA (when the app's romfs has
// shaders/smaa/: SMAA.hlsl, passes.glsl, area.bin, search.bin; loaded by loadShaders).
bool smaaAvailable();
void pictureSetAa(Picture* p, int mode);
#endif
#ifdef SW2_NES_PICTURE
// NTSC signal: 0 RGB, 1 composite, 2 composite with dot crawl, 3 S-Video.
// decode = hue, saturation, brightness, contrast (as the palettes).
#else
// NTSC signal: 0 RGB, 1 composite, 2 composite with dot crawl, 3 S-Video,
// simulated from the RGB picture. decode = hue, saturation, brightness, contrast.
#endif
void pictureSetSignal(Picture* p, int signal, const float decode[4], float gammaOut);
#ifdef SW2_NES_PICTURE
void pictureUploadColors(Picture* p, const uint16_t* colors, float emuFrame);  // NES colour number per pixel
#else
void pictureSetFrameCount(Picture* p, float emuFrame);  // for dot crawl
#endif
int shaderCount();
bool shaderOk(int i);

// GPU-rendered cores (SW2PS2): the core draws with its own GL context, which
// shares objects with the interface's, into a target of w x h (RGBA8 with a
// depth/stencil buffer). coreEnter()/coreLeave() switch contexts around the
// core's calls; pictureFromCore() copies the w x h frame the core drew
// (bottom-left origin) into the picture, upright.
bool coreCreate(int w, int h, std::string& error);
void coreDestroy();
void coreEnter();
bool coreIsSurfaceless();
bool coreActive();  // a core context exists (coreCreate)
void coreLeave();
unsigned coreFramebuffer();
void* coreProc(const char* name);
#ifndef SW2_NES_PICTURE
void pictureFromCore(Picture* p, int w, int h);
#endif

// A small RGBA image (graph, icons), updated whole.
struct Image;
Image* imageCreate(int w, int h);
void imageUpload(Image* im, const uint32_t* rgba);
void imageDraw(Image* im, float x, float y, float w, float h, float alpha = 1.0f);
// Draws the part of the image from (u0, v0) to (u1, v1), as fractions of its size.
void imageDrawPart(Image* im, float x, float y, float w, float h, float u0, float v0, float u1, float v1);
void imageDestroy(Image* im);
// A smooth-scaled image (mipmapped), for art shown at any size.
Image* imageCreateSmooth(int w, int h, const uint32_t* rgba);  // mipmapped, anisotropic where the GPU has it
float textureAnisotropy();  // the anisotropic filtering smooth images get (0: none)
int imageWidth(Image* im);
int imageHeight(Image* im);

// A box in 3D: a cuboid with `front` on its front face (frontW x frontH UI units, depth deep), seen
// in perspective with its centre at (cx, cy), turned yawDeg around the vertical and pitchDeg
// around the horizontal. The other faces are `side`; all faces are lit from the upper left.
// front may be null (all faces `side`).
// back and spine (both long sides) may be null: those faces are `side` then. A spine image lying on its
// side (wider than tall) is turned to run up the box.
void box3D(Image* front, Image* back, Image* spine, float cx, float cy, float frontW, float frontH, float depth, float yawDeg, float pitchDeg, Color side);

}  // namespace gfx
