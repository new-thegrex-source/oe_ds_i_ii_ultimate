#pragma once

namespace SkyPortal {

// Keep in sync with SkyPortalSurface in Common.hlsl.
constexpr float surfaceTag = -10.0f;
struct Binding {
    std::string atlas;
    float upperFraction;
};

// Clip in texture V, preserving the winding and original UVs of the lit ground.
// The atlas rectangles and the material tag are constant across a triangle.
inline int ClipV(const dxrVertex_t* in, int count, dxrVertex_t* out, float v, bool above) {
    int n = 0;
    const dxrVertex_t* previous = &in[count - 1];
    for (int i = 0; i < count; ++i) {
        const auto& current = in[i];
        const float a = previous->st[1] - v, b = current.st[1] - v;
        if ((a < 0 && b > 0) || (a > 0 && b < 0)) {
            const float t = a / (a - b);
            auto& crossing = out[n++];
            crossing = *previous;
            for (int axis = 0; axis < 3; ++axis) {
                crossing.xyz[axis] += t * (current.xyz[axis] - previous->xyz[axis]);
                crossing.normal[axis] += t * (current.normal[axis] - previous->normal[axis]);
            }
            crossing.st[0] += t * (current.st[0] - previous->st[0]);
            crossing.st[1] = v;
        }
        if (above ? b <= 0 : b >= 0) out[n++] = current;
        previous = &current;
    }
    return n;
}

template<class Emit>
void Split(const dxrVertex_t* tri, float fraction, Emit emit) {
    if (fraction == 1) { emit(tri, true); return; }
    const float top = (std::min)({tri[0].st[1], tri[1].st[1], tri[2].st[1]});
    const float bottom = (std::max)({tri[0].st[1], tri[1].st[1], tri[2].st[1]});
    if (top == bottom) { emit(tri, top - std::floor(top) < fraction); return; }
    // Keep an invalid UV range from expanding one triangle into an unbounded mesh.
    if (bottom - top > 512 || std::fabs(top) > 1e6f || std::fabs(bottom) > 1e6f) {
        emit(tri, false);
        return;
    }
    for (int row = int(std::floor(top)); row < int(std::ceil(bottom)); ++row) {
        for (bool sky : {true, false}) {
            const float begin = sky ? float(row) : row + fraction;
            const float end = sky ? row + fraction : float(row + 1);
            if (top >= end || bottom <= begin) continue;
            dxrVertex_t a[4], b[5];
            const int n = ClipV(tri, 3, a, begin, false);
            if (n < 3) continue;
            const int m = ClipV(a, n, b, end, true);
            for (int i = 1; i + 1 < m; ++i) {
                const dxrVertex_t fan[] = {b[0], b[i], b[i + 1]};
                emit(fan, sky);
            }
        }
    }
}
}
