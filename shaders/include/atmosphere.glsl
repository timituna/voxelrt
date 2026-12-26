// How air and dust scatter the light of the sun (design v4 9.2). S. Hillaire, "A Scalable and Production Ready Sky and
// Atmosphere Rendering Technique", 2020; the tables of lost light are laid out as by E. Bruneton, 2008. All lengths are in
// kilometres, and a place is given by its distance from the middle of the planet and by the direction upwards.
#ifndef VX_ATMOSPHERE_GLSL
#define VX_ATMOSPHERE_GLSL

const float kTopRadius = kPlanetRadius + kAirTop;
const float kDustForward = 0.8;   // how much of the light dust sends on ahead
const vec3 kGround = vec3(0.25);  // what of the light the ground gives back

struct Air {   // at one place, for each kilometre
    vec3 scattersAir;
    float scattersDust;
    vec3 loses;   // scattered or absorbed
};
Air airAt(float radius) {
    const float height = max(radius - kPlanetRadius, 0.0);
    Air air;
    air.scattersAir = kAirScatters * exp(-height / kAirHeight);
    const float dust = scene.dust * exp(-height / kDustHeight);
    air.scattersDust = kDustScatters * dust;
    air.loses = air.scattersAir + vec3((kDustScatters + kDustAbsorbs) * dust) + kOzoneAbsorbs * max(0.0, 1.0 - abs(height - 25.0) / 15.0);
    return air;
}

// How far a ray goes until it leaves the air, `up` being the cosine to the direction upwards. isGround: it hits the planet.
float throughAir(float radius, float up, out bool isGround) {
    const float across = radius * radius * (up * up - 1.0);
    const float ground = across + kPlanetRadius * kPlanetRadius;
    isGround = up < 0.0 && ground >= 0.0;
    return max(isGround ? -radius * up - sqrt(ground) : -radius * up + sqrt(max(across + kTopRadius * kTopRadius, 0.0)), 0.0);
}

// The table of what arrives of light on the way to the upper end of the air.
void fromPlaceInTable(vec2 at, out float radius, out float up) {
    const float widest = sqrt(kTopRadius * kTopRadius - kPlanetRadius * kPlanetRadius), rho = widest * at.y;
    radius = sqrt(rho * rho + kPlanetRadius * kPlanetRadius);
    const float shortest = kTopRadius - radius, distance = mix(shortest, rho + widest, at.x);
    up = distance < 1e-4 ? 1.0 : clamp((widest * widest - rho * rho - distance * distance) / (2.0 * radius * distance), -1.0, 1.0);
}
vec2 placeInTable(float radius, float up) {
    const float widest = sqrt(kTopRadius * kTopRadius - kPlanetRadius * kPlanetRadius);
    const float rho = sqrt(max(radius * radius - kPlanetRadius * kPlanetRadius, 0.0));
    const float distance = max(-radius * up + sqrt(max(radius * radius * (up * up - 1.0) + kTopRadius * kTopRadius, 0.0)), 0.0);
    const float shortest = kTopRadius - radius;
    return clamp(vec2((distance - shortest) / max(rho + widest - shortest, 1e-4), rho / widest), 0.0, 1.0);
}
vec3 arrivesFrom(float radius, float up) {   // of the sun
    const vec2 at = placeInTable(radius, up) * vec2(kLostSize - 1u);
    const uvec2 low = min(uvec2(at), kLostSize - 2u);
    const vec2 f = at - vec2(low);
    const uint i = low.y * kLostSize.x + low.x;
    const vec3 light = mix(mix(skyLost[i].rgb, skyLost[i + 1u].rgb, f.x), mix(skyLost[i + kLostSize.x].rgb, skyLost[i + kLostSize.x + 1u].rgb, f.x), f.y);
    // The planet hides the sun, whose disc is half a degree wide.
    const float horizon = -sqrt(max(1.0 - kPlanetRadius * kPlanetRadius / (radius * radius), 0.0));
    return light * smoothstep(-0.0047, 0.0047, up - horizon);
}

// Light that was scattered more than once, the same in all directions.
vec3 spreadAt(float radius, float up) {
    const vec2 at = clamp(vec2(0.5 + 0.5 * up, (radius - kPlanetRadius) / kAirTop), 0.0, 1.0) * vec2(kSpreadSize - 1u);
    const uvec2 low = min(uvec2(at), kSpreadSize - 2u);
    const vec2 f = at - vec2(low);
    const uint i = low.y * kSpreadSize.x + low.x;
    return mix(mix(skySpread[i].rgb, skySpread[i + 1u].rgb, f.x), mix(skySpread[i + kSpreadSize.x].rgb, skySpread[i + kSpreadSize.x + 1u].rgb, f.x), f.y);
}

float airPhase(float cosine) { return 3.0 / (16.0 * PI) * (1.0 + cosine * cosine); }
float dustPhase(float cosine) {
    const float g = kDustForward, d = 1.0 + g * g - 2.0 * g * cosine;
    return 3.0 / (8.0 * PI) * (1.0 - g * g) * (1.0 + cosine * cosine) / ((2.0 + g * g) * d * sqrt(d));
}

#endif
