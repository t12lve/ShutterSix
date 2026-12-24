// SPDX-License-Identifier: GPL-3.0-or-later
#include "spline_path.h"

#include "../optics/focal_math.h"

#include <Windows.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdlib>
#include <fstream>
#include <sstream>
#include <string_view>

#pragma warning(push, 0)
#include <nlohmann/json.hpp>
#pragma warning(pop)

namespace s6::paths {

namespace {

using json = nlohmann::json;

struct Vec3 {
    float x = 0.0f;
    float y = 0.0f;
    float z = 0.0f;
};

Vec3 Add(Vec3 a, Vec3 b) noexcept {
    return {a.x + b.x, a.y + b.y, a.z + b.z};
}

Vec3 Sub(Vec3 a, Vec3 b) noexcept {
    return {a.x - b.x, a.y - b.y, a.z - b.z};
}

Vec3 Scale(Vec3 a, float s) noexcept {
    return {a.x * s, a.y * s, a.z * s};
}

float Dist(Vec3 a, Vec3 b) noexcept {
    const float dx = b.x - a.x;
    const float dy = b.y - a.y;
    const float dz = b.z - a.z;
    return std::sqrt(dx * dx + dy * dy + dz * dz);
}

// Centripetal Catmull-Rom spline (alpha = 0.5) using Barry-Goldman pyramidal formulation.
// Guards degenerate/coincident control points gracefully.
Vec3 CatmullRomCentripetal(Vec3 p0, Vec3 p1, Vec3 p2, Vec3 p3, float u) noexcept {
    constexpr float kMinStep = 1e-4f;
    const float dt01 = (std::max)(std::sqrt(Dist(p0, p1)), kMinStep);
    const float dt12 = (std::max)(std::sqrt(Dist(p1, p2)), kMinStep);
    const float dt23 = (std::max)(std::sqrt(Dist(p2, p3)), kMinStep);

    const float t0 = 0.0f;
    const float t1 = t0 + dt01;
    const float t2 = t1 + dt12;
    const float t3 = t2 + dt23;
    const float t = t1 + std::clamp(u, 0.0f, 1.0f) * (t2 - t1);

    const Vec3 a1 = Add(Scale(p0, (t1 - t) / (t1 - t0)), Scale(p1, (t - t0) / (t1 - t0)));
    const Vec3 a2 = Add(Scale(p1, (t2 - t) / (t2 - t1)), Scale(p2, (t - t1) / (t2 - t1)));
    const Vec3 a3 = Add(Scale(p2, (t3 - t) / (t3 - t2)), Scale(p3, (t - t2) / (t3 - t2)));

    const Vec3 b1 = Add(Scale(a1, (t2 - t) / (t2 - t0)), Scale(a2, (t - t0) / (t2 - t0)));
    const Vec3 b2 = Add(Scale(a2, (t3 - t) / (t3 - t1)), Scale(a3, (t - t1) / (t3 - t1)));

    return Add(Scale(b1, (t2 - t) / (t2 - t1)), Scale(b2, (t - t1) / (t2 - t1)));
}

// Uniform Catmull-Rom for scalar attributes with gentle fallback for endpoints.
float CatmullRomScalar(float v0, float v1, float v2, float v3, float u) noexcept {
    const float u2 = u * u;
    const float u3 = u2 * u;
    return 0.5f * ((2.0f * v1) +
                   (-v0 + v2) * u +
                   (2.0f * v0 - 5.0f * v1 + 4.0f * v2 - v3) * u2 +
                   (-v0 + 3.0f * v1 - 3.0f * v2 + v3) * u3);
}

float ApplyEaseInOut(float u) noexcept {
    const float t = std::clamp(u, 0.0f, 1.0f);
    return t * t * (3.0f - 2.0f * t);
}

// Deterministic hash-based 1D value noise in [-1, 1].
float Hash1D(std::int64_t n, std::uint32_t seed) noexcept {
    std::uint64_t x = static_cast<std::uint64_t>(n) * 0x9E3779B97F4A7C15ULL;
    x ^= static_cast<std::uint64_t>(seed) * 0xBF58476D1CE4E5B9ULL;
    x = (x ^ (x >> 30)) * 0xBF58476D1CE4E5B9ULL;
    x = (x ^ (x >> 27)) * 0x94D049BB133111EBULL;
    x ^= (x >> 31);
    const double unit = static_cast<double>(x >> 11) * (1.0 / 9007199254740992.0);
    return static_cast<float>(unit * 2.0 - 1.0);
}

float ValueNoise1D(double x, std::uint32_t seed) noexcept {
    const double fl = std::floor(x);
    const std::int64_t i = static_cast<std::int64_t>(fl);
    const float f = static_cast<float>(x - fl);
    const float s = f * f * (3.0f - 2.0f * f);
    const float a = Hash1D(i, seed);
    const float b = Hash1D(i + 1, seed);
    return a + (b - a) * s;
}

float Fbm1D(double t, std::uint32_t seed) noexcept {
    float sum = 0.0f;
    float amp = 0.5f;
    double freq = 1.0;
    float norm = 0.0f;
    for (int oct = 0; oct < 3; ++oct) {
        sum += amp * ValueNoise1D(t * freq, seed + static_cast<std::uint32_t>(oct) * 97u);
        norm += amp;
        amp *= 0.5f;
        freq *= 2.07;
    }
    return (norm > 0.0f) ? (sum / norm) : 0.0f;
}

float WrapTimeOfDay(float hours) noexcept {
    if (!std::isfinite(hours)) {
        return 12.0f;
    }
    float h = std::fmod(hours, 24.0f);
    if (h < 0.0f) {
        h += 24.0f;
    }
    return h;
}

float LerpTimeOfDay(float a, float b, float u) noexcept {
    const float ha = WrapTimeOfDay(a);
    const float hb = WrapTimeOfDay(b);
    float diff = hb - ha;
    if (diff > 12.0f) {
        diff -= 24.0f;
    } else if (diff < -12.0f) {
        diff += 24.0f;
    }
    return WrapTimeOfDay(ha + diff * u);
}

std::string Trim(std::string_view sv) {
    while (!sv.empty() && (sv.front() == ' ' || sv.front() == '\t' || sv.front() == '\r')) {
        sv.remove_prefix(1);
    }
    while (!sv.empty() && (sv.back() == ' ' || sv.back() == '\t' || sv.back() == '\r')) {
        sv.remove_suffix(1);
    }
    return std::string(sv);
}

float ParseFloat(const std::string& s, float fallback) noexcept {
    if (s.empty()) {
        return fallback;
    }
    char* end = nullptr;
    const float v = std::strtof(s.c_str(), &end);
    if (end == s.c_str() || !std::isfinite(v)) {
        return fallback;
    }
    return v;
}

PathNode NodeFromJson(const json& j) {
    PathNode n{};
    n.x = j.value("x", 0.0f);
    n.y = j.value("y", 0.0f);
    n.z = j.value("z", 0.0f);
    n.pitch = j.value("pitch", 0.0f);
    n.yaw = j.value("yaw", 0.0f);
    n.roll = j.value("roll", 0.0f);
    n.vFovDeg = optics::ClampVFovDeg(j.value("vFovDeg", 50.0f));
    n.overrideTimeOfDay = j.value("overrideTimeOfDay", false);
    n.timeOfDayHours = WrapTimeOfDay(j.value("timeOfDayHours", 12.0f));
    n.lutIntensity = std::clamp(j.value("lutIntensity", 1.0f), 0.0f, 1.0f);
    n.dofFocusDist = (std::max)(j.value("dofFocusDist", 10.0f), 0.001f);
    n.dofAperture = std::clamp(j.value("dofAperture", 4.0f), 1.0f, 32.0f);
    n.fisheyeStrength = std::clamp(j.value("fisheyeStrength", 0.0f), 0.0f, 1.5f);
    n.durationSec = (std::max)(j.value("durationSec", 3.0f), 0.05f);
    n.easeInOut = j.value("easeInOut", true);
    return n;
}

json NodeToJson(const PathNode& n) {
    return json{
        {"x", n.x},
        {"y", n.y},
        {"z", n.z},
        {"pitch", n.pitch},
        {"yaw", n.yaw},
        {"roll", n.roll},
        {"vFovDeg", optics::ClampVFovDeg(n.vFovDeg)},
        {"overrideTimeOfDay", n.overrideTimeOfDay},
        {"timeOfDayHours", WrapTimeOfDay(n.timeOfDayHours)},
        {"lutIntensity", n.lutIntensity},
        {"dofFocusDist", n.dofFocusDist},
        {"dofAperture", n.dofAperture},
        {"fisheyeStrength", n.fisheyeStrength},
        {"durationSec", (std::max)(n.durationSec, 0.05f)},
        {"easeInOut", n.easeInOut}
    };
}

} // namespace

float WrapAngleDeg(float deg) noexcept {
    if (!std::isfinite(deg)) {
        return 0.0f;
    }
    float w = std::fmod(deg, 360.0f);
    if (w > 180.0f) {
        w -= 360.0f;
    } else if (w <= -180.0f) {
        w += 360.0f;
    }
    return w;
}

float ShortestAngleDeltaDeg(float fromDeg, float toDeg) noexcept {
    return WrapAngleDeg(toDeg - fromDeg);
}

PathNode WorldToPlayerLocal(const PathNode& worldNode, const float playerPos[3], float playerHeadingRad) noexcept {
    PathNode local = worldNode;
    const float dx = worldNode.x - playerPos[0];
    const float dy = worldNode.y - playerPos[1];
    const float dz = worldNode.z - playerPos[2];
    const float c = std::cos(playerHeadingRad);
    const float s = std::sin(playerHeadingRad);
    // Inverse of rotation by +playerHeadingRad around +Z.
    local.x = c * dx + s * dy;
    local.y = -s * dx + c * dy;
    local.z = dz;
    local.yaw = WrapAngleDeg(worldNode.yaw - optics::RadToDeg(playerHeadingRad));
    return local;
}

PathNode PlayerLocalToWorld(const PathNode& localNode, const float playerPos[3], float playerHeadingRad) noexcept {
    PathNode world = localNode;
    const float c = std::cos(playerHeadingRad);
    const float s = std::sin(playerHeadingRad);
    // Forward rotation by +playerHeadingRad around +Z (yaw=0 faces +Y, +yaw CCW toward -X).
    world.x = playerPos[0] + (c * localNode.x - s * localNode.y);
    world.y = playerPos[1] + (s * localNode.x + c * localNode.y);
    world.z = playerPos[2] + localNode.z;
    world.yaw = WrapAngleDeg(localNode.yaw + optics::RadToDeg(playerHeadingRad));
    return world;
}

HandheldShakeOffset EvaluateHandheldShake(double elapsedSec, float amplitude, float frequency) noexcept {
    HandheldShakeOffset out{};
    if (!std::isfinite(elapsedSec) || !(amplitude > 0.0f) || !(frequency > 0.0f)) {
        return out;
    }
    const double t = elapsedSec * static_cast<double>(frequency);
    out.posOffset[0] = amplitude * Fbm1D(t, 0x1101u);
    out.posOffset[1] = amplitude * Fbm1D(t, 0x2202u);
    out.posOffset[2] = amplitude * Fbm1D(t, 0x3303u) * 0.7f;

    // Gentle rotational breathing proportional to translational shake amplitude.
    const float rotScaleDeg = amplitude * 3.5f;
    out.rotOffsetDeg[0] = rotScaleDeg * Fbm1D(t * 0.85, 0x4404u);
    out.rotOffsetDeg[1] = rotScaleDeg * Fbm1D(t * 0.80, 0x5505u);
    out.rotOffsetDeg[2] = rotScaleDeg * Fbm1D(t * 0.65, 0x6606u) * 0.6f;
    return out;
}

std::size_t PathManager::CreatePath(const std::string& name) {
    CameraPath p{};
    p.name = name.empty() ? ("Path " + std::to_string(paths_.size() + 1)) : name;
    paths_.push_back(std::move(p));
    return paths_.size() - 1;
}

bool PathManager::DeletePath(std::size_t pathIndex) {
    if (pathIndex >= paths_.size()) {
        return false;
    }
    paths_.erase(paths_.begin() + static_cast<std::ptrdiff_t>(pathIndex));
    return true;
}

bool PathManager::RenamePath(std::size_t pathIndex, const std::string& newName) {
    if (pathIndex >= paths_.size() || newName.empty()) {
        return false;
    }
    paths_[pathIndex].name = newName;
    return true;
}

const CameraPath* PathManager::GetPath(std::size_t pathIndex) const noexcept {
    if (pathIndex >= paths_.size()) {
        return nullptr;
    }
    return &paths_[pathIndex];
}

CameraPath* PathManager::GetPathMutable(std::size_t pathIndex) noexcept {
    if (pathIndex >= paths_.size()) {
        return nullptr;
    }
    return &paths_[pathIndex];
}

bool PathManager::AppendNode(std::size_t pathIndex, const PathNode& node) {
    CameraPath* p = GetPathMutable(pathIndex);
    if (!p) {
        return false;
    }
    p->nodes.push_back(node);
    return true;
}

bool PathManager::InsertNode(std::size_t pathIndex, std::size_t nodeIndex, const PathNode& node) {
    CameraPath* p = GetPathMutable(pathIndex);
    if (!p || nodeIndex > p->nodes.size()) {
        return false;
    }
    p->nodes.insert(p->nodes.begin() + static_cast<std::ptrdiff_t>(nodeIndex), node);
    return true;
}

bool PathManager::ReplaceNode(std::size_t pathIndex, std::size_t nodeIndex, const PathNode& node) {
    CameraPath* p = GetPathMutable(pathIndex);
    if (!p || nodeIndex >= p->nodes.size()) {
        return false;
    }
    p->nodes[nodeIndex] = node;
    return true;
}

bool PathManager::DeleteNode(std::size_t pathIndex, std::size_t nodeIndex) {
    CameraPath* p = GetPathMutable(pathIndex);
    if (!p || nodeIndex >= p->nodes.size()) {
        return false;
    }
    p->nodes.erase(p->nodes.begin() + static_cast<std::ptrdiff_t>(nodeIndex));
    return true;
}

bool PathManager::ImportLegacyWaypoints(const std::filesystem::path& viceCamWaypointsIni,
                                        const std::string& pathName,
                                        float defaultSegmentSec) {
    std::error_code ec;
    if (!std::filesystem::exists(viceCamWaypointsIni, ec)) {
        return false;
    }
    std::ifstream file(viceCamWaypointsIni, std::ios::binary);
    if (!file) {
        return false;
    }

    std::vector<PathNode> imported;
    int expectedCount = -1;
    int currentIdx = -1;
    std::string section;

    auto ensureSlot = [&](int idx) -> PathNode* {
        if (idx < 0 || idx >= 512) {
            return nullptr;
        }
        if (static_cast<std::size_t>(idx) >= imported.size()) {
            imported.resize(static_cast<std::size_t>(idx) + 1);
            imported[static_cast<std::size_t>(idx)].durationSec = (std::max)(defaultSegmentSec, 0.05f);
        }
        return &imported[static_cast<std::size_t>(idx)];
    };

    std::string line;
    while (std::getline(file, line)) {
        if (line.size() >= 3 &&
            static_cast<unsigned char>(line[0]) == 0xEF &&
            static_cast<unsigned char>(line[1]) == 0xBB &&
            static_cast<unsigned char>(line[2]) == 0xBF) {
            line.erase(0, 3);
        }
        const std::string trimmed = Trim(line);
        if (trimmed.empty() || trimmed[0] == ';' || trimmed[0] == '#') {
            continue;
        }
        if (trimmed.front() == '[' && trimmed.back() == ']') {
            section = Trim(std::string_view(trimmed).substr(1, trimmed.size() - 2));
            currentIdx = -1;
            if (section.size() > 2 && section[0] == 'w' && section[1] == 'p') {
                char* end = nullptr;
                const long idx = std::strtol(section.c_str() + 2, &end, 10);
                if (end != section.c_str() + 2 && *end == '\0' && idx >= 0 && idx < 512) {
                    currentIdx = static_cast<int>(idx);
                    (void)ensureSlot(currentIdx);
                }
            }
            continue;
        }

        const std::size_t eq = trimmed.find('=');
        if (eq == std::string::npos) {
            continue;
        }
        const std::string key = Trim(std::string_view(trimmed).substr(0, eq));
        const std::string val = Trim(std::string_view(trimmed).substr(eq + 1));

        if (section == "waypoints" && key == "count") {
            char* end = nullptr;
            const long cnt = std::strtol(val.c_str(), &end, 10);
            if (end != val.c_str() && cnt >= 0) {
                expectedCount = static_cast<int>((std::min)(cnt, 512L));
            }
            continue;
        }

        if (currentIdx >= 0) {
            PathNode* n = ensureSlot(currentIdx);
            if (!n) {
                continue;
            }
            if (key == "x") n->x = ParseFloat(val, n->x);
            else if (key == "y") n->y = ParseFloat(val, n->y);
            else if (key == "z") n->z = ParseFloat(val, n->z);
            else if (key == "pitch") n->pitch = ParseFloat(val, n->pitch);
            else if (key == "yaw") n->yaw = ParseFloat(val, n->yaw);
            else if (key == "roll") n->roll = ParseFloat(val, n->roll);
            else if (key == "fov") n->vFovDeg = optics::ClampVFovDeg(ParseFloat(val, n->vFovDeg));
        }
    }

    if (expectedCount >= 0 && static_cast<std::size_t>(expectedCount) < imported.size()) {
        imported.resize(static_cast<std::size_t>(expectedCount));
    }
    if (imported.empty()) {
        return false;
    }

    CameraPath path{};
    path.name = pathName.empty() ? "Imported Waypoints" : pathName;
    path.nodes = std::move(imported);
    paths_.push_back(std::move(path));
    return true;
}

float PathManager::TotalDuration(const CameraPath& path) noexcept {
    const std::size_t n = path.nodes.size();
    if (n < 2) {
        return 0.0f;
    }
    const std::size_t segCount = path.loop ? n : (n - 1);
    float total = 0.0f;
    for (std::size_t i = 0; i < segCount; ++i) {
        total += (std::max)(path.nodes[i].durationSec, 0.05f);
    }
    return total;
}

EvaluatedCameraSample PathManager::Evaluate(const CameraPath& path,
                                            double timeSec,
                                            bool applyShake,
                                            const float* playerPos,
                                            float playerHeadingRad) noexcept {
    EvaluatedCameraSample out{};
    const std::size_t n = path.nodes.size();
    if (n == 0) {
        return out;
    }

    auto fillFromSingle = [&](const PathNode& node) {
        PathNode resolved = node;
        if (path.playerRelative && playerPos != nullptr) {
            resolved = PlayerLocalToWorld(node, playerPos, playerHeadingRad);
        }
        out.x = resolved.x;
        out.y = resolved.y;
        out.z = resolved.z;
        out.pitch = resolved.pitch;
        out.yaw = WrapAngleDeg(resolved.yaw);
        out.roll = WrapAngleDeg(resolved.roll);
        out.vFovDeg = optics::ClampVFovDeg(resolved.vFovDeg);
        out.focalMm = optics::VFovDegToFocalMm(out.vFovDeg);
        out.overrideTimeOfDay = resolved.overrideTimeOfDay;
        out.timeOfDayHours = WrapTimeOfDay(resolved.timeOfDayHours);
        out.lutIntensity = resolved.lutIntensity;
        out.dofFocusDist = resolved.dofFocusDist;
        out.dofAperture = resolved.dofAperture;
        out.fisheyeStrength = resolved.fisheyeStrength;
    };

    if (n == 1) {
        fillFromSingle(path.nodes[0]);
        if (applyShake && path.shakeAmplitude > 0.0f) {
            const HandheldShakeOffset shake = EvaluateHandheldShake(timeSec, path.shakeAmplitude, path.shakeFrequency);
            for (int i = 0; i < 3; ++i) {
                out.shakePos[i] = shake.posOffset[i];
                out.shakeRotDeg[i] = shake.rotOffsetDeg[i];
            }
            out.x += shake.posOffset[0];
            out.y += shake.posOffset[1];
            out.z += shake.posOffset[2];
            out.pitch += shake.rotOffsetDeg[0];
            out.yaw = WrapAngleDeg(out.yaw + shake.rotOffsetDeg[1]);
            out.roll = WrapAngleDeg(out.roll + shake.rotOffsetDeg[2]);
        }
        return out;
    }

    const std::size_t segCount = path.loop ? n : (n - 1);
    const double total = static_cast<double>(TotalDuration(path));
    double t = std::isfinite(timeSec) ? timeSec : 0.0;
    if (path.loop && total > 0.0) {
        t = std::fmod(t, total);
        if (t < 0.0) {
            t += total;
        }
    } else {
        t = std::clamp(t, 0.0, total);
    }
    const bool single = path.singleMove && !path.loop;
    if (single && path.nodes[0].easeInOut && total > 0.0) {
        t = total * static_cast<double>(ApplyEaseInOut(static_cast<float>(t / total)));
    }

    std::size_t segIdx = segCount - 1;
    double localT = 0.0;
    double accum = 0.0;
    for (std::size_t i = 0; i < segCount; ++i) {
        const double segDur = static_cast<double>((std::max)(path.nodes[i].durationSec, 0.05f));
        if (t <= accum + segDur || i + 1 == segCount) {
            segIdx = i;
            localT = std::clamp((t - accum) / segDur, 0.0, 1.0);
            break;
        }
        accum += segDur;
    }

    auto fetchPos = [&](std::ptrdiff_t idx) -> Vec3 {
        if (path.loop) {
            const std::ptrdiff_t count = static_cast<std::ptrdiff_t>(n);
            std::ptrdiff_t wrapped = idx % count;
            if (wrapped < 0) {
                wrapped += count;
            }
            const PathNode& nd = path.nodes[static_cast<std::size_t>(wrapped)];
            return {nd.x, nd.y, nd.z};
        }
        if (idx < 0) {
            const Vec3 a = {path.nodes[0].x, path.nodes[0].y, path.nodes[0].z};
            const Vec3 b = {path.nodes[1].x, path.nodes[1].y, path.nodes[1].z};
            return Sub(Scale(a, 2.0f), b);
        }
        if (idx >= static_cast<std::ptrdiff_t>(n)) {
            const Vec3 a = {path.nodes[n - 1].x, path.nodes[n - 1].y, path.nodes[n - 1].z};
            const Vec3 b = {path.nodes[n - 2].x, path.nodes[n - 2].y, path.nodes[n - 2].z};
            return Sub(Scale(a, 2.0f), b);
        }
        const PathNode& nd = path.nodes[static_cast<std::size_t>(idx)];
        return {nd.x, nd.y, nd.z};
    };

    auto fetchNode = [&](std::ptrdiff_t idx) -> const PathNode& {
        if (path.loop) {
            const std::ptrdiff_t count = static_cast<std::ptrdiff_t>(n);
            std::ptrdiff_t wrapped = idx % count;
            if (wrapped < 0) {
                wrapped += count;
            }
            return path.nodes[static_cast<std::size_t>(wrapped)];
        }
        const std::ptrdiff_t clamped = std::clamp<std::ptrdiff_t>(idx, 0, static_cast<std::ptrdiff_t>(n - 1));
        return path.nodes[static_cast<std::size_t>(clamped)];
    };

    const std::ptrdiff_t i1 = static_cast<std::ptrdiff_t>(segIdx);
    const PathNode& n0 = fetchNode(i1 - 1);
    const PathNode& n1 = fetchNode(i1);
    const PathNode& n2 = fetchNode(i1 + 1);
    const PathNode& n3 = fetchNode(i1 + 2);

    const float uRaw = static_cast<float>(localT);
    const float u = (n1.easeInOut && !single) ? ApplyEaseInOut(uRaw) : uRaw;

    const Vec3 pos = CatmullRomCentripetal(
        fetchPos(i1 - 1), fetchPos(i1), fetchPos(i1 + 1), fetchPos(i1 + 2), u);

    const bool extendFirst = single && segIdx == 0;
    const bool extendLast = single && segIdx + 1 == segCount;
    auto interp4 = [&](float v0, float v1, float v2, float v3) -> float {
        return CatmullRomScalar(extendFirst ? 2.0f * v1 - v2 : v0, v1, v2, extendLast ? 2.0f * v2 - v1 : v3, u);
    };

    // Unwrap angles around n1 so Catmull-Rom takes the shortest arc without flipping at +/-180.
    auto interpAngle = [&](float a0, float a1, float a2, float a3) -> float {
        const float u0 = a1 + ShortestAngleDeltaDeg(a1, a0);
        const float u1 = a1;
        const float u2 = a1 + ShortestAngleDeltaDeg(a1, a2);
        const float u3 = u2 + ShortestAngleDeltaDeg(u2, a3);
        return WrapAngleDeg(interp4(u0, u1, u2, u3));
    };

    PathNode interp{};
    interp.x = pos.x;
    interp.y = pos.y;
    interp.z = pos.z;
    interp.pitch = interpAngle(n0.pitch, n1.pitch, n2.pitch, n3.pitch);
    interp.yaw = interpAngle(n0.yaw, n1.yaw, n2.yaw, n3.yaw);
    interp.roll = interpAngle(n0.roll, n1.roll, n2.roll, n3.roll);
    interp.vFovDeg = optics::ClampVFovDeg(interp4(n0.vFovDeg, n1.vFovDeg, n2.vFovDeg, n3.vFovDeg));

    interp.overrideTimeOfDay = n1.overrideTimeOfDay || n2.overrideTimeOfDay;
    if (n1.overrideTimeOfDay && n2.overrideTimeOfDay) {
        interp.timeOfDayHours = LerpTimeOfDay(n1.timeOfDayHours, n2.timeOfDayHours, u);
    } else if (n1.overrideTimeOfDay) {
        interp.timeOfDayHours = WrapTimeOfDay(n1.timeOfDayHours);
    } else {
        interp.timeOfDayHours = WrapTimeOfDay(n2.timeOfDayHours);
    }

    interp.lutIntensity = std::clamp(
        CatmullRomScalar(n0.lutIntensity, n1.lutIntensity, n2.lutIntensity, n3.lutIntensity, u), 0.0f, 1.0f);
    interp.dofFocusDist = (std::max)(
        CatmullRomScalar(n0.dofFocusDist, n1.dofFocusDist, n2.dofFocusDist, n3.dofFocusDist, u), 0.001f);
    interp.dofAperture = std::clamp(
        CatmullRomScalar(n0.dofAperture, n1.dofAperture, n2.dofAperture, n3.dofAperture, u), 1.0f, 32.0f);
    interp.fisheyeStrength = std::clamp(
        CatmullRomScalar(n0.fisheyeStrength, n1.fisheyeStrength, n2.fisheyeStrength, n3.fisheyeStrength, u), 0.0f, 1.5f);

    if (path.playerRelative && playerPos != nullptr) {
        interp = PlayerLocalToWorld(interp, playerPos, playerHeadingRad);
    }

    out.x = interp.x;
    out.y = interp.y;
    out.z = interp.z;
    out.pitch = interp.pitch;
    out.yaw = WrapAngleDeg(interp.yaw);
    out.roll = WrapAngleDeg(interp.roll);
    out.vFovDeg = interp.vFovDeg;
    out.focalMm = optics::VFovDegToFocalMm(out.vFovDeg);
    out.overrideTimeOfDay = interp.overrideTimeOfDay;
    out.timeOfDayHours = interp.timeOfDayHours;
    out.lutIntensity = interp.lutIntensity;
    out.dofFocusDist = interp.dofFocusDist;
    out.dofAperture = interp.dofAperture;
    out.fisheyeStrength = interp.fisheyeStrength;
    out.segmentIndex = segIdx;
    out.segmentT = uRaw;

    if (applyShake && path.shakeAmplitude > 0.0f) {
        const HandheldShakeOffset shake = EvaluateHandheldShake(timeSec, path.shakeAmplitude, path.shakeFrequency);
        for (int i = 0; i < 3; ++i) {
            out.shakePos[i] = shake.posOffset[i];
            out.shakeRotDeg[i] = shake.rotOffsetDeg[i];
        }
        out.x += shake.posOffset[0];
        out.y += shake.posOffset[1];
        out.z += shake.posOffset[2];
        out.pitch += shake.rotOffsetDeg[0];
        out.yaw = WrapAngleDeg(out.yaw + shake.rotOffsetDeg[1]);
        out.roll = WrapAngleDeg(out.roll + shake.rotOffsetDeg[2]);
    }

    return out;
}

std::filesystem::path GetDefaultPathsJsonPath() {
    wchar_t buf[MAX_PATH]{};
    const DWORD len = GetEnvironmentVariableW(L"LOCALAPPDATA", buf, MAX_PATH);
    std::filesystem::path base = (len > 0 && len < MAX_PATH) ? std::filesystem::path(buf) : std::filesystem::current_path();
    return base / L"ShutterSix" / L"ShutterSixPaths.json";
}

bool LoadPathsJson(const std::filesystem::path& path,
                   std::vector<CameraPath>& outPaths,
                   std::string* errorOut) {
    std::error_code ec;
    if (!std::filesystem::exists(path, ec)) {
        outPaths.clear();
        return true;
    }
    std::ifstream f(path, std::ios::binary);
    if (!f) {
        if (errorOut) *errorOut = "Failed to open paths JSON for reading.";
        return false;
    }

    try {
        json root;
        f >> root;
        std::vector<CameraPath> loaded;
        if (root.is_object() && root.contains("paths") && root["paths"].is_array()) {
            for (const auto& pj : root["paths"]) {
                if (!pj.is_object()) continue;
                CameraPath cp{};
                cp.name = pj.value("name", "Path");
                cp.loop = pj.value("loop", false);
                cp.playerRelative = pj.value("playerRelative", false);
                cp.singleMove = pj.value("singleMove", false);
                cp.shakeAmplitude = (std::max)(pj.value("shakeAmplitude", 0.0f), 0.0f);
                cp.shakeFrequency = (std::max)(pj.value("shakeFrequency", 1.0f), 0.01f);
                if (pj.contains("nodes") && pj["nodes"].is_array()) {
                    for (const auto& nj : pj["nodes"]) {
                        if (nj.is_object()) {
                            cp.nodes.push_back(NodeFromJson(nj));
                        }
                    }
                }
                loaded.push_back(std::move(cp));
            }
        }
        outPaths = std::move(loaded);
        return true;
    } catch (const std::exception& e) {
        if (errorOut) *errorOut = e.what();
        return false;
    }
}

bool SavePathsJson(const std::filesystem::path& path,
                   const std::vector<CameraPath>& paths,
                   std::string* errorOut) {
    try {
        std::error_code ec;
        if (path.has_parent_path()) {
            std::filesystem::create_directories(path.parent_path(), ec);
        }

        json root;
        root["schemaVersion"] = 1;
        json arr = json::array();
        for (const auto& cp : paths) {
            json nodes = json::array();
            for (const auto& n : cp.nodes) {
                nodes.push_back(NodeToJson(n));
            }
            arr.push_back(json{
                {"name", cp.name},
                {"loop", cp.loop},
                {"playerRelative", cp.playerRelative},
                {"singleMove", cp.singleMove},
                {"shakeAmplitude", cp.shakeAmplitude},
                {"shakeFrequency", cp.shakeFrequency},
                {"nodes", std::move(nodes)}
            });
        }
        root["paths"] = std::move(arr);

        const std::string body = root.dump(2);
        const std::filesystem::path tmp = path.wstring() + L".tmp";
        {
            std::ofstream f(tmp, std::ios::binary | std::ios::trunc);
            if (!f) {
                if (errorOut) *errorOut = "Failed to open temporary paths JSON for writing.";
                return false;
            }
            f.write(body.data(), static_cast<std::streamsize>(body.size()));
            if (!f) {
                if (errorOut) *errorOut = "Failed to write temporary paths JSON.";
                return false;
            }
        }
        if (MoveFileExW(tmp.c_str(), path.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH) == FALSE) {
            if (errorOut) *errorOut = "Failed to atomically replace paths JSON.";
            return false;
        }
        return true;
    } catch (const std::exception& e) {
        if (errorOut) *errorOut = e.what();
        return false;
    }
}

} // namespace s6::paths
