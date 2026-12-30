#pragma once
// Where a lamp's light comes from, in the world, worked out the same way for the live
// view, lamp shadows and the path tracer.
//
// - PointLight: a point, shining every way.
// - SpotLight: a point, shining in a cone down its -Y (Angle wide).
// - SurfaceLight: one whole side (Face) of the part it's in glows, out of that side,
//   spread Angle wide (Roblox's SurfaceLight). Outside a part it's a small 1 x 1 stud
//   square at the light, facing its own Face.
#include "SceneNode.h"

#include <glm/glm.hpp>

#include <cmath>

// A part's side as a direction in the part's own space (Roblox NormalId).
inline glm::vec3 faceVector(Face f) {
    switch (f) {
        case Face::Right:  return {1, 0, 0};
        case Face::Top:    return {0, 1, 0};
        case Face::Back:   return {0, 0, 1};
        case Face::Left:   return {-1, 0, 0};
        case Face::Bottom: return {0, -1, 0};
        default:           return {0, 0, -1};   // Front
    }
}

struct LightShape {
    glm::vec3 pos{0.0f};           // where it shines from (a surface light: the middle of the side)
    glm::vec3 dir{0.0f, -1.0f, 0.0f};   // which way it shines (spot and surface lights)
    glm::vec3 halfU{0.0f};         // surface lights: half the lit side, along its two edges
    glm::vec3 halfV{0.0f};         //   (cross(halfU, halfV) points the way it shines)
    bool      surface = false;
    // How far out from the side the light starts, so the part it's on doesn't shadow it.
    static constexpr float kLift = 0.02f;
};

// The widest a light's cone can be, in degrees (a surface light can light a whole half
// of the world in front of it; a spot light stops just short).
inline float lightAngleMax(const SceneNode& n) { return n.lightType == LightType::Surface ? 180.0f : 179.0f; }

inline LightShape lightShape(const SceneNode& n, const glm::mat4& world) {
    LightShape s;
    s.pos = glm::vec3(world[3]);
    if (n.lightType == LightType::Spot) {
        const glm::vec3 d(world * glm::vec4(0, -1, 0, 0));
        s.dir = glm::length(d) > 1e-9f ? glm::normalize(d) : glm::vec3(0, -1, 0);
        return s;
    }
    if (n.lightType != LightType::Surface) return s;
    s.surface = true;
    const SceneNode* part = n.parent && n.parent->isPart() ? n.parent : nullptr;
    glm::mat4 M = world;
    if (part) {
        M = part->worldMatrix();
    } else {
        for (int i = 0; i < 3; ++i) {   // (a lone light: its own turn, a 1 x 1 square)
            const float len = glm::length(glm::vec3(M[i]));
            if (len > 1e-9f) M[i] = glm::vec4(glm::vec3(M[i]) / len, 0.0f);
        }
    }
    const glm::vec3 f = faceVector(n.face);
    int axis = std::abs(f.x) > 0.5f ? 0 : std::abs(f.y) > 0.5f ? 1 : 2;
    const glm::vec3 col[3] = {glm::vec3(M[0]), glm::vec3(M[1]), glm::vec3(M[2])};
    const float sign = f[axis];
    glm::vec3 out = col[axis] * sign;
    const glm::vec3 N = glm::length(out) > 1e-9f ? glm::normalize(out) : glm::vec3(0, 1, 0);
    s.dir = N;
    s.pos = glm::vec3(M[3]) + out * (part ? 0.5f : 0.0f) + N * LightShape::kLift;
    s.halfU = col[(axis + 1) % 3] * 0.5f;
    s.halfV = col[(axis + 2) % 3] * 0.5f;
    if (glm::dot(glm::cross(s.halfU, s.halfV), N) < 0.0f) s.halfV = -s.halfV;
    return s;
}

inline LightShape lightShape(const SceneNode& n) { return lightShape(n, n.worldMatrix()); }
