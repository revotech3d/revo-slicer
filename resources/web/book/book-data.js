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
//   img.<file>                                  caption of a drawing
//   ui.<id>                                     the page's own text
// Example values (ex) are written with a dot and shown with the language's decimal separator.

var BOOK = {langs: ["pl", "en", "de", "fr", "es", "cs"]};

BOOK.apps   = ["surface", "strength", "overhang", "speed", "temp", "material", "adhesion", "multi", "machine", "output"];
BOOK.shapes = ["concave", "convex", "ribbed", "slanted", "ring", "slender", "loaded", "shelf", "foam"];

// Features no other slicer has. keys: every setting taking part, with example values to type in.
BOOK.features = [
  {id: "nonplanar", img: "nonplanar.jpg", apps: ["surface"], level: "pro", limits: 4, how: true, slug: "non-planar",
   keys: [
     {k: "nonplanar_layers", ex: ["off", "on"]},
     {k: "nonplanar_gap_width", ex: ["0", "4 mm", "8 mm"]},
     {k: "nonplanar_top_along_slope", ex: ["off", "on"]},
     {k: "top_surface_pattern", ex: ["monotonicline", "radial", "turbine"]},
     {k: "enable_arc_fitting", ex: ["off"]}
   ]},
  {id: "conical", img: "conical.jpg", apps: ["overhang", "surface"], level: "pro", limits: 3, slug: "conical-layers",
   keys: [
     {k: "nonplanar_layers", ex: ["on"]},
     {k: "nonplanar_conical_angle", ex: ["0", "12.8°", "-12.8°", "6°"]},
     {k: "nonplanar_conical_center", ex: ["X 0, Y 0", "X 15, Y 0"]},
     {k: "nonplanar_conical_ring", ex: ["0", "30 mm"]}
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
     {k: "stress_aligned_infill", ex: ["off", "on"]},
     {k: "wave_infill", ex: ["off", "on"]}
   ]},
  {id: "arc-overhangs", img: "arc-overhangs.jpg", apps: ["overhang"], level: "beginner", limits: 1, slug: "arc-overhangs",
   keys: [
     {k: "arc_overhangs", ex: ["off", "on"]}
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
  {id: "funnel", name: "0.20mm Example Funnel @Revon", shape: "concave", apps: ["surface"], level: "pro", img: "funnel-preview.jpg",
   features: ["nonplanar", "radial"], tip: true,
   changes: [["nonplanar_layers", "on"], ["enable_arc_fitting", "off"], ["top_surface_pattern", "radial"], ["top_shell_layers", "6"], ["wall_loops", "4"]]},
  {id: "dome", name: "0.20mm Example Dome @Revon", shape: "convex", apps: ["surface"], level: "pro", img: "nonplanar.jpg",
   features: ["nonplanar", "radial"],
   changes: [["nonplanar_layers", "on"], ["enable_arc_fitting", "off"], ["top_surface_pattern", "turbine"], ["top_shell_layers", "5"]]},
  {id: "ribbed", name: "0.20mm Example Ribbed Top @Revon", shape: "ribbed", apps: ["surface", "strength"], level: "pro", img: "lamellae.jpg",
   features: ["nonplanar"],
   changes: [["nonplanar_layers", "on"], ["enable_arc_fitting", "off"], ["nonplanar_gap_width", "4 mm"], ["nonplanar_top_along_slope", "on"],
             ["top_surface_pattern", "monotonicline"], ["top_shell_layers", "5"]]},
  {id: "flared", name: "0.20mm Example Flared Cup @Revon", shape: "slanted", apps: ["overhang"], level: "pro", img: "conical.jpg",
   features: ["conical"],
   changes: [["nonplanar_layers", "on"], ["enable_arc_fitting", "off"], ["nonplanar_conical_angle", "12.8°"], ["wall_loops", "3"]]},
  {id: "bowl", name: "0.20mm Example Inward Bowl @Revon", shape: "slanted", apps: ["overhang"], level: "pro", img: "conical.jpg",
   features: ["conical"],
   changes: [["nonplanar_layers", "on"], ["enable_arc_fitting", "off"], ["nonplanar_conical_angle", "-12.8°"], ["wall_loops", "3"]]},
  {id: "torus", name: "0.20mm Example Torus @Revon", shape: "ring", apps: ["overhang", "surface"], level: "pro", img: "conical.jpg",
   features: ["conical"], tip: true,
   changes: [["nonplanar_layers", "on"], ["enable_arc_fitting", "off"], ["nonplanar_conical_angle", "12.8°"], ["nonplanar_conical_ring", "30 mm"],
             ["wall_loops", "3"]]},
  {id: "bracket", name: "0.20mm Example Bracket @Revon", shape: "slender", apps: ["strength"], level: "beginner", img: "along-part.jpg",
   features: ["strength"],
   changes: [["stress_aligned_infill", "on"], ["sparse_infill_pattern", "rectilinear"], ["sparse_infill_density", "30%"], ["wall_loops", "4"]]},
  {id: "strong", name: "0.20mm Example Strong Wall @Revon", shape: "loaded", apps: ["strength"], level: "beginner", img: "staggered.jpg",
   features: ["strength"],
   changes: [["staggered_perimeters", "on"], ["wave_infill", "on"], ["wall_loops", "4"], ["sparse_infill_density", "25%"]]},
  {id: "shelf", name: "0.20mm Example Overhang Shelf @Revon", shape: "shelf", apps: ["overhang"], level: "beginner", img: "arc-overhangs.jpg",
   features: ["arc-overhangs"],
   changes: [["arc_overhangs", "on"]]},
  {id: "lwpla", name: "0.20mm Example LW-PLA Zones @Revon", shape: "foam", apps: ["material"], level: "pro", img: "zones.jpg",
   features: ["zones", "adaptive-temp"], tip: true,
   changes: [["zone_paint_temperatures", "+5, +20, +10, +15, +25, +30, -5, -10 °C"], ["zone_paint_flows", "*"], ["zone_paint_gradient", "6 mm"],
             ["zone_paint_depth", "*"]]}
];

// Settings that are [r]evo's own, and the chapter that explains each.
BOOK.revoKeys = {};
BOOK.features.forEach(function (f) {
  f.keys.forEach(function (k) {
    if (/^(nonplanar_|adaptive_nozzle_|hotend_|zone_paint_|motor_resonance_)|^(staggered_perimeters|stress_aligned_infill|wave_infill|arc_overhangs)$/.test(k.k) &&
        !BOOK.revoKeys[k.k])
      BOOK.revoKeys[k.k] = f.id;
  });
});

// Words for example values that are not numbers: on, off and the enum values used above.
BOOK.words = ["on", "off", "radial", "turbine", "monotonicline", "rectilinear"];

// Article of each chapter on revo3d.pl.
BOOK.article = function (lang, slug) { return "https://revo3d.pl/" + lang + "/wiki/revo-slicer/#" + slug; };
