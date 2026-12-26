// CPU <-> GPU shared layouts (design 5.6). Included by both C++ and GLSL; every block that uses these
// structs is layout(scalar), so vec3 packs like glm::vec3. Changes need two approvals (design 11.3).
#ifndef VX_GPU_SHARED_H
#define VX_GPU_SHARED_H

#ifdef __cplusplus
  #include <cstdint>
  #include <glm/glm.hpp>
  namespace vx::gpu {
  using vec2 = glm::vec2; using vec3 = glm::vec3; using vec4 = glm::vec4; using ivec3 = glm::ivec3; using mat4 = glm::mat4;
  using uvec2 = glm::uvec2; using ivec2 = glm::ivec2; using uvec3 = glm::uvec3; using uint = std::uint32_t;
  #define VX_CONST inline constexpr
#else
  #define VX_CONST const
#endif

VX_CONST uint kChunk          = 32u;   // edge of a chunk, in cells: what is stored, uploaded and skipped as one
VX_CONST uint kBrick          = 8u;    // edge of a brick, in cells: what is skipped inside a chunk
VX_CONST uint kRegion         = 8u;    // edge of a region, in chunks: what is skipped where nothing is
VX_CONST uint kMaxInstances   = 4096u; // visible groups
VX_CONST uint kLocalSize      = 8u;
VX_CONST uint kNone           = 0xFFFFFFFFu;

// All lengths are in voxels (design v2 4.4).
struct Material {                      // 52 B
    vec3  albedo;       float roughness;
    float metallic;     float emission;
    float transmission; float tintDistance;
    uvec3 images;       float imageScale;       // one more than the index of the image for each Side, 16 bits each; 0 = none
    uint  flags;                                // imageScale: repetitions per voxel
};
VX_CONST uint kSmooth         = 1u;    // Material::flags: how its images are magnified
VX_CONST uint kImages         = 256u;  // that the shader can choose from
struct Light {                         // 52 B: a point light or a spotlight
    vec3 position;      float range;
    vec3 color;         float intensity;
    vec3 direction;     float coneScale;        // the light in a direction at the angle a from this one is
    float coneOffset;                           // clamp(cos(a) * coneScale + coneOffset, 0, 1)
};

struct Scene {                         // uniform buffer, 96 B. What belongs to the project
    vec3 sunDirection; float sunIntensity;      // direction the light travels in (-Z of the entity)
    vec3 sunColor;     uint  lightCount;
    vec3 skyTop;       float ambient;
    vec3 skyBottom;    uint  nodeCount;
    uint dimSky;       uint  hides;    // while a group is open, everything outside of it is dimmed. hides: something
                                       // has kNotForCamera
    uint cameraMedium; uint particleNodes;     // what the camera is in: the material of water, or kNone
    uint _r0;          uint _r1;        uint _r2;       uint _r3;
};

// What a chunk that is not all one material has in it, so that a ray can cross the empty parts in few steps.
struct ChunkBricks {                   // 264 B
    uvec2 occupancy;                            // Chunk::occupancy: the bricks that contain something
    uint  filled[64];                           // for each of them, the first and the last cell of the box around it:
};                                              // x, y, z, x, y, z, 3 bits each

// Where a volume's chunks are (design v2.5 7.1). Its directory has an entry for every region of kRegion^3 chunks in its
// bounds: 0 = there is nothing, anything else = where the region's page begins, in the same buffer. A page has an entry
// for each chunk: 0 = there is nothing, kUniform | m = all of it is material m, anything else = one more than the slot
// in the pool. So voxels that are far apart cost no more than voxels that are close together.
VX_CONST uint kUniform        = 0x80000000u;

VX_CONST uint kDimmed         = 1u;    // outside of the group that is being edited
VX_CONST uint kHighlighted    = 2u;    // selected
VX_CONST uint kTurned         = 4u;    // not on the grid of the world: rays are turned into its own space
VX_CONST uint kNotForCamera   = 8u;    // the camera is inside of it: seen in reflections and by lights only
// Water, which has heights instead of voxels: `directory` is where those of its columns begin, 16 bits each, and
// regionMin.x where there are two for each 8 x 8 columns: the lowest one, and the highest one * 65536, and then for larger
// blocks, see WaterSurface::blocks. regionMin.y is the lowest of all. regionDims.z is the number of its material. Its cells are those of the world.
VX_CONST uint kWater          = 16u;
VX_CONST uint kMoved          = 64u;   // it was somewhere else in the last frame
VX_CONST uint kMayBeCovered   = 32u;   // something transparent with a higher priority may have voxels in the same cells

// One visible volume: a group or the loose voxels. The cells of those that are not turned lie on the grid of the
// world, so where two of them share a face, rays reach both at exactly the same distance; the higher priority is
// seen then.
struct VolumeInstance {                // 252 B
    mat4  localFromWorld; mat4 worldFromLocal;
    vec4  previous[3];                          // the rows of worldFromLocal in the last frame
    ivec3 regionMin;      uint directory;       // where it begins; it covers regionDims regions from this one on
    uvec3 regionDims;     uint priority;
    ivec3 boxLo;          uint flags;           // all of its voxels are in [boxLo, boxHi), in its own cells
    ivec3 boxHi;          ivec3 imageOffset;    // from its own cells to those that place the images
    uint  id;                                   // the same in every frame, 1 to 65535; 0 = water
};

// The instances' boxes as a tree in depth-first order. `next` is the node after everything below this one.
struct Node {
    vec3 lo; uint next;
    vec3 hi; uint instance;            // kNone: an inner node
};

// Particles are nodes, too, in a tree of their own: a leaf is a cube, and its `instance` is its colour. That has 10 bits
// for the square root of each part, red in the lowest ones, so it is never kNone.
VX_CONST uint kParticle       = 0xFFFFFFFDu; // in the place of a material: Hit::instance is that colour

struct PickResult {                    // what the ray through the cursor pixel hit first
    ivec3 cell; uint face;             // of the world; face = 2 * axis + (1 if the normal points up the axis)
    uint  instance; uint hit;
};

VX_CONST uint kBlueNoiseSize  = 64u;   // edge of the pattern of blue_noise.h

struct View { vec3 position; float tanHalfFovY; vec3 right; float aspect; vec3 up; float maxDistance; vec3 forward; float _r; };

VX_CONST uint kShadowsOff     = 0u;    // Frame::shadows
VX_CONST uint kShadowsHard    = 1u;

struct Frame {                         // uniform buffer, one per frame in flight. Numbers from the settings are here, too, so
    View  camera; View previous;       // that a change needs no new shader. previous: of the last frame
    uvec2 renderSize; uvec2 outputSize;         // the passes before the upscaler work on renderSize pixels
    uvec2 previousSize; uvec2 cursor;           // cursor: of the output
    uint  pickSlot;   uint  frameIndex;
    uint  maxSteps;   uint  maxTransparentSurfaces;
    uint  maxLights;  uint  shadows;
    float unseen;                               // light that would add less than this to a pixel is not looked for
    float footprint;                            // the angle that one sample stands for, to choose the size of images
    float aoDistance; float aoStrength;
    float reflectionRoughness;                  // above it, surfaces reflect only the colour of the sky
    float sharpness;
    float exposure;
    uint  options;                              // see kUseColourImages
};
VX_CONST uint kUseColourImages = 1u;

VX_CONST uint kFirstSample    = 1u;    // of the frame: earlier images are those of the frame before
VX_CONST uint kForgetHistory  = 2u;    // there are none, or they show something else
VX_CONST uint kStill          = 4u;    // nothing has changed since the last sample

struct Step {                          // push constants, 48 B: what differs between the samples of a frame and between passes
    uint sampleIndex; uint flags;               // sampleIndex: goes on in every frame and never starts again (design v4 5.1)
    vec2 jitter;                                // of this sample, in pixels
    uint stillSamples;                          // since anything has changed, with this one
    uint pass; uint groupIndex; uint _r;
    vec4 values;                                // of the pass
};

#ifdef __cplusplus
  static_assert(sizeof(Material) == 52 && sizeof(Light) == 52);
  static_assert(sizeof(Scene) == 96);
  static_assert(sizeof(VolumeInstance) == 252 && sizeof(Node) == 32 && sizeof(PickResult) == 24);
  static_assert(sizeof(View) == 64 && sizeof(Step) == 48 && sizeof(ChunkBricks) == 264);
  static_assert(kChunk == 32 && kBrick == 8 && kRegion == 8); // the shader shifts by their logarithms
  }  // namespace vx::gpu
#endif
#endif
