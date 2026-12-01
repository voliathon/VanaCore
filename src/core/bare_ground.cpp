#include "bare_ground.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <unordered_map>

#include "zonemesh.hpp"

namespace vanacore::bare_ground {
namespace {

constexpr float kCell = 8.0f;  // the drawn triangles by where they are, squares this wide
constexpr float kNear = 0.1f;  // the collision lies on the drawn ground to the hundredth
constexpr std::uint8_t kStone = 5;

std::uint64_t cell_key(int x, int z)
{
    return static_cast<std::uint64_t>(static_cast<std::uint32_t>(x)) << 32 | static_cast<std::uint32_t>(z);
}

int cell(float v)
{
    return static_cast<int>(std::floor(v / kCell));
}

// Drawn triangles (9 floats each, in the world) by the squares they reach into
class Drawn {
public:
    explicit Drawn(const std::vector<float>& tris) : t_(tris)
    {
        for (std::size_t i = 0; i + 9 <= t_.size(); i += 9) {
            const auto x = std::minmax({t_[i], t_[i + 3], t_[i + 6]}), z = std::minmax({t_[i + 2], t_[i + 5], t_[i + 8]});
            if (x.second - x.first > 512.0f || z.second - z.first > 512.0f)
                continue; // (a backdrop's)
            for (int cx = cell(x.first); cx <= cell(x.second); ++cx)
                for (int cz = cell(z.first); cz <= cell(z.second); ++cz)
                    cells_[cell_key(cx, cz)].push_back(i);
        }
    }

    // one of them lies at p
    bool at(const float* p) const
    {
        const auto it = cells_.find(cell_key(cell(p[0]), cell(p[2])));
        return it != cells_.end() && std::any_of(it->second.begin(), it->second.end(), [&](std::size_t i) { return over(&t_[i], p); });
    }

private:
    static bool over(const float* t, const float* p)
    {
        const float ax = t[3] - t[0], az = t[5] - t[2], bx = t[6] - t[0], bz = t[8] - t[2], px = p[0] - t[0], pz = p[2] - t[2];
        const float d = ax * bz - bx * az;
        if (std::fabs(d) < 1e-6f)
            return false;
        const float u = (px * bz - bx * pz) / d, w = (ax * pz - px * az) / d;
        return u >= -1e-3f && w >= -1e-3f && u + w <= 1.001f && std::fabs(t[1] + u * (t[4] - t[1]) + w * (t[7] - t[1]) - p[1]) < kNear;
    }

    const std::vector<float>& t_;
    std::unordered_map<std::uint64_t, std::vector<std::size_t>> cells_;
};

// the middle of triangle t of the floors, where matrix m places it
void middle(const zonefloor::Floors& f, std::size_t m, std::size_t t, float* out)
{
    const float* a = &f.tris[t * 9];
    const float* k = &f.matrices[m * 12];
    const float p[3] = {(a[0] + a[3] + a[6]) / 3.0f, (a[1] + a[4] + a[7]) / 3.0f, (a[2] + a[5] + a[8]) / 3.0f};
    for (int j = 0; j < 3; ++j)
        out[j] = p[0] * k[j] + p[1] * k[3 + j] + p[2] * k[6 + j] + k[9 + j];
}

} // namespace

bool has(int zone)
{
    return zone == 94 || (zone >= 238 && zone <= 241); // Windurst Waters [S]; Windurst Waters, Walls, Port and Woods
}

std::vector<std::uint8_t> find(int zone, const std::vector<std::uint8_t>& dat, const std::uint8_t* table1, const std::uint8_t* table2,
                               const zonefloor::Floors& f)
{
    std::vector<std::uint8_t> out;
    std::vector<float> tris;
    // (Windurst's textures, a letter after them for the zone: 00 the dirt with grass, 09 the rock faces. 02 is its paving)
    if (!has(zone) || !zonemesh::drawn_with(dat, table1, table2, {"t_win00", "t_win09"}, tris) || tris.empty())
        return out;
    const Drawn drawn(tris);
    for (std::size_t p = 0; p + 2 <= f.pairs.size(); p += 2) {
        const std::size_t m = f.pairs[p], mesh = f.pairs[p + 1];
        if ((m + 1) * 12 > f.matrices.size() || mesh + 1 >= f.mesh_first.size())
            return {};
        for (std::size_t t = f.mesh_first[mesh]; t < f.mesh_first[mesh + 1]; ++t) {
            float w[3] = {0, 0, 0};
            if (f.terrain[t] == kStone)
                middle(f, m, t, w);
            out.push_back(f.terrain[t] == kStone && drawn.at(w) ? 1 : 0);
        }
    }
    return out;
}

} // namespace vanacore::bare_ground
