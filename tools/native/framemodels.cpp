// Moonlight XR for Frame: the Steam Frame controller model converter. GPLv3. See framemodels.h.
// Ported from tools/frame-models/frame-controller-models.py (itself ported from the owner's
// Wiicompiled_VR-PLUS-steam-frame converter): the grip transform, the component walk, the motion
// reading and the quadric simplifier are that script's. Built with -ffp-contract=off so the doubles
// round as Python's do.
#include "framemodels.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <map>
#include <queue>
#include <set>
#include <stdexcept>
#include <tuple>
#include <unistd.h>

#include "util.h"

#define STB_IMAGE_IMPLEMENTATION
#define STBI_NO_STDIO_FAILURE_STRINGS
#include "../../ui/third_party/stb_image.h"

namespace mlxr {
namespace framemodels {

namespace {

const int kVersion = 2;
const int kVertexFloats = 12, kNameBytes = 32, kMotionFloats = 32;
const int kMotionOrigin = 0, kMotionAxis = 3, kMotionRange = 6, kMotionPressed = 8, kMotionFrame = 9, kMotionRotX = 18, kMotionRotY = 20, kMotionPress = 22;

Vec sub(const Vec& a, const Vec& b) { return {a[0] - b[0], a[1] - b[1], a[2] - b[2]}; }
Vec add(const Vec& a, const Vec& b) { return {a[0] + b[0], a[1] + b[1], a[2] + b[2]}; }
double dot(const Vec& a, const Vec& b) { return a[0] * b[0] + a[1] * b[1] + a[2] * b[2]; }
Vec cross(const Vec& a, const Vec& b) { return {a[1] * b[2] - a[2] * b[1], a[2] * b[0] - a[0] * b[2], a[0] * b[1] - a[1] * b[0]}; }
Vec scale(const Vec& a, double s) { return {a[0] * s, a[1] * s, a[2] * s}; }
Vec norm(const Vec& a) {
    double n = std::sqrt(dot(a, a));
    return n != 0 ? Vec{a[0] / n, a[1] / n, a[2] / n} : Vec{0.0, 0.0, 0.0};
}

// Python round(x, digits) as a hashing key: -0.0 and 0.0 are the same key
std::string key(double x, int digits) {
    char b[64];
    std::snprintf(b, sizeof b, "%.*f", digits, x);
    std::string s = b;
    if (s[0] == '-' && s.find_first_not_of("-0.") == std::string::npos) s.erase(0, 1);
    return s;
}

void mul3(const double a[3][3], const double b[3][3], double o[3][3]) {
    for (int i = 0; i < 3; i++)
        for (int j = 0; j < 3; j++) { double s = 0; for (int k = 0; k < 3; k++) s = s + a[i][k] * b[k][j]; o[i][j] = s; }
}

Vec numVec(const Json& j, const char* what) {
    if (!j.isArray() || j.items().size() < 3) throw std::runtime_error(std::string("bad vector in ") + what);
    return {j.items()[0].asDouble(), j.items()[1].asDouble(), j.items()[2].asDouble()};
}

bool truthy(const Json* j) {
    if (!j) return false;
    switch (j->type()) {
    case Json::Null: return false;
    case Json::Bool: return j->asBool();
    case Json::Number: return j->asDouble() != 0;
    case Json::String: return !j->text().empty();
    case Json::Array: return !j->items().empty();
    case Json::Object: return !j->members().empty();
    }
    return false;
}

Vec numVecOr(const Json* j, Vec def) { return j && j->isArray() && j->items().size() >= 3 ? numVec(*j, "motion") : def; }

struct Motion { int type = 0; std::string path; std::array<double, kMotionFloats> f{}; bool hasPressed = false; double pressed = 0; };

struct Grip {
    Vec origin; double rot[3][3];
    Vec toGrip(const Vec& p) const { Vec o; for (int i = 0; i < 3; i++) { double s = 0; for (int j = 0; j < 3; j++) s = s + rot[j][i] * (p[j] - origin[j]); o[i] = s; } return o; }
    Vec dirToGrip(const Vec& d) const { Vec o; for (int i = 0; i < 3; i++) { double s = 0; for (int j = 0; j < 3; j++) s = s + rot[j][i] * d[j]; o[i] = s; } return o; }
};

Motion motionBlock(const Json* motion, const Grip& g) {
    Motion m;
    m.f.fill(0.0);
    if (!motion || !motion->isObject()) return m;
    std::string kind = motion->stringOr("type", "");
    int type = kind == "translate" ? 1 : kind == "rotate" ? 2 : kind == "joystick" ? 3 : kind == "dpad" ? 4 : 0;
    if (!type) return m;
    for (const char* k : {"component_path", "joystick_path", "trigger_path", "pressed_path", "dpad_up_path"}) {
        const Json* p = motion->find(k);
        if (truthy(p) && p->isString()) { m.path = p->text(); break; }
    }
    const Json* rng = motion->find("value_mapping");
    double r0 = 0, r1 = 0;
    if (rng && rng->isArray() && rng->items().size() >= 2) { r0 = rng->items()[0].asDouble(); r1 = rng->items()[1].asDouble(); }
    else if (rng) throw std::runtime_error("bad value_mapping");
    m.f[kMotionRange] = r0; m.f[kMotionRange + 1] = r1;
    if (const Json* po = motion->find("pressed_value_override")) { m.hasPressed = true; m.pressed = po->asDouble(); }
    if (type == 1 || type == 2) {
        const Json* ax = motion->find("axis");
        if (!ax) throw std::runtime_error("motion without axis");
        Vec a = norm(g.dirToGrip(numVec(*ax, "axis")));
        for (int c = 0; c < 3; c++) m.f[kMotionAxis + c] = a[c];
    }
    if (type == 2) {
        const Json* pv = motion->find("pivot");
        if (!pv) throw std::runtime_error("rotate motion without pivot");
        Vec p = g.toGrip(numVec(*pv, "pivot"));
        for (int c = 0; c < 3; c++) m.f[kMotionOrigin + c] = p[c];
    }
    if (type == 3 || type == 4) {
        const Json* ce = motion->find("center");
        if (!ce) throw std::runtime_error("joystick motion without center");
        Vec c = g.toGrip(numVec(*ce, "center"));
        for (int k = 0; k < 3; k++) m.f[kMotionOrigin + k] = c[k];
        double frame[3][3];
        eulerXyz(numVecOr(motion->find("rotate_xyz"), {0, 0, 0}), frame);
        for (int col = 0; col < 3; col++) {
            Vec d = g.dirToGrip({frame[0][col], frame[1][col], frame[2][col]});
            for (int k = 0; k < 3; k++) m.f[kMotionFrame + 3 * col + k] = d[k];
        }
        auto pair = [&](const char* name, int at) {
            const Json* j = motion->find(name);
            double a = 0, b = 0;
            if (j && j->isArray() && j->items().size() >= 2) { a = j->items()[0].asDouble(); b = j->items()[1].asDouble(); }
            m.f[at] = a; m.f[at + 1] = b;
        };
        pair("joystick_rotation_x", kMotionRotX);
        pair("joystick_rotation_y", kMotionRotY);
        Vec press = numVecOr(motion->find("press_translate"), {0, 0, 0});
        Vec v;
        for (int r = 0; r < 3; r++) { double s = 0; for (int c2 = 0; c2 < 3; c2++) s = s + frame[r][c2] * press[c2]; v[r] = s; }
        Vec pg = g.dirToGrip(v);
        for (int k = 0; k < 3; k++) m.f[kMotionPress + k] = pg[k];
    }
    m.type = type;
    return m;
}

struct Comp { std::string name, path; unsigned first, count; Motion motion; };

void put32(std::string& s, uint32_t v) { for (int i = 0; i < 4; i++) s += (char)(v >> (8 * i) & 0xFF); }
void putF(std::string& s, float f) { uint32_t v; std::memcpy(&v, &f, 4); put32(s, v); }
void packName(std::string& s, const std::string& n) {
    std::string b = n.substr(0, kNameBytes - 1);
    s += b;
    s.append(kNameBytes - b.size(), '\0');
}

bool loadRgb(const std::string& path, Image& out) {
    int w, h, n;
    unsigned char* px = stbi_load(path.c_str(), &w, &h, &n, 3);
    if (!px) return false;
    out.w = w; out.h = h;
    out.rgb.assign(px, px + (size_t)w * h * 3);
    stbi_image_free(px);
    return true;
}

std::string interleave(const std::vector<unsigned char>& rgb, const std::vector<unsigned char>& a, size_t texels) {
    std::string out(texels * 4, '\0');
    for (size_t i = 0; i < texels; i++) {
        out[4 * i] = (char)rgb[3 * i]; out[4 * i + 1] = (char)rgb[3 * i + 1]; out[4 * i + 2] = (char)rgb[3 * i + 2]; out[4 * i + 3] = (char)a[3 * i];
    }
    return out;
}

}  // namespace

void eulerXyz(const Vec& degrees, double o[3][3]) {
    const double rad = M_PI / 180.0;   // math.radians(d) is d * (pi / 180)
    double x = degrees[0] * rad, y = degrees[1] * rad, z = degrees[2] * rad;
    double cx = std::cos(x), sx = std::sin(x), cy = std::cos(y), sy = std::sin(y), cz = std::cos(z), sz = std::sin(z);
    double rx[3][3] = {{1, 0, 0}, {0, cx, -sx}, {0, sx, cx}};
    double ry[3][3] = {{cy, 0, sy}, {0, 1, 0}, {-sy, 0, cy}};
    double rz[3][3] = {{cz, -sz, 0}, {sz, cz, 0}, {0, 0, 1}};
    double t[3][3];
    mul3(ry, rx, t);
    mul3(rz, t, o);
}

std::vector<Tri> readObj(const std::string& text) {
    std::vector<Vec> vs, vns;
    std::vector<std::array<double, 2>> vts;
    std::vector<Tri> tris;
    size_t pos = 0;
    while (pos < text.size()) {
        size_t nl = text.find('\n', pos);
        std::string line = text.substr(pos, nl == std::string::npos ? std::string::npos : nl - pos);
        pos = nl == std::string::npos ? text.size() : nl + 1;
        std::vector<std::string> parts;
        size_t i = 0;
        while (i < line.size()) {
            while (i < line.size() && std::isspace((unsigned char)line[i])) i++;
            size_t b = i;
            while (i < line.size() && !std::isspace((unsigned char)line[i])) i++;
            if (i > b) parts.push_back(line.substr(b, i - b));
        }
        if (parts.empty()) continue;
        auto f = [&](size_t k) { return std::strtod(parts.at(k).c_str(), nullptr); };
        if (parts[0] == "v") vs.push_back({f(1), f(2), f(3)});
        else if (parts[0] == "vt") vts.push_back({f(1), f(2)});
        else if (parts[0] == "vn") vns.push_back({f(1), f(2), f(3)});
        else if (parts[0] == "f") {
            std::vector<Corner> corners;
            for (size_t k = 1; k < parts.size(); k++) {
                std::string ref[3];
                size_t a = 0;
                for (int c = 0; c < 3; c++) {
                    size_t sl = parts[k].find('/', a);
                    ref[c] = parts[k].substr(a, sl == std::string::npos ? std::string::npos : sl - a);
                    if (sl == std::string::npos) break;
                    a = sl + 1;
                }
                long iv = std::strtol(ref[0].c_str(), nullptr, 10);
                if (iv < 1 || (size_t)iv > vs.size()) throw std::runtime_error("OBJ face refers to a missing vertex");
                Corner c{vs[iv - 1], {0.0, 0.0}, {0.0, 1.0, 0.0}};
                if (!ref[1].empty()) {
                    long t = std::strtol(ref[1].c_str(), nullptr, 10);
                    if (t < 1 || (size_t)t > vts.size()) throw std::runtime_error("OBJ face refers to a missing texture coordinate");
                    c.uv[0] = vts[t - 1][0]; c.uv[1] = vts[t - 1][1];
                }
                if (!ref[2].empty()) {
                    long nn = std::strtol(ref[2].c_str(), nullptr, 10);
                    if (nn < 1 || (size_t)nn > vns.size()) throw std::runtime_error("OBJ face refers to a missing normal");
                    c.n = vns[nn - 1];
                }
                corners.push_back(c);
            }
            for (size_t k = 1; k + 1 < corners.size(); k++) tris.push_back({corners[0], corners[k], corners[k + 1]});
        }
    }
    return tris;
}

void buildVertices(const std::vector<Tri>& tris, unsigned firstVertex, std::vector<std::array<float, 12>>& verts, std::vector<unsigned>& indices) {
    std::map<std::string, unsigned> index;
    std::vector<Vec> pos, nrm;
    std::vector<std::array<double, 2>> uvs;
    std::vector<unsigned> idx;
    for (const Tri& tri : tris)
        for (const Corner& c : tri) {
            std::string k = key(c.pos[0], 7) + "," + key(c.pos[1], 7) + "," + key(c.pos[2], 7) + "," + key(c.uv[0], 6) + "," + key(c.uv[1], 6) + "," +
                            key(c.n[0], 5) + "," + key(c.n[1], 5) + "," + key(c.n[2], 5);
            auto it = index.find(k);
            unsigned v;
            if (it == index.end()) {
                v = (unsigned)pos.size();
                index[k] = v;
                pos.push_back(c.pos); nrm.push_back(c.n); uvs.push_back({c.uv[0], c.uv[1]});
            } else v = it->second;
            idx.push_back(v);
        }
    std::vector<Vec> tan(pos.size(), Vec{0, 0, 0}), bit(pos.size(), Vec{0, 0, 0});
    for (size_t t = 0; t + 2 < idx.size(); t += 3) {
        unsigned i0 = idx[t], i1 = idx[t + 1], i2 = idx[t + 2];
        Vec e1 = sub(pos[i1], pos[i0]), e2 = sub(pos[i2], pos[i0]);
        double du1 = uvs[i1][0] - uvs[i0][0], dv1 = uvs[i1][1] - uvs[i0][1];
        double du2 = uvs[i2][0] - uvs[i0][0], dv2 = uvs[i2][1] - uvs[i0][1];
        double r = du1 * dv2 - du2 * dv1;
        if (std::fabs(r) < 1e-12) continue;
        Vec sdir = scale(sub(scale(e1, dv2), scale(e2, dv1)), 1.0 / r);
        Vec tdir = scale(sub(scale(e2, du1), scale(e1, du2)), 1.0 / r);
        for (unsigned i : {i0, i1, i2}) { tan[i] = add(tan[i], sdir); bit[i] = add(bit[i], tdir); }
    }
    for (size_t k = 0; k < pos.size(); k++) {
        const Vec& n = nrm[k];
        Vec t = norm(sub(tan[k], scale(n, dot(n, tan[k]))));
        if (dot(t, t) < 0.5) t = norm(cross(n, std::fabs(n[1]) < 0.9 ? Vec{0.0, 1.0, 0.0} : Vec{1.0, 0.0, 0.0}));
        double w = dot(cross(n, t), bit[k]) < 0.0 ? -1.0 : 1.0;
        verts.push_back({(float)pos[k][0], (float)pos[k][1], (float)pos[k][2], (float)n[0], (float)n[1], (float)n[2], (float)t[0], (float)t[1],
                         (float)t[2], (float)w, (float)uvs[k][0], (float)(1.0 - uvs[k][1])});
    }
    for (unsigned i : idx) indices.push_back(firstVertex + i);
}

std::vector<Tri> simplify(const std::vector<Tri>& tris, size_t target) {
    typedef std::array<double, 10> Quad;
    std::map<std::string, int> ids;
    std::vector<Vec> P;
    std::vector<std::array<int, 3>> faces;
    std::vector<std::array<std::pair<std::array<double, 2>, Vec>, 3>> attrs;
    for (const Tri& tri : tris) {
        std::array<int, 3> f;
        for (int k = 0; k < 3; k++) {
            std::string kk = key(tri[k].pos[0], 7) + "," + key(tri[k].pos[1], 7) + "," + key(tri[k].pos[2], 7);
            auto it = ids.find(kk);
            if (it == ids.end()) { it = ids.emplace(kk, (int)P.size()).first; P.push_back(tri[k].pos); }
            f[k] = it->second;
        }
        if (f[0] != f[1] && f[1] != f[2] && f[0] != f[2]) {
            faces.push_back(f);
            attrs.push_back({std::make_pair(std::array<double, 2>{tri[0].uv[0], tri[0].uv[1]}, tri[0].n), std::make_pair(std::array<double, 2>{tri[1].uv[0], tri[1].uv[1]}, tri[1].n),
                             std::make_pair(std::array<double, 2>{tri[2].uv[0], tri[2].uv[1]}, tri[2].n)});
        }
    }
    if (faces.size() <= target) return tris;

    std::map<int, std::set<std::pair<long long, long long>>> uvSets;
    std::map<std::pair<int, int>, int> edgeCount;
    std::map<int, std::set<int>> vfaces;
    for (size_t fi = 0; fi < faces.size(); fi++)
        for (int k = 0; k < 3; k++) {
            const auto& uv = attrs[fi][k].first;
            uvSets[faces[fi][k]].insert({std::llround(uv[0] * 1e5), std::llround(uv[1] * 1e5)});
            int a = faces[fi][k], b = faces[fi][(k + 1) % 3];
            edgeCount[{std::min(a, b), std::max(a, b)}]++;
            vfaces[faces[fi][k]].insert((int)fi);
        }
    std::set<int> locked;
    for (auto& s : uvSets) if (s.second.size() > 1) locked.insert(s.first);
    for (auto& e : edgeCount) if (e.second != 2) { locked.insert(e.first.first); locked.insert(e.first.second); }

    std::map<int, Quad> Q;
    auto plane = [&](const std::array<int, 3>& f, std::array<double, 4>& p, double& area) {
        Vec n = cross(sub(P[f[1]], P[f[0]]), sub(P[f[2]], P[f[0]]));
        area = std::sqrt(dot(n, n));
        if (area == 0) return false;
        n = scale(n, 1 / area);
        p = {n[0], n[1], n[2], -dot(n, P[f[0]])};
        return true;
    };
    for (auto& f : faces) {
        std::array<double, 4> p; double w;
        if (!plane(f, p, w)) continue;
        double a = p[0], b = p[1], c = p[2], d = p[3];
        Quad q = {a * a, a * b, a * c, a * d, b * b, b * c, b * d, c * c, c * d, d * d};
        for (int v : f) {
            auto it = Q.emplace(v, Quad{}).first;
            for (int k = 0; k < 10; k++) it->second[k] = it->second[k] + w * q[k];
        }
    }
    auto qOf = [&](int v) -> Quad& { return Q.emplace(v, Quad{}).first->second; };
    auto error = [](const Quad& q, const Vec& p) {
        double x = p[0], y = p[1], z = p[2];
        return q[0] * x * x + 2 * q[1] * x * y + 2 * q[2] * x * z + 2 * q[3] * x + q[4] * y * y + 2 * q[5] * y * z + 2 * q[6] * y + q[7] * z * z + 2 * q[8] * z + q[9];
    };
    std::vector<bool> alive(faces.size(), true);
    long live = (long)faces.size();
    std::map<int, int> version;
    typedef std::tuple<double, int, int, int, int> Item;
    std::priority_queue<Item, std::vector<Item>, std::greater<Item>> heap;
    auto neighbours = [&](int v) {
        std::set<int> out;
        for (int fi : vfaces[v]) for (int w : faces[fi]) if (w != v) out.insert(w);
        return out;
    };
    auto push = [&](int u, int v) {
        if (locked.count(u)) return;
        Quad q;
        for (int k = 0; k < 10; k++) q[k] = qOf(u)[k] + qOf(v)[k];
        heap.emplace(error(q, P[v]), u, v, version[u], version[v]);
    };
    for (auto& e : edgeCount) { push(e.first.first, e.first.second); push(e.first.second, e.first.first); }
    auto faceNormal = [](const Vec& a, const Vec& b, const Vec& c) { return cross(sub(b, a), sub(c, a)); };

    while ((size_t)live > target && !heap.empty()) {
        Item it = heap.top(); heap.pop();
        int u = std::get<1>(it), v = std::get<2>(it);
        if (version[u] != std::get<3>(it) || version[v] != std::get<4>(it) || locked.count(u) || vfaces[u].empty() || vfaces[v].empty()) continue;
        std::set<int> shared;
        for (int fi : vfaces[u]) if (vfaces[v].count(fi)) shared.insert(fi);
        if (shared.size() != 2) continue;
        // link condition: the edge's two opposite vertices are the only common neighbours
        std::set<int> nu = neighbours(u), nv = neighbours(v);
        size_t common = 0;
        for (int w : nu) if (nv.count(w)) common++;
        if (common != 2) continue;
        bool ok = true;
        for (int fi : vfaces[u]) {
            if (shared.count(fi)) continue;
            Vec before[3], after[3];
            for (int k = 0; k < 3; k++) { before[k] = P[faces[fi][k]]; after[k] = faces[fi][k] == u ? P[v] : P[faces[fi][k]]; }
            Vec nb = faceNormal(before[0], before[1], before[2]), na = faceNormal(after[0], after[1], after[2]);
            double la = std::sqrt(dot(na, na)), lb = std::sqrt(dot(nb, nb));
            if (la < 1e-12 || lb < 1e-12 || dot(na, nb) / (la * lb) < 0.3) { ok = false; break; }
        }
        if (!ok) continue;
        int sf = *shared.begin();   // either shared face's chart will do (Python took the set's first)
        int vk = 0;
        for (int k = 0; k < 3; k++) if (faces[sf][k] == v) vk = k;
        auto vAttr = attrs[sf][vk];
        for (int fi : shared) {
            alive[fi] = false;
            live--;
            for (int w : faces[fi]) vfaces[w].erase(fi);
        }
        std::vector<int> uf(vfaces[u].begin(), vfaces[u].end());
        for (int fi : uf) {
            for (int k = 0; k < 3; k++) if (faces[fi][k] == u) { faces[fi][k] = v; attrs[fi][k] = vAttr; break; }
            vfaces[v].insert(fi);
        }
        vfaces[u].clear();
        for (int k = 0; k < 10; k++) qOf(v)[k] = qOf(u)[k] + qOf(v)[k];
        version[v]++;
        std::set<int> ring = neighbours(v);
        for (int w : ring) version[w]++;
        for (int w : ring) { push(v, w); push(w, v); }
    }
    std::vector<Tri> out;
    for (size_t fi = 0; fi < faces.size(); fi++) {
        if (!alive[fi]) continue;
        Tri t;
        for (int k = 0; k < 3; k++) t[k] = Corner{P[faces[fi][k]], {attrs[fi][k].first[0], attrs[fi][k].first[1]}, attrs[fi][k].second};
        out.push_back(t);
    }
    return out;
}

Image scaleArea(const Image& src, int w, int h) {
    Image out;
    out.w = w; out.h = h;
    out.rgb.resize((size_t)w * h * 3);
    std::vector<double> tmp((size_t)w * src.h * 3);
    for (int y = 0; y < src.h; y++)       // horizontal pass, each output pixel the area average of its source span
        for (int x = 0; x < w; x++) {
            double a = (double)x * src.w / w, b = (double)(x + 1) * src.w / w, acc[3] = {0, 0, 0}, wsum = 0;
            for (int sx = (int)a; sx < src.w && sx < b; sx++) {
                double cov = std::min<double>(b, sx + 1) - std::max<double>(a, sx);
                if (cov <= 0) continue;
                for (int c = 0; c < 3; c++) acc[c] += cov * src.rgb[((size_t)y * src.w + sx) * 3 + c];
                wsum += cov;
            }
            for (int c = 0; c < 3; c++) tmp[((size_t)y * w + x) * 3 + c] = acc[c] / wsum;
        }
    for (int y = 0; y < h; y++)
        for (int x = 0; x < w; x++) {
            double a = (double)y * src.h / h, b = (double)(y + 1) * src.h / h, acc[3] = {0, 0, 0}, wsum = 0;
            for (int sy = (int)a; sy < src.h && sy < b; sy++) {
                double cov = std::min<double>(b, sy + 1) - std::max<double>(a, sy);
                if (cov <= 0) continue;
                for (int c = 0; c < 3; c++) acc[c] += cov * tmp[((size_t)sy * w + x) * 3 + c];
                wsum += cov;
            }
            for (int c = 0; c < 3; c++) out.rgb[((size_t)y * w + x) * 3 + c] = (unsigned char)std::min(255.0, std::floor(acc[c] / wsum + 0.5));
        }
    return out;
}

Convert convertHand(const std::string& hand, const std::string& rendermodels, size_t budget, int texture) {
    std::string name = "frame_controller_" + hand;
    std::string dir = joinPath(rendermodels, name);
    std::string text;
    if (!readFile(joinPath(dir, name + ".json"), text)) throw std::runtime_error("cannot read " + joinPath(dir, name + ".json"));
    auto doc = Json::parse(text);
    const Json* components = doc ? doc->find("components") : nullptr;
    if (!components || !components->isObject()) throw std::runtime_error(name + ".json has no components");
    const Json* gripc = components->find("openxr_grip");
    if (!truthy(gripc)) gripc = components->find("handgrip");
    if (!truthy(gripc)) throw std::runtime_error("no openxr_grip or handgrip component");
    const Json* local = gripc->find("component_local");
    if (!local) throw std::runtime_error("grip without component_local");
    Grip g;
    const Json* org = local->find("origin");
    if (!org) throw std::runtime_error("grip without origin");
    g.origin = numVec(*org, "grip origin");
    eulerXyz(numVecOr(local->find("rotate_xyz"), {0, 0, 0}), g.rot);

    std::map<std::string, std::vector<Tri>> meshes;
    for (auto& kv : components->members()) {
        const Json& c = kv.second;
        if (!c.find("filename")) continue;
        const Json* vis = c.find("visibility");
        const Json* def = vis ? vis->find("default") : nullptr;
        if (def && !truthy(def)) continue;
        std::string obj;
        if (!readFile(joinPath(dir, c.find("filename")->text()), obj)) throw std::runtime_error("cannot read " + c.find("filename")->text());
        meshes[kv.first] = readObj(obj);
    }
    if (meshes.empty()) throw std::runtime_error(name + ": no visible component meshes");
    size_t full = 0;
    for (auto& m : meshes) full += m.second.size();

    if (budget > 0) {   // debugging only: the budget shared by size, a floor so small buttons keep their shape
        long remaining = (long)budget, leftToDo = (long)full;
        std::vector<std::string> keys;   // the file's order, so equal sizes stay in it as Python's stable sort leaves them
        for (auto& kv : components->members()) if (meshes.count(kv.first)) keys.push_back(kv.first);
        std::stable_sort(keys.begin(), keys.end(), [&](const std::string& a, const std::string& b) { return meshes[a].size() > meshes[b].size(); });
        for (const std::string& k : keys) {
            long n = (long)meshes[k].size();
            long share = (long)std::nearbyint((double)n * remaining / leftToDo);
            meshes[k] = simplify(meshes[k], (size_t)std::max<long>(std::min<long>(n, 60), share));
            remaining -= (long)meshes[k].size();
            leftToDo -= n;
        }
    }

    std::vector<std::string> order;
    for (auto& m : meshes) order.push_back(m.first);   // body first, then by name
    std::sort(order.begin(), order.end(), [](const std::string& a, const std::string& b) {
        return std::make_pair(a != "body", a) < std::make_pair(b != "body", b);
    });
    std::vector<std::array<float, 12>> verts;
    std::vector<unsigned> indices;
    std::vector<Comp> comps;
    for (const std::string& k : order) {
        std::vector<Tri> tris = meshes[k];
        for (Tri& t : tris)
            for (Corner& c : t) { c.pos = g.toGrip(c.pos); c.n = norm(g.dirToGrip(c.n)); }
        std::vector<unsigned> idx;
        size_t before = verts.size();
        buildVertices(tris, (unsigned)before, verts, idx);
        Motion m = motionBlock(components->find(k)->find("motion"), g);
        comps.push_back(Comp{k, m.path, (unsigned)indices.size(), (unsigned)idx.size(), m});
        indices.insert(indices.end(), idx.begin(), idx.end());
    }
    if (verts.size() >= (1u << 22)) throw std::runtime_error(name + ": too many vertices for the client");

    // textures: base colour (needed), the rest as flat stand-ins when SteamVR has none
    Image colour;
    if (!loadRgb(joinPath(dir, name + "_color.png"), colour)) throw std::runtime_error("cannot read " + joinPath(dir, name + "_color.png"));
    if (texture > 0 && (colour.w != texture || colour.h != texture)) colour = scaleArea(colour, texture, texture);
    size_t texels = (size_t)colour.w * colour.h;
    auto optional = [&](const char* kind, unsigned char r, unsigned char gg, unsigned char b) {
        Image im;
        if (loadRgb(joinPath(dir, name + "_" + kind + ".png"), im)) {
            if (im.w != colour.w || im.h != colour.h) im = scaleArea(im, colour.w, colour.h);
            return im.rgb;
        }
        std::vector<unsigned char> flat(texels * 3);
        for (size_t i = 0; i < texels; i++) { flat[3 * i] = r; flat[3 * i + 1] = gg; flat[3 * i + 2] = b; }
        return flat;
    };
    std::vector<unsigned char> ao = optional("ao", 255, 255, 255), normal = optional("normal", 128, 128, 255), rough = optional("rough", 128, 128, 128);
    // Valve's normal maps have DirectX's green (+g down the texture); the client's shader reads OpenGL's
    for (size_t i = 1; i < normal.size(); i += 3) normal[i] = (unsigned char)(255 - normal[i]);
    std::string colourSurf = interleave(colour.rgb, ao, texels), surface = interleave(normal, rough, texels);

    Convert out;
    std::string& b = out.bytes;
    b += "MXFM";
    for (uint32_t v : {(uint32_t)kVersion, (uint32_t)verts.size(), (uint32_t)indices.size(), (uint32_t)comps.size(), (uint32_t)colour.w, (uint32_t)colour.h, 0u}) put32(b, v);
    for (const Comp& c : comps) {
        packName(b, c.name);
        packName(b, c.path);
        put32(b, c.first); put32(b, c.count); put32(b, (uint32_t)c.motion.type); put32(b, 0);
        for (int k = 0; k < kMotionFloats; k++) {
            if (k == kMotionPressed) putF(b, c.motion.hasPressed ? (float)c.motion.pressed : std::nanf(""));
            else putF(b, (float)c.motion.f[k]);
        }
    }
    for (auto& v : verts) for (float f : v) putF(b, f);
    for (unsigned i : indices) put32(b, i);
    b += colourSurf;
    b += surface;
    out.triangles = indices.size() / 3; out.full = full; out.vertices = verts.size(); out.components = comps.size(); out.texW = colour.w; out.texH = colour.h;
    return out;
}

int run(const std::vector<std::string>& args) {
    if (args.empty()) {
        std::fputs("usage: mlxr-frame-tools frame-models OUTDIR [SteamVR rendermodels dir]\n", stderr);
        return 1;
    }
    std::string out = args[0];
    std::string src = args.size() > 1 ? args[1] : kRenderModels;
    if (!isDir(src)) { std::fprintf(stderr, "%s: no Steam Frame controller models here (is SteamVR installed?)\n", src.c_str()); return 1; }
    long triangles = std::atol(getEnv("MLXR_FRAME_MODEL_TRIANGLES", "0").c_str());
    int texture = std::atoi(getEnv("MLXR_FRAME_MODEL_TEXTURE", "0").c_str());
    std::vector<std::pair<std::string, Convert>> models;
    try {
        for (const char* hand : {"left", "right"}) {
            Convert c = convertHand(hand, src, triangles > 0 ? (size_t)triangles : 0, texture);
            std::printf("%s: %zu triangles of %zu, %zu vertices, %zu components, textures %dx%d\n", hand, c.triangles, c.full, c.vertices, c.components, c.texW, c.texH);
            models.emplace_back(hand, std::move(c));
        }
    } catch (const std::exception& e) {
        std::fprintf(stderr, "could not convert the Steam Frame controller models from %s: %s\n", src.c_str(), e.what());
        return 1;
    }
    // Both hands or neither: the client wants a pair
    if (!makeDirs(out)) { std::fprintf(stderr, "cannot make %s\n", out.c_str()); return 1; }
    for (auto& m : models) {
        std::string path = joinPath(out, "frame_controller_" + m.first + ".model");
        if (!writeFileAtomic(path, m.second.bytes, 0644)) { std::fprintf(stderr, "cannot write %s\n", path.c_str()); return 1; }
    }
    for (const char* hand : {"left", "right"}) std::remove(joinPath(out, std::string("frame_controller_") + hand + ".room").c_str());   // the vertex coloured pair an older converter wrote
    return 0;
}

}  // namespace framemodels
}  // namespace mlxr
