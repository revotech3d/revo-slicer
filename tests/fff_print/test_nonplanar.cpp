#include <catch2/catch_all.hpp>

#include <cmath>
#include <memory>
#include <regex>
#include <sstream>
#include <string>
#include <vector>

#include "libslic3r/HotendModel.hpp"
#include "libslic3r/NonPlanar.hpp"
#include "libslic3r/Point.hpp"
#include "libslic3r/TriangleMesh.hpp"

using namespace Slic3r;
using Catch::Matchers::WithinAbs;

namespace {

// Top surface of a dome over a 40 x 40 mm square, z = base + rise * (1 - r^2 / 800) (slope up to ~8 deg).
double dome(double x, double y) { return 6. + 2. * (1. - (x * x + y * y) / 800.); }

indexed_triangle_set dome_top(double (*height)(double, double))
{
    indexed_triangle_set its;
    const int    n    = 40;
    const double step = 40. / n;
    for (int j = 0; j <= n; ++j)
        for (int i = 0; i <= n; ++i) {
            const double x = -20. + i * step, y = -20. + j * step;
            its.vertices.emplace_back(float(x), float(y), float(height(x, y)));
        }
    for (int j = 0; j < n; ++j)
        for (int i = 0; i < n; ++i) {
            const int a = j * (n + 1) + i, b = a + 1, c = a + n + 1, d = c + 1;
            its.indices.emplace_back(a, b, d);
            its.indices.emplace_back(a, d, c);
        }
    return its;
}

NonPlanarParams test_params()
{
    NonPlanarParams params;
    params.max_angle_deg = 12.8;
    params.z_base        = 0.4;
    params.layer_height  = 0.2;
    return params;
}

std::shared_ptr<NonPlanarField> dome_field()
{
    std::string error;
    auto        field = NonPlanarField::build({dome_top(dome)}, test_params(), error);
    REQUIRE(field);
    return field;
}

} // namespace

TEST_CASE("Flattening puts the top of the object on one flat layer", "[NonPlanar]")
{
    auto field = dome_field();
    // The flat top is a whole number of layers above the base.
    const double layers = (field->top() - field->z_base()) / field->layer_height();
    CHECK_THAT(layers, WithinAbs(std::round(layers), 1e-9));

    indexed_triangle_set its = dome_top(dome);
    field->flatten(its);
    for (const stl_vertex &v : its.vertices)
        CHECK_THAT(double(v.z()), WithinAbs(field->top(), 0.02));
}

TEST_CASE("Curving a flattened point gives the original point back", "[NonPlanar]")
{
    auto field = dome_field();
    for (double x : {-19., -7., 0., 11., 19.})
        for (double z : {0.1, 0.4, 2., 5., 7.9}) {
            const Vec2d p(x, 0.5 * x);
            CHECK_THAT(field->curve_z(p, field->flatten_z(p, z)), WithinAbs(z, 1e-9));
        }
    // The flat base is left alone.
    CHECK_THAT(field->flatten_z(Vec2d(5., 5.), 0.3), WithinAbs(0.3, 1e-12));
}

TEST_CASE("A top steeper than the toolhead clearance is lowered to the clearance slope", "[NonPlanar]")
{
    // A 30 degree ridge along X.
    auto ridge = [](double x, double) { return 14. - std::abs(x) * std::tan(30. * M_PI / 180.); };
    std::string error;
    auto        field = NonPlanarField::build({dome_top(+ridge)}, test_params(), error);
    REQUIRE(field);
    const double span        = field->top() - field->z_base();
    const double max_slope   = std::tan(test_params().max_angle_deg * M_PI / 180.);
    for (double x = -15.; x < 15.; x += 0.25) {
        // The last layer lies at z_base + span * k; its slope must stay within the clearance.
        const double slope = span * std::abs(field->k(Vec2d(x + 0.25, 0.)) - field->k(Vec2d(x, 0.))) / 0.25;
        CHECK(slope <= max_slope * 1.05);
    }
}

TEST_CASE("An object whose top comes down to the flat base is refused", "[NonPlanar]")
{
    auto low = [](double x, double) { return 0.5 + std::abs(x) * 0.01; };
    std::string error;
    auto        field = NonPlanarField::build({dome_top(+low)}, test_params(), error);
    CHECK(!field);
    CHECK(!error.empty());
}

TEST_CASE("Curved layers stay inside the nozzle's layer height limits", "[NonPlanar]")
{
    // Top from 2.4 mm at the corners to 7.4 mm in the middle: curved layers 3.5x thicker in the middle than at the corners.
    auto tall = [](double x, double y) { return 2.4 + 5. * (1. - (x * x + y * y) / 800.); };
    NonPlanarParams params = test_params();
    params.max_angle_deg   = 60.;
    params.min_thickness   = 0.08;
    params.max_thickness   = 0.3;
    std::string error;
    auto        field = NonPlanarField::build({dome_top(+tall)}, params, error);
    REQUIRE(field);
    CHECK(params.layer_height * field->k_min() >= params.min_thickness - 1e-6);
    CHECK(params.layer_height * field->k_max() <= params.max_thickness + 1e-6);

    SECTION("where the limits can't cover the top, the layers keep the nearest printable thickness") {
        params.min_thickness = 0.15;
        params.max_thickness = 0.25;
        auto clamped = NonPlanarField::build({dome_top(+tall)}, params, error);
        REQUIRE(clamped);
        CHECK(clamped->clamped_share() > 0.);
        CHECK(params.layer_height * clamped->k_min() >= params.min_thickness - 1e-6);
        CHECK(params.layer_height * clamped->k_max() <= params.max_thickness + 1e-6);
    }
}

TEST_CASE("The last layer follows the top of the object and the flat layers stay untouched", "[NonPlanar]")
{
    auto           field = dome_field();
    NonPlanarGCode np(field, true, false);
    np.set_origin(Vec2d(100., 100.));

    const std::string flat = "G1 Z0.2 F600\nG1 X80 Y100 F3000\nG1 X120 Y100 E2\n";
    CHECK(np.process_layer(flat, 0.2) == flat);

    std::ostringstream top;
    top << "G1 Z" << field->top() << " F600\nG1 X80 Y100 F3000\nG1 X120 Y100 E4 ; top\n";
    const std::string out = np.process_layer(top.str(), field->top());

    const std::regex move(R"(G1 X([-\d.]+) Y([-\d.]+) Z([-\d.]+)(?: E([-\d.]+))?)");
    double e_total = 0.;
    int    pieces  = 0;
    for (std::sregex_iterator it(out.begin(), out.end(), move), end; it != end; ++it) {
        const double x = std::stod((*it)[1]) - 100., y = std::stod((*it)[2]) - 100., z = std::stod((*it)[3]);
        CHECK_THAT(z, WithinAbs(dome(x, y), 0.01));
        if ((*it)[4].matched) {
            e_total += std::stod((*it)[4]);
            ++pieces;
        }
    }
    // The 40 mm line is split into 1 mm pieces, and the dome is thicker in the middle than at the ends.
    CHECK(pieces == 40);
    CHECK(e_total > 4. * field->k_min());
    CHECK(e_total < 4. * field->k_max());
}

namespace {

// 1 mm wide slots every 5 mm (x = 0, ±5, ±10, ±15, ±20), 3 mm deep, in a flat 8 mm top, open at both ends.
double lamellae(double x, double /*y*/)
{
    const double d = std::abs(std::remainder(x, 5.));
    return d < 0.5 ? 5. : 8.;
}

indexed_triangle_set fine_top(double (*height)(double, double))
{
    // 0.25 mm grid so the 1 mm slots are resolved.
    indexed_triangle_set its;
    const int    n    = 160;
    const double step = 40. / n;
    for (int j = 0; j <= n; ++j)
        for (int i = 0; i <= n; ++i) {
            const double x = -20. + i * step, y = -20. + j * step;
            its.vertices.emplace_back(float(x), float(y), float(height(x, y)));
        }
    for (int j = 0; j < n; ++j)
        for (int i = 0; i < n; ++i) {
            const int a = j * (n + 1) + i, b = a + 1, c = a + n + 1, d = c + 1;
            its.indices.emplace_back(a, b, d);
            its.indices.emplace_back(a, d, c);
        }
    return its;
}

double ramp_x(double x, double /*y*/) { return 6. + 0.1 * x; }
double ramp_y(double /*x*/, double y) { return 6. + 0.1 * y; }

} // namespace

TEST_CASE("Bridging narrow gaps keeps the curved layers on the tops of the lamellae", "[NonPlanar]")
{
    std::string error;
    NonPlanarParams params = test_params();
    auto plain = NonPlanarField::build({fine_top(lamellae)}, params, error);
    REQUIRE(plain);
    params.gap_width = 2.;
    auto bridged = NonPlanarField::build({fine_top(lamellae)}, params, error);
    REQUIRE(bridged);
    // Over a narrow slot both stay level with the lamellae: bridging fills the slot in the height map, and without it
    // the layers take the upper envelope of the top, which spans the slot too.
    const Vec2d slot(5., 0.), lamella(7.5, 0.);
    CHECK_THAT(plain->k(slot), WithinAbs(plain->k(lamella), 0.02));
    CHECK_THAT(bridged->k(slot), WithinAbs(bridged->k(lamella), 0.02));
}

TEST_CASE("The slope direction of the curved top follows the main slope and is undefined for a dome", "[NonPlanar]")
{
    std::string error;
    auto along_x = NonPlanarField::build({dome_top(ramp_x)}, test_params(), error);
    auto along_y = NonPlanarField::build({dome_top(ramp_y)}, test_params(), error);
    REQUIRE(along_x);
    REQUIRE(along_y);
    // Line directions are taken modulo pi.
    const double ax = along_x->slope_direction(), ay = along_y->slope_direction();
    CHECK_THAT(std::min(ax, PI - ax), WithinAbs(0., 0.05));
    CHECK_THAT(ay, WithinAbs(0.5 * PI, 0.05));
    CHECK(dome_field()->slope_direction() < 0.);
}

TEST_CASE("Extrusion along a curved layer changes gradually from piece to piece", "[NonPlanar]")
{
    // The flow of a curved layer is scaled by the local layer thickness. The thickness follows the slope-limited
    // top, so neighbouring 1 mm pieces may not differ by more than a few percent: no sudden blobs or gaps.
    auto           field = dome_field();
    NonPlanarGCode np(field, true, false);
    np.set_origin(Vec2d(100., 100.));
    std::ostringstream top;
    top << "G1 Z" << field->top() << " F600\nG1 X80 Y95 F3000\nG1 X120 Y95 E4\n";
    const std::string out = np.process_layer(top.str(), field->top());

    const std::regex    move(R"(G1 X([-\d.]+) Y([-\d.]+) Z([-\d.]+) E([-\d.]+))");
    std::vector<double> e_per_mm;
    double              x_prev = -20.;
    for (std::sregex_iterator it(out.begin(), out.end(), move), end; it != end; ++it) {
        const double x = std::stod((*it)[1]) - 100.;
        e_per_mm.push_back(std::stod((*it)[4]) / (x - x_prev));
        x_prev = x;
    }
    REQUIRE(e_per_mm.size() == 40);
    double worst = 0.;
    for (size_t i = 1; i < e_per_mm.size(); ++i)
        worst = std::max(worst, std::abs(e_per_mm[i] / e_per_mm[i - 1] - 1.));
    CHECK(worst < 0.05);
}

namespace {

std::shared_ptr<NonPlanarField> cone_field(double angle)
{
    NonPlanarParams params = test_params();
    params.conical_angle   = angle;
    std::string error;
    auto        field = NonPlanarField::build({dome_top(dome)}, params, error);
    REQUIRE(field);
    REQUIRE(field->conical());
    return field;
}

} // namespace

TEST_CASE("Conical layers grow out of the flat base and keep their slope above the ramp", "[NonPlanar]")
{
    for (double angle : {10., -10., 30.}) {
        auto         field = cone_field(angle);
        const double tan   = std::tan(std::min(std::abs(angle), 12.8) * PI / 180.);
        for (double x : {0., 5., 14., 19.})
            for (double z : {0.1, 0.4, 0.6, 2., 5., 12.}) {
                const Vec2d p(x, -0.5 * x);
                // Round trip through the flat frame.
                CHECK_THAT(field->curve_z(p, field->flatten_z(p, z)), WithinAbs(z, 1e-9));
                // Never below the flat base, never above the flattened height.
                const double zc = field->curve_z(p, z);
                CHECK(zc >= std::min(z, field->z_base()) - 1e-9);
            }
        // Far above the ramp neighbouring columns differ by r * tan(angle), limited to the clearance angle.
        const Vec2d  a(0., 0.), b(10., 0.);
        const double dz = field->curve_z(b, 20.) - field->curve_z(a, 20.);
        CHECK_THAT(dz, WithinAbs(angle > 0. ? -10. * tan : 10. * tan, 1e-9));
    }
}

TEST_CASE("Conical layers keep the extruded volume and stay inside the nozzle's limits", "[NonPlanar]")
{
    NonPlanarParams params = test_params();
    params.conical_angle   = 12.8;
    params.min_thickness   = 0.15;
    std::string error;
    auto        field = NonPlanarField::build({dome_top(dome)}, params, error);
    REQUIRE(field);
    CHECK(field->k_min() * params.layer_height >= params.min_thickness - 1e-9);
    // Lowered outwards: the flattened object is taller than the object.
    CHECK(field->top() > 8.);
    // The scaled flow of the layers in one column adds up to its curved height.
    const Vec2d p(18., 6.);
    double      sum = 0.;
    for (double z = field->z_base() + params.layer_height; z < 15. + 1e-9; z += params.layer_height)
        sum += field->flow_scale(p, z) * params.layer_height;
    CHECK_THAT(sum, WithinAbs(field->curve_z(p, 15.) - field->z_base(), 1e-6));
    // Above the ramp every layer has the nominal thickness.
    CHECK_THAT(field->flow_scale(p, 30.), WithinAbs(1., 1e-9));
}

TEST_CASE("Conical layers fall away on both sides of a ridge ring around a moved center", "[NonPlanar]")
{
    NonPlanarParams params = test_params();
    params.conical_angle   = 10.;
    params.conical_ring    = 10.;
    params.conical_offset  = Vec2d(3., 0.);
    std::string error;
    auto        field = NonPlanarField::build({dome_top(dome)}, params, error);
    REQUIRE(field);
    // The dome spans -20..20, so the center sits at (3, 0) and the ridge at 10 mm from it.
    const double z_far = 30.;
    const double on_ridge = field->curve_z(Vec2d(13., 0.), z_far);
    const double inside   = field->curve_z(Vec2d(8., 0.), z_far);  // 5 mm inside the ridge
    const double outside  = field->curve_z(Vec2d(18., 0.), z_far); // 5 mm outside it
    CHECK_THAT(inside, WithinAbs(outside, 1e-9));
    CHECK_THAT(on_ridge - inside, WithinAbs(5. * std::tan(10. * PI / 180.), 1e-9));
    for (double x : {-19., 0., 8., 13., 19.})
        for (double z : {0.6, 3., 9.}) {
            const Vec2d p(x, 0.);
            CHECK_THAT(field->curve_z(p, field->flatten_z(p, z)), WithinAbs(z, 1e-9));
        }
}

TEST_CASE("A steep funnel keeps its steps local and the rest of the top stays curved", "[NonPlanar]")
{
    // Flat at 8 mm, dropping in a funnel to a 1 mm lip in the middle (up to 67 degrees, far over the clearance).
    auto funnel = [](double x, double y) {
        const double r = std::hypot(x, y), d = std::max(0., 1. - r / 6.);
        return 8. - 7. * d * d;
    };
    std::string error;
    auto        field = NonPlanarField::build({fine_top(+funnel)}, test_params(), error);
    REQUIRE(field);
    // Away from the funnel the last layer lies on the top; inside it the layers pass above the funnel's floor.
    for (const Vec2d p : {Vec2d(15., 0.), Vec2d(-12., 10.), Vec2d(0., 18.)})
        CHECK_THAT(field->curve_z(p, field->top()), WithinAbs(8., 0.1));
    CHECK(field->curve_z(Vec2d(0.5, 0.), field->top()) > 2.);
}

TEST_CASE("Non-planar clearance angle comes from the nozzle shape", "[NonPlanar]")
{
    // E3D V6: the bottom corner of the hex limits the slope.
    const std::vector<Vec2d> v6 { {2.5, 1.5}, {4.04, 1.5}, {8., 5.} };
    CHECK_THAT(nozzle_clearance_angle_deg(v6, 2.5, 11.), WithinAbs(std::atan2(1.5, 4.04) * 180. / PI, 1e-9));
    // No usable point: the Belt toolhead clearance.
    CHECK_THAT(nozzle_clearance_angle_deg({}, 2.5, 11.), WithinAbs(std::atan2(2.5, 11.) * 180. / PI, 1e-9));
    CHECK_THAT(nozzle_clearance_angle_deg({ {0., 0.} }, 2.5, 11.), WithinAbs(std::atan2(2.5, 11.) * 180. / PI, 1e-9));
}

TEST_CASE("Overhang lean drops the layers only outside the footprint", "[NonPlanar]")
{
    // A 10 mm pillar under a 30 mm cap: the cap overhangs the pillar by 10 mm on every side.
    auto box = [](float x, float y, float z, const Vec3f &at) {
        indexed_triangle_set its = its_make_cube(x, y, z);
        for (stl_vertex &v : its.vertices)
            v += at;
        return its;
    };
    const indexed_triangle_set pillar = box(10.f, 10.f, 10.f, Vec3f(10.f, 10.f, 0.f));
    const indexed_triangle_set cap    = box(30.f, 30.f, 2.f, Vec3f(0.f, 0.f, 10.f));
    NonPlanarParams params;
    params.max_angle_deg = 20.;
    params.z_base        = 0.4;
    params.layer_height  = 0.2;
    params.overhang_lean = true;
    std::string error;
    auto        field = NonPlanarField::build({pillar, cap}, params, error);
    REQUIRE(field);
    CHECK(field->conical());
    const double tan_a = std::tan(20. * PI / 180.);
    // Above the pillar the layers stay flat.
    CHECK_THAT(field->curve_z(Vec2d(15., 15.), 11.), WithinAbs(11., 1e-6));
    // At the edge of the cap, 10 mm out from the pillar, they have dropped by up to 10 mm * tan(a).
    const double drop = 11. - field->curve_z(Vec2d(0., 15.), 11.);
    CHECK(drop > 0.85 * 10. * tan_a);
    CHECK(drop <= 10. * tan_a + 1e-6);
    // The map stays invertible.
    CHECK_THAT(field->flatten_z(Vec2d(0., 15.), field->curve_z(Vec2d(0., 15.), 11.)), WithinAbs(11., 1e-6));
}

TEST_CASE("Nozzle clearance follows the nozzle outline", "[NonPlanar]")
{
    // E3D V6: cone to (2.5, 1.5), hex corner (4.04, 1.5), heater block (8, 5).
    NozzleClearance clearance({ {2.5, 1.5}, {4.04, 1.5}, {8., 5.} });
    REQUIRE_FALSE(clearance.empty());
    // Nothing printed: no limit.
    CHECK(std::isinf(clearance.min_tip_z(Vec2d(0., 0.))));
    clearance.printed(Vec2d(3., 0.), 10.);
    // 3 mm away the nozzle bottom is 1.5 mm above the tip: the tip may go down to 8.5 mm.
    CHECK_THAT(clearance.min_tip_z(Vec2d(0., 0.)), WithinAbs(8.5, 1e-9));
    // Out of reach of the outline: no limit.
    CHECK(std::isinf(clearance.min_tip_z(Vec2d(20., 0.))));
}

TEST_CASE("E3D V6 hotend model gives the clearance angle of its heater block", "[NonPlanar]")
{
    const std::vector<Vec2d> bare = hotend_profile(HotendModel::E3DV6);
    const std::vector<Vec2d> sock = hotend_profile(HotendModel::E3DV6Sock);
    REQUIRE_FALSE(bare.empty());
    const double a_bare = nozzle_clearance_angle_deg(bare, 2.5, 11.), a_sock = nozzle_clearance_angle_deg(sock, 2.5, 11.);
    // The far corner of the block (8, 15.5) mm at 5 mm limits the bare V6, the sock makes it larger and lower.
    CHECK(a_bare > 15.);
    CHECK(a_bare < 18.);
    CHECK(a_sock < a_bare);
    // Under the hex the model is 1.5 mm above the tip, under the block 5 mm, outside it nothing.
    CHECK_THAT(hotend_underside(HotendModel::E3DV6, Vec2d(3.5, 0.)), WithinAbs(1.5, 1e-9));
    CHECK_THAT(hotend_underside(HotendModel::E3DV6, Vec2d(0., 12.)), WithinAbs(5., 1e-9));
    CHECK(hotend_underside(HotendModel::E3DV6, Vec2d(0., -12.)) < 0.);
}
