// demo_earth -- a good-looking demo source window for super-imposer:
// the Earth seen from space, rendered with the fixed-function OpenGL
// pipeline only (no shaders), so it runs anywhere the main program
// does, including legacy OpenGL 2.1 contexts on macOS.
//
// Layers, back to front:
//   starfield (points + a few glow sprites), sun glow sprite,
//   night side (city lights, lit by an "anti-sun" directional light),
//   day side (textured, sun-lit, specular glint on the oceans,
//   blended additively over the night pass so the terminator is
//   smooth), cloud layer, atmosphere limb rim and outer halo.
//
// The background is pure black (0,0,0) on purpose: when this window
// is used as source A of super-imposer with the default key colour,
// space itself becomes transparent and only the planet, the stars
// and the glow stay in the composite.
//
// Textures live in an "assets" folder next to the executable (or in
// ./assets or ./tools/assets relative to the working directory);
// see tools/assets/CREDITS.txt for their provenance.
//
// Controls: drag = orbit, wheel = zoom, space = pause rotation,
// 1/2/3 = toggle stars / clouds / atmosphere, R = reset view,
// right-click = brightness menu (0.0-1.0 in 0.1 steps). The
// brightness scales the whole picture; 1.0 is the unscaled render
// and the default 0.5 is dimmer, to sit behind the Human68k screen
// as a moving wallpaper without competing with it.
// A future serial link (X68000 side) is expected to drive the view
// parameters in struct ViewState from outside; keep them together.
//
// Options: --speed N (rotation speed multiplier, default 1),
//          --size WxH (default 960x720, 4:3 like the X68000 screen
//          it backs), --still (no rotation),
//          --spin0 DEG (initial rotation; 140 shows Europe at night),
//          --brightness N (0.0-1.0, default 0.5).

#ifdef _WIN32
#define NOMINMAX
#include <windows.h>  // for CALLBACK, which <GL/glu.h> needs on Windows
#endif
#include <GLFW/glfw3.h>
#ifdef __APPLE__
#include <OpenGL/glu.h>
#else
#include <GL/glu.h>
#endif

// The Windows SDK <GL/gl.h> stops at OpenGL 1.1; supply the two
// post-1.1 constants used below (values fixed by the GL spec).
#ifndef GL_CLAMP_TO_EDGE
#define GL_CLAMP_TO_EDGE 0x812F
#endif
#ifndef GL_TEXTURE_MAX_LOD
#define GL_TEXTURE_MAX_LOD 0x813B
#endif

#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

#define STB_IMAGE_IMPLEMENTATION
#include "stb_image.h"

#ifndef GL_TEXTURE_MAX_ANISOTROPY_EXT
#define GL_TEXTURE_MAX_ANISOTROPY_EXT 0x84FE
#endif

namespace {

const double kPi = 3.14159265358979323846;

// Everything an external controller (keyboard today, a serial link
// tomorrow) is allowed to steer.
struct ViewState {
    double spinDeg = -140.0;   // earth rotation; -140 puts Japan in front
    double cloudDeg = -140.0;
    double lonOffset = 0.0;    // drag orbit
    double latOffset = 0.0;
    double camDist = 3.3;
    bool paused = false;
    bool showStars = true;
    bool showClouds = true;
    bool showAtmo = true;
    double brightness = 0.5;   // 1.0 = unscaled render
};

ViewState g_view;
double g_speed = 1.0;
bool g_still = false;
bool g_dragging = false;
double g_lastX = 0.0, g_lastY = 0.0;
double g_cursorX = 0.0, g_cursorY = 0.0;
int g_winW = 960, g_winH = 720;   // window (not framebuffer) size
bool g_menuOpen = false;
double g_menuX = 0.0, g_menuY = 0.0;  // menu top-left, window coords

GLuint g_texDay = 0, g_texNight = 0, g_texSpec = 0, g_texCloud = 0;
GLuint g_texGlow = 0, g_texHalo = 0;

struct Sphere {
    std::vector<float> pos;     // 3 per vertex
    std::vector<float> nrm;     // 3 per vertex
    std::vector<float> uv;      // 2 per vertex
    std::vector<unsigned int> idx;
};

Sphere makeSphere(int sectors, int stacks) {
    Sphere s;
    for (int st = 0; st <= stacks; ++st) {
        double v = static_cast<double>(st) / stacks;      // 0 top .. 1 bottom
        double lat = (0.5 - v) * kPi;                     // +90 .. -90 deg
        double cl = std::cos(lat), sl = std::sin(lat);
        for (int se = 0; se <= sectors; ++se) {
            double u = static_cast<double>(se) / sectors; // 0 .. 1
            double lon = (u - 0.5) * 2.0 * kPi;
            double x = cl * std::sin(lon);
            double y = sl;
            double z = cl * std::cos(lon);
            s.pos.push_back(static_cast<float>(x));
            s.pos.push_back(static_cast<float>(y));
            s.pos.push_back(static_cast<float>(z));
            s.nrm.push_back(static_cast<float>(x));
            s.nrm.push_back(static_cast<float>(y));
            s.nrm.push_back(static_cast<float>(z));
            s.uv.push_back(static_cast<float>(u));
            s.uv.push_back(static_cast<float>(1.0 - v));
        }
    }
    for (int st = 0; st < stacks; ++st) {
        for (int se = 0; se < sectors; ++se) {
            unsigned int a = st * (sectors + 1) + se;
            unsigned int b = a + sectors + 1;
            s.idx.push_back(a);
            s.idx.push_back(b);
            s.idx.push_back(a + 1);
            s.idx.push_back(b);
            s.idx.push_back(b + 1);
            s.idx.push_back(a + 1);
        }
    }
    return s;
}

Sphere g_earth;   // dense: smooth per-vertex terminator
Sphere g_atmo;    // coarse: per-vertex rim colours

void drawSphere(const Sphere& s, float radius) {
    glPushMatrix();
    glScalef(radius, radius, radius);
    glEnableClientState(GL_VERTEX_ARRAY);
    glEnableClientState(GL_NORMAL_ARRAY);
    glEnableClientState(GL_TEXTURE_COORD_ARRAY);
    glVertexPointer(3, GL_FLOAT, 0, s.pos.data());
    glNormalPointer(GL_FLOAT, 0, s.nrm.data());
    glTexCoordPointer(2, GL_FLOAT, 0, s.uv.data());
    glDrawElements(GL_TRIANGLES, static_cast<GLsizei>(s.idx.size()),
                   GL_UNSIGNED_INT, s.idx.data());
    glDisableClientState(GL_VERTEX_ARRAY);
    glDisableClientState(GL_NORMAL_ARRAY);
    glDisableClientState(GL_TEXTURE_COORD_ARRAY);
    glPopMatrix();
}

std::string findAsset(const std::string& exeDir, const char* name) {
    const std::string candidates[] = {
        exeDir + "/assets/" + name,
        std::string("assets/") + name,
        std::string("tools/assets/") + name,
    };
    for (const std::string& p : candidates) {
        FILE* f = std::fopen(p.c_str(), "rb");
        if (f) {
            std::fclose(f);
            return p;
        }
    }
    return "";
}

GLuint loadTexture(const std::string& path, bool srgbLike) {
    (void)srgbLike;
    int w = 0, h = 0, comp = 0;
    stbi_set_flip_vertically_on_load(1);
    unsigned char* data = stbi_load(path.c_str(), &w, &h, &comp, 3);
    if (!data) {
        std::fprintf(stderr, "demo_earth: cannot load %s\n", path.c_str());
        return 0;
    }
    GLuint tex = 0;
    glGenTextures(1, &tex);
    glBindTexture(GL_TEXTURE_2D, tex);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_REPEAT);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER,
                    GL_LINEAR_MIPMAP_LINEAR);
    GLfloat aniso = 1.0f;
    glGetFloatv(GL_TEXTURE_MAX_ANISOTROPY_EXT, &aniso);
    if (aniso > 8.0f) aniso = 8.0f;
    glTexParameterf(GL_TEXTURE_2D, GL_TEXTURE_MAX_ANISOTROPY_EXT, aniso);
    gluBuild2DMipmaps(GL_TEXTURE_2D, GL_RGB, w, h, GL_RGB,
                      GL_UNSIGNED_BYTE, data);
    stbi_image_free(data);
    return tex;
}

// Ocean mask derived from the day map: deep blue water reflects the
// sun, land and ice do not.  Stored as white RGB with the mask in the
// alpha channel; the glint pass (see render()) uses a specular-only
// material and SRC_ALPHA blending, so the highlight lands on water
// only.
GLuint makeSpecularFromDay(const std::string& path) {
    int w = 0, h = 0, comp = 0;
    stbi_set_flip_vertically_on_load(1);
    unsigned char* data = stbi_load(path.c_str(), &w, &h, &comp, 3);
    if (!data) return 0;
    std::vector<unsigned char> spec(static_cast<size_t>(w) * h * 4);
    for (size_t i = 0; i < static_cast<size_t>(w) * h; ++i) {
        int r = data[i * 3 + 0], b = data[i * 3 + 2];
        int ocean = (b - r - 10) * 2;             // blue dominance
        if (ocean < 0) ocean = 0;
        if (ocean > 235) ocean = 235;
        spec[i * 4 + 0] = 255;
        spec[i * 4 + 1] = 255;
        spec[i * 4 + 2] = 255;
        spec[i * 4 + 3] = static_cast<unsigned char>(ocean);
    }
    GLuint tex = 0;
    glGenTextures(1, &tex);
    glBindTexture(GL_TEXTURE_2D, tex);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_REPEAT);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER,
                    GL_LINEAR_MIPMAP_LINEAR);
    gluBuild2DMipmaps(GL_TEXTURE_2D, GL_RGBA, w, h, GL_RGBA,
                      GL_UNSIGNED_BYTE, spec.data());
    stbi_image_free(data);
    return tex;
}

// Night lights texture: city lights are 1-2 px features in the
// source map, and mip averaging at demo scale washes them out
// almost completely.  Dilate them (3x3 max filter) and boost the
// gain before upload, and cap the mip level, so the clusters keep
// their energy when minified.
GLuint makeNightTexture(const std::string& path) {
    int w = 0, h = 0, comp = 0;
    stbi_set_flip_vertically_on_load(1);
    unsigned char* data = stbi_load(path.c_str(), &w, &h, &comp, 3);
    if (!data) return 0;
    std::vector<unsigned char> out(static_cast<size_t>(w) * h * 3);
    for (int y = 0; y < h; ++y) {
        for (int x = 0; x < w; ++x) {
            int mx[3] = {0, 0, 0};
            for (int dy = -1; dy <= 1; ++dy) {
                int yy = y + dy;
                if (yy < 0 || yy >= h) continue;
                for (int dx = -1; dx <= 1; ++dx) {
                    int xx = (x + dx + w) % w;
                    const unsigned char* p =
                        &data[(static_cast<size_t>(yy) * w + xx) * 3];
                    for (int c = 0; c < 3; ++c)
                        if (p[c] > mx[c]) mx[c] = p[c];
                }
            }
            unsigned char* q = &out[(static_cast<size_t>(y) * w + x) * 3];
            for (int c = 0; c < 3; ++c) {
                int v = static_cast<int>(mx[c] * 1.55f);
                q[c] = static_cast<unsigned char>(v > 255 ? 255 : v);
            }
        }
    }
    GLuint tex = 0;
    glGenTextures(1, &tex);
    glBindTexture(GL_TEXTURE_2D, tex);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_REPEAT);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER,
                    GL_LINEAR_MIPMAP_LINEAR);
    glTexParameterf(GL_TEXTURE_2D, GL_TEXTURE_MAX_LOD, 2.0f);
    gluBuild2DMipmaps(GL_TEXTURE_2D, GL_RGB, w, h, GL_RGB,
                      GL_UNSIGNED_BYTE, out.data());
    stbi_image_free(data);
    return tex;
}

GLuint makeCloudTexture(const std::string& path) {
    int w = 0, h = 0, comp = 0;
    stbi_set_flip_vertically_on_load(1);
    unsigned char* data = stbi_load(path.c_str(), &w, &h, &comp, 3);
    if (!data) return 0;
    std::vector<unsigned char> rgba(static_cast<size_t>(w) * h * 4);
    for (size_t i = 0; i < static_cast<size_t>(w) * h; ++i) {
        int lum = (data[i * 3 + 0] + data[i * 3 + 1] + data[i * 3 + 2]) / 3;
        // Cut the map's background haze, keep the cloud shapes.
        double a = (lum - 42) / (255.0 - 42.0);
        if (a < 0) a = 0;
        a = std::pow(a, 1.35) * 0.92;
        rgba[i * 4 + 0] = 255;
        rgba[i * 4 + 1] = 255;
        rgba[i * 4 + 2] = 255;
        rgba[i * 4 + 3] = static_cast<unsigned char>(a * 255);
    }
    GLuint tex = 0;
    glGenTextures(1, &tex);
    glBindTexture(GL_TEXTURE_2D, tex);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_REPEAT);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER,
                    GL_LINEAR_MIPMAP_LINEAR);
    gluBuild2DMipmaps(GL_TEXTURE_2D, GL_RGBA, w, h, GL_RGBA,
                      GL_UNSIGNED_BYTE, rgba.data());
    stbi_image_free(data);
    return tex;
}

// Radial glow sprite (sun / bright stars), generated procedurally.
GLuint makeGlowTexture() {
    const int N = 256;
    std::vector<unsigned char> img(N * N * 4);
    for (int y = 0; y < N; ++y) {
        for (int x = 0; x < N; ++x) {
            double dx = (x - N / 2) / (N / 2.0);
            double dy = (y - N / 2) / (N / 2.0);
            double r = std::sqrt(dx * dx + dy * dy);
            double a = std::pow(std::max(0.0, 1.0 - r), 2.4);
            a += 0.9 * std::pow(std::max(0.0, 1.0 - r * 3.2), 2.0);
            if (a > 1.0) a = 1.0;
            size_t i = (static_cast<size_t>(y) * N + x) * 4;
            img[i + 0] = 255;
            img[i + 1] = 246;
            img[i + 2] = 224;
            img[i + 3] = static_cast<unsigned char>(a * 255);
        }
    }
    GLuint tex = 0;
    glGenTextures(1, &tex);
    glBindTexture(GL_TEXTURE_2D, tex);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, N, N, 0, GL_RGBA,
                 GL_UNSIGNED_BYTE, img.data());
    return tex;
}

// Atmosphere halo billboard: colour is premultiplied (additive
// blending), alpha peaks just outside the earth's limb (rho = 1)
// and fades to zero at rho = 1.65.
GLuint makeHaloTexture() {
    const int N = 512;
    const double kHalf = 1.65;   // billboard half-size in earth radii
    std::vector<unsigned char> img(N * N * 4);
    for (int y = 0; y < N; ++y) {
        for (int x = 0; x < N; ++x) {
            double dx = (x - N / 2) / (N / 2.0) * kHalf;
            double dy = (y - N / 2) / (N / 2.0) * kHalf;
            double rho = std::sqrt(dx * dx + dy * dy);
            double a;
            if (rho < 1.0) {
                a = 0.30 * std::pow(rho, 10.0);   // mostly hidden by earth
            } else {
                a = 0.42 * std::pow((kHalf - rho) / (kHalf - 1.0), 1.7);
            }
            size_t i = (static_cast<size_t>(y) * N + x) * 4;
            img[i + 0] = static_cast<unsigned char>(0.36 * a * 255);
            img[i + 1] = static_cast<unsigned char>(0.57 * a * 255);
            img[i + 2] = static_cast<unsigned char>(1.00 * a * 255);
            img[i + 3] = 255;
        }
    }
    GLuint tex = 0;
    glGenTextures(1, &tex);
    glBindTexture(GL_TEXTURE_2D, tex);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, N, N, 0, GL_RGBA,
                 GL_UNSIGNED_BYTE, img.data());
    return tex;
}

struct Star {
    float x, y, z;
    float r, g, b;
    float size;
};
std::vector<Star> g_stars;
std::vector<Star> g_brightStars;   // drawn as glow sprites

void makeStars() {
    std::srand(20261127);
    for (int i = 0; i < 1500; ++i) {
        double u = std::rand() / static_cast<double>(RAND_MAX) * 2 - 1;
        double th = std::rand() / static_cast<double>(RAND_MAX) * 2 * kPi;
        double s = std::sqrt(1 - u * u);
        Star st;
        const double R = 130.0;
        st.x = static_cast<float>(R * s * std::cos(th));
        st.y = static_cast<float>(R * u);
        st.z = static_cast<float>(R * s * std::sin(th));
        double t = std::rand() / static_cast<double>(RAND_MAX);
        float cr = 1.0f, cg = 1.0f, cb = 1.0f;
        if (t < 0.25) { cr = 0.78f; cg = 0.87f; cb = 1.0f; }
        else if (t < 0.45) { cr = 1.0f; cg = 0.90f; cb = 0.76f; }
        float bright = 0.30f + 0.70f * static_cast<float>(
            std::pow(std::rand() / static_cast<double>(RAND_MAX), 2.2));
        st.r = cr * bright; st.g = cg * bright; st.b = cb * bright;
        st.size = (std::rand() % 5 == 0) ? 2.0f : 1.0f;
        g_stars.push_back(st);
        if (i % 60 == 0) g_brightStars.push_back(st);
    }
}

void drawBillboard(double cx, double cy, double cz, double half,
                   GLuint tex, float tintR, float tintG, float tintB) {
    glBindTexture(GL_TEXTURE_2D, tex);
    glColor4f(tintR, tintG, tintB, 1.0f);
    glBegin(GL_QUADS);
    glTexCoord2f(0, 0); glVertex3d(cx - half, cy - half, cz);
    glTexCoord2f(1, 0); glVertex3d(cx + half, cy - half, cz);
    glTexCoord2f(1, 1); glVertex3d(cx + half, cy + half, cz);
    glTexCoord2f(0, 1); glVertex3d(cx - half, cy + half, cz);
    glEnd();
}

// Direction from the earth towards the sun (world space).  Mostly
// side-on: with the sun behind the viewer the midnight point hides
// behind the planet and the night crescent stays nearly black, so
// the sun sits well to the left to give a half-phase earth whose
// night half shows the city lights.  LIGHT0's diffuse is raised to
// compensate for the oblique light at disc centre.
const double kSunDir[3] = {-0.88, 0.25, 0.40};

void setMaterial(const float* diffuse, const float* ambient,
                 const float* specular, float shininess) {
    glMaterialfv(GL_FRONT, GL_DIFFUSE, diffuse);
    glMaterialfv(GL_FRONT, GL_AMBIENT, ambient);
    glMaterialfv(GL_FRONT, GL_SPECULAR, specular);
    glMaterialf(GL_FRONT, GL_SHININESS, shininess);
    const float black[4] = {0, 0, 0, 1};
    glMaterialfv(GL_FRONT, GL_EMISSION, black);
}

// --- brightness menu -------------------------------------------------
// A tiny 5x7 bitmap font (digits, '.', and the letters of
// "BRIGHTNESS") so the right-click menu needs no font machinery.
const unsigned char* glyphFor(char c) {
    static const unsigned char digits[10][7] = {
        {0x0E,0x11,0x13,0x15,0x19,0x11,0x0E},  // 0
        {0x04,0x0C,0x04,0x04,0x04,0x04,0x0E},  // 1
        {0x0E,0x11,0x01,0x02,0x04,0x08,0x1F},  // 2
        {0x1F,0x02,0x04,0x02,0x01,0x11,0x0E},  // 3
        {0x02,0x06,0x0A,0x12,0x1F,0x02,0x02},  // 4
        {0x1F,0x10,0x1E,0x01,0x01,0x11,0x0E},  // 5
        {0x06,0x08,0x10,0x1E,0x11,0x11,0x0E},  // 6
        {0x1F,0x01,0x02,0x04,0x08,0x08,0x08},  // 7
        {0x0E,0x11,0x11,0x0E,0x11,0x11,0x0E},  // 8
        {0x0E,0x11,0x11,0x0F,0x01,0x02,0x0C},  // 9
    };
    static const unsigned char dot[7] =
        {0x00,0x00,0x00,0x00,0x00,0x0C,0x0C};
    static const unsigned char letters[][7] = {
        {0x1E,0x11,0x11,0x1E,0x11,0x11,0x1E},  // B
        {0x1E,0x11,0x11,0x1E,0x14,0x12,0x11},  // R
        {0x0E,0x04,0x04,0x04,0x04,0x04,0x0E},  // I
        {0x0E,0x11,0x10,0x17,0x11,0x11,0x0F},  // G
        {0x11,0x11,0x11,0x1F,0x11,0x11,0x11},  // H
        {0x1F,0x04,0x04,0x04,0x04,0x04,0x04},  // T
        {0x11,0x19,0x15,0x13,0x11,0x11,0x11},  // N
        {0x1F,0x10,0x10,0x1E,0x10,0x10,0x1F},  // E
        {0x0F,0x10,0x10,0x0E,0x01,0x01,0x1E},  // S
    };
    if (c >= '0' && c <= '9') return digits[c - '0'];
    if (c == '.') return dot;
    const char* order = "BRIGHTNES";
    for (int i = 0; order[i]; ++i)
        if (order[i] == c) return letters[i];
    return dot;
}

void drawText(double x, double y, const char* text, double scale) {
    glBegin(GL_QUADS);
    for (const char* p = text; *p; ++p, x += 6.0 * scale) {
        const unsigned char* g = glyphFor(*p);
        for (int row = 0; row < 7; ++row)
            for (int col = 0; col < 5; ++col)
                if (g[row] & (0x10 >> col)) {
                    double px = x + col * scale, py = y + row * scale;
                    glVertex2d(px, py);
                    glVertex2d(px + scale, py);
                    glVertex2d(px + scale, py + scale);
                    glVertex2d(px, py + scale);
                }
    }
    glEnd();
}

const double kMenuW = 176.0, kMenuTitleH = 32.0, kMenuItemH = 28.0;
const int kMenuItems = 11;  // 1.0, 0.9, ..., 0.0

double menuHeight() { return kMenuTitleH + kMenuItems * kMenuItemH + 6.0; }
double menuItemValue(int i) { return 1.0 - 0.1 * i; }

// Item index under (x, y) in window coords, or -1.
int menuItemAt(double x, double y) {
    if (!g_menuOpen) return -1;
    if (x < g_menuX || x >= g_menuX + kMenuW) return -1;
    double rel = y - g_menuY - kMenuTitleH;
    if (rel < 0) return -1;
    int i = static_cast<int>(rel / kMenuItemH);
    return (i < kMenuItems) ? i : -1;
}

void quad2d(double x, double y, double w, double h) {
    glBegin(GL_QUADS);
    glVertex2d(x, y);
    glVertex2d(x + w, y);
    glVertex2d(x + w, y + h);
    glVertex2d(x, y + h);
    glEnd();
}

// Dim the finished scene to g_view.brightness, then draw the
// brightness menu (undimmed) on top. Window-coordinate ortho.
void drawOverlay() {
    glMatrixMode(GL_PROJECTION);
    glLoadIdentity();
    glOrtho(0, g_winW, g_winH, 0, -1, 1);
    glMatrixMode(GL_MODELVIEW);
    glLoadIdentity();
    glDisable(GL_DEPTH_TEST);
    glDisable(GL_LIGHTING);
    glDisable(GL_TEXTURE_2D);
    glEnable(GL_BLEND);
    glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);

    if (g_view.brightness < 1.0) {
        glColor4d(0, 0, 0, 1.0 - g_view.brightness);
        quad2d(0, 0, g_winW, g_winH);
    }

    if (g_menuOpen) {
        double mh = menuHeight();
        glColor4d(0.09, 0.11, 0.17, 0.94);
        quad2d(g_menuX, g_menuY, kMenuW, mh);
        glColor4d(0.45, 0.55, 0.75, 1.0);
        glBegin(GL_LINE_LOOP);
        glVertex2d(g_menuX, g_menuY);
        glVertex2d(g_menuX + kMenuW, g_menuY);
        glVertex2d(g_menuX + kMenuW, g_menuY + mh);
        glVertex2d(g_menuX, g_menuY + mh);
        glEnd();
        glColor4d(0.65, 0.75, 0.95, 1.0);
        drawText(g_menuX + 16, g_menuY + 9, "BRIGHTNESS", 2.0);
        int hover = menuItemAt(g_cursorX, g_cursorY);
        for (int i = 0; i < kMenuItems; ++i) {
            double iy = g_menuY + kMenuTitleH + i * kMenuItemH;
            if (i == hover) {
                glColor4d(0.20, 0.35, 0.65, 1.0);
                quad2d(g_menuX + 3, iy, kMenuW - 6, kMenuItemH);
            }
            double v = menuItemValue(i);
            bool current = std::fabs(g_view.brightness - v) < 0.051;
            if (current) {  // dot marking the current value
                glColor4d(1.0, 0.85, 0.35, 1.0);
                quad2d(g_menuX + 14, iy + kMenuItemH / 2 - 3, 6, 6);
            }
            char label[8];
            std::snprintf(label, sizeof(label), "%.1f", v);
            glColor4d(1, 1, 1, 1);
            drawText(g_menuX + 34, iy + 7, label, 2.0);
            // A bar showing the level, next to the number.
            glColor4d(0.35, 0.45, 0.65, 1.0);
            quad2d(g_menuX + 84, iy + kMenuItemH / 2 - 3, 76, 6);
            glColor4d(0.85, 0.90, 1.0, 1.0);
            quad2d(g_menuX + 84, iy + kMenuItemH / 2 - 3, 76 * v, 6);
        }
    }
    glDisable(GL_BLEND);
    glEnable(GL_DEPTH_TEST);
    glColor4f(1, 1, 1, 1);
}

void render(int width, int height) {
    glViewport(0, 0, width, height);
    glClearColor(0.0f, 0.0f, 0.0f, 1.0f);
    glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);

    glMatrixMode(GL_PROJECTION);
    glLoadIdentity();
    gluPerspective(38.0, width / static_cast<double>(height), 0.1, 400.0);
    glMatrixMode(GL_MODELVIEW);
    glLoadIdentity();
    gluLookAt(0, 0, g_view.camDist, 0, 0, 0, 0, 1, 0);

    // Lights are directional and fixed in world (= eye) space.
    float sunPos[4] = {static_cast<float>(kSunDir[0]),
                       static_cast<float>(kSunDir[1]),
                       static_cast<float>(kSunDir[2]), 0.0f};
    float antiPos[4] = {-sunPos[0], -sunPos[1], -sunPos[2], 0.0f};
    glLightfv(GL_LIGHT0, GL_POSITION, sunPos);
    glLightfv(GL_LIGHT1, GL_POSITION, antiPos);

    // --- stars -----------------------------------------------------
    if (g_view.showStars) {
        glDisable(GL_LIGHTING);
        glDisable(GL_TEXTURE_2D);
        glDepthMask(GL_FALSE);
        glDisable(GL_DEPTH_TEST);
        for (float sz : {1.0f, 2.0f}) {
            glPointSize(sz);
            glBegin(GL_POINTS);
            for (const Star& st : g_stars) {
                if (st.size != sz) continue;
                glColor3f(st.r, st.g, st.b);
                glVertex3f(st.x, st.y, st.z);
            }
            glEnd();
        }
        // Bright stars get a soft glow sprite.
        glEnable(GL_TEXTURE_2D);
        glEnable(GL_BLEND);
        glBlendFunc(GL_SRC_ALPHA, GL_ONE);
        for (const Star& st : g_brightStars) {
            drawBillboard(st.x, st.y, st.z, 2.6, g_texGlow,
                          st.r, st.g, st.b);
        }
        glDisable(GL_BLEND);
        glEnable(GL_DEPTH_TEST);
        glDepthMask(GL_TRUE);
    }

    // (No sun sprite: the sun sits behind the viewer, lighting the
    // globe; a visible disc would need it inside the frustum, which
    // would flatten the terminator.  The lit limb sells it.)

    // --- earth orientation ------------------------------------------
    // Axial tilt, then spin, then the user's drag orbit.
    glPushMatrix();
    glRotatef(static_cast<float>(g_view.latOffset), 1, 0, 0);
    glRotatef(static_cast<float>(g_view.lonOffset), 0, 1, 0);
    glRotatef(-23.4f, 0, 0, 1);

    // Night pass: city lights, lit by the anti-sun light only.
    {
        glEnable(GL_LIGHTING);
        glDisable(GL_LIGHT0);
        glEnable(GL_LIGHT1);
        glEnable(GL_TEXTURE_2D);
        glBindTexture(GL_TEXTURE_2D, g_texNight);
        const float dif[4] = {1.45f, 1.32f, 1.06f, 1.0f};  // warm lights
        const float amb[4] = {0, 0, 0, 1};
        const float spc[4] = {0, 0, 0, 1};
        setMaterial(dif, amb, spc, 1.0f);
        // Floor lift: without it the darkest night ocean sums to
        // exactly (0,0,0), and a chroma-key compositor (super-imposer
        // with key 000000) punches holes in the planet.  A whisper of
        // emission keeps every sphere pixel off pure black; the space
        // background stays (0,0,0) and still keys out.
        const float emi[4] = {0.008f, 0.012f, 0.024f, 1.0f};
        glMaterialfv(GL_FRONT, GL_EMISSION, emi);
        glPushMatrix();
        glRotatef(static_cast<float>(g_view.spinDeg), 0, 1, 0);
        drawSphere(g_earth, 1.000f);
        glPopMatrix();
        glDisable(GL_LIGHT1);
        glEnable(GL_LIGHT0);
    }

    // Day pass: additively over the night pass.
    {
        glEnable(GL_BLEND);
        glBlendFunc(GL_ONE, GL_ONE);
        glDepthMask(GL_FALSE);
        glBindTexture(GL_TEXTURE_2D, g_texDay);
        const float dif[4] = {1.0f, 1.0f, 1.0f, 1.0f};
        const float amb[4] = {0.045f, 0.045f, 0.045f, 1.0f};
        const float spc[4] = {0.10f, 0.11f, 0.12f, 1.0f};
        setMaterial(dif, amb, spc, 16.0f);
        glPushMatrix();
        glRotatef(static_cast<float>(g_view.spinDeg), 0, 1, 0);
        drawSphere(g_earth, 1.0015f);
        glPopMatrix();
        glDepthMask(GL_TRUE);
        glDisable(GL_BLEND);
    }

    // Ocean glint pass: specular-only material (diffuse black), the
    // ocean mask rides in the texture alpha and SRC_ALPHA blending
    // applies the highlight to water only.
    {
        glEnable(GL_BLEND);
        glBlendFunc(GL_SRC_ALPHA, GL_ONE);
        glDepthMask(GL_FALSE);
        glBindTexture(GL_TEXTURE_2D, g_texSpec);
        const float dif[4] = {0, 0, 0, 1};
        const float amb[4] = {0, 0, 0, 1};
        const float spc[4] = {0.95f, 0.99f, 1.05f, 1.0f};
        setMaterial(dif, amb, spc, 46.0f);
        glPushMatrix();
        glRotatef(static_cast<float>(g_view.spinDeg), 0, 1, 0);
        drawSphere(g_earth, 1.0025f);
        glPopMatrix();
        glDepthMask(GL_TRUE);
        glDisable(GL_BLEND);
    }

    // Clouds: their own, slightly faster spin.
    if (g_view.showClouds) {
        glEnable(GL_BLEND);
        glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
        glDepthMask(GL_FALSE);
        glBindTexture(GL_TEXTURE_2D, g_texCloud);
        const float dif[4] = {1.0f, 1.0f, 1.0f, 1.0f};
        const float amb[4] = {0.05f, 0.05f, 0.06f, 1.0f};
        const float spc[4] = {0, 0, 0, 1};
        setMaterial(dif, amb, spc, 1.0f);
        glPushMatrix();
        glRotatef(static_cast<float>(g_view.cloudDeg), 0, 1, 0);
        drawSphere(g_earth, 1.009f);
        glPopMatrix();
        glDepthMask(GL_TRUE);
        glDisable(GL_BLEND);
    }
    glPopMatrix();   // earth orientation

    // --- atmosphere --------------------------------------------------
    if (g_view.showAtmo) {
        glDisable(GL_LIGHTING);
        glEnable(GL_BLEND);
        glBlendFunc(GL_ONE, GL_ONE);
        glDepthMask(GL_FALSE);

        // Outer halo billboard (does not rotate with the earth).
        glEnable(GL_TEXTURE_2D);
        drawBillboard(0, 0, 0, 1.65, g_texHalo, 1.0f, 1.0f, 1.0f);

        // Limb rim: per-vertex colours, bright where the surface is
        // edge-on to the camera, weighted towards the day side.
        glDisable(GL_TEXTURE_2D);
        const Sphere& s = g_atmo;
        std::vector<float> col(s.pos.size() / 3 * 4);
        double cam[3] = {0, 0, g_view.camDist};
        double sl = std::sqrt(kSunDir[0] * kSunDir[0] +
                              kSunDir[1] * kSunDir[1] +
                              kSunDir[2] * kSunDir[2]);
        double sd[3] = {kSunDir[0] / sl, kSunDir[1] / sl, kSunDir[2] / sl};
        for (size_t i = 0; i < s.pos.size() / 3; ++i) {
            double px = s.pos[i * 3], py = s.pos[i * 3 + 1],
                   pz = s.pos[i * 3 + 2];
            double vx = cam[0] - px, vy = cam[1] - py, vz = cam[2] - pz;
            double vl = std::sqrt(vx * vx + vy * vy + vz * vz);
            double facing = std::fabs((px * vx + py * vy + pz * vz) / vl);
            double rim = std::pow(std::max(0.0, 1.0 - facing), 3.0);
            double day = 0.22 + 0.78 * std::max(0.0, px * sd[0] +
                                                     py * sd[1] +
                                                     pz * sd[2]);
            double a = rim * day * 0.85;
            col[i * 4 + 0] = static_cast<float>(0.36 * a);
            col[i * 4 + 1] = static_cast<float>(0.57 * a);
            col[i * 4 + 2] = static_cast<float>(1.00 * a);
            col[i * 4 + 3] = 1.0f;
        }
        glEnableClientState(GL_VERTEX_ARRAY);
        glEnableClientState(GL_COLOR_ARRAY);
        glVertexPointer(3, GL_FLOAT, 0, s.pos.data());
        glColorPointer(4, GL_FLOAT, 0, col.data());
        glPushMatrix();
        glScalef(1.012f, 1.012f, 1.012f);
        glDrawElements(GL_TRIANGLES, static_cast<GLsizei>(s.idx.size()),
                       GL_UNSIGNED_INT, s.idx.data());
        glPopMatrix();
        glDisableClientState(GL_VERTEX_ARRAY);
        glDisableClientState(GL_COLOR_ARRAY);

        glDepthMask(GL_TRUE);
        glDisable(GL_BLEND);
    }
    glColor4f(1, 1, 1, 1);
    drawOverlay();
}

void onKey(GLFWwindow* win, int key, int, int action, int) {
    if (action != GLFW_PRESS) return;
    switch (key) {
        case GLFW_KEY_ESCAPE:
            if (g_menuOpen) g_menuOpen = false;
            else glfwSetWindowShouldClose(win, 1);
            break;
        case GLFW_KEY_SPACE: g_view.paused = !g_view.paused; break;
        case GLFW_KEY_1: g_view.showStars = !g_view.showStars; break;
        case GLFW_KEY_2: g_view.showClouds = !g_view.showClouds; break;
        case GLFW_KEY_3: g_view.showAtmo = !g_view.showAtmo; break;
        case GLFW_KEY_R:
            g_view.lonOffset = 0.0;
            g_view.latOffset = 0.0;
            g_view.camDist = 3.3;
            break;
        default: break;
    }
}

void onMouseButton(GLFWwindow* win, int button, int action, int) {
    double x = 0, y = 0;
    glfwGetCursorPos(win, &x, &y);
    if (button == GLFW_MOUSE_BUTTON_RIGHT && action == GLFW_PRESS) {
        // Open (or move) the brightness menu, kept inside the window.
        g_menuX = x;
        g_menuY = y;
        if (g_menuX + kMenuW > g_winW) g_menuX = g_winW - kMenuW;
        if (g_menuY + menuHeight() > g_winH)
            g_menuY = g_winH - menuHeight();
        if (g_menuX < 0) g_menuX = 0;
        if (g_menuY < 0) g_menuY = 0;
        g_menuOpen = true;
        return;
    }
    if (button != GLFW_MOUSE_BUTTON_LEFT) return;
    if (action == GLFW_PRESS && g_menuOpen) {
        int i = menuItemAt(x, y);
        if (i >= 0) g_view.brightness = menuItemValue(i);
        g_menuOpen = false;
        return;  // the click was for the menu, not a drag
    }
    g_dragging = (action == GLFW_PRESS);
    g_lastX = x;
    g_lastY = y;
}

void onCursor(GLFWwindow*, double x, double y) {
    g_cursorX = x;
    g_cursorY = y;
    if (g_dragging) {
        g_view.lonOffset += (x - g_lastX) * 0.25;
        g_view.latOffset += (y - g_lastY) * 0.25;
        if (g_view.latOffset > 60.0) g_view.latOffset = 60.0;
        if (g_view.latOffset < -60.0) g_view.latOffset = -60.0;
    }
    g_lastX = x;
    g_lastY = y;
}

void onScroll(GLFWwindow*, double, double yoff) {
    g_view.camDist *= (yoff > 0) ? 0.92 : 1.09;
    if (g_view.camDist < 2.3) g_view.camDist = 2.3;
    if (g_view.camDist > 6.0) g_view.camDist = 6.0;
}

}  // namespace

int main(int argc, char** argv) {
    int width = 960, height = 720;  // 4:3, matching the X68000 screen
    std::string exeDir;
    if (argc > 0) {
        const char* slash = std::strrchr(argv[0], '/');
        if (slash) exeDir.assign(argv[0],
                                 static_cast<size_t>(slash - argv[0]));
        else exeDir = ".";
    }
    for (int i = 1; i < argc; ++i) {
        if (std::strcmp(argv[i], "--speed") == 0 && i + 1 < argc) {
            g_speed = std::atof(argv[++i]);
        } else if (std::strcmp(argv[i], "--size") == 0 && i + 1 < argc) {
            std::sscanf(argv[++i], "%dx%d", &width, &height);
        } else if (std::strcmp(argv[i], "--still") == 0) {
            g_still = true;
        } else if (std::strcmp(argv[i], "--spin0") == 0 && i + 1 < argc) {
            g_view.spinDeg = g_view.cloudDeg = std::atof(argv[++i]);
        } else if (std::strcmp(argv[i], "--brightness") == 0 &&
                   i + 1 < argc) {
            g_view.brightness = std::atof(argv[++i]);
            if (g_view.brightness < 0.0) g_view.brightness = 0.0;
            if (g_view.brightness > 1.0) g_view.brightness = 1.0;
        }
    }

    if (!glfwInit()) {
        std::fprintf(stderr, "demo_earth: glfwInit failed\n");
        return 1;
    }
    GLFWwindow* win = glfwCreateWindow(width, height, "EARTH (demo)",
                                       nullptr, nullptr);
    if (!win) {
        std::fprintf(stderr, "demo_earth: cannot create window\n");
        glfwTerminate();
        return 1;
    }
    glfwMakeContextCurrent(win);
    glfwSwapInterval(1);
    glfwSetKeyCallback(win, onKey);
    glfwSetMouseButtonCallback(win, onMouseButton);
    glfwSetCursorPosCallback(win, onCursor);
    glfwSetScrollCallback(win, onScroll);

    glEnable(GL_DEPTH_TEST);
    glShadeModel(GL_SMOOTH);
    // Global ambient stays black; each pass sets its own terms.
    const float noAmbient[4] = {0, 0, 0, 1};
    glLightModelfv(GL_LIGHT_MODEL_AMBIENT, noAmbient);
    const float white[4] = {1, 1, 1, 1};
    const float sunBright[4] = {1.50f, 1.47f, 1.42f, 1.0f};
    glLightfv(GL_LIGHT0, GL_DIFFUSE, sunBright);
    glLightfv(GL_LIGHT0, GL_SPECULAR, white);
    glLightfv(GL_LIGHT0, GL_AMBIENT, noAmbient);
    glLightfv(GL_LIGHT1, GL_DIFFUSE, white);
    glLightfv(GL_LIGHT1, GL_AMBIENT, noAmbient);

    std::string dayPath = findAsset(exeDir, "earth_day.jpg");
    std::string nightPath = findAsset(exeDir, "earth_night.jpg");
    std::string cloudPath = findAsset(exeDir, "earth_clouds.jpg");
    if (dayPath.empty() || nightPath.empty() || cloudPath.empty()) {
        std::fprintf(stderr,
                     "demo_earth: earth textures not found "
                     "(looked in %s/assets, ./assets, ./tools/assets)\n",
                     exeDir.c_str());
        return 1;
    }
    g_texDay = loadTexture(dayPath, true);
    g_texNight = makeNightTexture(nightPath);
    g_texSpec = makeSpecularFromDay(dayPath);
    g_texCloud = makeCloudTexture(cloudPath);
    g_texGlow = makeGlowTexture();
    g_texHalo = makeHaloTexture();
    if (!g_texDay || !g_texNight || !g_texCloud) return 1;

    g_earth = makeSphere(128, 80);
    g_atmo = makeSphere(64, 48);
    makeStars();

    double last = glfwGetTime();
    while (!glfwWindowShouldClose(win)) {
        double now = glfwGetTime();
        double dt = now - last;
        last = now;
        if (!g_view.paused && !g_still) {
            // One full turn in about 210 seconds at --speed 1.
            g_view.spinDeg += dt * (360.0 / 210.0) * g_speed;
            g_view.cloudDeg += dt * (360.0 / 210.0) * g_speed * 1.22 +
                               dt * 0.12 * g_speed;
        }
        int w = 0, h = 0;
        glfwGetFramebufferSize(win, &w, &h);
        glfwGetWindowSize(win, &g_winW, &g_winH);
        if (w > 0 && h > 0) render(w, h);
        glfwSwapBuffers(win);
        glfwPollEvents();
    }
    glfwDestroyWindow(win);
    glfwTerminate();
    return 0;
}
