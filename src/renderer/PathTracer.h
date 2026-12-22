#pragma once
// Path tracing (Studio's Path Traced view, for key art and trailers), like Unreal's
// viewport path tracer: every pixel follows light through many bounces off the parts,
// mesh parts and terrain, adding one more sample each pass until the picture is clean.
// Soft sun shadows, coloured light bouncing off walls, glass, shiny metal, glowing Neon
// and lamps all come out of the same simple rule, so it looks the way light really does.
//
// All on the processor (no graphics card needed), so it works the same everywhere. It
// is slow on purpose: it's for still pictures, not for playing. Studio keeps calling
// work() each frame with a little time; the picture gets cleaner the longer you wait.
//
//   PathTracer pt;
//   pt.build(scene);                       // copy what's in the world now
//   pt.setCamera(view, proj, 640, 360);
//   while (pt.samples() < 64) pt.work(30.0f);
//   pt.image();                            // RGBA, top row first
#include <glm/glm.hpp>
#include <atomic>
#include <cstdint>
#include <memory>
#include <vector>

class Scene;
class Terrain;

class PathTracer {
public:
    PathTracer();
    ~PathTracer();

    // Copy the scene's parts, lights, sky and terrain (rendering then never touches the
    // scene, which can go on changing). Starts the picture again.
    void build(Scene& scene);
    // The camera and picture size. Starts the picture again if any of them changed.
    void setCamera(const glm::mat4& view, const glm::mat4& proj, int width, int height);
    void restart();                          // throw away the samples so far

    int  maxBounces = 5;                     // light bounces after the first hit (more: brighter corners, slower)
    float exposure = 1.0f;

    // Render for about `ms` milliseconds on all the processor's cores. Returns true when
    // the picture changed. One "sample" is one more ray for every pixel.
    bool work(float ms);
    int  samples() const { return m_samples; }
    int  width() const { return m_w; }
    int  height() const { return m_h; }
    size_t triangles() const;                // what's in it (for the window's status line)
    size_t parts() const;
    // The picture so far, tone-mapped (8-bit RGBA, top row first).
    const std::vector<uint8_t>& image();
    // The light reaching one pixel, averaged over the samples so far (linear, before tone mapping).
    glm::vec3 pixel(int x, int y) const;

    // A ray into the copied world (tests): what it hits first.
    struct Hit { float t = 0.0f; glm::vec3 n{0.0f}; int material = -1; bool terrain = false; };
    bool trace(const glm::vec3& from, const glm::vec3& dir, Hit& hit, float maxT = 1e30f) const;

    struct World;   // (PathTracer.cpp)
private:
    void renderRows(int y0, int y1);

    std::unique_ptr<World> m_world;
    glm::mat4 m_view{1.0f}, m_proj{1.0f}, m_invViewProj{1.0f};
    glm::vec3 m_eye{0.0f};
    int m_w = 0, m_h = 0;
    int m_samples = 0;
    int m_row = 0;                           // the next row of the pass being drawn
    std::vector<glm::vec3> m_sum;            // all samples added up, per pixel
    std::vector<uint8_t>   m_image;
    bool                   m_imageDirty = true;
};
