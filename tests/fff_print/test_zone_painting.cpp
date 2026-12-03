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

// Paints the side of the volume facing +X as a reinforced zone.
void paint_max_x_side(ModelVolume &volume)
{
    const TriangleMesh &mesh = volume.mesh();
    const BoundingBoxf3 bbox = mesh.bounding_box();
    TriangleSelector    selector(mesh);
    for (int i = 0; i < int(mesh.its.indices.size()); ++i) {
        bool side = true;
        for (int j = 0; j < 3; ++j)
            side = side && std::abs(mesh.its.vertices[mesh.its.indices[i][j]].x() - bbox.max.x()) < EPSILON;
        if (side)
            selector.set_facet(i, EnforcerBlockerType::ENFORCER);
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
        {"zone_paint_reinforced_offset", "5"},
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
        {"zone_paint_reinforced_offset", "5"},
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
