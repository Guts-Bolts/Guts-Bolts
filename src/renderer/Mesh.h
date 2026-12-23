#pragma once
#include "GL.h"
#include <glm/glm.hpp>
#include <algorithm>
#include <vector>

struct Vertex {
    glm::vec3 position;
    glm::vec3 normal;
    glm::vec2 uv;
    glm::vec4 color{1.0f};
    glm::vec4 tangent{1.0f, 0.0f, 0.0f, 1.0f};
};

// One copy's settings when many copies of a mesh are drawn at once (Mesh::drawInstanced).
struct InstanceData {
    glm::mat4 model;   // where it is (shader inputs 8-11)
    glm::vec4 color;   // rgb, alpha (12)
    glm::vec4 info;    // material id, selected (0/1), wet (0..1), a gib's or splat's seed (13)
    glm::vec4 extra{0.0f};   // a splat: look, dry, mark; a gib: skin colour, skin on (14)
};

class Mesh {
public:
    Mesh() = default;
    // `lods`: also make simpler copies for when it is small on the screen (MeshLod.h).
    // Only for meshes that stay as they are (not ones rebuilt every frame).
    Mesh(const std::vector<Vertex>& verts, const std::vector<uint32_t>& indices, bool lods = false);
    ~Mesh();

    Mesh(const Mesh&)            = delete;
    Mesh& operator=(const Mesh&) = delete;
    Mesh(Mesh&& o) noexcept;
    Mesh& operator=(Mesh&& o) noexcept;

    void draw() const;
    // Draw `count` copies at once (instancing): `perCopy` is a buffer of InstanceData,
    // one for each copy (shader inputs 8-13). See SceneRenderer's part drawing.
    // `first`: start at that copy in perCopy (several meshes' copies can share one buffer).
    void drawInstanced(GLuint perCopy, int count, int first = 0) const;
    // Replace the whole mesh (for shapes that change every frame, like waves).
    void update(const std::vector<Vertex>& verts, const std::vector<uint32_t>& indices);
    int  indexCount() const { return m_indexCount; }
    // Bytes it takes on the graphics card (all its detail levels too). Studio's stress test.
    size_t bytes() const { size_t b = m_vboBytes + m_eboBytes; for (const Mesh& l : m_lods) b += l.m_vboBytes + l.m_eboBytes; return b; }
    // Draws copies the graphics card listed itself (GpuCulling.h): how many and where they
    // start come from the record at `offset` in the bound GL_DRAW_INDIRECT_BUFFER, the
    // copies' settings from `perCopy`. Computers only.
    void drawIndirect(GLuint perCopy, size_t offset) const;
    // Goes up each time update() changes it (a cache that remembers a mesh by its
    // pointer can tell it was refilled in place).
    unsigned version() const { return m_version; }
    // An optional 4th value per corner (shader input 3), after update(). The
    // terrain uses it for how much of each ground is at each corner.
    void setExtra(const std::vector<glm::vec4>& extra);
    // No graphics at all (the game server program): meshes keep their size but
    // nothing goes to a graphics card.
    static inline bool headless = false;

    // Detail levels. The renderer sets `lod` to the level it wants (0 = full) just before
    // draw() / drawInstanced() and back to 0 after; a mesh without that level draws its
    // simplest one, or itself.
    static inline int lod = 0;
    static inline long trianglesDrawn = 0;   // counted while drawing (reset by the renderer each frame)
    int  lodCount() const { return (int)m_lods.size(); }
    int  lodIndexCount(int level) const { return level <= 0 || m_lods.empty() ? m_indexCount : m_lods[std::min(level, (int)m_lods.size()) - 1].m_indexCount; }
    const std::vector<float>& lodPixels() const { return m_lodPixels; }

private:
    void upload(const std::vector<Vertex>& verts, const std::vector<uint32_t>& indices);
    void release();

    GLuint m_vao = 0, m_vbo = 0, m_ebo = 0, m_extra = 0;
    int    m_indexCount = 0;
    size_t m_vboBytes = 0, m_eboBytes = 0;
    unsigned m_version = 0;   // (how big the buffers are: update() refills them in place when it fits)
    std::vector<Mesh>  m_lods;        // simpler copies, most detailed first
    std::vector<float> m_lodPixels;   // each one's "under this many pixels across"
    const Mesh& shown() const { return lod <= 0 || m_lods.empty() ? *this : m_lods[std::min(lod, (int)m_lods.size()) - 1]; }
};
