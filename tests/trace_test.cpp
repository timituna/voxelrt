// Regression tests for the voxel DDA. The bug these are built around: hit points
// were reported relative to the grid entry instead of the ray origin, so shadow
// rays started from a camera-dependent position and shadows swung with the view.
#include <cmath>
#include <cstdio>
#include <cstdint>
#include <vector>

#include "render/voxel_trace.h"
#include "vrt/camera.h"
#include "vrt/scene.h"

namespace {

int g_failures = 0;

void check(bool condition, const char* message) {
    if (!condition) {
        std::printf("FAIL: %s\n", message);
        ++g_failures;
    }
}

bool projectWorldPoint(const vrt::Camera& camera, vrt::Vec3 point, uint32_t width, uint32_t height,
                       float& pixelX, float& pixelY) {
    const vrt::Vec3 forward = vrt::cameraForward(camera);
    const vrt::Vec3 right = vrt::cameraRight(camera);
    const vrt::Vec3 up = vrt::cameraUp(camera);
    const vrt::Vec3 rel = point - camera.position;
    const float depth = vrt::dot(rel, forward);
    if (depth <= 1e-3f) return false;
    const float aspect = static_cast<float>(width) / static_cast<float>(height);
    const float tanHalf = std::tan(0.5f * camera.fovY);
    const float ndcX = vrt::dot(rel, right) / (depth * tanHalf * aspect);
    const float ndcY = vrt::dot(rel, up) / (depth * tanHalf);
    pixelX = (ndcX + 1.0f) * 0.5f * static_cast<float>(width) - 0.5f;
    pixelY = (1.0f - ndcY) * 0.5f * static_cast<float>(height) - 0.5f;
    return pixelX >= 0.0f && pixelY >= 0.0f && pixelX < static_cast<float>(width) &&
           pixelY < static_cast<float>(height);
}

bool shadowedAt(const vrt::SceneView& view, vrt::Vec3 surfacePoint) {
    const vrt::Vec3 toSun = vrt::normalize(-view.sunDirection);
    vrt::Ray ray;
    ray.origin = surfacePoint + vrt::Vec3{0.0f, 1.0f, 0.0f} * 0.05f;
    ray.direction = toSun;
    return vrt::traceVoxels(view, ray, 2048.0f).hit;
}

// Slow reference traversal: march the ray and report the first occupied sample.
bool bruteForceTrace(const vrt::SceneView& view, const vrt::Ray& ray, float maxDistance,
                     float step, vrt::Vec3& firstHit) {
    for (float t = 0.0f; t <= maxDistance; t += step) {
        const vrt::Vec3 p = ray.origin + ray.direction * t;
        if (p.x < 0.0f || p.y < 0.0f || p.z < 0.0f || p.x >= view.dimX || p.y >= view.dimY ||
            p.z >= view.dimZ) {
            continue;
        }
        const int x = static_cast<int>(p.x);
        const int y = static_cast<int>(p.y);
        const int z = static_cast<int>(p.z);
        const uint8_t material = view.cells[vrt::voxelIndex(x, y, z, view.dimX, view.dimY)];
        if (material != 0) {
            firstHit = p;
            return true;
        }
    }
    return false;
}

vrt::Camera orbitCamera(float azimuthRadians) {
    const vrt::Vec3 target{30.0f, 16.0f, 30.0f};
    const vrt::Vec3 eye{target.x + 78.0f * std::cos(azimuthRadians), 42.0f,
                        target.z + 78.0f * std::sin(azimuthRadians)};
    vrt::Camera camera;
    vrt::cameraLookAt(camera, eye, target);
    return camera;
}

// 1) DDA cell/entry distance must agree with brute-force marching.
void testAgainstBruteForce(const vrt::SceneView& view) {
    const uint32_t width = 24;
    const uint32_t height = 14;
    const float step = 0.01f;
    const float maxDistance = 220.0f;
    int compared = 0;
    int mismatched = 0;
    for (int viewIndex = 0; viewIndex < 8; ++viewIndex) {
        const vrt::Camera camera = orbitCamera(3.14159265f * 2.0f * static_cast<float>(viewIndex) / 6.0f);
        for (uint32_t y = 0; y < height; ++y) {
            for (uint32_t x = 0; x < width; ++x) {
                const vrt::Ray ray = vrt::cameraRay(camera, static_cast<float>(x),
                                                    static_cast<float>(y), width, height);
                const vrt::VoxelHit hit = vrt::traceVoxels(view, ray, maxDistance);
                vrt::Vec3 brutePoint;
                const bool bruteHit = bruteForceTrace(view, ray, maxDistance, step, brutePoint);
                if (!hit.hit && !bruteHit) continue;
                if (hit.hit != bruteHit) {
                    ++mismatched;
                    if (mismatched <= 3) {
                        std::printf("  hit/miss mismatch view=%d px=%u py=%u hit=%d brute=%d\n",
                                    viewIndex, x, y, static_cast<int>(hit.hit),
                                    static_cast<int>(bruteHit));
                    }
                    continue;
                }
                if (!hit.hit || !bruteHit) continue;
                const float expectedDistance = vrt::dot(brutePoint - ray.origin, ray.direction);
                check(std::fabs(hit.t - expectedDistance) < 5.0f * step,
                      "DDA entry distance does not match brute-force march");
                const int bx = static_cast<int>(brutePoint.x);
                const int by = static_cast<int>(brutePoint.y);
                const int bz = static_cast<int>(brutePoint.z);
                if (bx != hit.x || by != hit.y || bz != hit.z) {
                    ++mismatched;
                    if (mismatched <= 3) {
                        std::printf("  cell mismatch view=%d px=%u py=%u dda=(%d,%d,%d) brute=(%d,%d,%d)\n",
                                    viewIndex, x, y, hit.x, hit.y, hit.z, bx, by, bz);
                    }
                }
                ++compared;
            }
        }
    }
    std::printf("brute-force comparisons: %d, mismatches: %d\n", compared, mismatched);
    check(compared > 300, "too few brute-force comparisons ran");
    check(mismatched == 0, "DDA/brute-force mismatches");
}

// 2) A ray aimed exactly at a known world point must report a hit point there.
//    This is the direct regression for the shadow-anchor bug.
void testAimedRayHitPoint(const vrt::SceneView& view) {
    const uint32_t width = 320;
    const uint32_t height = 200;
    int checkedPoints = 0;
    for (int viewIndex = 0; viewIndex < 4; ++viewIndex) {
        const vrt::Camera camera = orbitCamera(3.14159265f * 2.0f * static_cast<float>(viewIndex) / 4.0f);
        for (int zc = 4; zc < 60; zc += 8) {
            for (int xc = 4; xc < 60; xc += 8) {
                const vrt::Vec3 surfacePoint{static_cast<float>(xc) + 0.5f, 6.0f,
                                             static_cast<float>(zc) + 0.5f};
                float pixelX = 0.0f;
                float pixelY = 0.0f;
                if (!projectWorldPoint(camera, surfacePoint, width, height, pixelX, pixelY)) continue;
                const vrt::Ray ray = vrt::cameraRay(camera, pixelX, pixelY, width, height);
                const vrt::VoxelHit hit = vrt::traceVoxels(view, ray, 4096.0f);
                if (!hit.hit || hit.material != 1 || hit.normal.y < 0.9f) continue;
                check(std::fabs(hit.point.y - 6.0f) < 0.05f,
                      "aimed ground ray hit point is not on the ground plane");
                const float horizontalError = std::sqrt(
                    (hit.point.x - surfacePoint.x) * (hit.point.x - surfacePoint.x) +
                    (hit.point.z - surfacePoint.z) * (hit.point.z - surfacePoint.z));
                check(horizontalError < 1.0f,
                      "aimed ray hit point drifted away from the world point (camera-dependent t bug)");
                ++checkedPoints;
            }
        }
    }
    check(checkedPoints > 40, "too few aimed-ray checks ran");
}

// 3) A world point's shadow state must not depend on the camera looking at it.
void testShadowIsViewIndependent(const vrt::SceneView& view) {
    const uint32_t width = 320;
    const uint32_t height = 200;

    // Find ground points that are safely inside a shadow or safely lit (neighbour
    // mask avoids points sitting exactly on a shadow edge).
    std::vector<vrt::Vec3> samples;
    for (int z = 2; z < view.dimZ - 2 && samples.size() < 24; z += 3) {
        for (int x = 2; x < view.dimX - 2 && samples.size() < 24; x += 3) {
            const vrt::Vec3 p{static_cast<float>(x) + 0.5f, 6.0f, static_cast<float>(z) + 0.5f};
            const bool center = shadowedAt(view, p);
            bool uniform = true;
            for (int dz = -1; dz <= 1 && uniform; ++dz) {
                for (int dx = -1; dx <= 1 && uniform; ++dx) {
                    const vrt::Vec3 q{static_cast<float>(x + dx) + 0.5f, 6.0f,
                                      static_cast<float>(z + dz) + 0.5f};
                    if (shadowedAt(view, q) != center) uniform = false;
                }
            }
            if (uniform) samples.push_back(p);
        }
    }
    check(samples.size() >= 8, "not enough uniform shadow/lit samples found");

    int comparisons = 0;
    for (const vrt::Vec3& sample : samples) {
        const bool worldShadow = shadowedAt(view, sample);
        for (int viewIndex = 0; viewIndex < 3; ++viewIndex) {
            const vrt::Camera camera =
                orbitCamera(3.14159265f * 2.0f * static_cast<float>(viewIndex) / 3.0f + 0.4f);
            float pixelX = 0.0f;
            float pixelY = 0.0f;
            if (!projectWorldPoint(camera, sample, width, height, pixelX, pixelY)) continue;
            const vrt::Ray ray = vrt::cameraRay(camera, pixelX, pixelY, width, height);
            const vrt::VoxelHit hit = vrt::traceVoxels(view, ray, 4096.0f);
            if (!hit.hit || hit.material != 1 || hit.normal.y < 0.9f) continue;
            const bool renderedShadow = shadowedAt(view, hit.point);
            check(renderedShadow == worldShadow,
                  "shadow state changed with the camera (shadow anchored to the view ray)");
            ++comparisons;
        }
    }
    check(comparisons > 20, "too few shadow view-independence comparisons ran");
}

}  // namespace

int main() {
    const vrt::Scene scene = vrt::makeDemoScene();
    const vrt::SceneView view = scene.view();

    testAgainstBruteForce(view);
    testAimedRayHitPoint(view);
    testShadowIsViewIndependent(view);

    if (g_failures == 0) {
        std::printf("trace tests: ok\n");
        return 0;
    }
    std::printf("trace tests: %d failure(s)\n", g_failures);
    return 1;
}
