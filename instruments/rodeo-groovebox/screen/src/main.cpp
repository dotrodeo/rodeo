// rodeo-groovebox: the screen, on raylib. The browser version
// (../screen-web/index.html) ported line for line: the same model, the same
// world, the same layout. On the Pi it draws straight to HDMI (raylib's DRM
// platform, OpenGL ES 2); on a Mac or Linux desktop it opens a window.
//
// With a Rodeo on USB it draws the Rodeo (src/link.h: ALSA MIDI and the host
// protocol, Linux only); without one, a built-in demo sequence. It looks for
// the Rodeo every two seconds, so either can be plugged in first.
//
//   ./groovebox-screen            the demo
//   MSAA=1 ./groovebox-screen     with 4x multisampling (20 fps on a Zero W)
//   F, or SECONDS=n               print the frame rate every second; quit after n s
//   SHOT=out.png SECONDS=n        and save the last frame
//   SIZE=1280x720                 a display mode other than the preferred one
//   SPLASH=0                      no splash: straight to the world
//   SPLASH_SHOT=splash.png        render the splash (the boot splash's picture) and quit
//   NOAUDIO=1                     don't capture the Rodeo's sound (audio.h)
//   HDMI_AUDIO=1                  play the Rodeo's sound out of HDMI too (audio.h; H flips it)
//   VIEW=1, MAIN=n                the demo in the roll; on the Main page, in meter n
//   MIXER=n                       the demo in the mixer, on its page n
//
// Keys: space plays and stops, 1-4 select a track, 5 the Main page, 6 the mixer, Tab the next page, R record,
// V the piano roll
// (with a Rodeo they go to it), H the Rodeo's sound on HDMI, Esc quits.
#include <algorithm>
#include <atomic>
#include <chrono>
#include <mutex>
#include <thread>
#include <complex>
#include <stdint.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <initializer_list>
#include <map>
#include <string>
#include <vector>
#ifdef __linux__
#include <alsa/asoundlib.h> // link.h, which is included inside the namespace below
#include <sys/resource.h>   // audio.h's thread
#include <pthread.h>        // audio.h: SCHED_FIFO while it plays to HDMI
#include <sched.h>
#include <errno.h>
#include <stddef.h>     // NotifyReady: offsetof
#include <sys/socket.h> // NotifyReady
#include <sys/syscall.h>
#include <sys/un.h>
#include <unistd.h>
#endif
#ifdef PLATFORM_DRM_BUILD
#include <errno.h>
#include <fcntl.h>
#include <xf86drm.h>
#include <xf86drmMode.h>
#endif
#include "raylib.h"
#include "rlgl.h"

namespace
{
constexpr int   W = 1280, H = 720, STEPS = 16; // the demo's pattern: a bar
constexpr int   MAXSTEPS = 64;                 // a pattern's most: four bars
constexpr float PI2 = 6.283185307f;

// ------------------------------------------------------------------ palette

Color Hex(unsigned rgb, float a = 1.f)
{
    a = a < 0.f ? 0.f : a > 1.f ? 1.f : a;
    return Color{(unsigned char)(rgb >> 16), (unsigned char)(rgb >> 8), (unsigned char)rgb,
                 (unsigned char)lroundf(a * 255.f)};
}
const Color BG    = Hex(0x000000);
const Color INK   = Hex(0xe9e6f2);
const Color DIM   = Hex(0x5d5a6c);
const Color FAINT = Hex(0x2a2833);
const Color TICK  = Hex(0x34313f);
const unsigned kInputRgb = 0xffb8de; // the mixer's audio inputs
const unsigned kTrackRgb[4] = {0xffb3a1, 0x9ee6c8, 0xd2b8ff, 0x9fd0ff};
const char*    kTrackName[4] = {"DRUMS", "BASS", "LEAD", "CHORDS"};
Color Tint(int t, float a) { return Hex(kTrackRgb[t], a); }
Color Col(int t) { return Hex(kTrackRgb[t]); }

float Rand() { return (float)rand() / (float)RAND_MAX; }
float Clamp01(float x) { return x < 0.f ? 0.f : x > 1.f ? 1.f : x; }

// ------------------------------------------------------------------ drawing helpers

Font font;
bool have_font = false;

void TextBatch(const char* s, float x, float y, float size, Color c, int align, float spacing);

void Text(const char* s, float x, float y, float size, Color c, int align = 0, float spacing = 0.f)
{
    TextBatch(s, x, y, size, c, align, spacing); // into the text batch (below)
}

void FlushText();

// ------------------------------------------------------------------ one batch of triangles
// Every shape is coloured triangles in one buffer, drawn with one call: raylib's
// shape functions each cost about 20 us of setup on the Pi Zero W's one core,
// which at a few hundred shapes a frame was most of the frame. Text stays
// raylib's. Flush() draws the triangles, then raylib's batch, so text lands on top.

struct Vert
{
    float         x, y;
    unsigned char r, g, b, a;
};
constexpr int kMaxVerts = 60000;
Vert          verts[kMaxVerts];
int           nverts = 0;
unsigned int  shader = 0, vbo = 0;
int           mvp_loc = -1, pos_loc = -1, col_loc = -1;

#ifdef PLATFORM_DRM_BUILD
const char* kVs = "#version 100\nattribute vec2 pos; attribute vec4 col; uniform mat4 mvp; varying vec4 c;\n"
                  "void main() { c = col; gl_Position = mvp * vec4(pos, 0.0, 1.0); }\n";
const char* kFs = "#version 100\nprecision mediump float; varying vec4 c; void main() { gl_FragColor = c; }\n";
#else
const char* kVs = "#version 330\nin vec2 pos; in vec4 col; uniform mat4 mvp; out vec4 c;\n"
                  "void main() { c = col; gl_Position = mvp * vec4(pos, 0.0, 1.0); }\n";
const char* kFs = "#version 330\nin vec4 c; out vec4 o; void main() { o = c; }\n";
#endif

void InitBatch()
{
    shader  = rlLoadShaderCode(kVs, kFs);
    mvp_loc = rlGetLocationUniform(shader, "mvp");
    pos_loc = rlGetLocationAttrib(shader, "pos");
    col_loc = rlGetLocationAttrib(shader, "col");
    vbo     = rlLoadVertexBuffer(nullptr, sizeof verts, true);
}

void Flush()
{
    if(nverts > 0)
    {
        rlDrawRenderBatchActive(); // what raylib has queued goes first
        unsigned int vao = rlLoadVertexArray();
        rlEnableVertexArray(vao); // a no-op on GLES2
        rlDisableBackfaceCulling(); // the shapes wind either way
        rlEnableShader(shader);
        rlSetUniformMatrix(mvp_loc, rlGetMatrixProjection());
        rlEnableVertexBuffer(vbo);
        rlUpdateVertexBuffer(vbo, verts, nverts * (int)sizeof(Vert), 0);
        rlSetVertexAttribute(pos_loc, 2, RL_FLOAT, false, sizeof(Vert), 0);
        rlEnableVertexAttribute(pos_loc);
        rlSetVertexAttribute(col_loc, 4, RL_UNSIGNED_BYTE, true, sizeof(Vert), 8);
        rlEnableVertexAttribute(col_loc);
        rlDrawVertexArray(0, nverts);
        rlDisableVertexAttribute(pos_loc);
        rlDisableVertexAttribute(col_loc);
        rlDisableVertexBuffer();
        rlDisableShader();
        rlDisableVertexArray();
        rlUnloadVertexArray(vao);
        rlEnableBackfaceCulling();
        nverts = 0;
    }
    FlushText(); // then the text, on top
}

// ------------------------------------------------------------------ one batch of text
// raylib's DrawTextEx costs as much per glyph as its shapes did per shape (about
// 20 us on the Zero W), and the page has a few hundred glyphs: they go into one
// textured buffer, drawn with one call, the font's atlas their texture.

struct TVert
{
    float         x, y, u, v;
    unsigned char r, g, b, a;
};
constexpr int kMaxTVerts = 12000;
TVert         tverts[kMaxTVerts];
int           ntverts = 0;
unsigned int  tshader = 0, tvbo = 0;
int           tmvp_loc = -1, tpos_loc = -1, tuv_loc = -1, tcol_loc = -1, ttex_loc = -1;

#ifdef PLATFORM_DRM_BUILD
const char* kTVs = "#version 100\nattribute vec2 pos; attribute vec2 uv; attribute vec4 col; uniform mat4 mvp;\n"
                   "varying vec2 t; varying vec4 c;\n"
                   "void main() { t = uv; c = col; gl_Position = mvp * vec4(pos, 0.0, 1.0); }\n";
const char* kTFs = "#version 100\nprecision mediump float; varying vec2 t; varying vec4 c; uniform sampler2D tex;\n"
                   "void main() { gl_FragColor = texture2D(tex, t) * c; }\n";
#else
const char* kTVs = "#version 330\nin vec2 pos; in vec2 uv; in vec4 col; uniform mat4 mvp; out vec2 t; out vec4 c;\n"
                   "void main() { t = uv; c = col; gl_Position = mvp * vec4(pos, 0.0, 1.0); }\n";
const char* kTFs = "#version 330\nin vec2 t; in vec4 c; uniform sampler2D tex; out vec4 o;\n"
                   "void main() { o = texture(tex, t) * c; }\n";
#endif

void InitText()
{
    tshader  = rlLoadShaderCode(kTVs, kTFs);
    tmvp_loc = rlGetLocationUniform(tshader, "mvp");
    ttex_loc = rlGetLocationUniform(tshader, "tex");
    tpos_loc = rlGetLocationAttrib(tshader, "pos");
    tuv_loc  = rlGetLocationAttrib(tshader, "uv");
    tcol_loc = rlGetLocationAttrib(tshader, "col");
    tvbo     = rlLoadVertexBuffer(nullptr, sizeof tverts, true);
}

void FlushText()
{
    rlDrawRenderBatchActive();
    if(ntverts == 0)
        return;
    unsigned int vao = rlLoadVertexArray();
    rlEnableVertexArray(vao);
    rlDisableBackfaceCulling();
    rlEnableShader(tshader);
    rlSetUniformMatrix(tmvp_loc, rlGetMatrixProjection());
    rlActiveTextureSlot(0);
    rlEnableTexture(font.texture.id);
    int unit = 0;
    rlSetUniform(ttex_loc, &unit, RL_SHADER_UNIFORM_INT, 1);
    rlEnableVertexBuffer(tvbo);
    rlUpdateVertexBuffer(tvbo, tverts, ntverts * (int)sizeof(TVert), 0);
    rlSetVertexAttribute(tpos_loc, 2, RL_FLOAT, false, sizeof(TVert), 0);
    rlEnableVertexAttribute(tpos_loc);
    rlSetVertexAttribute(tuv_loc, 2, RL_FLOAT, false, sizeof(TVert), 8);
    rlEnableVertexAttribute(tuv_loc);
    rlSetVertexAttribute(tcol_loc, 4, RL_UNSIGNED_BYTE, true, sizeof(TVert), 16);
    rlEnableVertexAttribute(tcol_loc);
    rlDrawVertexArray(0, ntverts);
    rlDisableVertexAttribute(tpos_loc);
    rlDisableVertexAttribute(tuv_loc);
    rlDisableVertexAttribute(tcol_loc);
    rlDisableVertexBuffer();
    rlDisableTexture();
    rlDisableShader();
    rlDisableVertexArray();
    rlUnloadVertexArray(vao);
    rlEnableBackfaceCulling();
    ntverts = 0;
}

// As raylib's DrawTextEx and MeasureTextEx lay a string out, but into the batch
void TextBatch(const char* s, float x, float y, float size, Color c, int align, float spacing)
{
    float scale = size / font.baseSize, pad = (float)font.glyphPadding;
    float width = 0;
    int   n     = 0;
    for(const char* p = s; *p; p++, n++)
    {
        int idx = GetGlyphIndex(font, (unsigned char)*p);
        width += (font.glyphs[idx].advanceX ? font.glyphs[idx].advanceX : font.recs[idx].width) * scale;
    }
    if(n > 1)
        width += (n - 1) * spacing;
    float pen = align == 0 ? x : align == 1 ? x - width / 2 : x - width;
    float top = y - size * 0.8f; // y is the baseline, as on the canvas
    float tw = (float)font.texture.width, th = (float)font.texture.height;
    for(const char* p = s; *p; p++)
    {
        int        idx = GetGlyphIndex(font, (unsigned char)*p);
        Rectangle  r   = font.recs[idx];
        GlyphInfo& g   = font.glyphs[idx];
        if(*p != ' ')
        {
            if(ntverts + 6 > kMaxTVerts)
                FlushText();
            float x0 = pen + g.offsetX * scale - pad * scale, y0 = top + g.offsetY * scale - pad * scale;
            float x1 = x0 + (r.width + 2 * pad) * scale, y1 = y0 + (r.height + 2 * pad) * scale;
            float u0 = (r.x - pad) / tw, v0 = (r.y - pad) / th;
            float u1 = (r.x + r.width + pad) / tw, v1 = (r.y + r.height + pad) / th;
            TVert a = {x0, y0, u0, v0, c.r, c.g, c.b, c.a}, b = {x1, y0, u1, v0, c.r, c.g, c.b, c.a};
            TVert d = {x1, y1, u1, v1, c.r, c.g, c.b, c.a}, e = {x0, y1, u0, v1, c.r, c.g, c.b, c.a};
            tverts[ntverts++] = a, tverts[ntverts++] = b, tverts[ntverts++] = d;
            tverts[ntverts++] = a, tverts[ntverts++] = d, tverts[ntverts++] = e;
        }
        pen += (g.advanceX ? g.advanceX : r.width) * scale + spacing;
    }
}

// The world's squash in the roll: y about y_base, times y_scale (1 elsewhere)
float y_base = 0, y_scale = 1;
inline void V(float x, float y, Color c)
{
    if(nverts >= kMaxVerts)
        Flush();
    verts[nverts++] = Vert{x, y_base + (y - y_base) * y_scale, c.r, c.g, c.b, c.a};
}
inline void Tri(float ax, float ay, float bx, float by, float cx, float cy, Color c)
{
    if(nverts + 3 > kMaxVerts)
        Flush();
    V(ax, ay, c), V(bx, by, c), V(cx, cy, c);
}
inline void Quad(float ax, float ay, float bx, float by, float cx, float cy, float dx, float dy, Color c)
{
    Tri(ax, ay, bx, by, cx, cy, c);
    Tri(ax, ay, cx, cy, dx, dy, c);
}

void Fill(float x, float y, float w, float h, Color c) { Quad(x, y, x + w, y, x + w, y + h, x, y + h, c); }

void RectLines(float x, float y, float w, float h, Color c, float width)
{
    float o = width / 2;
    Fill(x - o, y - o, w + width, width, c);         // top
    Fill(x - o, y + h - o, w + width, width, c);     // bottom
    Fill(x - o, y + o, width, h - width, c);         // left
    Fill(x + w - o, y + o, width, h - width, c);     // right
}

// A ring between two radii, from a0 to a1 (radians), in n pieces
void Annulus(float cx, float cy, float r0, float r1, float a0, float a1, int n, Color c)
{
    float step = (a1 - a0) / n, ca = cosf(a0), sa = sinf(a0);
    float cs = cosf(step), ss = sinf(step);
    for(int k = 0; k < n; k++)
    {
        float cb = ca * cs - sa * ss, sb = sa * cs + ca * ss; // rotate by one step
        Quad(cx + ca * r0, cy + sa * r0, cx + ca * r1, cy + sa * r1, cx + cb * r1, cy + sb * r1, cx + cb * r0,
             cy + sb * r0, c);
        ca = cb, sa = sb;
    }
}

int Segments(float r) { return r < 12 ? 12 : r > 80 ? 40 : (int)(r / 2); }
void Circle(float cx, float cy, float r, Color c, float width)
{
    Annulus(cx, cy, r - width / 2, r + width / 2, 0, PI2, Segments(r), c);
}
void RingArc(float cx, float cy, float r, float a0, float a1, Color c, float width)
{
    Annulus(cx, cy, r - width / 2, r + width / 2, a0, a1, Segments(r), c);
}
void Disc(float cx, float cy, float r, Color c)
{
    int   n = Segments(r) + 8;
    float step = PI2 / n, px = cx + r, py = cy;
    for(int k = 1; k <= n; k++)
    {
        float x = cx + cosf(k * step) * r, y = cy + sinf(k * step) * r;
        Tri(cx, cy, px, py, x, y, c);
        px = x, py = y;
    }
}

// A polyline, joined: the canvas's stroke()
Vector2 path[512];
int     npath = 0;
void Begin() { npath = 0; }
void To(float x, float y)
{
    if(npath < 512)
        path[npath++] = Vector2{x, y};
}
void Stroke(Color c, float width)
{
    // Each point offset along the average of its two segments' normals (a miter,
    // limited so a sharp corner doesn't spike)
    if(npath < 2)
        return;
    float h = width / 2, lx = 0, ly = 0, rx = 0, ry = 0;
    for(int i = 0; i < npath; i++)
    {
        const Vector2& p = path[i];
        float nx = 0, ny = 0;
        auto add = [&](const Vector2& a, const Vector2& b) {
            float dx = b.x - a.x, dy = b.y - a.y, len = sqrtf(dx * dx + dy * dy);
            if(len > 1e-4f)
                nx += -dy / len, ny += dx / len;
        };
        if(i > 0)
            add(path[i - 1], p);
        if(i < npath - 1)
            add(p, path[i + 1]);
        float len = sqrtf(nx * nx + ny * ny);
        if(len < 1e-4f)
            nx = 0, ny = 1, len = 1;
        nx /= len, ny /= len;
        // the miter's length: 1/cos of half the turn, at most 3
        float scale = h;
        if(i > 0 && i < npath - 1)
        {
            float dx = p.x - path[i - 1].x, dy = p.y - path[i - 1].y, l = sqrtf(dx * dx + dy * dy);
            float d  = l > 1e-4f ? (-dy * nx + dx * ny) / l : 1.f;
            scale    = h / fmaxf(d, 0.33f);
        }
        float ax = p.x + nx * scale, ay = p.y + ny * scale, bx = p.x - nx * scale, by = p.y - ny * scale;
        if(i > 0)
            Quad(lx, ly, ax, ay, bx, by, rx, ry, c);
        lx = ax, ly = ay, rx = bx, ry = by;
    }
}
void Line(float x0, float y0, float x1, float y1, float width, Color c)
{
    Begin();
    To(x0, y0);
    To(x1, y1);
    Stroke(c, width);
}
void Poly(float cx, float cy, float r, int n, float a, Color c, float width)
{
    Begin();
    for(int k = 0; k <= n + 1; k++) // one past the start, so the first corner joins
        To(cx + cosf(a + k * PI2 / n) * r, cy + sinf(a + k * PI2 / n) * r);
    Stroke(c, width);
}

// ------------------------------------------------------------------ the model

struct Step
{
    int note = 0, vel = 100, gate = 4, flags = 0; // gate in eighths of a step, to four bars
    int more[2] = {0, 0}; // a chord step's other notes, or a bass or lead step's for its arpeggiator
    int vels[8] = {};     // a drum lane's or a chord note's own velocity, 0 to follow vel
    int gates[8] = {};    // and its own gate, 0 to follow gate
};
struct Pattern
{
    int  len = 16;
    Step s[MAXSTEPS];
};
struct Item
{
    std::string name, text;
    float       norm  = 0.f;
    int         value = 0; // the parameter's own value (the LFO page reads its choices)
};
struct Strip // the mixer's: an audio input or a track
{
    float level = 0.f, pan = 0.f, send = 0.f; // 0..1; the pan -1..1
    bool  mute = false;
};
struct Model
{
    bool    live = false, playing = true, rec = false;
    int     bpm = 120, track = 1, page = 0;
    int     pat[4] = {}, next[4] = {-1, -1, -1, -1};
    int     from[4] = {}; // the step since Start each track's pattern started on (link.h)
    int     mute = 0, cursor = -1, lane = 0, step = -1;
    int     view = 0, chord = 1; // the sequencer: 0 steps, 1 the piano roll; the chord track's shape
    bool    main = false;        // the Main page is up, not the track's
    bool    mixer = false;       // the mixer is
    int     strip = 0;           // its strip the encoders work: IN 1..4, the tracks, the master
    Strip   strips[8];           // IN 1..4, then the tracks (link.h)
    float   meters[10] = {};     // the strips' levels now and the mix's left and right, 1 full scale
    double  clipped[4] = {-10, -10, -10, -10}; // when each input last hit full scale
    void    Meter(int s, float peak)
    {
        meters[s] = std::max(meters[s], peak); // DrawMixerPanel lets them fall
        if(s < 4 && peak > 0.98f)
            clipped[s] = GetTime();
    }
    int     meter = 0;           // the time signature, as firmware/src/seq.h's Meter
    int     bars  = 4;           // the patterns' length and the view's, in bars (the Main page's BARS)
    int     hdmi  = -1;          // the Rodeo's `hdmi` setting: sound out of HDMI too; -1 none (audio.h's own)
    int     pitch = 60;          // the panel's cursor row in the roll
    float   levels[4] = {0.8f, 0.8f, 0.8f, 0.8f}; // pot bank 2, 0..1 (link.h)
    float   master    = 0.8f;                     // the master volume, 0..1 (0.8 about unity)
    std::vector<int> scope;      // the selected track's own output (link.h), thousandths
    int     scope_track = -1;
    double  scope_at    = -10;
    float   lfo_phase = 0, lfo_value = 0; // the selected track's LFO, from the scope (link.h)
    double  lfo_at    = -10;
    int     lfo_track = -1;
    std::vector<float> lfo_hist;          // the random shape's last levels
    Pattern steps[4];
    std::string page_title, kit;
    Item        items[4];
} model;

float energy[4];
float flash[4][MAXSTEPS];

// The step track t's pattern is on, or -1
int Here(int t)
{
    if(model.step < 0)
        return -1;
    int len = std::max(1, model.steps[t].len), k = model.step - model.from[t];
    return ((k % len) + len) % len;
}

int MeterBar();
int MeterBeat();
constexpr int VIEW_BARS = 4;
// The steps showing: as many as the longest pattern playing has, filling the
// width whatever that is (64 small steps, or 8 wide ones), so the tracks' steps
// line up in time
int View()
{
    int n = 1;
    for(const Pattern& p : model.steps)
        n = std::max(n, std::min(MAXSTEPS, p.len));
    return n;
}
int ViewBars() { return (View() + MeterBar() - 1) / std::max(1, MeterBar()); } // a part bar counts

// The first of the steps showing: the four bars the cursor is in (or, with no
// cursor, the ones playing on the selected track). Only a pattern longer than
// four bars (64 steps in 3/4) has more than one view.
int Window()
{
    int t = model.track, len = model.steps[t].len;
    int at = model.live && model.cursor >= 0 ? model.cursor : std::max(0, Here(t));
    at     = std::min(at, std::max(0, len - 1));
    return at / View() * View();
}

const char* kDrumPages[6][5]  = {{"KIT", "KIT", "TUNE", "DECAY", "LEVEL"}, {"FILTER", "CUTOFF", "RES", "ENV", "DRIVE"},
                                 {"FILTER ENV", "ATTACK", "DECAY", "SUSTAIN", "RELEASE"},
                                 {"LFO", "DEST", "SHAPE", "RATE", "DEPTH"}, {"FX", "TYPE", "TIME", "FEEDBK", "MIX"},
                                 {"MIX", "LEVEL", "PAN", "SEND", "SIZE"}};
const char* kSynthPages[9][5] = {{"ENVELOPE", "ATTACK", "DECAY", "SUSTAIN", "RELEASE"},
                                 {"FILTER", "CUTOFF", "RES", "ENV", "DRIVE"},
                                 {"FILTER ENV", "ATTACK", "DECAY", "SUSTAIN", "RELEASE"},
                                 {"OSC", "SHAPE", "DETUNE", "OCTAVE", "GLIDE"},
                                 {"OSC 2", "SHAPE", "PITCH", "FINE", "LEVEL"}, // bass and lead only
                                 {"ARP", "MODE", "RATE", "OCTAVES", "GATE"},
                                 {"LFO", "DEST", "SHAPE", "RATE", "DEPTH"},
                                 {"FX", "TYPE", "TIME", "FEEDBK", "MIX"},
                                 {"MIX", "LEVEL", "PAN", "SEND", "SIZE"}};
int Pages(int t) { return t == 0 ? 6 : t == 3 ? 8 : 9; }

// The time signature (firmware/src/seq.h): the bar and the beat, in steps
const char* kMeterNames[6] = {"4/4", "3/4", "2/4", "6/8", "5/8", "7/8"};
int MeterBar() { static const int b[6] = {16, 12, 8, 12, 10, 14}; return model.meter >= 0 && model.meter < 6 ? b[model.meter] : 16; }
int MeterBeat() { static const int b[6] = {4, 4, 4, 6, 2, 2}; return model.meter >= 0 && model.meter < 6 ? b[model.meter] : 4; }

// A gate, as seq.cpp's GateName() but short: "3/8", "1.5 ST", "3 BEATS", "2 BARS"
std::string GateText(int g)
{
    char buf[24];
    if(g < 8)
        snprintf(buf, sizeof buf, "%d/8", g);
    else if(g % 128 == 0)
        snprintf(buf, sizeof buf, "%d BAR%s", g / 128, g == 128 ? "" : "S");
    else if(g % 32 == 0)
        snprintf(buf, sizeof buf, "%d BEAT%s", g / 32, g == 32 ? "" : "S");
    else if(g % 4 == 0)
        snprintf(buf, sizeof buf, g % 8 ? "%d.5 ST" : "%d ST", g / 8);
    else
        snprintf(buf, sizeof buf, "%d+%d/8", g / 8, g % 8);
    return buf;
}
const char* const* PageNames(int t, int page)
{
    return t == 0 ? kDrumPages[page] : kSynthPages[t == 3 && page >= 4 ? page + 1 : page]; // the chords: no OSC 2
}

// ------------------------------------------------------------------ the world

const Rectangle WORLD = {40, 96, 820, 360};

// The layout is 1280x720; a screen of another size gets it scaled to fit, by the
// projection (Layout()): not a render texture, so multisampling still applies,
// and not a camera, whose matrix rlgl applies to every vertex on the CPU.
Camera2D view = {{0, 0}, {0, 0}, 0, 1};
struct Shape
{
    int   kind; // 0 circle, 1 square, 2 tri, 3 bars, 4 dot
    float x, y, r, spin;
};
const Shape cluster[] = {{0, 190, 220, 58, 0}, {1, 300, 300, 34, 0.3f}, {2, 320, 168, 46, -0.2f},
                         {3, 110, 330, 30, 0.1f}, {4, 250, 150, 14, 0}};
struct Ring
{
    float x, y, r, v, life, max;
    int   t, kind; // kind 0 circle, 1 tri
    float a;
    float g = 1;   // as strong as its track was loud
};
struct Spark
{
    float x, y, life, max, r;
    float g = 1;
};
struct Hill
{
    float x, h, w;
};
std::vector<Ring>  rings;
std::vector<Spark> sparks;
std::vector<Hill>  hills;
float clusterPunch = 0, clusterTurn = 0, halo = 0, clk = 0;
struct
{
    float x = 520, y = 220, tx = 520, ty = 220;
    std::vector<Vector2> trail;
} swim;
struct Star
{
    float x, y, p, s;
};
std::vector<Star> stars;

// How loud a track is heard, 0..1: its level pot and the master (0.8 is about
// unity), nothing when muted. The demo's tracks are always full.
float Loudness(int t)
{
    if(!model.live)
        return 1;
    if(model.mute & (1 << t))
        return 0;
    return Clamp01(model.levels[t]) * Clamp01(model.master / 0.8f);
}

void Hit(int t, int note, float vel)
{
    // as loud as the track is heard: turned down, its shapes fade with it; silent, none
    float g = Loudness(t);
    if(g < 0.02f)
        return;
    energy[t] = fminf(1.3f, energy[t] + g * (0.45f + 0.6f * vel));
    if(int h = Here(t); h >= 0)
        flash[t][h] = fmaxf(flash[t][h], g);
    if(t == 0)
    {
        int lane = note - 36;
        if(lane == 0)
        {
            rings.push_back({190, 220, 60, (260 + 160 * vel) * (0.5f + 0.5f * g), 0, 1.1f, 0, 0, 0, g});
            clusterPunch = fmaxf(clusterPunch, g);
        }
        else if(lane == 1)
        {
            rings.push_back({320, 168, 46, 80, 0, 0.6f, 0, 1, clusterTurn, g});
            clusterTurn += 0.7f * g;
        }
        else
            for(int n = 0; n < (lane == 3 ? 7 : 3); n++)
                sparks.push_back({90 + Rand() * 300, 120 + Rand() * 250, 0, 0.35f + Rand() * 0.3f, 5 + Rand() * 9, g});
    }
    else if(t == 1)
    {
        float f = Clamp01((note - 28) / 24.f);
        hills.push_back({WORLD.x + 80 + f * (WORLD.width - 160), (40 + 50 * vel) * g, 70 + 40 * vel});
    }
    else if(t == 2)
    {
        float f  = Clamp01((note - 60) / 24.f);
        swim.ty  = WORLD.y + WORLD.height * (0.78f - 0.6f * f);
        rings.push_back({swim.x, swim.y, 6, 90, 0, 1.2f, 2, 0, 0, g});
    }
    else
        halo = fmaxf(halo, g);
}

#include "link.h"
#include "audio.h"

// ------------------------------------------------------------------ the sound
// The Rodeo's mix (audio.h), smoothed: quick to rise, slower to fall. Nothing
// fresh (no card, or unplugged) and it all sinks to zero, leaving the notes.

struct
{
    float level = 0, low = 0, mid = 0, high = 0; // 0..1
    float punch  = 0;                             // a kick: the lows jumping
    float ground = 0, twinkle = 0;                // phases that run faster with the mids and the highs
    float raw_low = 0;
    float mean[4] = {};                           // each one's average over a few seconds
    float lo[4] = {1, 1, 1, 1}, hi[4] = {};       // their range since the last report
} snd;

void Listen(float dt)
{
    Audio::Levels l = audio.Get();
    bool fresh = GetTime() - l.at < 0.25;
    // Each measure against its own average over the last few seconds, so the world
    // moves with what changes (a kick, a fill, the hats coming in); then all of it
    // times how loud the mix is: full from -21 dBFS (a track at its usual level),
    // calmer below, still at -45 dBFS and under (turned down, or stopped).
    float raw[4] = {l.rms, fmaxf(l.bands[0], l.bands[1]), 0.5f * (l.bands[2] + l.bands[3]),
                    0.5f * (l.bands[4] + l.bands[5])};
    float out[4], loud = fresh ? Clamp01((l.rms - 0.25f) / 0.4f) : 0.f;
    for(int k = 0; k < 4; k++)
    {
        if(fresh && snd.mean[k] == 0) // the first measure: start from it
            snd.mean[k] = raw[k];
        if(fresh)
            snd.mean[k] += (raw[k] - snd.mean[k]) * (1 - expf(-dt / 3.f));
        out[k] = fresh ? Clamp01(0.45f + 3.f * (raw[k] - snd.mean[k])) * Clamp01((raw[k] - 0.1f) / 0.15f) * loud : 0.f;
    }
    float level = out[0], low = out[1], mid = out[2], high = out[3];
    auto follow = [&](float& s, float t, float up, float down) {
        s += (t - s) * (1 - expf(-dt * (t > s ? up : down)));
    };
    follow(snd.level, level, 30, 5);
    follow(snd.low, low, 30, 6);
    follow(snd.mid, mid, 20, 4);
    follow(snd.high, high, 30, 6);
    if(low - snd.raw_low > 0.12f)
        snd.punch = fminf(1, snd.punch + 2 * (low - snd.raw_low));
    snd.raw_low = low;
    for(int k = 0; k < 4; k++) // the report's range, each second
    {
        float v[4] = {snd.level, snd.low, snd.mid, snd.high};
        snd.lo[k] = fminf(snd.lo[k], v[k]), snd.hi[k] = fmaxf(snd.hi[k], v[k]);
    }
    snd.punch *= powf(0.01f, dt);
    snd.ground += dt * (0.4f + 2.2f * snd.mid);
    snd.twinkle += dt * 5 * snd.high;
}

// ------------------------------------------------------------------ the demo

struct Demo
{
    const char* drums  = "k.h.s.hkk.h.s.ho";
    int         bass[16] = {36, 0, 36, 0, 43, 0, 36, 39, 0, 41, 0, 36, 43, 0, 46, 0};
    int         lead[16] = {0, 0, 72, 0, 0, 75, 0, 79, 0, 0, 77, 0, 75, 0, 72, 0};
    int         chords[16] = {60, 0, 0, 0, 0, 0, 0, 0, 58, 0, 0, 0, 0, 0, 63, 0};
    float       vel[16] = {1, .5f, .8f, .5f, .9f, .5f, .7f, .6f, 1, .5f, .8f, .5f, .9f, .6f, .7f, .8f};
    float       phase = 0, vals[4] = {0.3f, 0.45f, 0.7f, 0.4f}, targets[4] = {0.3f, 0.45f, 0.7f, 0.4f};
    int         bars = 0;

    void Start()
    {
        for(int i = 0; i < STEPS; i++)
        {
            int  v = (int)lroundf(vel[i] * 127);
            char d = drums[i];
            int  lane = d == 'k' ? 1 : d == 's' ? 2 : d == 'h' ? 4 : d == 'o' ? 8 : 0;
            model.steps[0].s[i] = {lane, v, 4, 0};
            model.steps[1].s[i] = {bass[i], v, 3, 0};
            model.steps[2].s[i] = {lead[i], v, 6, 0};
            model.steps[3].s[i] = {chords[i], v, 20, 0, {chords[i] ? chords[i] + 3 : 0, chords[i] ? chords[i] + 7 : 0}};
        }
    }

    void Fire()
    {
        for(int t = 0; t < 4; t++)
        {
            const Step& st = model.steps[t].s[model.step % 16];
            if(!st.note)
                continue;
            if(t == 0)
            {
                for(int l = 0; l < 8; l++)
                    if(st.note & (1 << l))
                        Hit(0, 36 + l, st.vel / 127.f);
            }
            else
                Hit(t, st.note, st.vel / 127.f);
        }
    }

    void Tick(float dt)
    {
        for(int k = 0; k < 4; k++)
            vals[k] += (targets[k] - vals[k]) * fminf(1.f, dt * 3);
        static const char* const kMain[5] = {"PLAY", "TEMPO", "SWING", "METER", "MASTER"};
        const char* const* names = model.main ? kMain : PageNames(model.track, model.mixer ? 0 : model.page);
        model.page_title         = names[0];
        for(int k = 0; k < 4; k++)
        {
            model.items[k].name = names[k + 1];
            model.items[k].norm = vals[k];
            model.items[k].text  = std::to_string((int)lroundf(vals[k] * 100));
            model.items[k].value = (int)lroundf(vals[k] * (k == 2 ? 1000 : model.page_title == "OSC" && k == 0 ? 6 : model.page_title == "OSC 2" && k == 0 ? 5 : 4));
            if(model.page_title == "ARP") // mode (not off), rate, octaves, gate
            {
                const int lo[4] = {1, 0, 1, 20}, span[4] = {5, 6, 3, 80};
                model.items[k].value = lo[k] + (int)lroundf(vals[k] * span[k]);
            }
        }
        if(model.mixer) // the inputs up and playing, the meters following the demo's notes
        {
            static const char* const kPages[3] = {"LEVEL", "PAN", "SEND"};
            model.page_title                   = kPages[model.page % 3];
            for(int s = 0; s < 8; s++)
            {
                float in = 0.35f + 0.25f * sinf(clk * (3 + s)) * sinf(clk * 1.3f + s);
                model.Meter(s, s < 4 ? (s < 2 ? in : 0) : 0.6f * fminf(1, energy[s - 4]));
            }
            model.Meter(8, 0.7f * fminf(1, energy[0] + 0.3f)), model.Meter(9, 0.6f * fminf(1, energy[0] + 0.3f));
        }
        if(!model.playing)
            return;
        phase += dt / (60.f / model.bpm / 4.f);
        while(phase >= 1 || model.step < 0)
        {
            phase = model.step < 0 ? 0 : phase - 1;
            model.step++;
            if(model.step % 16 == 0 && model.step > 0)
            {
                bars++;
                if(bars % 2 == 0 && !model.mixer)
                {
                    model.track = (model.track + 1) % 4;
                    model.page  = (model.page + 1) % Pages(model.track);
                    for(auto& t : targets)
                        t = 0.1f + Rand() * 0.8f;
                }
                for(auto& p : model.pat)
                    p = (bars / 4) % 8;
            }
            Fire();
        }
    }
} demo;

// ------------------------------------------------------------------ world layers

void DrawStars()
{
    // the highs: faster twinkling, and a shifting third of the stars lit up
    for(const Star& s : stars)
    {
        float lit = Clamp01(sinf(s.p * 7.3f + snd.twinkle * 0.7f) * 2 - 0.6f) * snd.high;
        float tw  = 0.35f + 0.35f * sinf(clk * s.s + s.p + snd.twinkle * s.s) + 0.3f * fminf(1, energy[3]) + 0.8f * lit;
        float sz  = 2 + 1.5f * lit;
        Fill(s.x - (sz - 2) / 2, s.y - (sz - 2) / 2, sz, sz, Tint(3, fminf(1, tw * 0.7f)));
    }
}

void DrawMoon()
{
    // its glow: the chords' hits (halo) and the mix's level
    float cx = 700, cy = 236, r = 50, e = fmaxf(fminf(1, energy[3]), snd.level);
    for(int k = 0; k < 4; k++)
    {
        float rr = r + 16 + k * 13 + (halo * 14 + snd.level * 9) * (k + 1) * 0.5f;
        float gap = 0.6f + k * 0.25f - 0.15f * snd.level, turn = clk * 0.05f * (k % 2 ? -1 : 1);
        RingArc(cx, cy, rr, -PI2 / 4 + gap + turn, PI2 * 0.75f - gap + turn,
                Tint(3, 0.55f - k * 0.11f + halo * 0.3f + snd.level * 0.3f), 2);
    }
    Disc(cx, cy, r, Tint(3, 0.85f + 0.15f * e));
    Disc(cx - 26 - 6 * sinf(clk * 0.3f), cy - 6, r * 0.92f, BG);
}

void DrawContours()
{
    // The ground's height at each x once; each contour is a step down from it
    constexpr int kStep = 10, kN = 820 / kStep + 1;
    static float height[kN];
    float base = WORLD.y + WORLD.height - 8;
    for(int i = 0; i < kN; i++)
    {
        float x = WORLD.x + i * kStep;
        // the lows lift the ground (a kick punches it), the mids roll it faster and ripple it
        float h = (14 + 8 * sinf(x * 0.012f + snd.ground) + 6 * sinf(x * 0.031f - snd.ground * 0.6f))
                      * (1 + 1.1f * snd.low + 0.6f * snd.punch)
                  + 9 * snd.mid * sinf(x * 0.06f - snd.ground * 3);
        for(const Hill& hl : hills)
        {
            float d = (x - hl.x) / hl.w;
            if(d > -3 && d < 3)
                h += hl.h * expf(-d * d);
        }
        height[i] = h;
    }
    for(int c = 5; c >= 0; c--)
    {
        Begin();
        for(int i = 0; i < kN; i++)
            To(WORLD.x + i * kStep, base - fmaxf(0, height[i] - c * 11) * (1 - c * 0.06f) - c * 3);
        Stroke(Tint(1, 0.9f - c * 0.14f), c == 0 ? 3 : 2);
    }
}

void DrawCluster(float dt)
{
    clusterPunch *= powf(0.02f, dt);
    float e = fminf(1, energy[0]);
    for(const Shape& s : cluster)
    {
        float sc = 1 + 0.12f * clusterPunch;
        float a  = s.spin * clk + (s.kind == 2 ? clusterTurn * 0.4f : 0);
        float r  = s.r * sc;
        for(int pass = 0; pass < 2; pass++)
        {
            float off = pass ? 0 : 5, alpha = pass ? 0.9f : 0.25f, w = pass ? 2.5f : 1.5f;
            Color c = Tint(0, alpha * (0.6f + 0.4f * e));
            float x = s.x + off, y = s.y - off;
            if(s.kind == 0 || s.kind == 4)
                Circle(x, y, r, c, w);
            else if(s.kind == 1)
                Poly(x, y, r * 1.2f, 4, a + PI2 / 8, c, w);
            else if(s.kind == 2)
                Poly(x, y, r * 1.2f, 3, a - PI2 / 4, c, w);
            else
                for(int k = 0; k < 3; k++)
                    RectLines(x - r, y - r * 0.7f + k * r * 0.6f, r * 2, r * 0.32f, c, w);
        }
    }
    for(auto& sp : sparks)
        sp.life += dt;
    sparks.erase(std::remove_if(sparks.begin(), sparks.end(), [](const Spark& s) { return s.life >= s.max; }), sparks.end());
    for(const Spark& sp : sparks)
    {
        float a = (1 - sp.life / sp.max) * sp.g, r = sp.r * (0.6f + 0.6f * sp.life / sp.max);
        for(int k = 0; k < 4; k++)
        {
            float ang = k * PI2 / 8;
            Line(sp.x - cosf(ang) * r, sp.y - sinf(ang) * r, sp.x + cosf(ang) * r, sp.y + sinf(ang) * r, 1.5f,
                 Tint(0, a));
        }
    }
}

void DrawSwimmer(float dt)
{
    swim.tx = WORLD.x + WORLD.width * (0.45f + 0.2f * sinf(clk * 0.9f));
    swim.x += (swim.tx - swim.x) * fminf(1, dt * 3);
    swim.y += (swim.ty - swim.y) * fminf(1, dt * 4);
    float wig = sinf(clk * 7) * 3;
    swim.trail.insert(swim.trail.begin(), Vector2{swim.x, swim.y + wig});
    if(swim.trail.size() > 40)
        swim.trail.pop_back();
    float e = fminf(1, energy[2]);
    int   n = (int)swim.trail.size();
    for(int k = n - 1; k >= 0; k -= 3)
    {
        float f = 1 - (float)k / n;
        Circle(swim.trail[k].x, swim.trail[k].y, 2 + 11 * f * f, Tint(2, 0.15f + 0.75f * f), 2);
    }
    Disc(swim.trail[0].x, swim.trail[0].y, 5 + 3 * e, Tint(2, 0.9f));
}

void DrawRings(float dt)
{
    for(auto& r : rings)
        r.life += dt;
    rings.erase(std::remove_if(rings.begin(), rings.end(), [](const Ring& r) { return r.life >= r.max; }), rings.end());
    for(const Ring& r : rings)
    {
        float f = r.life / r.max, a = (1 - f) * (1 - f) * r.g, rad = r.r + r.v * r.life;
        if(r.kind == 1)
            Poly(r.x, r.y, rad * 1.2f, 3, r.a - PI2 / 4 + f * 1.2f, Tint(r.t, a * 0.9f), 2);
        else
            Circle(r.x, r.y, rad, Tint(r.t, a * 0.9f), 2);
    }
}

double sect[8];
#define T0 double _t = GetTime();
#define T1(i) { double _n = GetTime(); sect[i] += (_n - _t) * 1000; _t = _n; }
constexpr float kRollSquash = 0.5f;
float           squash      = 1;

void DrawWorld(float dt)
{
    T0
    // in the roll and the mixer the world gives up height: squashed, not cropped
    squash += ((model.view == 1 || model.mixer ? kRollSquash : 1.f) - squash) * fminf(1, dt * 6);
    y_base = WORLD.y, y_scale = squash;
    BeginScissorMode((int)(view.offset.x + WORLD.x * view.zoom), (int)(view.offset.y + WORLD.y * view.zoom),
                     (int)(WORLD.width * view.zoom), (int)(WORLD.height * squash * view.zoom));
    DrawStars(); T1(0)
    DrawMoon(); T1(1)
    DrawContours(); T1(2)
    DrawCluster(dt); T1(3)
    DrawRings(dt); T1(4)
    DrawSwimmer(dt); T1(5)
    Flush();
    y_scale = 1;
    EndScissorMode();
    for(auto& hl : hills)
        hl.h *= powf(0.35f, dt);
    hills.erase(std::remove_if(hills.begin(), hills.end(), [](const Hill& h) { return h.h <= 1; }), hills.end());
    halo *= powf(0.15f, dt);
}

// ------------------------------------------------------------------ top bar

void DrawTop()
{
    Text("RODEO", 40, 58, 22, INK, 0, 6);
    Text("GROOVEBOX", 152, 58, 22, DIM, 0, 6);
    float x = 420;
    if(model.playing)
    {
        Begin();
        To(x, 40); To(x + 16, 50); To(x, 60); To(x, 40); To(x + 16, 50);
        Stroke(INK, 2);
    }
    else
    {
        RectLines(x, 41, 5, 18, INK, 2);
        RectLines(x + 10, 41, 5, 18, INK, 2);
    }
    Text(std::to_string(model.bpm).c_str(), x + 34, 58, 26, INK);
    Text("BPM", x + 88, 58, 14, DIM, 0, 2);
    const char* letters = "ABCDEFGH";
    int         t       = model.track;
    for(int k = 0; k < 8; k++)
    {
        float px = x + 150 + k * 30;
        bool  on = k == model.pat[t], queued = k == model.next[t];
        if(on || queued)
            RectLines(px - 10, 36, 22, 28, on ? Col(t) : INK, 2);
        char s[2] = {letters[k], 0};
        Text(s, px + 1, 57, 16, on ? Col(t) : DIM, 1);
    }
    // the bar's beats, as the meter has them, and the meter
    int   beats = (MeterBar() + MeterBeat() - 1) / MeterBeat();
    int   beat  = model.step >= 0 ? (model.step % MeterBar()) / MeterBeat() : -1;
    float pitch = std::min(18.f, 72.f / beats);
    for(int b = 0; b < beats; b++)
    {
        bool on = model.playing && beat == b;
        Fill(x + 410 + b * pitch, on ? 40 : 46, pitch * 0.55f, on ? 18 : 8, on ? INK : FAINT);
    }
    Text(kMeterNames[model.meter >= 0 && model.meter < 6 ? model.meter : 0], x + 88, 38, 11, DIM, 0, 1);
    if(model.rec)
    {
        Disc(x + 506, 50, 7, INK);
        Text("REC", x + 520, 56, 14, INK, 0, 2);
    }
    Text(model.live ? "LIVE" : "DEMO", W - 40, 56, 13, model.live ? INK : DIM, 2, 3);
}

// ------------------------------------------------------------------ the sequencer

const float SEQ_X = 40, SEQ_Y = 488, ROW_H = 50, STEP_X = 160, STEP_END = 872; // the page's sliders from 890
const float BEAT_GAP = 2, BAR_GAP = 10;
// Four bars across, whatever the time signature: a step's pitch, its width and
// the gap after it. The steps are grouped by the beat, and further by the bar.
float StepPitch()
{
    int view = View(), beat = std::max(1, MeterBeat()), bar = std::max(1, MeterBar());
    int beat_gaps = (view - 1) / beat, bar_gaps = (view - 1) / bar; // the gaps inside the view
    return (STEP_END - STEP_X - (beat_gaps - bar_gaps) * BEAT_GAP - bar_gaps * BAR_GAP) / view;
}
float StepW() { return StepPitch() - std::min(10.f, StepPitch() * 0.22f); }
float Gap() { return StepPitch() - StepW(); }
float StepX(int i)
{
    int beat = std::max(1, MeterBeat()), bar = std::max(1, MeterBar());
    return STEP_X + i * StepPitch() + (i / beat - i / bar) * BEAT_GAP + (i / bar) * BAR_GAP;
}
// "BARS 5-8 / 6", over a pattern longer than the four bars showing
std::string ViewLabel(int w0, int len)
{
    int bar = std::max(1, MeterBar()), first = w0 / bar + 1, last = std::min(w0 + View(), len);
    return "BARS " + std::to_string(first) + "-" + std::to_string((last + bar - 1) / bar) + " / "
           + std::to_string((len + bar - 1) / bar);
}

void DrawRoll(float dt);
void DrawMixerPanel(float dt);

void DrawSequencer(float dt)
{
    for(auto& track : flash)
        for(float& f : track)
            f *= powf(0.03f, dt);
    if(model.mixer)
        return DrawMixerPanel(dt);
    if(model.view == 1)
        return DrawRoll(dt);
    int w0 = Window();
    for(int b = 0; b < ViewBars(); b++) // the bars' numbers over their first steps
        Text(std::to_string(w0 / std::max(1, MeterBar()) + b + 1).c_str(), StepX(b * MeterBar()), SEQ_Y - 4, 9,
             DIM, 0, 1);
    for(int t = 0; t < 4; t++)
    {
        float y = SEQ_Y + t * ROW_H;
        bool  sel = t == model.track, muted = model.mute & (1 << t);
        const Pattern& p = model.steps[t];
        Text(kTrackName[t], SEQ_X, y + 27, 15, muted ? FAINT : sel ? Col(t) : DIM, 0, 3);
        if(sel)
            Fill(SEQ_X, y + 34, 22, 2, Col(t));
        Fill(SEQ_X + 100, y + 18, 3, 12 * fminf(1, energy[t]) + 1, Tint(t, 0.8f));
        int here = Here(t) - w0;
        if(p.len > View()) // which of its bars are showing
            Text(ViewLabel(w0, p.len).c_str(), SEQ_X, y + 46, 9, w0 < p.len ? DIM : FAINT, 0, 1);
        int shown = std::min(View(), MAXSTEPS - w0);
        for(int i = 0; i < shown; i++)
        {
            const Step& st = p.s[w0 + i];
            bool  on = st.note > 0 && w0 + i < p.len;
            float f = flash[t][w0 + i], bw = StepW() * (0.85f + 0.15f * f), bh = 26 + 4 * f;
            float cx = StepX(i) + StepW() / 2, cy = y + 22;
            float bx = cx - bw / 2, by = cy - bh / 2 + 4;
            float a = muted ? 0.35f : 1.f;
            if(w0 + i >= p.len)
                RectLines(bx, by, bw, bh, Tint(t, 0.06f), 1);
            else if(on)
            {
                RectLines(bx, by, bw, bh, Tint(t, a), 2);
                float in = std::max(1.5f, bw * 0.18f), vh = (bh - 2 * in) * (0.3f + 0.7f * st.vel / 127.f);
                Fill(bx + in, by + bh - in - vh, bw - 2 * in, vh, Tint(t, a));
                if(f > 0.05f)
                    Fill(bx, by, bw, bh, Tint(t, f * a));
                if(st.flags & 1)
                    Fill(bx + bw / 2 - 2, by - 6, 4, 3, INK); // accent
                if((st.flags & 2) && t != 0)
                    Fill(bx + bw, by + bh / 2 - 1, Gap() + 4, 2, Tint(t, a)); // tie
                if(t == 0 && sel && model.live && (st.note & (1 << model.lane)))
                    Disc(cx, by + bh + 6, 2.5f, INK); // the cursor's drum lane
            }
            else
                RectLines(bx, by, bw, bh, model.playing && i == here ? Tint(t, 0.6f) : Tint(t, 0.18f), 1.5f);
        }
        if(model.playing && here >= 0 && here < View())
            Fill(StepX(here), y + 42, StepW(), 2, Tint(t, 0.9f));
        if(muted)
            Fill(SEQ_X, y + 22, 72, 1.5f, DIM);
    }
    // the panel's step cursor, on the selected track
    if(model.live && model.cursor >= 0)
    {
        float y = SEQ_Y + model.track * ROW_H;
        RectLines(StepX(model.cursor - w0) - 2, y + 2, StepW() + 4, 38, INK, 1.5f);
        if(model.track == 0)
            Text(("LANE " + std::to_string(model.lane + 1)).c_str(), SEQ_X + 100, y + 46, 10, DIM, 2, 1);
    }
}


// ------------------------------------------------------------------ the piano roll
// The selected track's pattern with pitch up the side: each note a bar as long
// as its gate (a tie runs into the next step); the drum track a row per lane.
// The other three tracks shrink to strips underneath. As screen-web's drawRoll().

const char* kNoteNames[12] = {"C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B"};

// A note's own velocity (firmware/src/seq.h's vels): a drum lane's (n the lane),
// or a chord note's
int NoteVel(int t, const Step& st, int n)
{
    if(t == 0 && n >= 0 && n < 8)
        return st.vels[n] ? st.vels[n] : st.vel;
    if(t != 0)
    {
        const int slots[3] = {st.note, st.more[0], st.more[1]};
        for(int k = 0; k < 3; k++)
            if(slots[k] && slots[k] == n)
                return st.vels[k] ? st.vels[k] : st.vel;
    }
    return st.vel;
}

// A note's own gate, as NoteVel's
int NoteGate(int t, const Step& st, int n)
{
    if(t == 0 && n >= 0 && n < 8)
        return st.gates[n] ? st.gates[n] : st.gate;
    if(t != 0)
    {
        const int slots[3] = {st.note, st.more[0], st.more[1]};
        for(int k = 0; k < 3; k++)
            if(slots[k] && slots[k] == n)
                return st.gates[k] ? st.gates[k] : st.gate;
    }
    return st.gate;
}

int NotesOf(int t, const Step& st, int* out)
{
    int n = 0;
    if(!st.note)
        return 0;
    if(t == 0)
    {
        for(int l = 0; l < 8; l++)
            if(st.note & (1 << l))
                out[n++] = l;
    }
    else
    {
        out[n++] = st.note;
        for(int m : st.more) // a chord step's own notes, or those a bass or lead step arpeggiates
                if(m)
                    out[n++] = m;
    }
    return n;
}

void DrawRoll(float dt)
{
    const float STRIP = 14, STEP_PITCH = StepPitch(), STEP_W = StepW(), GAP = Gap();
    const int   VIEW = View();
    const float ROLL_Y = WORLD.y + WORLD.height * squash + 26, ROLL_H = H - 16 - 3 * STRIP - 10 - ROLL_Y;
    int         t = model.track;
    const Pattern& p = model.steps[t];
    Color col = Col(t);
    float x0 = StepX(0), x1 = StepX(VIEW - 1) + STEP_W, top = ROLL_Y, bot = ROLL_Y + ROLL_H;
    int   w0 = Window(), here = Here(t) - w0; // the bars showing, and the playhead in them
    int   buf[8];

    int lo = 0, hi = 7;
    if(t != 0)
    {
        lo = 127, hi = 0;
        for(int i = w0; i < std::min(p.len, w0 + VIEW); i++) // the bars showing's
        {
            int n = NotesOf(t, p.s[i], buf);
            for(int k = 0; k < n; k++)
                lo = std::min(lo, buf[k]), hi = std::max(hi, buf[k]);
        }
        if(lo > hi)
            lo = hi = t == 1 ? 36 : 60;
        if(model.live) // the cursor's row is always in view
            lo = std::min(lo, model.pitch), hi = std::max(hi, model.pitch);
        lo -= 2, hi += 2;
        while(hi - lo < 12)
        {
            lo--;
            if(hi - lo < 12)
                hi++;
        }
        if(hi - lo > 30)
        {
            int mid = model.live ? model.pitch : (hi + lo) / 2;
            lo = mid - 15, hi = mid + 15;
        }
    }
    int   rows = hi - lo + 1;
    float rh   = ROLL_H / rows;
    auto  rowY = [&](int n) { return bot - (n - lo + 1) * rh; };

    Text(kTrackName[t], SEQ_X, top + 14, 15, col, 0, 3);
    Fill(SEQ_X, top + 21, 22, 2, col);
    Text("ROLL", SEQ_X, top + 40, 11, DIM, 0, 2);

    const Color ROW = Hex(0x141318);
    for(int n = lo; n <= hi; n++)
    {
        float y = rowY(n);
        bool  c = t == 0 || n % 12 == 0;
        Fill(x0, y + rh, x1 - x0, 1, c ? FAINT : ROW);
        if((c && rh * (t == 0 ? 1 : 12) >= 10) || rh >= 18) // every row's name once there's room
        {
            std::string label = t == 0 ? "L" + std::to_string(n + 1)
                                       : std::string(kNoteNames[n % 12]) + std::to_string(n / 12 - 1);
            Text(label.c_str(), x0 - 10, y + rh / 2 + 4, 10,
                 (t == 0 && n == model.lane && model.live) ? INK : c ? DIM : FAINT, 2, 1);
        }
    }
    for(int i = 0; i <= VIEW; i += std::max(1, MeterBeat())) // the beats, and brighter the bars, numbered
    {
        bool  bar = i % MeterBar() == 0;
        float x   = i < VIEW ? StepX(i) - (bar ? BAR_GAP : BEAT_GAP) / 2 - GAP / 2 : x1 + 4;
        Fill(x, top, 1, ROLL_H, bar ? DIM : FAINT);
        if(bar && i < VIEW)
            Text(std::to_string((w0 + i) / MeterBar() + 1).c_str(), StepX(i), top - 4, 9, DIM, 0, 1);
    }
    if(p.len - w0 < VIEW)
        Fill(StepX(p.len - w0) - 4, top, x1 - StepX(p.len - w0) + 8, ROLL_H, Color{0, 0, 0, 176});
    if(p.len > VIEW)
        Text(ViewLabel(w0, p.len).c_str(), SEQ_X, top + 58, 10, DIM, 0, 2);

    float cur_x = 0, cur_y = 0;
    bool  cursor = model.live && model.cursor >= 0;
    if(cursor) // its row and column faint (its cell is outlined over the notes)
    {
        cur_y = rowY(t == 0 ? model.lane : model.pitch), cur_x = StepX(model.cursor - w0);
        Fill(x0, cur_y, x1 - x0, rh, Color{255, 255, 255, 13});
        Fill(cur_x - 3, top, STEP_W + 6, ROLL_H, Color{255, 255, 255, 13});
    }
    if(model.playing && here >= 0 && here < VIEW)
        Fill(StepX(here) + STEP_W / 2 - 1, top, 2, ROLL_H, Tint(t, 0.35f));

    // Every note sounding in the bar showing: those starting in it, and those
    // from earlier bars still held into it
    for(int i = 0; i < std::min(p.len, w0 + VIEW); i++)
    {
        const Step& st = p.s[i];
        float f = flash[t][i];
        bool tie = (st.flags & 2) && t != 0;
        int  n   = NotesOf(t, st, buf);
        for(int k = 0; k < n; k++)
        {
            if(buf[k] < lo || buf[k] > hi)
                continue;
            // each note as long as its own gate, to the roll's end (an arrow if longer)
            float y = rowY(buf[k]) + 1.5f, h = std::max(3.f, rh - 3);
            float w = std::max(6.f, NoteGate(t, st, buf[k]) / 8.f * STEP_PITCH - GAP);
            if(tie)
                w = std::max(w, STEP_PITCH + 2);
            float x = i >= w0 ? StepX(i - w0) : x0 + (i - w0) * STEP_PITCH; // from before: off the left
            if(x + w <= x0)
                continue;
            if(x < x0) // held in from an earlier bar
                w -= x0 - x, x = x0;
            bool more = x + w > x1 + 4;
            if(more)
                w = x1 + 4 - x;
            float nv = NoteVel(t, st, buf[k]) / 127.f;
            Fill(x, y, w, h, Tint(t, 0.1f + 0.8f * nv + 0.4f * f));
            RectLines(x, y, w, h, col, 1.5f);
            if(more) // it goes on past the bar
            {
                Begin();
                To(x + w + 3, y + 1), To(x + w + 3 + h / 2, y + h / 2), To(x + w + 3, y + h - 1);
                Stroke(col, 1.5f);
            }
            if(st.flags & 1 && i >= w0)
                Fill(x, y - 3, 6, 2, INK);
        }
    }

    if(cursor)
    {
        RectLines(cur_x - 3, cur_y - 1, STEP_W + 6, rh + 2, INK, 2);
        if(t != 0)
        {
            std::string name = std::string(kNoteNames[model.pitch % 12]) + std::to_string(model.pitch / 12 - 1);
            Text(name.c_str(), x1 + 8, cur_y + rh / 2 + 4, 11, INK, 0, 1);
        }
    }

    int k = 0;
    for(int o = 0; o < 4; o++)
    {
        if(o == t)
            continue;
        float y = bot + 10 + k++ * STRIP;
        const Pattern& q = model.steps[o];
        bool muted = model.mute & (1 << o);
        int  h2 = Here(o) - w0;
        Text(kTrackName[o], SEQ_X, y + 10, 10, muted ? FAINT : DIM, 0, 2);
        for(int i = 0; i < VIEW && w0 + i < MAXSTEPS; i++)
        {
            int  j  = w0 + i;
            bool on = j < q.len && q.s[j].note > 0;
            Fill(StepX(i), y + 3, STEP_W, 6,
                 !on ? Tint(o, j < q.len ? 0.08f : 0.03f) : Tint(o, (muted ? 0.3f : 0.75f) + 0.25f * flash[o][j]));
            if(model.playing && i == h2)
                Fill(StepX(i), y + 10, STEP_W, 1.5f, INK);
        }
    }
}

// ------------------------------------------------------------------ the track's page

float lfo_beats = 0; // the LFO's place, beats since play: follows the playhead
int   lfo_step  = -1;

void DrawGraph(float x, float y, float w, float h, int t)
{
    float e = fminf(1, energy[t]);
    auto  v = [](int k) { return model.items[k].norm; };
    Line(x, y + h, x + w, y + h, 1.5f, FAINT);
    Begin();
    const std::string& title = model.page_title;
    if(title == "ENVELOPE" || title == "FILTER ENV")
    {
        float xa = x + 10 + v(0) * 70, xd = xa + 20 + v(1) * 80, xs = xd + 60;
        float xr = fminf(x + w - 8, xs + 20 + v(3) * 100), top = y + 10, sy = y + h - (h - 10) * v(2);
        auto quad = [](Vector2 p0, Vector2 c, Vector2 p1) {
            for(int i = 1; i <= 16; i++)
            {
                float u = i / 16.f, m = 1 - u;
                To(m * m * p0.x + 2 * m * u * c.x + u * u * p1.x, m * m * p0.y + 2 * m * u * c.y + u * u * p1.y);
            }
        };
        To(x, y + h);
        quad({x, y + h}, {(x + xa) / 2, top + 20}, {xa, top});
        quad({xa, top}, {xa + (xd - xa) * 0.3f, sy}, {xd, sy});
        To(xs, sy);
        quad({xs, sy}, {xs + (xr - xs) * 0.25f, y + h}, {xr, y + h});
    }
    else if(title == "FILTER")
    {
        float fc = 0.08f + 0.8f * fminf(1, v(0) + 0.08f * e), res = v(1);
        for(int i = 0; i <= 90; i++)
        {
            float f = i / 90.f, bump = res * 0.45f * expf(-powf((f - fc) / 0.045f, 2));
            float g = (f < fc ? 0.55f : fmaxf(0, 0.55f * (1 - (f - fc) / (1 - fc + 0.12f) * 1.7f))) + bump;
            To(x + f * w, y + h - g * (h - 16));
        }
    }
    else if(title == "FX")
    {
        // what the effect does: a delay's echoes, a chorus's two wavering copies,
        // a phaser's notches sweeping (as screen-web's)
        int   type = model.items[0].value, a = model.items[1].value;
        float b = v(2), mix = v(3);
        Line(x, y + h, x + w, y + h, 1, FAINT);
        if(type == 1)
        {
            float beats = Link::LfoBeats(std::min(800, a)), span = 8, amp = 1;
            int   k = 0;
            for(float tb = 0; tb <= span && amp > 0.02f && k < 64; tb += beats, k++)
            {
                float px = x + tb / span * w, top = y + h - (h - 12) * amp * (k ? 0.3f + 0.7f * mix : 1);
                Line(px, y + h, px, top, 2.5f, Col(t));
                Line(px - 4, top, px + 4, top, 2.5f, Col(t));
                amp *= k ? 0.95f * b : 1;
                if(b <= 0.001f && k)
                    break;
            }
            return;
        }
        float ph = clk * 0.05f * powf(100.f, std::max(0, std::min(1000, a)) / 1000.f) * PI2;
        if(type == 3)
        {
            // the phaser's response, as insert.cpp computes it: the dry plus four
            // allpasses with feedback, its notches swept by the rate; 20 Hz to 20 kHz
            // on a log scale, 100 Hz, 1 kHz and 10 kHz marked
            using C       = std::complex<float>;
            float sweep   = 0.5f + 0.5f * sinf(ph), fc = 200.f * powf(2.f, 4.f * b * sweep);
            float k       = tanf(3.14159265f * fc / 48000.f), ap = (1 - k) / (1 + k);
            for(float mark : {100.f, 1000.f, 10000.f})
                Fill(x + logf(mark / 20) / logf(1000) * w, y + 6, 1, h - 6, FAINT);
            Begin();
            for(int i = 0; i <= 160; i++)
            {
                float f  = 20.f * powf(1000.f, i / 160.f);
                C     z  = std::polar(1.f, -PI2 * f / 48000.f); // e^-jw
                C     a1 = (C(-ap) + z) / (C(1) - ap * z);
                C     a4 = a1 * a1 * a1 * a1;
                C     o  = 0.5f * (C(1) + a4 / (C(1) - 0.5f * a4));
                float mag = (1 - mix) + mix * std::abs(o);
                To(x + i / 160.f * w, y + h - 8 - std::min(1.4f, mag) / 1.4f * (h - 16));
            }
            Stroke(Col(t), 2.5f);
            return;
        }
        if(type == 2)
        {
            // a chorus: the sound, and a copy a few milliseconds behind it whose delay
            // sways with the rate, as far as the depth; the copy as bright as the mix
            float shift = 0.12f * b * sinf(ph);
            for(int pass = 0; pass < 2; pass++)
            {
                float off = pass ? shift + 0.06f : 0;
                Begin();
                for(int i = 0; i <= 160; i++)
                {
                    float f = i / 160.f;
                    To(x + f * w, y + h / 2 - sinf((f - off) * PI2 * 3) * 0.75f * (h / 2 - 12));
                }
                Stroke(pass ? Tint(t, 0.35f + 0.65f * mix) : Tint(t, 0.4f), pass ? 2.5f : 2.f);
            }
            return;
        }
        Line(x, y + h / 2, x + w, y + h / 2, 2.5f, Tint(t, 0.3f)); // off: the sound passes untouched
        return;
    }
    else if(title == "MIX")
    {
        // the track in the stereo field (a ring at its pan, as big as its level) and its
        // send into the shared reverb (a tail as tall as the send, as long as the size)
        float lvl = v(0), pan = model.items[1].value / 100.f, send = v(2), size = v(3);
        Line(x, y + h / 2, x + w, y + h / 2, 1, FAINT);
        Text("L", x, y + h / 2 - 8, 11, DIM, 0);
        Text("R", x + w, y + h / 2 - 8, 11, DIM, 2);
        float cx = x + w / 2 + pan * (w / 2 - 20), r = 6 + 26 * lvl * (0.85f + 0.15f * e);
        Circle(cx, y + h / 2, r, Col(t), 2.5f);
        Begin();
        for(int i = 0; i <= 80; i++)
        {
            float f = i / 80.f, tail = send * expf(-f / (0.08f + 0.5f * size));
            To(cx + f * (w / 2), y + h - 6 - tail * (h / 2 - 16));
        }
        Stroke(Tint(t, 0.6f), 2);
        return;
    }
    else if(title == "ARP")
    {
        // A bar of the arpeggio (firmware/src/seq.cpp's ArpTick): the notes of the
        // step at the cursor (or playing), one after another at the rate, each as
        // long as the gate; a dot on the one playing. Off: the notes struck together.
        static const int kPulses[7] = {3, 4, 6, 8, 12, 16, 24};
        int   mode = std::clamp(model.items[0].value, 0, 6), rate = std::clamp(model.items[1].value, 0, 6);
        int   oct = std::clamp(model.items[2].value, 1, 4), gate = std::clamp(model.items[3].value, 5, 101);
        const Pattern& p  = model.steps[t];
        int            at = model.live && model.cursor >= 0 ? model.cursor : std::max(0, Here(t));
        int            raw[8], n = NotesOf(t, p.s[std::min(at, MAXSTEPS - 1)], raw);
        std::vector<int> notes(raw, raw + std::min(n, 3));
        if(notes.empty()) // nothing there: a sketch of the shape
            notes = t == 3 ? std::vector<int>{60, 64, 67} : std::vector<int>{48};
        if(mode != 6)
            std::sort(notes.begin(), notes.end());
        int len = (int)notes.size() * oct, rp = kPulses[rate], count = 16 * 6 / rp; // a bar of 16 steps
        auto pick = [&](int c) {
            int j = c % len;
            if(mode == 2)
                j = len - 1 - c % len;
            else if(mode == 3 || mode == 4)
            {
                int period = len > 1 ? 2 * len - 2 : 1, x2 = c % period;
                j          = x2 < len ? x2 : period - x2;
                if(mode == 4)
                    j = len - 1 - j;
            }
            else if(mode == 5)
            {
                float z = sinf(c * 12.9898f + 78.233f) * 43758.5453f;
                j       = (int)((z - floorf(z)) * len) % len;
            }
            return j;
        };
        int   lo = notes.front(), hi = notes.front();
        for(int k : notes)
            lo = std::min(lo, k), hi = std::max(hi, k);
        hi += 12 * (oct - 1);
        auto  yOf  = [&](int note) { return y + h - 10 - (hi > lo ? (float)(note - lo) / (hi - lo) : 0.5f) * (h - 24); };
        float cw   = w / count;
        float play = fmodf(lfo_beats * 24.f / rp, (float)count);
        if(mode == 0)
        {
            for(int k : notes)
                Line(x + 4, yOf(k), x + w * 0.5f, yOf(k), 4, Tint(t, 0.5f));
            return;
        }
        for(int c = 0; c < count; c++)
        {
            int   j    = pick(c);
            int   note = notes[j % notes.size()] + 12 * (j / (int)notes.size());
            float x0 = x + c * cw, x1 = x0 + cw * (gate > 100 ? 1.f : gate / 100.f) - 2;
            bool  now = model.playing && (int)play == c;
            Line(x0, yOf(note), std::max(x0 + 3, x1), yOf(note), now ? 6 : 4, now ? INK : Col(t));
        }
        if(model.playing)
        {
            int c = (int)play, j = pick(c);
            Disc(x + c * cw, yOf(notes[j % notes.size()] + 12 * (j / (int)notes.size())), 5 + 2 * e, INK);
        }
        return;
    }
    else if(title == "LFO")
    {
        // the wave at its depth, and a dot where the LFO really is (the Rodeo says, about
        // 15 times a second; between, it moves on at the rate). Random: its last levels.
        int   dest = model.items[0].value, shape = model.items[1].value, rate = model.items[2].value;
        float depth = dest ? 0.15f + 0.85f * v(3) : 0.15f, beats = Link::LfoBeats(rate);
        bool  fresh = model.live && model.lfo_track == t && GetTime() - model.lfo_at < 0.5;
        float ph    = fresh ? fmodf(model.lfo_phase + (float)(GetTime() - model.lfo_at) * model.bpm / 60.f / beats, 1.f)
                            : fmodf(lfo_beats / beats, 1.f);
        auto  yOf   = [&](float val) { return y + h / 2 - val * depth * (h / 2 - 10); };
        Line(x, y + h / 2, x + w, y + h / 2, 1, FAINT);
        Color col = dest ? Col(t) : Tint(t, 0.35f);
        if(shape == 4)
        {
            // four cycles: three held levels gone by, and the one now
            auto  held = [](int c) { float z = sinf(c * 12.9898f + 4.1f) * 43758.5453f; return (z - floorf(z)) * 2 - 1; };
            int   cyc  = (int)floorf(lfo_beats / beats);
            float levels[4];
            if(fresh)
            {
                int n = (int)model.lfo_hist.size();
                for(int k = 0; k < 3; k++)
                    levels[k] = k - (3 - n) >= 0 ? model.lfo_hist[k - (3 - n)] : 0.f;
                levels[3] = model.lfo_value;
            }
            else
                for(int k = 0; k < 4; k++)
                    levels[k] = held(cyc - 3 + k);
            Begin();
            for(int k = 0; k < 4; k++)
            {
                To(x + k / 4.f * w, yOf(levels[k]));
                To(x + (k + 1) / 4.f * w, yOf(levels[k]));
            }
            Stroke(col, 2.5f);
            Disc(x + (3 + ph) / 4.f * w, yOf(levels[3]), 5 + 2 * e, dest ? INK : DIM);
            return;
        }
        auto wave = [&](float p) {
            p -= floorf(p);
            switch(shape)
            {
                case 0: return sinf(p * PI2);
                case 1: return p < 0.25f ? 4 * p : p < 0.75f ? 2 - 4 * p : 4 * p - 4;
                case 2: return 1 - 2 * p;
                default: return p < 0.5f ? 1.f : -1.f;
            }
        };
        Begin();
        for(int i = 0; i <= 160; i++)
            To(x + i / 160.f * w, yOf(wave(i / 160.f * 2)));
        Stroke(col, 2.5f);
        Disc(x + ph / 2 * w, yOf(wave(ph)), 5 + 2 * e, dest ? INK : DIM);
        return;
    }
    else
    {
        // the track as it sounds, when it does; else a preview of its shape
        bool fresh = model.live && model.scope_track == t && GetTime() - model.scope_at < 0.4 && !model.scope.empty();
        int  peak  = 0;
        if(fresh)
            for(int s : model.scope)
                peak = std::max(peak, std::abs(s));
        if(peak > 20)
        {
            float gain = std::min(8.f, 900.f / peak) / 1000.f; // fills the graph, however quiet
            int   n    = (int)model.scope.size();
            for(int i = 0; i < n; i++)
                To(x + (float)i / (n - 1) * w, y + h / 2 - model.scope[i] * gain * (h / 2 - 8));
            Stroke(Col(t), 2.5f);
            return;
        }
        if(title == "KIT")
        {
            // a hit: a burst of noise falling away as the decay says, the tune its grain
            float    dec = 0.1f + 0.9f * v(2), tune = v(1);
            uint32_t r   = 12345;
            for(int i = 0; i <= 160; i++)
            {
                float f = i / 160.f, env = expf(-f / (0.06f + 0.5f * dec)) * fminf(1, f * 60);
                r       = (r * 1103515245u + 12345u) & 0x7fffffffu;
                float n = 0.55f * sinf(f * (40 + 80 * tune)) + 0.45f * ((float)r / 0x3fffffff - 1.f);
                To(x + f * w, y + h / 2 - env * n * (h / 2 - 10) * (0.7f + 0.3f * e));
            }
        }
        else
        {
            // two cycles of the shape chosen (firmware/src/synth.h's Shape; on OSC 2,
            // its Osc2Shape: off, saw, square, pulse, triangle, sine)
            int  shape = model.items[0].value;
            bool osc2  = title == "OSC 2";
            auto wave  = [&](float ph, float f) {
                float saw = 1 - 2 * ph, sq = ph < 0.5f ? 1.f : -1.f;
                if(osc2)
                    return shape <= 0 ? 0.f : shape >= 5 ? sinf(PI2 * ph) : shape == 1 ? saw : shape == 2 ? sq
                         : shape == 3 ? (ph < 0.25f ? 1.f : -1.f) : ph < 0.25f ? 4 * ph : ph < 0.75f ? 2 - 4 * ph : 4 * ph - 4;
                switch(shape)
                {
                    case 0: return saw;
                    case 1: return sq;
                    case 2: return ph < 0.25f ? 1.f : -1.f; // pulse
                    case 3: return ph < 0.25f ? 4 * ph : ph < 0.75f ? 2 - 4 * ph : 4 * ph - 4;
                    case 4: return 0.65f * saw + 0.45f * sinf(PI2 * f); // saw + sub
                    case 5: return 0.65f * sq + 0.45f * sinf(PI2 * f);  // square + sub
                    default: return sinf(PI2 * ph + 1.4f * sinf(PI2 * ph)); // fm
                }
            };
            for(int i = 0; i <= 160; i++)
            {
                float f = i / 160.f, p = f * 2, ph = p - floorf(p);
                To(x + f * w, y + h / 2 - wave(ph, f) * (h / 2 - 12) * (0.8f + 0.2f * e));
            }
        }
    }
    Stroke(Col(t), 2.5f);
}

float shown[4];

// The step under the cursor (or, with no cursor, the one playing): its notes,
// velocity, gate and flags, in the sliders' columns. As screen-web's drawStep().
std::string NoteName(int n)
{
    return std::string(kNoteNames[n % 12]) + std::to_string(n / 12 - 1);
}

// The velocity the step details show: in the roll, the note under the cursor's
int CursorVel(int t, const Step& st)
{
    if(model.view == 1 && model.live && (t == 0 || t == 3))
    {
        int n = t == 0 ? model.lane : model.pitch, buf[8], k = NotesOf(t, st, buf);
        for(int i = 0; i < k; i++)
            if(buf[i] == n)
                return NoteVel(t, st, n);
    }
    return st.vel;
}

// And the gate: in the roll, the note under the cursor's
int CursorGate(int t, const Step& st)
{
    if(model.view == 1 && model.live && (t == 0 || t == 3))
    {
        int n = t == 0 ? model.lane : model.pitch, buf[8], k = NotesOf(t, st, buf);
        for(int i = 0; i < k; i++)
            if(buf[i] == n)
                return NoteGate(t, st, n);
    }
    return st.gate;
}

void DrawStep(float x, float y, int t)
{
    const Pattern& p = model.steps[t];
    int  i  = model.live && model.cursor >= 0 ? model.cursor : std::max(0, Here(t));
    const Step& st = p.s[i];
    bool on = st.note > 0;
    Text(("STEP " + std::to_string(i + 1)).c_str(), x, y - 26, 11, DIM, 0, 2);
    Fill(x + 70, y - 30, 270, 1, FAINT);
    std::string notes = "-";
    if(on)
    {
        notes.clear();
        int buf[8], n = NotesOf(t, st, buf);
        for(int k = 0; k < n; k++)
            notes += (k ? " " : "") + (t == 0 ? "L" + std::to_string(buf[k] + 1) : NoteName(buf[k]));
    }
    std::string flags = (st.flags & 1) ? "ACC" : "";
    if((st.flags & 2) && t != 0)
        flags += flags.empty() ? "TIE" : " TIE";
    const std::string cells[4][2] = {
        {notes, t == 0 ? "LANES" : t == 3 ? "NOTES" : "NOTE"},
        {on ? std::to_string(CursorVel(t, st)) : "-", "VEL"},
        {on ? GateText(CursorGate(t, st)) : "-", "GATE"},
        {on && !flags.empty() ? flags : "-", "FLAGS"},
    };
    for(int k = 0; k < 4; k++)
    {
        const std::string& v = cells[k][0];
        float size = v.size() > 8 ? 12 : v.size() > 4 ? 16 : 22;
        float cx   = k == 0 ? x : x + 30 + k * 88;
        int   al   = k == 0 ? 0 : 1;
        Text(v.c_str(), cx, y, size, on ? INK : DIM, al);
        Text(cells[k][1].c_str(), cx, y + 16, 11, DIM, al, 2);
    }
}

// Pot bank 2: each track's level, and its sound moving under it; mutes greyed
void DrawMixer(float x, float y)
{
    Text("MIX", x, y + 4, 11, DIM, 0, 2);
    for(int t = 0; t < 4; t++)
    {
        float cx = x + 30 + t * 88, w = 64, lvl = model.levels[t];
        bool  muted = model.mute & (1 << t);
        float a     = muted ? 0.25f : 1.f;
        Fill(cx - w / 2, y + 22, w, 2, FAINT);
        Fill(cx - w / 2, y + 22, w * lvl, 2, Tint(t, 0.55f * a));
        Fill(cx - w / 2 + w * lvl - 2, y + 16, 4, 14, Tint(t, a));            // the pot
        Fill(cx - w / 2, y + 30, w * lvl * fminf(1, energy[t]), 3, Tint(t, 0.9f * a)); // the sound
        Text(kTrackName[t], cx, y + 50, 11, muted ? FAINT : DIM, 1, 2);
    }
}

// ------------------------------------------------------------------ the mixer
// A strip for each audio input, each track and the master, in the pots' order:
// the level a fader with its meter beside it, the pan and the send under it. The
// page's control, the one the pots work, is bright and the other two dim; the
// encoders' strip is framed. The meters are before the levels (what comes in),
// in dB over 48, dim on a strip that's down or muted.

Color StripCol(int s, float a) { return s < 4 ? Hex(kInputRgb, a) : s < 8 ? Tint(s - 4, a) : Hex(0xe9e6f2, a); }
std::string StripName(int s) { return s < 4 ? "IN " + std::to_string(s + 1) : s < 8 ? kTrackName[s - 4] : "MASTER"; }
std::string PanText(float pan)
{
    int v = (int)lroundf(pan * 100);
    return v == 0 ? "C" : (v < 0 ? "L" : "R") + std::to_string(std::abs(v));
}
std::string Percent(float x) { return std::to_string((int)lroundf(x * 100)); }
float       MeterNorm(float peak) { return peak < 0.004f ? 0.f : Clamp01(1.f + 20.f * log10f(peak) / 48.f); }

void DrawMixerPanel(float dt)
{
    const float X = 40, SW = 1200 / 9.f, top = 372, bot = 590;
    int         page = model.page >= 0 && model.page < 3 ? model.page : 0;
    for(int s = 0; s < 9; s++)
    {
        bool         master = s == 8, picked = s == model.strip;
        const Strip  none;
        const Strip& st    = master ? none : model.strips[s];
        float        level = master ? model.master : st.level, x = X + s * SW, cx = x + SW / 2;
        float        a     = st.mute ? 0.3f : 1.f;
        auto         on    = [&](int p) { return page == p ? 1.f : 0.45f; }; // the page's control, or another
        if(picked)
            RectLines(x + 4, 318, SW - 8, 386, StripCol(s, 0.8f), 1.5f);
        Text(StripName(s).c_str(), cx, 344, 16, StripCol(s, a), 1, 2);
        if(st.mute)
            Text("MUTED", cx, 361, 11, INK, 1, 2);
        else if(s < 4 && GetTime() - model.clipped[s] < 1.5)
            Text("CLIP", cx, 361, 11, INK, 1, 2);

        // the fader
        float fx = cx - 14, y = bot - (bot - top) * level;
        for(int m = 0; m <= 8; m++)
            Fill(fx - 7, bot - (bot - top) * m / 8 - 1, 14, 2, TICK);
        Fill(fx - 2, y, 4, bot - y, StripCol(s, 0.45f * a * on(0)));
        Fill(fx - 18, y - 3, 36, 6, StripCol(s, a * on(0)));
        // the meter: a strip's, or the mix's two sides
        for(int side = 0; side < (master ? 2 : 1); side++)
        {
            float w = master ? 5 : 8, mx = cx + 20 + side * 8, h = (bot - top) * MeterNorm(model.meters[s + side]);
            Fill(mx, top, w, bot - top, FAINT);
            Fill(mx, bot - h, w, h, StripCol(s, st.mute || level <= 0 ? 0.35f : 0.9f));
        }
        Text(Percent(level).c_str(), cx, bot + 26, 18, page == 0 ? INK : DIM, 1);
        if(master)
            continue;

        // the pan, from the middle, and the send
        float w = SW - 44, px = cx + st.pan * w / 2, py = bot + 44;
        Fill(cx - w / 2, py, w, 2, FAINT);
        Fill(cx - 0.5f, py - 4, 1, 10, DIM);
        Fill(std::min(cx, px), py, fabsf(px - cx), 2, StripCol(s, 0.6f * a * on(1)));
        Fill(px - 2, py - 6, 4, 14, StripCol(s, a * on(1)));
        Text(PanText(st.pan).c_str(), cx, py + 22, 13, page == 1 ? INK : DIM, 1);
        float sy = py + 38, sx = cx - w / 2;
        Fill(sx, sy, w, 2, FAINT);
        Fill(sx, sy, w * st.send, 2, StripCol(s, 0.6f * a * on(2)));
        Fill(sx + w * st.send - 2, sy - 6, 4, 14, StripCol(s, a * on(2)));
        Text(("SEND " + Percent(st.send)).c_str(), cx, sy + 22, 13, page == 2 ? INK : DIM, 1);
    }
    for(float& m : model.meters) // they fall 24 dB a second
        m *= powf(0.063f, dt);
}

// Beside the world: which page of the mixer, and the encoders' strip in full
void DrawMixerTitle(float x, float y, float w)
{
    int s = std::clamp(model.strip, 0, 8);
    Text("MIXER", x, y + 34, 40, INK, 0, 4);
    Text(model.page_title.c_str(), x + w, y + 32, 20, INK, 2, 3);
    Text(StripName(s).c_str(), x, y + 92, 26, StripCol(s, 1), 0, 3);
    if(s < 8 && model.strips[s].mute)
        Text("MUTED", x + w, y + 92, 16, INK, 2, 2);
    std::string cells[3][2] = {{Percent(s < 8 ? model.strips[s].level : model.master), "LEVEL"},
                               {s < 8 ? PanText(model.strips[s].pan) : "-", "PAN"},
                               {s < 8 ? Percent(model.strips[s].send) : "-", "SEND"}};
    for(int k = 0; k < 3; k++)
    {
        Text(cells[k][0].c_str(), x + k * 120, y + 146, 30, INK);
        Text(cells[k][1].c_str(), x + k * 120, y + 168, 12, DIM, 0, 2);
    }
}

// The Main page's picture: a bar of the meter, a cell a step grouped by its
// beats, the playhead lighting them; under it, the tempo
void DrawBar(float x, float y, float w, float h)
{
    int   bar = MeterBar(), beat = MeterBeat();
    int   here = model.playing && model.step >= 0 ? model.step % bar : -1;
    int   groups = (bar + beat - 1) / beat;
    float gap = 10, cw = (w - gap * (groups - 1)) / bar;
    for(int i = 0; i < bar; i++)
    {
        float cx = x + i * cw + (i / beat) * gap, top = y + 24, ch = h - 64;
        bool  downbeat = i % beat == 0, on = i == here;
        float a = on ? 1.f : downbeat ? 0.45f : 0.18f;
        Fill(cx + 2, top + (downbeat ? 0 : ch * 0.35f), cw - 4, downbeat ? ch : ch * 0.65f, Hex(0xe9e6f2, a));
    }
    char s[48];
    snprintf(s, sizeof s, "%s   %d BPM", kMeterNames[model.meter >= 0 && model.meter < 6 ? model.meter : 0], model.bpm);
    Text(s, x, y + h - 8, 14, DIM, 0, 2);
}

void DrawPage(float dt)
{
    float x = 900, y = 96, w = 340;
    if(model.mixer)
        return DrawMixerTitle(x, y, w);
    int   t = model.track;
    bool  main = model.main;
    Color c = main ? INK : Col(t), c2 = main ? Hex(0xe9e6f2, 0.45f) : Tint(t, 0.45f);
    Text(main ? "MAIN" : kTrackName[t], x, y + 34, 40, c, 0, 4);
    Text(model.page_title.c_str(), x + w, y + 32, 20, INK, 2, 3);
    if(main)
        DrawBar(x, y + 60, w, 130);
    else
        DrawGraph(x, y + 60, w, 130, t);
    for(int k = 0; k < 4; k++)
    {
        const Item& it = model.items[k];
        if(it.norm < 0) // no slider in this place on the page
            continue;
        shown[k] += (it.norm - shown[k]) * fminf(1, dt * 10);
        float sx = x + 30 + k * 88, top = y + 230, bot = y + 380;
        for(int m = 0; m <= 8; m++)
            Fill(sx - 7, bot - (bot - top) * m / 8 - 1, 14, 2, TICK);
        float vy = bot - (bot - top) * shown[k];
        Fill(sx - 2, vy, 4, bot - vy, c2);
        Fill(sx - 18, vy - 3, 36, 6, c);
        Text(it.text.c_str(), sx, bot + 44, it.text.size() > 4 ? 18 : 26, INK, 1);
        Text(it.name.c_str(), sx, bot + 68, 13, DIM, 1, 2);
    }
    DrawStep(x, y + 504, t);
    DrawMixer(x, y + 552);
}
// The projection that maps the 1280x720 layout onto the screen, letterboxed
void Layout()
{
    rlDrawRenderBatchActive();
    float left = -view.offset.x / view.zoom, top = -view.offset.y / view.zoom;
    float right = left + GetScreenWidth() / view.zoom, bottom = top + GetScreenHeight() / view.zoom;
    rlMatrixMode(RL_PROJECTION);
    rlLoadIdentity();
    rlOrtho(left, right, bottom, top, 0.0, 1.0);
    rlMatrixMode(RL_MODELVIEW);
    rlLoadIdentity();
}
// ------------------------------------------------------------------ the splash
// From power-on until the Rodeo answers: the boot splash (Plymouth, the same
// picture: SPLASH_SHOT renders it), then this, then a fade into the world. With
// no Rodeo after kSplashWait seconds it fades into the demo instead.

constexpr float kSplashWait = 12;
float           splash      = 1; // 1 the splash, fading to 0 the world

void DrawSplash(float a, bool status)
{
    if(a <= 0.001f)
        return;
    float left = -view.offset.x / view.zoom - 2, top = -view.offset.y / view.zoom - 2;
    Fill(left, top, GetScreenWidth() / view.zoom + 4, GetScreenHeight() / view.zoom + 4, Color{0, 0, 0, (unsigned char)lroundf(a * 255)});
    float cx = W / 2.f, cy = 270, r = 54;
    Disc(cx, cy, r, Tint(3, a * 0.9f)); // the moon, as in the world
    Disc(cx - 26, cy - 6, r * 0.92f, Color{0, 0, 0, (unsigned char)lroundf(a * 255)});
    for(int k = 0; k < 4; k++) // its rings over the crescent's shadow
    {
        float rr = r + 16 + k * 13, gap = 0.6f + k * 0.25f, turn = status ? clk * 0.05f * (k % 2 ? -1 : 1) : 0;
        RingArc(cx, cy, rr, -PI2 / 4 + gap + turn, PI2 * 0.75f - gap + turn, Tint(3, a * (0.55f - k * 0.11f)), 2);
    }
    Text("RODEO", cx, 452, 44, Hex(0xe9e6f2, a), 1, 14);
    Text("GROOVEBOX", cx, 492, 18, Hex(0x5d5a6c, a), 1, 8);
    for(int t = 0; t < 4; t++) // the four tracks' colours, a short rule each
        Fill(cx - 66 + t * 34, 514, 28, 2, Tint(t, a * 0.9f));
    if(status)
    {
        const char* msg = model.live ? "THE RODEO IS WAKING" : "LOOKING FOR THE RODEO";
        float       blink = 0.45f + 0.35f * sinf(clk * 3);
        Text(msg, cx, 600, 12, Hex(0x5d5a6c, a * blink), 1, 3);
    }
}

#ifdef PLATFORM_DRM_BUILD
// At boot the service starts (~48 s) before the card is ours to open: on
// 2026-12-06 opening /dev/dri/card0 was refused (permission denied) until ~53 s,
// presumably until udev had given it the video group, so raylib's InitWindow
// failed and the app exited and restarted 2 s later. So wait until a fresh open
// of the card works, gets its resources and is master (Plymouth or anything else
// has let go), polling every 50 ms, for up to 15 s; then let raylib open it.
void WaitForDisplay()
{
    double t0 = GetTime(), said = 0;
    int    tries = 0;
    for(;;)
    {
        const char* why = nullptr;
        int         err = 0;
        int         fd  = open("/dev/dri/card0", O_RDWR | O_CLOEXEC);
        if(fd < 0)
            why = "open", err = errno;
        else
        {
            drmModeRes* res = drmModeGetResources(fd);
            if(!res)
                why = "its resources", err = errno;
            else if(!drmIsMaster(fd))
                why = "master (someone else holds it)";
            if(res)
                drmModeFreeResources(res);
            close(fd);
        }
        tries++;
        if(!why)
        {
            if(tries > 1)
                printf("the display was free after %.2f s, %d tries\n", GetTime() - t0, tries), fflush(stdout);
            return;
        }
        if(GetTime() - said > 1)
        {
            printf("waiting for the display: no %s%s%s\n", why, err ? ": " : "", err ? strerror(err) : "");
            fflush(stdout);
            said = GetTime();
        }
        if(GetTime() - t0 > 15)
        {
            printf("the display is still busy after 15 s; trying anyway\n"), fflush(stdout);
            return;
        }
        usleep(50000);
    }
}
#endif

// Tells systemd the first frame is up (the service is Type=notify), so what boots
// after it (the network, SSH) leaves the one core to it until then. A no-op when
// not started by systemd.
void NotifyReady()
{
#ifdef __linux__
    const char* path = getenv("NOTIFY_SOCKET");
    if(!path || !*path)
        return;
    sockaddr_un addr = {};
    addr.sun_family  = AF_UNIX;
    size_t len       = strlen(path);
    if(len >= sizeof addr.sun_path)
        return;
    memcpy(addr.sun_path, path, len);
    if(addr.sun_path[0] == '@')
        addr.sun_path[0] = 0; // an abstract socket
    int fd = socket(AF_UNIX, SOCK_DGRAM | SOCK_CLOEXEC, 0);
    if(fd < 0)
        return;
    const char msg[] = "READY=1";
    sendto(fd, msg, sizeof msg - 1, 0, (sockaddr*)&addr, (socklen_t)(offsetof(sockaddr_un, sun_path) + len));
    close(fd);
#endif
}

} // namespace

int main()
{
    // Multisampling costs the Zero W two thirds of its frame rate (60 to 20 fps at
    // 1024x600, 2026-12-01): off unless asked for
    if(getenv("MSAA"))
        SetConfigFlags(FLAG_MSAA_4X_HINT);
    if(!getenv("NOVSYNC"))
        SetConfigFlags(FLAG_VSYNC_HINT);
    SetTraceLogLevel(LOG_WARNING);
#ifdef PLATFORM_DRM_BUILD
    // The display's preferred mode: the first its connector lists (raylib's own
    // pick, given 0x0, was a small scaled mode). SIZE=WxH chooses another.
    int mw = 0, mh = 0;
    if(const char* size = getenv("SIZE"))
        sscanf(size, "%dx%d", &mw, &mh);
    for(int c = 0; c < 4 && !mw; c++)
    {
        char path[96], status[32] = {};
        snprintf(path, sizeof path, "/sys/class/drm/card%d-HDMI-A-1/status", c);
        FILE* f = fopen(path, "r");
        if(!f)
            continue;
        bool connected = fgets(status, sizeof status, f) && !strncmp(status, "connected", 9);
        fclose(f);
        snprintf(path, sizeof path, "/sys/class/drm/card%d-HDMI-A-1/modes", c);
        if(connected && (f = fopen(path, "r")))
        {
            if(fscanf(f, "%dx%d", &mw, &mh) != 2)
                mw = mh = 0;
            fclose(f);
        }
    }
    WaitForDisplay();
    InitWindow(mw, mh, "rodeo-groovebox");
#else
    InitWindow(W, H, "rodeo-groovebox");
#endif
    {
        float sw = (float)GetScreenWidth(), sh = (float)GetScreenHeight();
        view.zoom   = fminf(sw / W, sh / H);
        view.offset = Vector2{(sw - W * view.zoom) / 2, (sh - H * view.zoom) / 2};
        printf("screen %dx%d, layout scaled by %.3f\n", (int)sw, (int)sh, view.zoom);
        fflush(stdout);
    }
    SetExitKey(KEY_ESCAPE);
    HideCursor();

    const char* fonts[] = {"assets/font.ttf", "/usr/share/fonts/truetype/dejavu/DejaVuSansMono-Bold.ttf",
                           "/System/Library/Fonts/SFNSMono.ttf", "/Library/Fonts/Menlo.ttc"};
    for(const char* f : fonts)
        if(FileExists(f))
        {
            font      = LoadFontEx(f, 64, nullptr, 0); // large: it's drawn scaled down
            have_font = font.texture.id != 0;
            if(have_font)
            {
                SetTextureFilter(font.texture, TEXTURE_FILTER_BILINEAR);
                break;
            }
        }
    if(!have_font)
        font = GetFontDefault();

    for(int i = 0; i < 60; i++)
        stars.push_back({WORLD.x + Rand() * WORLD.width, WORLD.y + Rand() * WORLD.height * 0.55f, Rand() * 6.28f,
                         0.5f + Rand() * 1.3f});
    InitBatch();
    InitText();
    demo.Start();
    if(getenv("VIEW"))
        model.view = atoi(getenv("VIEW")); // a bench check of the roll
    if(getenv("MAIN")) // and of the Main page, in a meter (seq.h's: 0 4/4 .. 5 7/8)
        model.main = true, model.meter = atoi(getenv("MAIN")) % 6;
    if(getenv("MIXER")) // and of the mixer
    {
        model.mixer = true, model.page = atoi(getenv("MIXER")) % 3, model.strip = 1;
        const Strip strips[8] = {{0.72f, -1, 0.1f}, {0.72f, 1, 0.1f}, {0, -1, 0}, {0.5f, 0.4f, 0.3f, true},
                                 {0.85f, 0, 0.08f}, {0.8f, 0, 0.04f}, {0.65f, 0.15f, 0.3f}, {0.75f, -0.15f, 0.45f}};
        std::copy(strips, strips + 8, model.strips);
    }
    link_.OnLost = [] { demo.Start(); };
    audio.Start();
    if(getenv("SPLASH") && !strcmp(getenv("SPLASH"), "0"))
        splash = 0;
    const char* splash_shot = getenv("SPLASH_SHOT"); // the boot splash's picture: render it and quit
    double      splash_until = -1;                   // when the splash starts to fade

    const char* secs   = getenv("SECONDS");
    double      quit   = secs ? atof(secs) : 0;
    bool        report = secs != nullptr;
    double      t0 = GetTime(), last_report = t0;
    int         frames = 0, worst_ms = 0;
    double      build_ms = 0; // drawing calls, before the flip
    double      prev = t0;

    while(!WindowShouldClose())
    {
        float dt = fminf(0.05f, GetFrameTime());
        clk += dt;
        lfo_beats += dt * model.bpm / 60.f;
        if(model.step != lfo_step)
        {
            lfo_step = model.step;
            if(model.step >= 0)
                lfo_beats = model.step / 4.f;
        }
        if(model.live)
        {
            for(int key : {KEY_SPACE, KEY_ONE, KEY_TWO, KEY_THREE, KEY_FOUR, KEY_FIVE, KEY_SIX, KEY_TAB, KEY_R, KEY_V})
                if(IsKeyPressed(key))
                    link_.Key(key);
        }
        else
        {
            if(IsKeyPressed(KEY_SPACE))
            {
                model.playing = !model.playing;
                if(!model.playing)
                    model.step = -1;
            }
            for(int k = 0; k < 4; k++)
                if(IsKeyPressed(KEY_ONE + k))
                    model.track = k;
            if(IsKeyPressed(KEY_TAB))
                model.page = (model.page + 1) % (model.mixer ? 3 : Pages(model.track));
            if(IsKeyPressed(KEY_V))
                model.view = !model.view;
        }
        if(IsKeyPressed(KEY_F))
            report = !report;
        if(IsKeyPressed(KEY_H)) // with a Rodeo that has the setting, flipped there (the Main page's SETUP)
        {
            if(model.live && model.hdmi >= 0)
                link_.SetParam("hdmi", audio.hdmi ? 0 : 1);
            else
                audio.hdmi = !audio.hdmi;
        }
        if(model.live && model.hdmi >= 0 && audio.hdmi != (model.hdmi != 0))
            audio.hdmi = model.hdmi != 0;
        link_.Tick();
        Listen(dt);
        if(splash_until < 0 && (link_.answered || GetTime() > kSplashWait || splash == 0))
            splash_until = GetTime();
        if(splash_until >= 0)
            splash = fmaxf(0, splash - dt / 0.8f);
        if(!model.live && splash < 1)
            demo.Tick(dt);
        for(float& e : energy)
            e *= powf(0.05f, dt);

        double frame_start = GetTime();
        BeginDrawing();
        ClearBackground(BG);
        Layout();
        DrawTop();
        Flush();
        DrawWorld(dt);
        Flush();
        { T0 DrawSequencer(dt); T1(6) DrawPage(dt); T1(7) }
        Flush();
        if(splash > 0 || splash_shot)
        {
            DrawSplash(splash_shot ? 1 : splash, !splash_shot);
            Flush();
        }
        double built = GetTime();
        EndDrawing();
        build_ms += (built - frame_start) * 1000;

        double now = GetTime();
        int    ms  = (int)((now - prev) * 1000);
        prev       = now;
        if(ms > worst_ms)
            worst_ms = ms;
        frames++;
        static bool ready = false;
        if(!ready)
        {
            ready = true;
            printf("first frame\n"), fflush(stdout);
            NotifyReady();
        }
        if(now - last_report >= 1.0)
        {
            if(report)
            {
                printf("%.1f fps, worst frame %d ms, drawing calls %.1f ms a frame\n", frames / (now - last_report),
                       worst_ms, build_ms / frames);
                int         n = audio.analyses.exchange(0);
                long        us = audio.analysis_us.exchange(0);
                static long thread_was = 0;
                long        thread_us = audio.thread_us - thread_was;
                thread_was += thread_us;
                if(n)
                {
                    Audio::Levels l = audio.Get();
                    printf("  audio: thread %.1f%% CPU; %d analyses, %.2f ms each; rms %.2f peak %.2f bands",
                           thread_us / 10000.0 / (now - last_report), n, us / 1000.0 / n, l.rms, l.peak);
                    for(float b : l.bands)
                        printf(" %.2f", b);
                    printf("; world level %.2f-%.2f low %.2f-%.2f mid %.2f-%.2f high %.2f-%.2f\n", snd.lo[0], snd.hi[0],
                           snd.lo[1], snd.hi[1], snd.lo[2], snd.hi[2], snd.lo[3], snd.hi[3]);
                    printf("  heard: drums %.2f bass %.2f lead %.2f chords %.2f (levels, master %.2f, mutes)\n", Loudness(0),
                           Loudness(1), Loudness(2), Loudness(3), model.master);
                }
                printf("%s", audio.HdmiReport().c_str());
                fflush(stdout);
            }
            if(report && getenv("PROFILE"))
            {
                printf("  stars %.1f moon %.1f contours %.1f cluster %.1f rings %.1f swimmer %.1f seq %.1f page %.1f\n",
                       sect[0] / frames, sect[1] / frames, sect[2] / frames, sect[3] / frames, sect[4] / frames,
                       sect[5] / frames, sect[6] / frames, sect[7] / frames);
                fflush(stdout);
            }
            for(double& x : sect)
                x = 0;
            for(int k = 0; k < 4; k++)
                snd.lo[k] = 1, snd.hi[k] = 0;
            frames = 0, worst_ms = 0, build_ms = 0, last_report = now;
        }
        if(splash_shot && frames >= 3)
        {
            TakeScreenshot(splash_shot);
            break;
        }
        if(quit > 0 && now - t0 >= quit)
        {
            if(const char* shot = getenv("SHOT")) // the last frame, as a PNG
                TakeScreenshot(shot);
            if(getenv("PLAYTEST") && model.live)
                link_.Send(0x26, {0});
            if(getenv("VIEW") && model.live)
                link_.SetParam("view", 0);
            break;
        }
    }
    audio.Stop();
    CloseWindow();
    return 0;
}
