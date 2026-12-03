#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include <cmath>
#include <string>

#include "libslic3r/BoundingBox.hpp"
#include "libslic3r/ExPolygon.hpp"
#include "libslic3r/Layer.hpp"
#include "libslic3r/Model.hpp"
#include "libslic3r/Print.hpp"
#include "libslic3r/PrintConfig.hpp"
#include "libslic3r/Surface.hpp"
#include "libslic3r/TriangleMesh.hpp"
#include "libslic3r/TriangleSelector.hpp"
#include "libslic3r/libslic3r.h"

#include "test_helpers.hpp"

using namespace Slic3r;
using Catch::Matchers::WithinAbs;

namespace {

// Paints the side of the volume facing +X with palette slot `slot` (1 = the first zone).
void paint_max_x_side(ModelVolume &volume, int slot = 1)
{
    const TriangleMesh &mesh = volume.mesh();
    const BoundingBoxf3 bbox = mesh.bounding_box();
    TriangleSelector    selector(mesh);
    for (int i = 0; i < int(mesh.its.indices.size()); ++i) {
        bool side = true;
        for (int j = 0; j < 3; ++j)
            side = side && std::abs(mesh.its.vertices[mesh.its.indices[i][j]].x() - bbox.max.x()) < EPSILON;
        if (side)
            selector.set_facet(i, EnforcerBlockerType(slot));
    }
    REQUIRE(volume.zone_facets.set(selector));
}

} // namespace

TEST_CASE("A zone painted on one side reaches through the part in every layer", "[ZonePainting]")
{
    // A 20 x 20 x 4 mm block at 0.2 mm layers: 20 layers. The +X side is painted reinforced (+5 °C by default).
    DynamicPrintConfig config = DynamicPrintConfig::full_print_config();
    config.set_deserialize_strict({
        {"layer_height", "0.2"},
        {"initial_layer_print_height", "0.2"},
        {"zone_paint_temperatures", "5,20,10,15,25,30,-5,-10"},
        {"zone_paint_depth", "0"},
        {"gcode_comments", "1"},
    });

    Print print;
    Model model;
    Test::init_print({TriangleMesh(its_make_cube(20, 20, 4))}, print, model, config);
    paint_max_x_side(*model.objects.front()->volumes.front());
    print.apply(model, config);

    REQUIRE(print.objects().size() == 1);
    PrintObject &object = *print.get_object(0);
    object.slice();
    REQUIRE(object.layers().size() == 20);

    size_t zone_layers = 0;
    for (const Layer *layer : object.layers()) {
        BoundingBox zone_bbox;
        for (const LayerRegion *region : layer->regions())
            if (region->region().config().zone_nozzle_temperature_offset.value == 5 && !region->slices.empty())
                zone_bbox.merge(get_extents(to_expolygons(region->slices.surfaces)));
        if (!zone_bbox.defined)
            continue;
        ++zone_layers;
        // Through the whole part: the zone spans the block from the painted side to the opposite one.
        CHECK_THAT(unscale<double>(zone_bbox.size().x()), WithinAbs(20., 0.5));
    }
    CHECK(zone_layers == 20);
}

TEST_CASE("A painted zone raises the nozzle temperature in the G-code", "[ZonePainting]")
{
    // The same block, 250 °C nozzle with room up to 260 °C: the reinforced zone (+5) prints at 255 °C.
    DynamicPrintConfig config = DynamicPrintConfig::full_print_config();
    config.set_deserialize_strict({
        {"layer_height", "0.2"},
        {"initial_layer_print_height", "0.2"},
        {"nozzle_temperature", "250"},
        {"nozzle_temperature_initial_layer", "250"},
        {"nozzle_temperature_range_low", "190"},
        {"nozzle_temperature_range_high", "260"},
        {"zone_paint_temperatures", "5,20,10,15,25,30,-5,-10"},
        {"gcode_comments", "1"},
    });

    Print print;
    Model model;
    Test::init_print({TriangleMesh(its_make_cube(20, 20, 4))}, print, model, config);
    paint_max_x_side(*model.objects.front()->volumes.front());
    print.apply(model, config);
    const std::string gcode = Test::gcode(print);

    size_t markers = 0;
    for (size_t pos = gcode.find(";ZONE_TEMP:5"); pos != std::string::npos; pos = gcode.find(";ZONE_TEMP:5", pos + 1))
        ++markers;
    CHECK(markers >= 19); // every layer but the first one, which keeps its temperature
    CHECK(gcode.find("M104 S255") != std::string::npos);
}

TEST_CASE("A palette zone prints with its own temperature and flow, and its gradient steps in between", "[ZonePainting]")
{
    // Slot 3 is +20 °C at 70 % flow; a 6 mm gradient adds three steps around the zone: +15 / 77.5 %, +10 / 85 %, +5 / 92.5 %.
    DynamicPrintConfig config = DynamicPrintConfig::full_print_config();
    config.set_deserialize_strict({
        {"layer_height", "0.2"},
        {"initial_layer_print_height", "0.2"},
        {"print_flow_ratio", "1"},
        {"zone_paint_temperatures", "5,20,20,15,25,30,-5,-10"},
        {"zone_paint_flows", "100%,100%,70%,100%,100%,100%,100%,100%"},
        {"zone_paint_depth", "4"},
        {"zone_paint_gradient", "6"},
    });

    Print print;
    Model model;
    Test::init_print({TriangleMesh(its_make_cube(30, 30, 4))}, print, model, config);
    paint_max_x_side(*model.objects.front()->volumes.front(), 3);
    print.apply(model, config);
    PrintObject &object = *print.get_object(0);
    object.slice();

    // Middle layer: the zone is the 4 mm deep strip along +X, the steps 2 mm each further in.
    const Layer &layer = *object.get_layer(10);
    auto width_at = [&layer](int temperature, double flow) {
        BoundingBox bbox;
        for (const LayerRegion *region : layer.regions())
            if (region->region().config().zone_nozzle_temperature_offset.value == temperature &&
                std::abs(region->region().config().print_flow_ratio.value - flow) < 1e-6 && !region->slices.empty())
                bbox.merge(get_extents(to_expolygons(region->slices.surfaces)));
        return bbox.defined ? unscale<double>(bbox.size().x()) : 0.;
    };
    CHECK_THAT(width_at(20, 0.7), WithinAbs(4., 0.3));
    CHECK_THAT(width_at(15, 0.775), WithinAbs(2., 0.3));
    CHECK_THAT(width_at(10, 0.85), WithinAbs(2., 0.3));
    CHECK_THAT(width_at(5, 0.925), WithinAbs(2., 0.3));
}
