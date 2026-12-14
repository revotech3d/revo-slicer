// [r]evo Book structure: the example presets and the chapters on the slicer's own features, without any text.
// Every text lives in lang/<code>.js under the ids built here, one file per language (PL, EN, DE, FR, ES, CS), so
// the slicer and the manual on revo3d.pl read the same content and scripts/book_check.py can tell when a language
// misses an entry. Setting names, tooltips and the order of the manual come from the slicer itself (Book.onManual).
//
// Ids of the texts:
//   app.<id>, shape.<id>                        names of the filters
//   f.<feature>.title|lead|when|how             a feature chapter
//   f.<feature>.limit.<n>                       its limits and notes
//   f.<feature>.<key>.why                       what the setting does in this feature
//   f.<feature>.<key>.ex.<n>                    what the user gets with the n-th example value
//   p.<preset>.title|models|why|tip             an example preset
//   p.<preset>.<key>.v                          the value it sets, when the value needs words
//   p.<preset>.detailTitle, p.<preset>.d.<n>    the longer list of a wide card (wide: true, detail: count)
//   img.<file>                                  caption of a drawing
//   ui.<id>                                     the page's own text
// Example values (ex) are written with a dot and shown with the language's decimal separator.

var BOOK = {langs: ["pl", "en", "de", "fr", "es", "cs"]};

BOOK.apps   = ["surface", "strength", "overhang", "speed", "temp", "material", "adhesion", "multi", "machine", "output"];
BOOK.shapes = ["concave", "convex", "ribbed", "slanted", "ring", "slender", "loaded", "shelf", "foam", "vessel", "enclosure", "mechanical",
               "sign", "panel", "everyday", "belt"];

// Features no other slicer has. keys: every setting taking part, with example values to type in.
BOOK.features = [
  {id: "nonplanar", img: "nonplanar.jpg", apps: ["surface"], level: "pro", limits: 4, how: true, slug: "non-planar",
   keys: [
     {k: "nonplanar_layers", ex: ["off", "on"]},
     {k: "nonplanar_gap_width", ex: ["0", "4 mm", "8 mm"]},
     {k: "nonplanar_top_along_slope", ex: ["off", "on"]},
     {k: "nonplanar_top_around_holes", ex: ["off", "on"]},
     {k: "nonplanar_current_wave", ex: ["0 mm", "1.5 mm"]},
     {k: "nonplanar_slope_flow", ex: ["0%", "50%"]},
     {k: "hotend_model", ex: ["E3D V6", "E3D V6 + sock"]},
     {k: "nozzle_shape", ex: ["0x0", "2.5x1.5, 4.04x1.5, 8x5"]},
     {k: "top_surface_pattern", ex: ["monotonicline", "radial", "turbine"]},
     {k: "enable_arc_fitting", ex: ["off"]}
   ]},
  {id: "conical", img: "conical.jpg", apps: ["overhang", "surface"], level: "pro", limits: 3, slug: "conical-layers",
   keys: [
     {k: "nonplanar_layers", ex: ["on"]},
     {k: "nonplanar_conical_angle", ex: ["0", "12.8°", "-12.8°", "6°"]},
     {k: "nonplanar_conical_center", ex: ["X 0, Y 0", "X 15, Y 0"]},
     {k: "nonplanar_conical_ring", ex: ["0", "30 mm"]},
     {k: "nonplanar_overhang_lean", ex: ["off", "on"]}
   ]},
  {id: "half-walls", img: "model-halfwall.jpg", apps: ["surface"], level: "beginner", limits: 1, slug: "half-height-outer-wall",
   keys: [
     {k: "outer_wall_half_layers", ex: ["off", "on"]}
   ]},
  {id: "radial", img: "radial-turbine.jpg", apps: ["surface"], level: "beginner", limits: 1, slug: "radial-turbine",
   keys: [
     {k: "top_surface_pattern", ex: ["radial", "turbine"]},
     {k: "nonplanar_conical_center", ex: ["X 0, Y 0", "X -10, Y 5"]}
   ]},
  {id: "adaptive-temp", img: "adaptive-temp.jpg", apps: ["temp", "speed", "material"], level: "pro", limits: 1, slug: "adaptive-temperature",
   keys: [
     {k: "adaptive_nozzle_temperature", ex: ["off", "on"]},
     {k: "adaptive_nozzle_temperature_boost", ex: ["0", "10 °C", "20 °C"]},
     {k: "adaptive_nozzle_temperature_reduce", ex: ["0", "5 °C", "15 °C"]},
     {k: "adaptive_nozzle_temperature_drop", ex: ["0", "10 °C"]},
     {k: "adaptive_nozzle_temperature_bonding", ex: ["0", "15 °C"]},
     {k: "adaptive_nozzle_temperature_cooling_time", ex: ["10 s", "30 s"]},
     {k: "adaptive_nozzle_temperature_lead", ex: ["1 s", "4 s"]},
     {k: "adaptive_nozzle_temperature_flow", ex: ["210:100, 230:80, 250:65"]},
     {k: "hotend_heating_rate", ex: ["2 °C/s", "5 °C/s"]},
     {k: "hotend_cooling_rate", ex: ["1 °C/s", "3 °C/s"]}
   ]},
  {id: "zones", img: "zones.jpg", apps: ["material", "strength"], level: "pro", limits: 2, slug: "zone-brush",
   keys: [
     {k: "zone_paint_temperatures", ex: ["+20 °C", "-10 °C"]},
     {k: "zone_paint_flows", ex: ["100%", "70%", "110%"]},
     {k: "zone_paint_gradient", ex: ["0", "6 mm"]},
     {k: "zone_paint_depth", ex: ["0", "2 mm"]}
   ]},
  {id: "strength", img: "staggered.jpg", imgs: ["along-part.jpg", "wave.jpg"], apps: ["strength"], level: "beginner", limits: 0, slug: "strength",
   keys: [
     {k: "staggered_perimeters", ex: ["off", "on"]},
     {k: "interlocking_perimeters", ex: ["off", "on"]},
     {k: "interlocking_perimeters_flow", ex: ["100%", "106%"]},
     {k: "stress_aligned_infill", ex: ["off", "on"]},
     {k: "wave_infill", ex: ["off", "on"]},
     {k: "wave_solid_infill", ex: ["off", "on"]},
     {k: "wave_top_surface", ex: ["off", "on"]}
   ]},
  {id: "arc-overhangs", img: "arc-overhangs.jpg", apps: ["overhang"], level: "beginner", limits: 1, slug: "arc-overhangs",
   keys: [
     {k: "arc_overhangs", ex: ["off", "on"]}
   ]},
  {id: "path-opt", img: "path-opt.jpg", apps: ["speed"], level: "beginner", limits: 2, slug: "path-optimization",
   keys: [
     {k: "path_optimization", ex: ["off", "on"]},
     {k: "zone_print_order", ex: ["off", "on"]},
     {k: "hole_seam_shortest", ex: ["off", "on"]},
     {k: "continuous_infill", ex: ["off", "on"]},
     {k: "z_hop_min_travel", ex: ["0", "3 mm"]}
   ]},
  {id: "bonding-calib", img: "layer-bonding.jpg", apps: ["strength", "temp"], level: "pro", limits: 3, how: true, slug: "layer-bonding-calibration",
   keys: [
     {k: "interlayer_cooling_time", ex: ["0", "8 s"]},
     {k: "interlayer_bond_min", ex: ["15 °C", "25 °C"]},
     {k: "interlayer_bond_max", ex: ["70 °C", "55 °C"]}
   ]},
  {id: "layer-bonding", img: "layer-bonding.jpg", apps: ["strength", "temp"], level: "beginner", limits: 2, slug: "layer-bonding",
   keys: [
     {k: "interlayer_strength", ex: ["off", "on"]},
     {k: "temperature_vitrification", ex: ["45 °C", "80 °C"]}
   ]},
  {id: "motor-resonance", img: "motor-resonance.jpg", apps: ["machine", "surface"], level: "pro", limits: 2, slug: "motor-resonance",
   keys: [
     {k: "motor_resonance_speeds", ex: ["", "42-48, 95-103"]},
     {k: "motor_resonance_corexy", ex: ["off", "on"]}
   ]}
];

// Example presets: what each one sets on top of 0.20mm Standard @Revon. v: the value as typed, or "*" when the
// language file words it (p.<preset>.<key>.v).
BOOK.presets = [
  {id: "premium", model: "premium", name: "0.30mm Premium @Revon 0.6 nozzle", shape: "mechanical", apps: ["strength", "surface"], level: "pro", img: "staggered.jpg", imgs: ["staggered.jpg", "nonplanar.jpg", "path-opt.jpg", "layer-bonding.jpg"],
   features: ["nonplanar", "strength", "path-opt"], tip: true, wide: true, detail: 6,
   changes: [["wall_loops", "3"], ["sparse_infill_density", "60%"], ["sparse_infill_pattern", "gyroid"], ["top_shell_layers", "5"], ["bottom_shell_layers", "4"],
             ["interlocking_perimeters", "on"], ["stress_aligned_infill", "on"], ["support_type", "tree(auto)"], ["nonplanar_layers", "on"],
             ["nonplanar_top_along_slope", "on"], ["nonplanar_top_around_holes", "on"], ["continuous_paths", "on"], ["layer_change_ramp", "on"]]},
  {id: "funnel", model: "funnel", name: "0.20mm Funnel @Revon", shape: "concave", apps: ["surface"], level: "pro", img: "model-funnel.jpg",
   features: ["nonplanar", "radial"], tip: true,
   changes: [["nonplanar_layers", "on"], ["enable_arc_fitting", "off"], ["top_surface_pattern", "radial"], ["top_shell_layers", "6"], ["wall_loops", "4"]]},
  {id: "dome", model: "dome", name: "0.20mm Dome @Revon", shape: "convex", apps: ["surface"], level: "pro", img: "nonplanar.jpg",
   features: ["nonplanar", "radial"],
   changes: [["nonplanar_layers", "on"], ["enable_arc_fitting", "off"], ["top_surface_pattern", "turbine"], ["top_shell_layers", "5"]]},
  {id: "ribbed", model: "ribbed", name: "0.20mm Ribbed Top @Revon", shape: "ribbed", apps: ["surface", "strength"], level: "pro", img: "lamellae.jpg",
   features: ["nonplanar"],
   changes: [["nonplanar_layers", "on"], ["enable_arc_fitting", "off"], ["nonplanar_gap_width", "4 mm"], ["nonplanar_top_along_slope", "on"],
             ["top_surface_pattern", "monotonicline"], ["top_shell_layers", "5"]]},
  {id: "current", model: "premium", name: "0.20mm NonPlanar Current @Revon", shape: "panel", apps: ["surface"], level: "pro", img: "current.jpg",
   features: ["nonplanar"],
   changes: [["nonplanar_layers", "on"], ["enable_arc_fitting", "off"], ["nonplanar_top_along_slope", "on"], ["nonplanar_top_around_holes", "on"],
             ["top_surface_pattern", "monotonicline"], ["top_shell_layers", "4"]]},
  {id: "flared", model: "flared", name: "0.20mm Flared Cup @Revon", shape: "slanted", apps: ["overhang"], level: "pro", img: "conical.jpg",
   features: ["conical"],
   changes: [["nonplanar_layers", "on"], ["enable_arc_fitting", "off"], ["nonplanar_conical_angle", "12.8°"], ["wall_loops", "3"]]},
  {id: "bowl", model: "bowl", name: "0.20mm Inward Bowl @Revon", shape: "slanted", apps: ["overhang"], level: "pro", img: "conical.jpg",
   features: ["conical"],
   changes: [["nonplanar_layers", "on"], ["enable_arc_fitting", "off"], ["nonplanar_conical_angle", "-12.8°"], ["wall_loops", "3"]]},
  {id: "torus", model: "torus", name: "0.20mm Torus @Revon", shape: "ring", apps: ["overhang", "surface"], level: "pro", img: "conical.jpg",
   features: ["conical"], tip: true,
   changes: [["nonplanar_layers", "on"], ["enable_arc_fitting", "off"], ["nonplanar_conical_angle", "12.8°"], ["nonplanar_conical_ring", "30 mm"],
             ["wall_loops", "3"]]},
  {id: "bracket", model: "bracket", name: "0.20mm Bracket @Revon", shape: "slender", apps: ["strength"], level: "beginner", img: "along-part.jpg",
   features: ["strength"],
   changes: [["stress_aligned_infill", "on"], ["sparse_infill_pattern", "rectilinear"], ["sparse_infill_density", "30%"], ["wall_loops", "4"]]},
  {id: "strong", model: "strong", name: "0.20mm Strong Wall @Revon", shape: "loaded", apps: ["strength"], level: "beginner", img: "staggered.jpg",
   features: ["strength"],
   changes: [["staggered_perimeters", "on"], ["wave_infill", "on"], ["wall_loops", "4"], ["sparse_infill_density", "25%"]]},
  {id: "shelf", model: "shelf", name: "0.20mm Overhang Shelf @Revon", shape: "shelf", apps: ["overhang"], level: "beginner", img: "arc-overhangs.jpg",
   features: ["arc-overhangs"],
   changes: [["arc_overhangs", "on"]]},
  {id: "lwpla", model: "lwpla", name: "0.20mm LW-PLA Zones @Revon", shape: "foam", apps: ["material"], level: "pro", img: "zones.jpg",
   features: ["zones", "adaptive-temp"], tip: true,
   changes: [["zone_paint_temperatures", "+5, +20, +10, +15, +25, +30, -5, -10 °C"], ["zone_paint_flows", "*"], ["zone_paint_gradient", "6 mm"],
             ["zone_paint_depth", "*"]]},
  {id: "vase", model: "vase", name: "0.28mm Vase @Revon", shape: "vessel", apps: ["speed", "surface"], level: "beginner", img: "model-vase.jpg",
   features: [], changes: [["spiral_mode", "on"], ["spiral_mode_smooth", "on"], ["layer_height", "0.28 mm"], ["bottom_shell_layers", "4"], ["outer_wall_line_width", "0.6 mm"]]},
  {id: "draft", model: "draft", name: "0.30mm Draft Prototype @Revon", shape: "everyday", apps: ["speed"], level: "beginner", img: "model-draft.jpg",
   features: [], changes: [["layer_height", "0.3 mm"], ["wall_loops", "2"], ["sparse_infill_density", "10%"], ["sparse_infill_pattern", "grid"]]},
  {id: "fine", model: "fine", name: "0.12mm Fine Detail @Revon", shape: "everyday", apps: ["surface"], level: "beginner", img: "model-fine.jpg",
   features: [], changes: [["layer_height", "0.12 mm"], ["outer_wall_speed", "40 mm/s"], ["seam_position", "back"], ["top_shell_layers", "7"]]},
  {id: "box", model: "box", name: "0.20mm Box @Revon", shape: "enclosure", apps: ["surface"], level: "beginner", img: "model-box.jpg",
   features: [], changes: [["wall_loops", "3"], ["xy_contour_compensation", "-0.05 mm"], ["top_surface_pattern", "monotonic"], ["seam_position", "back"]]},
  {id: "wave", model: "wave", name: "0.20mm Wave Texture @Revon", shape: "everyday", apps: ["surface", "strength"], level: "beginner", img: "model-wave.jpg",
   features: ["strength"], changes: [["wave_top_surface", "on"], ["wave_solid_infill", "on"], ["wave_infill", "on"], ["top_shell_layers", "5"], ["sparse_infill_density", "20%"]]},
  {id: "lean", model: "lean", name: "0.20mm Lean Overhang @Revon", shape: "shelf", apps: ["overhang"], level: "pro", img: "model-lean.jpg",
   features: ["conical"], changes: [["nonplanar_layers", "on"], ["enable_arc_fitting", "off"], ["nonplanar_overhang_lean", "on"], ["enable_support", "off"], ["wall_loops", "3"]]},
  {id: "halfwall", model: "halfwall", name: "0.20mm Half-Height Walls @Revon", shape: "slanted", apps: ["surface"], level: "beginner", img: "model-halfwall.jpg",
   features: ["half-walls"], changes: [["outer_wall_half_layers", "on"], ["wall_loops", "3"], ["seam_position", "back"]]},
  {id: "housing", model: "housing", name: "0.20mm Electronics Housing @Revon", shape: "enclosure", apps: ["surface", "strength"], level: "beginner", img: "model-housing.jpg",
   features: [], changes: [["wall_loops", "3"], ["xy_hole_compensation", "0.1 mm"], ["sparse_infill_density", "20%"], ["top_surface_pattern", "monotonic"]]},
  {id: "mech", model: "mech", name: "0.20mm Strong Mechanical @Revon", shape: "mechanical", apps: ["strength"], level: "pro", img: "model-mech.jpg",
   features: ["strength"], changes: [["wall_loops", "6"], ["top_shell_layers", "6"], ["sparse_infill_density", "50%"], ["sparse_infill_pattern", "gyroid"], ["xy_hole_compensation", "0.1 mm"]]},
  {id: "voron", model: "voron", name: "0.20mm Voron Parts @Revon", shape: "mechanical", apps: ["strength", "machine"], level: "beginner", img: "model-voron.jpg",
   features: [], tip: true, changes: [["layer_height", "0.2 mm"], ["line_width", "0.4 mm"], ["wall_loops", "4"], ["top_shell_layers", "5"], ["bottom_shell_layers", "5"], ["sparse_infill_density", "40%"]]},
  {id: "neon", model: "neon", name: "0.20mm Neon Sign @Revon", shape: "sign", apps: ["surface"], level: "beginner", img: "neon.jpg",
   features: [], tip: true, changes: [["wall_loops", "3"], ["bottom_shell_layers", "1"], ["top_shell_layers", "0"], ["sparse_infill_density", "0%"]]},
  {id: "fender", model: "fender", name: "0.20mm Thin Fender @Revon", shape: "panel", apps: ["surface", "adhesion"], level: "pro", img: "model-fender.jpg",
   features: [], changes: [["wall_loops", "2"], ["sparse_infill_density", "0%"], ["outer_wall_speed", "50 mm/s"], ["brim_type", "outer_only"], ["brim_width", "8 mm"]]},
  {id: "large", model: "large", name: "0.48mm Large Format @Revon 0.8 nozzle", shape: "panel", apps: ["speed", "adhesion"], level: "pro", img: "model-large.jpg",
   features: [], changes: [["layer_height", "0.48 mm"], ["wall_loops", "3"], ["sparse_infill_density", "12%"], ["sparse_infill_pattern", "gyroid"], ["brim_width", "10 mm"]]},
  {id: "light", model: "light", name: "0.20mm Light Stiff @Revon", shape: "slender", apps: ["strength", "speed"], level: "beginner", img: "model-light.jpg",
   features: [], changes: [["wall_loops", "2"], ["sparse_infill_density", "8%"], ["sparse_infill_pattern", "cubic"]]},
  {id: "tpu", model: "tpu", name: "0.20mm Flexible TPU @Revon", shape: "everyday", apps: ["material"], level: "beginner", img: "model-tpu.jpg",
   features: [], tip: true, changes: [["outer_wall_speed", "25 mm/s"], ["inner_wall_speed", "30 mm/s"], ["initial_layer_speed", "15 mm/s"], ["wall_loops", "2"], ["sparse_infill_pattern", "gyroid"]]},
  {id: "watertight", model: "watertight", name: "0.20mm Watertight @Revon", shape: "vessel", apps: ["strength"], level: "beginner", img: "model-watertight.jpg",
   features: [], changes: [["wall_loops", "4"], ["print_flow_ratio", "1.05"], ["seam_position", "aligned"], ["top_shell_layers", "5"]]},
  {id: "smooth", model: "smooth", name: "0.20mm Smooth Top @Revon", shape: "panel", apps: ["surface"], level: "beginner", img: "model-smooth.jpg",
   features: [], changes: [["top_shell_layers", "6"], ["top_surface_pattern", "monotonic"], ["ironing_type", "top"]]},
  {id: "tree", model: "tree", name: "0.20mm Tree Supports @Revon", shape: "shelf", apps: ["overhang"], level: "beginner", img: "model-tree.jpg",
   features: [], changes: [["enable_support", "on"], ["support_type", "tree(auto)"], ["support_interface_top_layers", "2"]]},
  {id: "belt-series", model: "belt-series", name: "0.20mm Belt Series @Revon", shape: "belt", apps: ["machine", "speed"], level: "beginner", img: "model-belt-series.jpg",
   features: [], tip: true, changes: [["flat_belt_mode", "sequential"], ["flat_belt_copies", "10"], ["flat_belt_object_gap", "20 mm"]]},
  {id: "belt-tape", model: "belt-tape", name: "0.20mm Belt Tape of Parts @Revon", shape: "belt", apps: ["machine", "speed"], level: "pro", img: "model-belt-tape.jpg",
   features: [], tip: true, changes: [["flat_belt_mode", "sequential"], ["flat_belt_copies", "20"], ["flat_belt_object_gap", "8 mm"], ["flat_belt_perforation", "on"], ["flat_belt_perforation_width", "10 mm"]]},
  {id: "belt-plates", model: "belt-plates", name: "0.20mm Belt Plates @Revon", shape: "belt", apps: ["machine", "speed"], level: "beginner", img: "model-belt-plates.jpg",
   features: [], tip: true, changes: [["flat_belt_mode", "plates"], ["flat_belt_copies", "5"]]},
  {id: "belt-long", model: "belt-long", name: "0.20mm Belt Long Part @Revon", shape: "belt", apps: ["machine"], level: "pro", img: "model-belt-long.jpg",
   features: [], tip: true, changes: [["flat_belt_mode", "long_parts"], ["flat_belt_seam", "auto"], ["enable_arc_fitting", "off"]]},
  {id: "belt-cloth", model: "belt-cloth", name: "0.20mm Belt Endless Cloth @Revon", shape: "belt", apps: ["machine", "material"], level: "pro", img: "model-belt-cloth.jpg",
   features: [], tip: true, changes: [["flat_belt_mode", "cloth"], ["flat_belt_endless", "on"]]},
  {id: "terrarium-mesh", model: "terrarium-mesh", name: "0.20mm Terrarium Mesh @Revon", shape: "belt", apps: ["machine", "material"], level: "beginner", img: "model-belt-cloth.jpg",
   features: [], tip: true, changes: [["flat_belt_mode", "cloth"], ["flat_belt_endless", "on"], ["sparse_infill_pattern", "grid"], ["sparse_infill_density", "35%"], ["top_shell_layers", "0"], ["bottom_shell_layers", "0"]]},
  {id: "terrarium-bark", model: "terrarium-bark", name: "0.20mm Terrarium Background @Revon", shape: "panel", apps: ["surface"], level: "beginner", img: "nonplanar.jpg",
   features: ["nonplanar"], changes: [["nonplanar_layers", "on"], ["enable_arc_fitting", "off"], ["fuzzy_skin", "external"], ["fuzzy_skin_thickness", "0.3 mm"], ["sparse_infill_density", "10%"], ["top_shell_layers", "4"]]},
  {id: "interlocking", model: "bracket", name: "0.20mm Interlocking Bracket @Revon", shape: "loaded", apps: ["strength"], level: "pro", img: "staggered.jpg",
   features: ["strength"], tip: true, changes: [["wall_generator", "classic"], ["interlocking_perimeters", "on"], ["interlocking_perimeters_flow", "106%"], ["wall_loops", "4"], ["sparse_infill_density", "30%"]]}
];

// Settings that are [r]evo's own, and the chapter that explains each.
BOOK.revoKeys = {};
BOOK.features.forEach(function (f) {
  f.keys.forEach(function (k) {
    if (/^(nonplanar_|adaptive_nozzle_|hotend_|zone_paint_|motor_resonance_)|^(interlayer_strength|interlayer_cooling_time|interlayer_bond_min|interlayer_bond_max|path_optimization|zone_print_order|hole_seam_shortest|continuous_infill|z_hop_min_travel|staggered_perimeters|interlocking_perimeters|interlocking_perimeters_flow|stress_aligned_infill|wave_infill|wave_solid_infill|wave_top_surface|arc_overhangs|outer_wall_half_layers|nozzle_shape|hotend_model)$/.test(k.k) &&
        !BOOK.revoKeys[k.k])
      BOOK.revoKeys[k.k] = f.id;
  });
});

// Words for example values that are not numbers: on, off and the enum values used above.
BOOK.words = ["on", "off", "radial", "turbine", "monotonicline", "rectilinear", "monotonic", "grid", "gyroid", "cubic", "back", "aligned",
              "outer_only", "tree(auto)", "top", "sequential", "plates", "long_parts", "vsteps", "cloth"];

// Article of each chapter on revo3d.pl.
BOOK.article = function (lang, slug) { return "https://revo3d.pl/" + lang + "/wiki/revo-slicer/#" + slug; };
