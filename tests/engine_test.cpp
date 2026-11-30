// Cube engine tests: world bookkeeping, ray/cube intersection and a CPU render.
// No GPU needed. With --cuda it instead compares the CUDA renderer against the
// CPU renderer and exits 77 (ctest "skipped") when no CUDA device is present.
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

#include "engine/cube_renderer.h"
#include "engine/cube_trace.h"
#include "engine/scenes.h"
#include "vrt/camera.h"
#include "vxe/world.h"

namespace {

int failures = 0;

void expect(bool condition, const char* what) {
    if (!condition) {
        std::fprintf(stderr, "FAIL: %s\n", what);
        ++failures;
    }
}

bool near(float a, float b, float eps = 1e-4f) { return std::fabs(a - b) <= eps; }

void testWorld() {
    vxe::World world;
    const vxe::MaterialId red = world.addMaterial(vxe::Material::plastic({1, 0, 0}));
    const vxe::MaterialId gold = world.addMaterial(vxe::Material::metal({1, 0.8f, 0.3f}));

    expect(world.addCube({0, 0, 0}, red) != vxe::kInvalidCube, "add first cube");
    expect(world.addCube({0, 0, 0}, gold) == vxe::kInvalidCube, "reject occupied cell");
    expect(world.addCube({1000, 0, 0}, red) == vxe::kInvalidCube, "reject out of bounds");
    expect(world.contains({0, 0, 0}), "grid bit set");

    // Many cubes with alternating materials: forces hash table growth.
    for (int i = 1; i <= 200; ++i) world.addCube({i % 20 - 10, i / 20, -5}, i % 2 ? gold : red);
    bool lookupsOk = true;
    for (int i = 1; i <= 200; ++i) {
        const vxe::IVec3 p{i % 20 - 10, i / 20, -5};
        const vxe::CubeId id = world.cubeAt(p);
        if (id == vxe::kInvalidCube || world.cube(id).position != p ||
            world.cube(id).material != (i % 2 ? gold : red)) {
            lookupsOk = false;
        }
    }
    expect(lookupsOk, "position -> cube lookup after growth");

    const uint64_t before = world.version();
    expect(world.removeCube({-9, 0, -5}), "remove cube");
    expect(!world.contains({-9, 0, -5}), "grid bit cleared");
    expect(world.cubeAt({-9, 0, -5}) == vxe::kInvalidCube, "removed cube not found");
    expect(world.cubeAt({-8, 0, -5}) != vxe::kInvalidCube, "neighbours still found");
    expect(world.version() != before, "version bumps on change");

    // Two cubes can share a material, and editing it changes both.
    world.editMaterial(red).roughness = 0.9f;
    expect(near(world.material(world.cube(world.cubeAt({0, 0, 0})).material).roughness, 0.9f),
           "material table edit");
}

void testTrace() {
    const vxe::World world = vxe::makeFirstCubeWorld(vxe::Material::matte({1, 1, 1}));
    const vxe::WorldView view = world.view();
    struct Case {
        vrt::Vec3 origin;
        vrt::Vec3 dir;
        vrt::Vec3 normal;
        float t;
    };
    // Rays from each side toward the cube's center; the cube spans [0,1]^3.
    const Case cases[] = {
        {{5.5f, 0.5f, 0.5f}, {-1, 0, 0}, {1, 0, 0}, 4.5f},
        {{-3.f, 0.5f, 0.5f}, {1, 0, 0}, {-1, 0, 0}, 3.0f},
        {{0.5f, 7.f, 0.5f}, {0, -1, 0}, {0, 1, 0}, 6.0f},
        {{0.5f, -2.f, 0.5f}, {0, 1, 0}, {0, -1, 0}, 2.0f},
        {{0.5f, 0.5f, 10.f}, {0, 0, -1}, {0, 0, 1}, 9.0f},
        {{0.5f, 0.5f, -1.5f}, {0, 0, 1}, {0, 0, -1}, 1.5f},
    };
    for (const Case& c : cases) {
        const vxe::CubeHit hit = vxe::traceCubes(view, vrt::Ray{c.origin, c.dir}, 1000.0f);
        expect(hit.hit, "ray hits the cube");
        expect(hit.cell == vxe::IVec3{0, 0, 0}, "hit cell is the cube");
        expect(near(hit.t, c.t), "hit distance measured from ray origin");
        expect(near(hit.normal.x, c.normal.x) && near(hit.normal.y, c.normal.y) &&
                   near(hit.normal.z, c.normal.z),
               "face normal");
        expect(hit.cube == 0, "hit resolves to cube id");
    }
    // Diagonal ray from far outside the grid (the case that needs t from the origin).
    const vrt::Vec3 origin{80.5f, 80.5f, 80.5f};
    const vxe::CubeHit diag = vxe::traceCubes(
        view, vrt::Ray{origin, vrt::normalize(vrt::Vec3{0.5f, 0.5f, 0.5f} - origin)}, 1000.0f);
    expect(diag.hit && near(diag.point.x, 1.0f, 1e-3f) && near(diag.point.y, 1.0f, 1e-3f) &&
               near(diag.point.z, 1.0f, 1e-3f),
           "diagonal ray from outside the grid hits the corner");

    const vxe::CubeHit miss =
        vxe::traceCubes(view, vrt::Ray{{5.f, 5.f, 5.f}, {0, 1, 0}}, 1000.0f);
    expect(!miss.hit, "ray pointing away misses");
}

void testTransparency() {
    // A 3x3x2 pool of water on a solid floor, sun straight down.
    vxe::World world;
    vxe::Environment env;
    env.sunDirection = {0.0f, -1.0f, 0.0f};
    world.setEnvironment(env);
    const vxe::MaterialId floor = world.addMaterial(vxe::Material::matte({0.5f, 0.5f, 0.5f}));
    const vxe::MaterialId water =
        world.addMaterial(vxe::Material::transparent({0.1f, 0.4f, 0.8f}, 0.4f));
    const vxe::MaterialId stone = world.addMaterial(vxe::Material::matte({0.5f, 0.5f, 0.5f}));
    for (int z = 0; z < 3; ++z) {
        for (int x = 0; x < 3; ++x) {
            world.addCube({x, 0, z}, floor);
            world.addCube({x, 1, z}, water);
            world.addCube({x, 2, z}, water);
        }
    }
    const vxe::WorldView view = world.view();
    const vrt::Ray down{{1.5f, 10.0f, 1.5f}, {0.0f, -1.0f, 0.0f}};

    const vxe::CubeHit surface = vxe::traceCubes(view, down, 100.0f);
    expect(surface.hit && surface.cell == vxe::IVec3{1, 2, 1}, "ray stops at the water surface");
    const vxe::CubeHit through = vxe::traceCubes(view, down, 100.0f, water);
    expect(through.hit && through.cell == vxe::IVec3{1, 0, 1} && near(through.t, 9.0f),
           "skipping the water material reaches the pool floor");

    // Sun from the floor's top face: through two water cubes = one volume.
    const vrt::Ray toSun{{1.5f, 1.001f, 1.5f}, {0.0f, 1.0f, 0.0f}};
    const vrt::Vec3 lit = vxe::sunVisibility(view, toSun, 100.0f);
    const vrt::Vec3 once = vxe::materialTransmittance(world.material(water));
    expect(lit.z > 0.1f && lit.z > lit.x, "sunlight through water is blue-tinted, not blocked");
    expect(near(lit.x, once.x) && near(lit.z, once.z), "a water volume tints sunlight once");

    world.addCube({1, 3, 1}, stone);
    const vrt::Vec3 blocked = vxe::sunVisibility(world.view(), toSun, 100.0f);
    expect(blocked.x == 0.0f && blocked.y == 0.0f && blocked.z == 0.0f,
           "a solid cube above the water blocks the sun");
}

void testHouseWorld() {
    const vxe::World world = vxe::makeHouseWorld();
    expect(world.cubeCount() > 40000, "house world has its ground, house and sphere");
    // Pool water sits between the house and the sphere, with dirt below it.
    const vxe::CubeId poolTop = world.cubeAt({0, 0, -2});
    expect(poolTop != vxe::kInvalidCube &&
               world.material(world.cube(poolTop).material).opacity < 1.0f,
           "pool surface is transparent water");
    const vxe::CubeId poolFloor = world.cubeAt({0, -2, -2});
    expect(poolFloor != vxe::kInvalidCube &&
               world.material(world.cube(poolFloor).material).opacity >= 1.0f,
           "pool floor is solid");
    const vxe::CubeId sphereCenter = world.cubeAt({13, 5, -2});
    expect(sphereCenter != vxe::kInvalidCube &&
               world.material(world.cube(sphereCenter).material).metallic >= 1.0f,
           "sphere is metallic");
}

std::vector<uint8_t> renderFrom(vrt::IRenderer& renderer, uint32_t w, uint32_t h, vrt::Vec3 eye,
                                vrt::Vec3 at) {
    std::vector<uint8_t> pixels(static_cast<size_t>(w) * h * 4, 0);
    vrt::FrameParams params;
    vrt::cameraLookAt(params.camera, eye, at);
    params.camera.fovY = 0.9f;
    vrt::RenderTarget target;
    target.data = pixels.data();
    target.width = w;
    target.height = h;
    target.pitch = w * 4;
    renderer.resize(w, h);
    renderer.render(params, target);
    return pixels;
}

std::vector<uint8_t> render(vrt::IRenderer& renderer, uint32_t w, uint32_t h) {
    return renderFrom(renderer, w, h, {2.2f, 1.4f, 2.8f}, {0.5f, 0.5f, 0.5f});
}

void testCpuRender() {
    vxe::Material red;
    vxe::materialPreset("plastic", red);
    const vxe::World world = vxe::makeFirstCubeWorld(red);
    auto renderer = vxe::makeCpuCubeRenderer(world);
    const auto a = render(*renderer, 64, 36);
    const auto b = render(*renderer, 64, 36);
    expect(a == b, "cpu render is deterministic");
    const uint8_t* center = &a[(18 * 64 + 32) * 4];
    expect(center[0] > center[1] + 30 && center[0] > center[2] + 30,
           "center pixel shows the red cube");
    const uint8_t* corner = &a[0];
    expect(corner[2] > corner[0], "corner pixel shows the blue sky");
}

int testCuda() {
    vxe::Material gold;
    vxe::materialPreset("gold", gold);
    vxe::World world = vxe::makeFirstCubeWorld(gold);
    std::string error;
    auto cuda = vxe::makeCudaCubeRenderer(world, error);
    if (!cuda) {
        std::fprintf(stderr, "SKIP: no CUDA renderer (%s)\n", error.c_str());
        return 77;
    }
    auto cpu = vxe::makeCpuCubeRenderer(world);
    for (int pass = 0; pass < 2; ++pass) {
        const auto gpuPixels = render(*cuda, 160, 90);
        const auto cpuPixels = render(*cpu, 160, 90);
        int maxDiff = 0;
        size_t bigDiffs = 0;
        for (size_t i = 0; i < gpuPixels.size(); ++i) {
            const int d = std::abs(static_cast<int>(gpuPixels[i]) - static_cast<int>(cpuPixels[i]));
            if (d > maxDiff) maxDiff = d;
            if (d > 2) ++bigDiffs;
        }
        std::printf("pass %d: max channel diff %d, %zu values > 2\n", pass, maxDiff, bigDiffs);
        // Fast-math differences are allowed; a handful of edge pixels may differ.
        expect(bigDiffs < gpuPixels.size() / 200, "cuda matches cpu renderer");
        // Second pass: change the world and check the GPU picks it up.
        world.editMaterial(0).baseColor = {0.1f, 0.3f, 0.9f};
        world.addCube({1, 0, 0}, 0);
    }
    // The full scene: glossy metal, water, shadows. Same seeds on both sides.
    vxe::World house = vxe::makeHouseWorld();
    auto houseCuda = vxe::makeCudaCubeRenderer(house, error);
    if (!houseCuda) {
        expect(false, "cuda renderer for house world");
        return 0;
    }
    auto houseCpu = vxe::makeCpuCubeRenderer(house);
    const vrt::Vec3 eye{vxe::kHouseEye[0], vxe::kHouseEye[1], vxe::kHouseEye[2]};
    const vrt::Vec3 at{vxe::kHouseTarget[0], vxe::kHouseTarget[1], vxe::kHouseTarget[2]};
    const auto gpuPixels = renderFrom(*houseCuda, 160, 90, eye, at);
    const auto cpuPixels = renderFrom(*houseCpu, 160, 90, eye, at);
    size_t bigDiffs = 0;
    for (size_t i = 0; i < gpuPixels.size(); ++i) {
        const int d = static_cast<int>(gpuPixels[i]) - static_cast<int>(cpuPixels[i]);
        if (std::abs(d) > 2) ++bigDiffs;
    }
    std::printf("house: %zu values > 2\n", bigDiffs);
    expect(bigDiffs < gpuPixels.size() / 100, "cuda matches cpu on the house world");
    return 0;
}

}  // namespace

int main(int argc, char** argv) {
    if (argc > 1 && std::strcmp(argv[1], "--cuda") == 0) {
        const int rc = testCuda();
        if (rc != 0) return rc;
    } else {
        testWorld();
        testTrace();
        testCpuRender();
        testTransparency();
        testHouseWorld();
    }
    if (failures != 0) {
        std::fprintf(stderr, "%d check(s) failed\n", failures);
        return 1;
    }
    std::printf("ok\n");
    return 0;
}
