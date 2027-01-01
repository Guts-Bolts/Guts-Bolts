/* The C interface to the Rust parts of the Guts & Bolts engine (rust/, docs/engine/rust.md).
 *
 * Only plain numbers and pointers cross the bridge. Rust never keeps a pointer it was
 * given after a call returns, and never lets a bug (a Rust "panic") cross into C++:
 * it comes back as GB_RUST_INTERNAL, and the caller uses its old C++ code instead.
 *
 * Only built when CMake found Rust (GB_HAS_RUST is then defined); code that calls
 * these must keep working without them (#if GB_HAS_RUST ... #else old path #endif).
 */
#ifndef GB_RUST_H
#define GB_RUST_H

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* Bumped whenever this header changes (matches BRIDGE_VERSION in rust/src/lib.rs). */
#define GB_RUST_BRIDGE_VERSION 5u

/* Result codes. */
#define GB_RUST_OK        0  /* it worked */
#define GB_RUST_BAD_INPUT 1  /* the input wasn't valid (bad file, null pointer, sizes that don't add up) */
#define GB_RUST_INTERNAL  2  /* Rust hit a bug and stopped safely: use the old C++ code */
#define GB_RUST_UNSUPPORTED 3 /* the input is fine but needs the C++ code (something this Rust piece leaves to it) */

/* The library's bridge version; compare with GB_RUST_BRIDGE_VERSION. */
uint32_t gb_rust_bridge_version(void);

/* "gb_rust 0.1.0": a fixed string that lives for the whole program. */
const char* gb_rust_describe(void);

/* Adds up `len` bytes at `data` into *out_sum (a check that the bridge works).
 * GB_RUST_OK, or GB_RUST_BAD_INPUT for a null pointer. */
int32_t gb_rust_checksum(const uint8_t* data, size_t len, uint64_t* out_sum);

/* ---- Imported .mesh model files (rust/src/mesh_file.rs; the C++ side is src/scene/RobloxMesh.cpp) ----
 *
 * Reads the file's corners, triangles (the most detailed level of detail only), and
 * skeleton and skin weights, exactly as RobloxMesh::parseWithCpp does before build().
 * Draco-compressed shapes and hexadecimal numbers come back as GB_RUST_UNSUPPORTED. */

typedef struct GbMeshFile GbMeshFile;   /* owned by Rust: free with gb_mesh_file_free */

typedef struct GbMeshBone {
    const uint8_t* name;   /* not zero-terminated */
    size_t name_len;
    int32_t parent;        /* index of the parent bone, or -1 */
    float position[3];
    float rotation[9];     /* row by row, as in the file */
} GbMeshBone;

/* One corner, laid out like the C++ reader's Corner (src/scene/RobloxMesh.cpp checks). */
typedef struct GbMeshCorner {
    float pos[3];
    float normal[3];
    float uv[2];        /* rows counted from the top, as in the file */
    float color[4];     /* 0..1 */
    float tangent[4];   /* direction, handedness */
    uint32_t source_index;   /* the file's vertex it came from */
} GbMeshCorner;

/* Pointers into a GbMeshFile, valid until it's freed. */
typedef struct GbMeshFileView {
    size_t corner_count;
    const GbMeshCorner* corners;
    size_t index_count;       /* 3 per triangle */
    const uint32_t* indices;
    int32_t flip_v;           /* 1 = the picture's rows need flipping */
    int32_t has_skin;         /* 1 = bones and weights below are filled in */
    size_t bone_count;
    const GbMeshBone* bones;
    const size_t* weight_starts;   /* corner_count + 1: corner i's weights are [weight_starts[i], weight_starts[i+1]) */
    const uint16_t* weight_bones;
    const float* weight_values;
    const uint8_t* message;   /* why it failed (GB_RUST_BAD_INPUT) or a note (GB_RUST_OK); not zero-terminated */
    size_t message_len;
} GbMeshFileView;

/* GB_RUST_OK (the shape), GB_RUST_BAD_INPUT (the message says why), GB_RUST_UNSUPPORTED or
 * GB_RUST_INTERNAL (use the C++ reader). *out_file is set (maybe to null) and *out_view filled
 * in every time; free *out_file whenever it isn't null. */
int32_t gb_mesh_file_read(const uint8_t* data, size_t len, GbMeshFile** out_file, GbMeshFileView* out_view);
void gb_mesh_file_free(GbMeshFile* file);

/* ---- Binary place and model files: unpacking their chunks (rust/src/place_chunks.rs;
 *      the C++ side is readBinary in src/scene/RobloxFile.cpp) ----
 *
 * Walks the chunks one at a time and unpacks each (stored, LZ4 or zstd), exactly like
 * the C++ chunk loop, but refuses a chunk that says it unpacks to more than 512 MiB. */

/* The engine's zstd: unpack src into dst, return the bytes written or SIZE_MAX. */
typedef size_t (*GbZstdUnpack)(void* dst, size_t dst_cap, const void* src, size_t src_len);

typedef struct GbPlaceChunks GbPlaceChunks;   /* owned by Rust: free with gb_place_chunks_free */

typedef struct GbPlaceChunk {
    char name[5];            /* "INST", "PROP", ... zero-terminated */
    const uint8_t* bytes;    /* unpacked; valid until the next call or the free */
    size_t len;
    int32_t done;            /* 1 = no more chunks */
} GbPlaceChunk;

/* GB_RUST_OK, GB_RUST_BAD_INPUT (*why = the reason, a fixed zero-terminated text) or
 * GB_RUST_INTERNAL. The file's bytes must stay alive until gb_place_chunks_free. */
int32_t gb_place_chunks_open(const uint8_t* data, size_t len, GbZstdUnpack zstd, GbPlaceChunks** out, const char** why);
/* GB_RUST_OK (a chunk, or out->done = 1), GB_RUST_BAD_INPUT (*why says why) or GB_RUST_INTERNAL. */
int32_t gb_place_chunks_next(GbPlaceChunks* chunks, GbPlaceChunk* out, const char** why);
void gb_place_chunks_free(GbPlaceChunks* chunks);

/* ---- Physics on several cores (rust/src/contact_solver.rs; the C++ side is src/scene/RigidBodies.cpp) ----
 *
 * The contact solver: passes over every contact, nudging the two parts' speeds so they stop
 * pushing into each other. Groups of parts that don't touch are solved on different cores, in
 * the same order as the old one-core loop, so every number comes out exactly the same.
 */

/* One part. inv_inertia is a glm::mat3, column by column. in_joint: a joint holds it. */
typedef struct GbSolverBody {
    float v[3];
    float w[3];
    float inv_mass;
    float inv_inertia[9];
    int32_t dynamic;
    int32_t in_joint;
} GbSolverBody;

/* One touching point: part a is pushed along n; ra/rb run from each part's middle to it. */
typedef struct GbSolverContact {
    int32_t a, b;
    float ra[3], rb[3], n[3], t1[3], t2[3];
    float k_n, k_t1, k_t2, bias, mu;
    float jn, jt1, jt2;   /* how hard it has pushed and rubbed: in (warm start) and out */
} GbSolverContact;

/* Called after the contacts of each pass, where the joints are done (may change the speeds of
 * parts marked in_joint, through the same bodies array). Must not throw. */
typedef void (*GbJointPass)(void* ctx, int32_t pass);

/* GB_RUST_OK; GB_RUST_BAD_INPUT (null pointers, or a contact naming a missing part or one part
 * twice: nothing changed); GB_RUST_INTERNAL (a bug: speeds may be half solved). Below
 * threads_from contacts it all runs on the calling thread. */
int32_t gb_contact_solve(GbSolverBody* bodies, size_t body_count, GbSolverContact* contacts, size_t contact_count,
                         int32_t passes, size_t threads_from, GbJointPass joint_pass, void* ctx);

/* How many threads (the calling one included) the solver can use here. */
int32_t gb_contact_solver_threads(void);

/* ---- Sharing C++ work between cores (rust/src/parallel_ffi.rs) ---- */

/* One task: called with ctx and its number, from any thread, maybe at the same time as other
 * tasks. Must not throw. */
typedef void (*GbTask)(void* ctx, size_t task);

/* Runs task(ctx, i) for every i in [0, count) on every core and waits for all of them.
 * GB_RUST_OK; GB_RUST_BAD_INPUT (no task); GB_RUST_INTERNAL (a bug). */
int32_t gb_parallel_for(size_t count, GbTask task, void* ctx);

#ifdef __cplusplus
}
#endif

#endif /* GB_RUST_H */
