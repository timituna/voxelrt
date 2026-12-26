// CPU <-> GPU shared layouts (design 5.6). Included by both C++ and GLSL; every block that uses these
// structs is layout(scalar), so vec3 packs like glm::vec3. Changes need two approvals (design 11.3).
#ifndef VX_GPU_SHARED_H
#define VX_GPU_SHARED_H

#ifdef __cplusplus
  #include <cstdint>
  #include <glm/glm.hpp>
  namespace vx::gpu {
  using vec2 = glm::vec2; using vec3 = glm::vec3; using vec4 = glm::vec4; using ivec3 = glm::ivec3; using mat4 = glm::mat4;
  using uvec2 = glm::uvec2; using ivec2 = glm::ivec2; using uvec3 = glm::uvec3; using uvec4 = glm::uvec4; using uint = std::uint32_t;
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
struct Material {                      // 128 B
    vec3  albedo;       float roughness;
    float metallic;     float emission;
    float transmission; float tintDistance;
    uvec3 images;       float imageScale;       // one more than the index of the image for each Side, 16 bits each; 0 = none
    uint  flags;                                // imageScale: repetitions per voxel
    float bending;      float frosting; uint _r;
    vec3  glow;         uint  _s;               // colour of what it emits: the albedo, unless it has images for that
    uvec3 bumps;        uvec3 roughnessImages;  // like `images`
    uvec3 glowImages;   uint  _t; uint _u; uint _v;
};
VX_CONST uint kSmooth         = 1u;    // Material::flags: how its images are magnified
VX_CONST uint kLightsUp       = 2u;    // its emission lights what is around it
VX_CONST uint kCastsCaustics  = 4u;
VX_CONST uint kHasDetail      = 8u;    // images besides those for the colour
VX_CONST uint kFlipBumps      = 16u;   // green is down in its normal maps
VX_CONST uint kImages         = 1024u; // that the shader can choose from. Some cards can do less
struct Light {                         // 68 B: a point light or a spotlight
    vec3 position;      float range;
    vec3 color;         float intensity;
    vec3 direction;     float coneScale;        // the light in a direction at the angle a from this one is
    float coneOffset;                           // clamp(cos(a) * coneScale + coneOffset, 0, 1)
    float size;         float exact;            // exact: the part of its light that belongs to the main lights
    uint  isPhysical;   float beam;             // its light does not end at the range; how much of its beam is shown
};

// Voxels that glow, 8^3 at a time, as lights (ADR-0050). Copies of a volume share them.
struct GlowBrick {                     // 96 B
    uvec2 cells[8];                             // those that glow and are not hidden by others in the same chunk
    ivec3 corner;       uint count;             // in the cells of the volume; how many of `cells` are set
    vec3  radiance;     float _r;               // mean of all
};
// All lights except the main ones: glowing bricks and lamps.
struct LightEntry {                    // 16 B
    uint  light;        uint instance;          // instance = kNone: a lamp, lights[light]. Otherwise glowBricks[light] of it
    float power;        float upTo;             // upTo: the share of all power that this one and those before it have
};

struct Scene {                         // uniform buffer, 176 B. What belongs to the project
    vec3 sunDirection; float sunIntensity;      // direction the light travels in (-Z of the entity)
    vec3 sunColor;     uint  lightCount;
    vec3 skyTop;       float ambient;
    vec3 skyBottom;    uint  nodeCount;
    uint dimSky;       uint  hides;    // while a group is open, everything outside of it is dimmed. hides: something
                                       // has kNotForCamera
    uint cameraMedium; uint particleNodes;     // what the camera is in: the material of water, or kNone
    uint entryCount;   float sunSize;   uint firstWater; uint waterCount; // of lightEntries; half of the angle of the sun; which
                                       // of the instances are water
    vec3 hazeColor;    float hazeDensity;       // near the ground, for each voxel; it becomes less with the height, see haze.glsl
    float hazeHeight;  float glare;     float fogDensity; float fogHeight;
    vec3 towardsSun;   float skyLight;          // of the realistic sky: how strong the sun is above the air
    uint skyKind;      uint  skyImage;          // as SkyKind; one more than its index in the images, 0 = the stars of sky.glsl
    float skyBrightness; float skyTurn;         // of the image or the stars
    float dust;        float night;             // how much of it is in the air, see sky.h; how much of the stars can be seen
    float _s0;         float _s1;
};

// What a chunk that is not all one material has in it, so that a ray can cross the empty parts in few steps.
struct ChunkBricks {                   // 256 B
    uint  filled[64];                           // for each brick, the first and the last cell of the box around what is in it:
};                                              // x, y, z, x, y, z, 3 bits each; or kEmpty | d

// Where a volume's chunks are (design v2.5 7.1). Its directory has an entry for every region of kRegion^3 chunks in its
// bounds: where the region's page begins, in the same buffer, or kEmpty | d. A page has an entry for each chunk: the slot in
// the pool, kUniform | m = all of it is material m, or kEmpty | d.
// So voxels that are far apart cost no more than voxels that are close together.
VX_CONST uint kUniform        = 0x80000000u;
// There is nothing in this region, chunk or brick, nor in the box around it that goes on for d of them: 5 bits each for -x, +x,
// -y, +y, -z and +z (design v4 11.3). The box of a chunk ends with its region, and that of a brick with its chunk.
VX_CONST uint kEmpty          = 0x40000000u;
VX_CONST uint kMostEmpty      = 31u;

VX_CONST uint kDimmed         = 1u;    // outside of the group that is being edited
VX_CONST uint kHighlighted    = 2u;    // selected
VX_CONST uint kTurned         = 4u;    // not on the grid of the world: rays are turned into its own space
VX_CONST uint kNotForCamera   = 8u;    // the camera is inside of it: seen in reflections and by lights only
// Water, which has heights instead of voxels: `directory` is where those of its columns begin, 16 bits each, and
// regionMin.x where there are two for each 8 x 8 columns: the lowest one, and the highest one * 65536, and then for larger
// blocks, see WaterSurface::blocks. regionMin.y is the lowest of all. regionDims.z is the number of its material. Its cells are those of the world.
VX_CONST uint kWater          = 16u;
VX_CONST uint kMoved          = 64u;   // it was somewhere else in the last frame
VX_CONST uint kGlowIsListed   = 128u;  // everything in it that glows is in lightEntries, unless it is transparent
VX_CONST uint kMayBeCovered   = 32u;   // something transparent with a higher priority may have voxels in the same cells

// One visible volume: a group or the loose voxels. The cells of those that are not turned lie on the grid of the
// world, so where two of them share a face, rays reach both at exactly the same distance; the higher priority is
// seen then.
struct VolumeInstance {                // 252 B
    mat4  localFromWorld; mat4 worldFromLocal;
    vec4  previous[3];                          // the rows of worldFromLocal in the last frame. Of water: its ripples,
                                                // the strength, size and time, see ripples.glsl, and
                                                // the height of its calm surface and the place of its caustics, or -1
    ivec3 regionMin;      uint directory;       // where it begins; it covers regionDims regions from this one on
    uvec3 regionDims;     uint priority;
    ivec3 boxLo;          uint flags;           // all of its voxels are in [boxLo, boxHi), in its own cells
    ivec3 boxHi;          ivec3 imageOffset;    // from its own cells to those that place the images
    uint  id;                                   // the same in every frame, 1 to 65535; 0 = water
};

// Something that bends or mirrors light, and a main light whose photons are sent there, see photons.comp.
struct PhotonTarget {                  // 48 B
    ivec3 lo;          uint  instance;          // the box around it, in the cells of the instance
    ivec3 hi;          uint  light;             // 0 is the sun, then come the lamps
    uint  first;       uint  count;             // of its photons
    uint  isCone;      uint  _r;                // the light shines on a part of the box only
};

// The instances' boxes as a tree in depth-first order. `next` is the node after everything below this one, counted from the first
// one of the tree. There are kTreeOrders of them, scene.nodeCount nodes each, for rays in different directions (see bvh.h).
VX_CONST uint kTreeOrders     = 8u;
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

VX_CONST uvec2 kMeterSize     = uvec2(48u, 27u); // places of the picture where its brightness is measured

VX_CONST uint kRippleTile     = 64u;   // voxels after which the ripples of water repeat, see ripples.glsl
VX_CONST float kRipplePeriod  = 256.0f; // and seconds
VX_CONST uint kCausticMaps    = 6u;    // depths, see caustics.glsl
VX_CONST uint kCausticWaters  = 4u;    // so many waters can have caustics at once
VX_CONST uint kPhotonsPerRow  = 1024u; // of the area that photons.comp works on
VX_CONST float kRoughestMirror = 0.3f; // rougher metal spreads light too far to show a pattern

// Around the camera, each region has some of the lights, those that matter there more often (ADR-0049).
VX_CONST uint kGridCell       = 32u;   // edge of a region, in voxels
VX_CONST uvec3 kGridSize      = uvec3(32u, 16u, 32u);
VX_CONST uint kGridLights     = 16u;   // in each region
VX_CONST uint kLookAtAll      = 16u;   // if there are not more lights than that, no such list is needed

// The air of the realistic sky: scattering and absorption near the ground, for each kilometre, and heights in kilometres
// (Hillaire 2020, Bruneton 2008).
VX_CONST vec3 kAirScatters    = vec3(5.802e-3f, 13.558e-3f, 33.1e-3f);
VX_CONST vec3 kOzoneAbsorbs   = vec3(0.650e-3f, 1.881e-3f, 0.085e-3f);
VX_CONST float kDustScatters  = 3.996e-3f, kDustAbsorbs = 0.444e-3f;
VX_CONST float kAirHeight     = 8.0f, kDustHeight = 1.2f; // where only 1/e is left
VX_CONST float kPlanetRadius  = 6360.0f, kAirTop = 100.0f, kCameraHeight = 0.2f;
VX_CONST uvec2 kLostSize      = uvec2(256u, 64u);  // of the tables of sky.comp
VX_CONST uvec2 kSpreadSize    = uvec2(32u, 32u);
VX_CONST uvec2 kSkySize       = uvec2(192u, 128u);

struct View { vec3 position; float tanHalfFovY; vec3 right; float aspect; vec3 up; float maxDistance; vec3 forward; float _r; };

VX_CONST uint kShadowsOff     = 0u;    // Frame::shadows
VX_CONST uint kShadowsHard    = 1u;
VX_CONST uint kShadowsSoft    = 2u;
VX_CONST uint kMaxMainLights  = 17u;   // the sun and 16 lamps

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
    uvec2 pictureSize; uvec2 origin;            // of the camera's picture, of which renderSize pixels from `origin` on are rendered
    uint  mainLamps;   uint  directLamps;       // the first lamps are main lights, and so many after them get a ray each
    uint  lightSamples; uint bounces;           // rays to other lights, chosen at random
    float brightestDot; float restOfBounces;    // light of a path beyond the first is cut off there; what the bounces after the
    uint  historyFrames; uint extraPaths;       // last one are taken to add, as a part of the light of the last one
    uint  causticSize; float hazeFar;           // edge of the maps of caustics.glsl; 0: there are none. hazeFar: where the grid ends
    float glow;        float glowSize;          // how much of the picture is spread light, and how far it goes
    float lensRadius;  float focus;             // in voxels: of the hole that light comes through, and what distance is sharp
    uvec4 hazeGrid;                             // its cells; in w, in how many frames each of them looks again
    float photonReach; uint  photonTargets;     // photons come to what is so near to the camera; 0: there are none
    uint  photonCells; uint  photonFrames;      // places for the squares that count them, a power of two; so many frames are one mean
};
VX_CONST uint kUseColourImages = 1u;
VX_CONST uint kBendLight      = 2u;
VX_CONST uint kFrostGlass     = 4u;
VX_CONST uint kShowRipples    = 8u;
VX_CONST uint kOneWay         = 16u;   // pixels take turns in looking for what glass and water reflect
VX_CONST uint kShowHaze       = 32u;
VX_CONST uint kUseBumps       = 64u;
VX_CONST uint kUseRoughness   = 128u;
VX_CONST uint kUseGlow        = 256u;
VX_CONST uint kHasLens        = 512u;  // rays of the camera come from all over the lens. Otherwise blur is added to the picture

VX_CONST uint kFirstSample    = 1u;    // of the frame: earlier images are those of the frame before
VX_CONST uint kForgetHistory  = 2u;    // there are none, or they show something else
VX_CONST uint kStill          = 4u;    // nothing has changed since the last sample
VX_CONST uint kForgetShadows  = 8u;    // the main lights are other ones now
VX_CONST uint kSecondPhotons  = 16u;   // which of the two tables of photons.glsl is in use

struct Step {                          // push constants, 48 B: what differs between the samples of a frame and between passes
    uint sampleIndex; uint flags;               // sampleIndex: goes on in every frame and never starts again (design v4 5.1)
    vec2 jitter;                                // of this sample, in pixels
    uint stillSamples;                          // since anything has changed, with this one
    uint pass; uint groupIndex;
    uint photonSquares;                         // along the edge of a voxel, see photons.glsl
    vec4 values;                                // of the pass
};

#ifdef __cplusplus
  static_assert(sizeof(Material) == 128 && sizeof(Light) == 68 && sizeof(GlowBrick) == 96 && sizeof(LightEntry) == 16);
  static_assert(sizeof(Scene) == 176);
  static_assert(sizeof(VolumeInstance) == 252 && sizeof(Node) == 32 && sizeof(PickResult) == 24);
  static_assert(sizeof(View) == 64 && sizeof(Step) == 48 && sizeof(ChunkBricks) == 256 && sizeof(PhotonTarget) == 48);
  static_assert(kChunk == 32 && kBrick == 8 && kRegion == 8); // the shader shifts by their logarithms
  }  // namespace vx::gpu
#endif
#endif
